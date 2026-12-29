#include "core/diagnosticlogging.h"

#define PROVIDER_DEBUG(tag) DECENZA_SUBSYS_VALUE_STREAM(diagnosticOwner(), tag, qDebug) << diagnosticFields()
#define PROVIDER_WARN(tag) DECENZA_SUBSYS_VALUE_STREAM(diagnosticOwner(), tag, qWarning) << diagnosticFields()
#include "aiprovider.h"
#include "airequestshape.h"
#include "../core/translationmanager.h"
#include <QJsonDocument>
#include <QFile>
#include <QDate>
#include <algorithm>
#include <QJsonObject>
#include <QJsonArray>
#include <QNetworkRequest>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariant>

// ============================================================================
// AIProvider base class
// ============================================================================

AIProvider::AIProvider(QNetworkAccessManager* networkManager, QObject* parent)
    : QObject(parent)
    , m_networkManager(networkManager)
{
}

void AIProvider::setStatus(Status status)
{
    if (m_status != status) {
        m_status = status;
        emit statusChanged(status);
    }
}

QString AIProvider::tr_(const char* key, const char* fallback) const {
    return translateOrFallback(m_translationManager, key, fallback);
}

QString AIProvider::truncatedResponseError() const
{
    // Deliberately not "ask a more specific question": analyzeUrl() has no
    // question to narrow (the user pasted a link).
    return tr_("ai.error.truncated",
               "The AI's reply was cut off before it finished. Please try again.");
}

QString AIProvider::truncationNotice() const
{
    return QStringLiteral("\n\n_") +
           tr_("ai.notice.truncated", "This reply was cut off before it finished.") +
           QStringLiteral("_");
}

bool AIProvider::dispatchTruncatedOrEmpty(const QString& text, bool truncated,
                                          const QString& emptyMessage)
{
    if (!truncated && !text.isEmpty())
        return false;

    if (truncated && !text.isEmpty() && m_truncationPolicy == TruncationPolicy::ShowPartial) {
        emit analysisComplete(text + truncationNotice());
        return true;
    }
    emit analysisFailed(truncated ? truncatedResponseError() : emptyMessage);
    return true;
}

QString AIProvider::logSafeErrorBody(const QByteArray& body)
{
    // Even error.type/code and HTML prefixes are remote text and may echo a
    // prompt or credentials. Numeric statuses are captured on the operation.
    return QStringLiteral("bodyFormat=%1 bodyBytes=%2 contentOmitted")
        .arg(QJsonDocument::fromJson(body).isObject() ? QStringLiteral("json") : QStringLiteral("other"))
        .arg(body.size());
}

QString AIProvider::friendlyNetworkError(QNetworkReply* reply) const
{
    switch (reply->error()) {
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::HostNotFoundError:
        return tr_("ai.error.noConnection", "Could not connect to the AI service. Check your internet connection.");
    case QNetworkReply::TimeoutError:
    case QNetworkReply::OperationCanceledError:
        return tr_("ai.error.timeout", "Request timed out. The AI service may be slow — please try again.");
    case QNetworkReply::AuthenticationRequiredError:
        return tr_("ai.error.authFailed", "Authentication failed. Please check your API key in Settings.");
    case QNetworkReply::ContentAccessDenied:
        return tr_("ai.error.accessDenied", "Access denied. Your API key may not have permission for this model.");
    default:
        return tr_("ai.error.requestFailed", "Request failed: %1").arg(reply->errorString());
    }
}

QJsonArray AIProvider::buildOpenAIMessages(const QString& systemPrompt, const QJsonArray& messages)
{
    QJsonArray apiMessages;
    QJsonObject sysMsg;
    sysMsg["role"] = QString("system");
    sysMsg["content"] = systemPrompt;
    apiMessages.append(sysMsg);
    for (const auto& msg : messages) {
        apiMessages.append(msg);
    }
    return apiMessages;
}

QJsonObject AIProvider::userMessage(const QString& text)
{
    return {{"role", QStringLiteral("user")}, {"content", text}};
}

bool AIProvider::beginAnalysis(TruncationPolicy policy, RetryPolicy retry)
{
    if (!isConfigured()) {
        emit analysisFailed(notConfiguredMessage());
        return false;
    }
    setStatus(Status::Busy);
    m_retryPolicy = retry;
    m_retryCount = 0;
    ++m_reqGen;
    m_usedWebSearch = false;
    m_truncationPolicy = policy;
    return true;
}

QString AIProvider::apiErrorMessage(const QJsonObject& root)
{
    const QJsonValue error = root.value(QLatin1String("error"));
    return error.isObject() ? error.toObject().value(QLatin1String("message")).toString()
                            : error.toString();
}

void AIProvider::postAnalysis(const QNetworkRequest& request, const QJsonObject& body,
                              const ReplyParser& parse)
{
    // Photo uploads require a new user action to resend. Do not retain a retry copy.
    if (m_retryPolicy == RetryPolicy::TransientErrors)
        m_retryFn = [this, request, body, parse]() { postAnalysis(request, body, parse); };
    else
        m_retryFn = {};

    QNetworkReply* reply = m_networkManager->post(request, QJsonDocument(body).toJson());
    connect(reply, &QNetworkReply::finished, this, [this, reply, parse]() {
        reply->deleteLater();
        if (tryScheduleRetry(reply))
            return;
        m_retryFn = {};  // Release photo payloads before delivering completion.
        setStatus(Status::Ready);

        const QByteArray bytes = reply->readAll();
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject root = QJsonDocument::fromJson(bytes).object();
        if (const QString apiError = apiErrorMessage(root); !apiError.isEmpty()) {
            PROVIDER_DEBUG("AIProvider") << name() << "API error" << httpStatus << "remoteErrorContentOmitted";
            emit analysisFailed(apiErrorText(apiError));
        } else if (reply->error() != QNetworkReply::NoError) {
            // Bounded/classified, never the raw body — see logSafeErrorBody().
            if (!bytes.isEmpty())
                PROVIDER_DEBUG("AIProvider") << name() << "request failed" << httpStatus << "-" << logSafeErrorBody(bytes);
            emit analysisFailed(friendlyNetworkError(reply));
        } else {
            parse(root);
        }
    });
}

void CloudAIProvider::sendConnectionTest(QNetworkRequest request, const QJsonObject& body,
                                    const QString& connectedMessage, bool forbiddenMeansBadKey)
{
    if (!isConfigured()) {
        emit testResult(false, tr_("ai.test.keyNotConfigured", "API key not configured"));
        return;
    }
    // Disable HTTP/2 -- Qt's HTTP/2 layer intercepts 401 as an auth challenge
    // instead of passing the response body through, breaking custom auth schemes
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    QNetworkReply* reply = body.isEmpty() ? m_networkManager->get(request)
                                          : m_networkManager->post(request, QJsonDocument(body).toJson());
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, connectedMessage, forbiddenMeansBadKey]() {
        reportConnectionTest(reply, connectedMessage, forbiddenMeansBadKey);
    });
}

void CloudAIProvider::reportConnectionTest(QNetworkReply* reply, const QString& connectedMessage,
                                      bool forbiddenMeansBadKey)
{
    reply->deleteLater();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
    const QString apiError = apiErrorMessage(root);

    if (httpStatus == 401 || (forbiddenMeansBadKey && httpStatus == 403)) {
        emit testResult(false, apiError.isEmpty()
            ? tr_("ai.test.invalidKey", "Invalid API key")
            : tr_("ai.test.authFailed", "Authentication failed: %1").arg(apiError));
    } else if (reply->error() != QNetworkReply::NoError) {
        emit testResult(false, apiError.isEmpty()
            ? tr_("ai.test.connectionFailed", "Connection failed: %1").arg(reply->errorString())
            : tr_("ai.test.apiError", "API error: %1").arg(apiError));
    } else if (root.contains(QLatin1String("error"))) {
        emit testResult(false, tr_("ai.test.apiError", "API error: %1")
            .arg(apiError.isEmpty() ? tr_("ai.test.unknownError", "Unknown API error") : apiError));
    } else {
        emit testResult(true, connectedMessage);
    }
}

bool AIProvider::isRetryableHttpStatus(int httpStatus, int retryCount)
{
    if (httpStatus == 429 || httpStatus == 502 || httpStatus == 503 || httpStatus == 504)
        return retryCount < MAX_RETRIES;
    if (httpStatus >= 500 && httpStatus < 600)
        return retryCount < 1;
    return false;
}

int AIProvider::computeRetryDelayMs(int retryCount, QNetworkReply* reply)
{
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (httpStatus == 429) {
        const QByteArray retryAfter = reply->rawHeader("Retry-After");
        if (!retryAfter.isEmpty()) {
            bool ok;
            const int seconds = retryAfter.toInt(&ok);
            if (ok && seconds > 0)
                return qMin(seconds * 1000, 30000);
        }
    }
    return 1000 << (retryCount - 1);
}

bool AIProvider::tryScheduleRetry(QNetworkReply* reply)
{
    if (auto operation = m_logOperation.lock())
        operation->network(QStringLiteral("provider"), reply->url().toString(),
                           reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
                           int(reply->error()));
    if (!m_retryFn) return false;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (!isRetryableHttpStatus(status, m_retryCount)) return false;
    const int delay = computeRetryDelayMs(++m_retryCount, reply);
    const QByteArray body = reply->readAll();
    PROVIDER_DEBUG("Retry") << "HTTP" << status << "- retry" << m_retryCount
               << "in" << delay << "ms"
               << (body.isEmpty() ? QString() : QStringLiteral("- ") + logSafeErrorBody(body));
    // A server-driven backoff, not a heuristic guard. The generation counter
    // stops a stale timer firing after a new analyze() call.
    const int gen = m_reqGen;
    QTimer::singleShot(delay, this, [this, gen]() {
        if (gen != m_reqGen) return;
        // postAnalysis replaces m_retryFn. Keep this callable and its captured
        // request alive until the resend has finished reading that request.
        const auto retry = m_retryFn;
        retry();
    });
    return true;
}

QString AIProvider::shortModelName() const
{
    const QString model = modelName();
    for (const ModelOption& opt : availableModels()) {
        if (opt.id == model)
            return opt.displayName;
    }
    return model;
}

// Per-shot cost lines, from the tokens each model used on a real shot-analysis
// request (system + user prompt, cold cache) at the provider's published rate;
// monthly = 3 shots a day. AI_ADVISOR.md carries the rates and token counts.
// These rot: a catalog change updates this table in the same diff. A model with
// no line shows none, rather than a borrowed price.
// Terra 6.1: ~13.1K input / 0.34K output including reasoning on tasted
// scenarios at low effort, $1/$5 per million (2026-10-30 replay).
// Luna medium: ~13.1K input / 1.85K output including reasoning on tasted
// scenarios at $0.10/$0.50 per million in the same replay.
// These estimates exclude cache read/write adjustments.
namespace {
struct CostLine { const char* model; const char* key; const char* text; };
const CostLine kCostLines[] = {
    { "gpt-6.2-sol", "ai.cost.openai.sol62",
      "About $0.03 per shot — roughly $2.65/month at 3 shots a day." },
    { "gpt-6-luna", "ai.cost.openai.luna6.medium",
      "About $0.0022 per shot — roughly $0.20/month at 3 shots a day." },
    { "gpt-6.1-terra", "ai.cost.openai.terra61",
      "Estimated $0.015 per shot — roughly $1.40/month at 3 shots a day." },
    // Sonnet's tokenizer counts ~60% more tokens than OpenAI's for the same
    // prompt, and the first call writes the 5-minute cache at 1.25x.
    { "claude-sonnet-5-6", "ai.cost.anthropic.sonnet56",
      "About $0.06 per shot — roughly $5.80/month at 3 shots a day. "
      "Follow-up questions within a few minutes cost much less." },
    // Haiku 5.5: cold, with the cache write and ~1K thinking tokens (2026-10-07).
    { "claude-haiku-5-5", "ai.cost.anthropic.haiku55",
      "About $0.003 per shot — roughly $0.30/month at 3 shots a day. "
      "Follow-up questions within a few minutes cost much less." },
    // At its January 1, 2027 rate, $1.50/$7.50: Google charges half until then,
    // and users should not pick on an introductory price.
    { "gemini-3.8-flash", "ai.cost.gemini.flash38.2027",
      "About $0.024 per shot — roughly $2.20/month at 3 shots a day." },
    { "gemini-helium", "ai.cost.gemini.helium",
      "About $0.027 per shot — roughly $2.45/month at 3 shots a day." },
    // OpenRouter-only lines, from the cost it reported (2026-10-06). Its other
    // models price as their direct counterpart; Sonnet differs, with no cache write
    // (5.6: the direct replay's tokens at list price, 2026-12-22, not a reported cost).
    { "anthropic/claude-sonnet-5.6", "ai.cost.openrouter.sonnet56",
      "About $0.06 per shot — roughly $5.05/month at 3 shots a day." },
    // Haiku 5.5 at reasoning "low", no cache hit (2026-10-07).
    { "anthropic/claude-haiku-5.5", "ai.cost.openrouter.haiku55",
      "About $0.003 per shot — roughly $0.29/month at 3 shots a day." },
    { "z-ai/glm-5.3-flash", "ai.cost.openrouter.glm53flash",
      "About $0.001 per shot — roughly $0.10/month at 3 shots a day." },
    { "google/gemma-4-31b-it", "ai.cost.openrouter.gemma4",
      "About $0.002 per shot — roughly $0.17/month at 3 shots a day." },
};
}  // namespace

bool AIProvider::offersModel(const QString& modelId) const
{
    const QList<ModelOption> models = availableModels();
    return std::any_of(models.cbegin(), models.cend(),
                       [&modelId](const ModelOption& m) { return m.id == modelId; });
}

QString AIProvider::costHintFor(const QString& modelId) const
{
    if (!offersModel(modelId))
        return {};
    for (const QString& id : { modelId, modelId.section(QLatin1Char('/'), -1) }) {
        for (const CostLine& line : kCostLines) {
            if (id == QLatin1String(line.model))
                return tr_(line.key, line.text);
        }
    }
    return {};
}

AIProvider::ScanQuote AIProvider::scanQuote() const
{
    if (!supportsImages()) return {};
    // Short-context USD per million input/output tokens, shared with replay.py.
    static const auto rates = [] {
        QFile file(QStringLiteral(":/ai/model_rates.json"));
        if (!file.open(QIODevice::ReadOnly)) return QJsonObject{};
        return QJsonDocument::fromJson(file.readAll()).object();
    }();
    ScanQuote best;
    for (const auto& option : availableModels()) {
        const auto rate = rates.value(option.id).toArray();
        if (rate.size() != 2 || rate[0].toDouble() <= 0 || rate[1].toDouble() <= 0) continue;
        // Google lists a half-price introductory period through December 2026.
        const double factor = option.id == "gemini-3.8-flash" && QDate::currentDate() < QDate(2027, 1, 1)
            ? 0.5 : 1.0;
        // Observed single-image input and output. Include a cold 5-minute
        // Claude prompt cache write (1.25x), excluding optional search fees.
        const bool flash = option.id == "gemini-3.8-flash";
        const auto estimate = [&](int photos) {
            const bool haiku = option.id == "claude-haiku-5-5";
            const double input = haiku ? 3339 * 1.25 + 3224 * photos
                                       : 300 + (flash ? 1063 : 1500) * photos;
            const int output = haiku ? 100 : flash ? 50 : 400;
            return factor * (input * rate[0].toDouble() + output * rate[1].toDouble()) / 1e6;
        };
        if (best.model.isEmpty() || estimate(1) < best.onePhotoUsd) {
            // Upper estimate includes one paid search and its token budget,
            // including Claude cache writes. Free quotas and actual usage vary.
            const bool google = id() == "gemini";
            const double searchInput = google ? 500 : id() == "anthropic" ? 16000 : 8000;
            const double search = (google ? 0.014 : 0.010)
                + factor * (searchInput * rate[0].toDouble() + 600 * rate[1].toDouble()) / 1e6;
            best = {option.id, option.displayName, estimate(1), estimate(2), search};
        }
    }
    return best;
}

QString AIProvider::defaultCatalogModel() const
{
    const QList<ModelOption> models = availableModels();
    return models.isEmpty() ? QString() : models.first().id;
}

void AIProvider::selectCatalogModel(QString& model, const QString& modelId)
{
    if (modelId.isEmpty()) {
        model = defaultCatalogModel();
        return;
    }
    if (offersModel(modelId)) {
        model = modelId;
        return;
    }
    PROVIDER_WARN("AIProvider") << name() << "ignoring unknown model id:" << modelId;
}

// ============================================================================
// OpenAI Provider
// ============================================================================

OpenAIProvider::OpenAIProvider(QNetworkAccessManager* networkManager,
                               const QString& apiKey,
                               QObject* parent)
    : CloudAIProvider(networkManager, apiKey, parent)
{
    m_model = defaultCatalogModel();
}

QList<AIProvider::ModelOption> OpenAIProvider::availableModels() const
{
    // Sol remains the default; Terra is an optional middle price tier.
    // Rationale and measurements in docs/CLAUDE_MD/AI_ADVISOR.md.
    return {
        { "gpt-6.2-sol", "GPT-6.2 Sol" },
        { "gpt-6-luna", "GPT-6 Luna" },
        { "gpt-6.1-terra", "GPT-6.1 Terra" },
    };
}

QString OpenAIProvider::modelHint() const
{
    return QStringLiteral(
               "GPT-6.2 Sol is recommended: concise and careful. GPT-6 Luna is the best value "
               "tested, at about a twentieth of Sol's token price. "
               "GPT-6.1 Terra costs half as much per token as Sol.");
}

QString OpenAIProvider::notConfiguredMessage() const
{
    return tr_("ai.openai.keyMissing", "OpenAI API key not configured");
}

QString OpenAIProvider::apiErrorText(const QString& message) const
{
    return tr_("ai.openai.error", "OpenAI error: %1").arg(message);
}

QNetworkRequest OpenAIProvider::request(const QString& path, int timeoutMs) const
{
    return AIRequestShape::openAIRequest(m_baseUrl, m_apiKey, path, timeoutMs);
}

void OpenAIProvider::sendChat(const QJsonArray& messages, const QString& scanModel)
{
    const auto& model = scanModel.isEmpty() ? m_model : scanModel;
    QJsonObject requestBody;
    requestBody["model"] = model;
    requestBody["messages"] = messages;
    // gpt-5-family reasoning models REJECT max_tokens on chat/completions
    // ("Unsupported parameter"): HTTP 400 on gpt-5.4/gpt-5.4-mini, July 2026.
    requestBody["max_completion_tokens"] = MAX_OUTPUT_TOKENS;
    // Advisor settings use Terra low and Luna medium, separate from translation.
    if (scanModel.isEmpty()) AIRequestShape::setOpenAIAdvisorReasoning(requestBody, model);
    else AIRequestShape::minimizeOpenAIReasoning(requestBody, model);

    postAnalysis(request(QStringLiteral("/v1/chat/completions"), ANALYSIS_TIMEOUT_MS), requestBody,
                 [this](const QJsonObject& root) { onChatReply(root); });
}

void OpenAIProvider::analyze(const QString& systemPrompt, const QString& userPrompt)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;
    sendChat(buildOpenAIMessages(systemPrompt, QJsonArray{userMessage(userPrompt)}));
}

void OpenAIProvider::analyzeConversation(const QString& systemPrompt, const QJsonArray& messages)
{
    if (!beginAnalysis(TruncationPolicy::ShowPartial)) return;
    sendChat(buildOpenAIMessages(systemPrompt, messages));
}

void OpenAIProvider::extract(const QString& systemPrompt, const QString& userPrompt, const QString& model)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;
    sendChat(buildOpenAIMessages(systemPrompt, QJsonArray{userMessage(userPrompt)}), model);
}

void OpenAIProvider::extractImages(const QString& prompt, const QList<QByteArray>& jpeg, const QString& instruction)
{
    if (!beginAnalysis(TruncationPolicy::Fail, RetryPolicy::Never)) return;
    QJsonArray parts;
    for (const auto& image : jpeg)
        parts.append(QJsonObject{{"type", "input_image"}, {"image_url",
            QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(image.toBase64())}});
    parts.append(QJsonObject{{"type", "input_text"}, {"text", instruction}});
    const QJsonObject message{{"role", "user"}, {"content", parts}};
    sendWebRequest(prompt, QJsonArray{message}, scanQuote().model);
}

void OpenAIProvider::analyzeUrl(const QString& systemPrompt, const QString& userPrompt, const QString& model)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;
    sendWebRequest(systemPrompt, userPrompt, model);
}

void OpenAIProvider::sendWebRequest(const QString& systemPrompt, const QJsonValue& input, const QString& model)
{
    // web_search lives on the Responses API; its open_page action retrieves
    // the URL named in the user prompt (add-recipe-wizard-tea).
    QJsonObject requestBody;
    requestBody["model"] = model.isEmpty() ? m_model : model;
    requestBody["instructions"] = systemPrompt;
    requestBody["input"] = input;
    QJsonObject searchTool;
    searchTool["type"] = QString("web_search");
    requestBody["tools"] = QJsonArray{searchTool};
    // Reasoning "low": the lowest value every catalog entry accepts here
    // (gpt-6.2-sol rejects "none"; verified with web_search at "low":
    // Luna 2026-10-05, Terra 6.1 2026-10-30, Sol 6.2 2026-12-22). max_output_tokens covers
    // reasoning + the JSON answer; this path never emits a nextShot block.
    QJsonObject reasoning;
    reasoning["effort"] = QString("low");
    requestBody["reasoning"] = reasoning;
    requestBody["max_output_tokens"] = MAX_OUTPUT_TOKENS;

    postAnalysis(request(QStringLiteral("/v1/responses"), ANALYSIS_TIMEOUT_MS), requestBody,
                 [this](const QJsonObject& root) { onResponsesReply(root); });
}

void OpenAIProvider::searchWeb(const QString& systemPrompt, const QString& userPrompt, const QString& model)
{
    // OpenAI's one `web_search` tool both searches and opens a page, so this
    // is analyzeUrl's request.
    analyzeUrl(systemPrompt, userPrompt, model);
}

void OpenAIProvider::onResponsesReply(const QJsonObject& root)
{
    // The output array interleaves reasoning/web_search_call items with message
    // items. Part types are collected because when the answer is missing, WHAT
    // came back is the diagnosis (#1691: log shape, not content).
    QString text;
    QString refusal;
    QStringList partTypes;
    const QJsonArray output = root["output"].toArray();
    int searchCalls = 0;
    for (const QJsonValue& itemVal : output) {
        const QJsonObject item = itemVal.toObject();
        if (item["type"] == "web_search_call") ++searchCalls;
        if (item["type"].toString() != QLatin1String("message"))
            continue;
        const QJsonArray content = item["content"].toArray();
        for (const QJsonValue& partVal : content) {
            const QJsonObject part = partVal.toObject();
            const QString partType = part["type"].toString();
            partTypes << partType;
            if (partType == QLatin1String("output_text"))
                text += part["text"].toString();
            else if (partType == QLatin1String("refusal"))
                refusal = part["refusal"].toString();
        }
    }
    m_usedWebSearch = searchCalls > 0;
    PROVIDER_DEBUG("AIProvider") << "OpenAI web search calls:" << searchCalls;

    // Gate on completion, not on one reason. `incomplete_details.reason` is
    // also "content_filter", and status can be "failed"/"cancelled" — anything
    // other than "completed" means the text in hand is not the whole answer.
    const QString status = root["status"].toString();
    const QString incompleteReason = root["incomplete_details"].toObject()["reason"].toString();
    const bool truncated = status != QLatin1String("completed");
    if (text.isEmpty() || truncated) {
        PROVIDER_DEBUG("AIProvider") << "OpenAI Responses: model" << diagnosticModel() << "status" << diagnosticCode(status)
                   << "incomplete_reason" << diagnosticCode(incompleteReason)
                   << "part count" << partTypes.size() << "text chars" << text.size();
        // A refusal explains itself; the generic message took #1691 three days to place.
        if (text.isEmpty() && !refusal.isEmpty()) {
            emit analysisFailed(tr_("ai.openai.refused", "OpenAI declined the request: %1").arg(refusal));
            return;
        }
        if (dispatchTruncatedOrEmpty(text, truncated,
                tr_("ai.openai.emptyContent", "OpenAI returned empty response content")))
            return;
    }
    emit analysisComplete(text);
}

void OpenAIProvider::onChatReply(const QJsonObject& root)
{
    QJsonArray choices = root["choices"].toArray();
    if (choices.isEmpty()) {
        emit analysisFailed(tr_("ai.openai.noResponse", "OpenAI returned no response"));
        return;
    }

    const QJsonObject choice = choices[0].toObject();
    const QString finishReason = choice["finish_reason"].toString();
    const QJsonObject message = choice["message"].toObject();
    QString content = message["content"].toString();
    // "length" = hit max_completion_tokens; "content_filter" = moderation cut
    // it short. Either way the text in hand is not the whole answer.
    const bool truncated = finishReason == QLatin1String("length")
                        || finishReason == QLatin1String("content_filter");
    if (content.isEmpty() || truncated) {
        PROVIDER_DEBUG("OpenAI") << "model" << diagnosticModel() << "finish_reason" << diagnosticCode(finishReason)
                   << "content chars" << content.size()
                   << "reasoning tokens"
                   << root["usage"].toObject()["completion_tokens_details"]
                          .toObject()["reasoning_tokens"].toInt();
        // `message.refusal` carries the model's own stated reason; without this
        // it reads as a bare "empty response content".
        const QString refusal = message["refusal"].toString();
        if (content.isEmpty() && !refusal.isEmpty()) {
            emit analysisFailed(tr_("ai.openai.refused", "OpenAI declined the request: %1").arg(refusal));
            return;
        }
        if (dispatchTruncatedOrEmpty(content, truncated,
                tr_("ai.openai.emptyContent", "OpenAI returned empty response content")))
            return;
    }
    emit analysisComplete(content);
}

void OpenAIProvider::testConnection()
{
    // Lists models: a GET, so no tokens are spent.
    sendConnectionTest(request(QStringLiteral("/v1/models"), TEST_TIMEOUT_MS), {},
                       tr_("ai.openai.connected", "Connected to OpenAI successfully"), false);
}

// ============================================================================
// Anthropic Provider
// ============================================================================

// Shared with the bulk translator; see src/ai/airequestshape.h.
using AIRequestShape::minimizeAnthropicThinking;
using AIRequestShape::setAnthropicAdvisorThinking;

AnthropicProvider::AnthropicProvider(QNetworkAccessManager* networkManager,
                                     const QString& apiKey,
                                     QObject* parent)
    : CloudAIProvider(networkManager, apiKey, parent)
{
    m_model = defaultCatalogModel();
}

QList<AIProvider::ModelOption> AnthropicProvider::availableModels() const
{
    // Haiku 5.5 passed only with thinking on (AIRequestShape::setAnthropicAdvisorThinking).
    return {
        { "claude-sonnet-5-6", "Sonnet 5.6" },
        { "claude-haiku-5-5", "Haiku 5.5" },
    };
}

QString AnthropicProvider::modelHint() const
{
    return QStringLiteral(
               "Sonnet 5.6 is recommended: the most thorough dial-in reasoning, with the longest "
               "replies. Haiku 5.5 costs about a twentieth as much, with shorter replies.");
}

QString AnthropicProvider::notConfiguredMessage() const
{
    return tr_("ai.anthropic.keyMissing", "Anthropic API key not configured");
}

QString AnthropicProvider::apiErrorText(const QString& message) const
{
    return tr_("ai.anthropic.error", "Anthropic error: %1").arg(message);
}

QNetworkRequest AnthropicProvider::request(int timeoutMs) const
{
    // Caching is per block in the body: see ephemeralCache().
    return AIRequestShape::anthropicRequest(m_baseUrl, m_apiKey, timeoutMs);
}

QJsonObject AnthropicProvider::requestBody(const QString& systemPrompt, const QJsonArray& messages,
                                           bool advisorThinking, const QString& scanModel) const
{
    const auto& model = scanModel.isEmpty() ? m_model : scanModel;
    QJsonObject body;
    body["model"] = model;
    body["max_tokens"] = MAX_OUTPUT_TOKENS;
    if (advisorThinking)
        setAnthropicAdvisorThinking(body, model);
    else
        minimizeAnthropicThinking(body, model);
    body["system"] = buildCachedSystemPrompt(systemPrompt);
    body["messages"] = messages;
    return body;
}

void AnthropicProvider::sendRequest(const QJsonObject& requestBody, const QByteArray& betaFeature)
{
    QNetworkRequest req = request(ANALYSIS_TIMEOUT_MS);
    // Beta opt-in, for the request bodies that carry a beta tool. Empty for
    // everything else — the header is per-feature, not a blanket flag.
    if (!betaFeature.isEmpty())
        req.setRawHeader("anthropic-beta", betaFeature);
    postAnalysis(req, requestBody, [this](const QJsonObject& root) { onAnalysisReply(root); });
}

void AnthropicProvider::analyze(const QString& systemPrompt, const QString& userPrompt)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;
    sendRequest(requestBody(systemPrompt, QJsonArray{userMessage(userPrompt)}, true));
}

void AnthropicProvider::extract(const QString& systemPrompt, const QString& userPrompt, const QString& model)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;
    sendRequest(requestBody(systemPrompt, QJsonArray{userMessage(userPrompt)}, false, model));
}

static QJsonArray anthropicSearchTools(int limit)
{
    return QJsonArray{QJsonObject{{"type", "web_search_20250305"}, {"name", "web_search"}, {"max_uses", limit}}};
}

void AnthropicProvider::extractImages(const QString& prompt, const QList<QByteArray>& jpeg, const QString& instruction)
{
    if (!beginAnalysis(TruncationPolicy::Fail, RetryPolicy::Never)) return;
    QJsonArray parts;
    for (const auto& image : jpeg)
        parts.append(QJsonObject{{"type", "image"}, {"source", QJsonObject{
            {"type", "base64"}, {"media_type", "image/jpeg"}, {"data", QString::fromLatin1(image.toBase64())}}}});
    parts.append(QJsonObject{{"type", "text"}, {"text", instruction}});
    const QJsonObject message{{"role", "user"}, {"content", parts}};
    auto body = requestBody(prompt, QJsonArray{message}, false, scanQuote().model);
    body["tools"] = anthropicSearchTools(1);
    sendRequest(body);
}

void AnthropicProvider::analyzeUrl(const QString& systemPrompt, const QString& userPrompt, const QString& model)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;

    QJsonObject body = requestBody(systemPrompt, QJsonArray{userMessage(userPrompt)}, false, model);
    // max_uses 2 allows one retry; max_content_tokens bounds the cost of a
    // huge page (fetched content is billed as input tokens).
    QJsonObject fetchTool;
    fetchTool["type"] = QString("web_fetch_20250910");
    fetchTool["name"] = QString("web_fetch");
    fetchTool["max_uses"] = 2;
    fetchTool["max_content_tokens"] = 20000;
    body["tools"] = QJsonArray{fetchTool};

    // web_fetch is a BETA tool: without the opt-in header the API rejects the
    // request. (web_search, used by searchWeb, is GA.)
    sendRequest(body, QByteArrayLiteral("web-fetch-2025-09-10"));
}

void AnthropicProvider::searchWeb(const QString& systemPrompt, const QString& userPrompt, const QString& model)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;

    QJsonObject body = requestBody(systemPrompt, QJsonArray{userMessage(userPrompt)}, false, model);
    body["tools"] = anthropicSearchTools(model.isEmpty() ? 3 : 1);
    sendRequest(body);
}

void AnthropicProvider::analyzeConversation(const QString& systemPrompt, const QJsonArray& messages)
{
    if (!beginAnalysis(TruncationPolicy::ShowPartial)) return;
    sendRequest(requestBody(systemPrompt, messagesWithCachedFirstUser(messages), true));
}

// The cache_control every cached block carries. 5 minutes, not 1 hour: a
// 5-minute write costs 1.25x input against 2x, reads cost 0.1x either way, and
// each read restarts the TTL, so back-to-back questions stay cached. 1 hour
// only pays when the next question comes 5-60 minutes later, the uncommon
// case here (2026-10-05; the arithmetic is in AI_ADVISOR.md).
static QJsonObject ephemeralCache()
{
    QJsonObject cacheControl;
    cacheControl["type"] = QString("ephemeral");
    cacheControl["ttl"] = QString("5m");  // Anthropic API: Literal["5m", "1h"]
    return cacheControl;
}

QJsonArray AnthropicProvider::messagesWithCachedFirstUser(const QJsonArray& messages)
{
    // The first user message carries the per-shot context that follow-up
    // turns resend, so they read it at 0.1x. No-op unless messages[0] is a
    // plain-string user message.
    if (messages.isEmpty()) return messages;
    QJsonObject first = messages[0].toObject();
    if (first.value("role").toString() != "user") return messages;
    if (!first.value("content").isString()) return messages;

    QJsonObject block;
    block["type"] = QString("text");
    block["text"] = first.value("content").toString();
    block["cache_control"] = ephemeralCache();

    QJsonArray contentArr;
    contentArr.append(block);
    first["content"] = contentArr;

    QJsonArray out;
    out.append(first);
    for (qsizetype i = 1; i < messages.size(); ++i)
        out.append(messages[i]);
    return out;
}

QJsonArray AnthropicProvider::buildCachedSystemPrompt(const QString& systemPrompt)
{
    // The system prompt is the same for every shot, so it caches across shots too.
    QJsonObject block;
    block["type"] = QString("text");
    block["text"] = systemPrompt;
    block["cache_control"] = ephemeralCache();

    QJsonArray systemArray;
    systemArray.append(block);
    return systemArray;
}

void AnthropicProvider::onAnalysisReply(const QJsonObject& root)
{
    const auto usage = root["usage"].toObject();
    const int searches = usage["server_tool_use"].toObject()["web_search_requests"].toInt();
    m_usedWebSearch = searches > 0;
    PROVIDER_DEBUG("AIProvider") << "Anthropic usage — input:" << usage["input_tokens"].toInt()
        << "output:" << usage["output_tokens"].toInt()
        << "cache writes:" << usage["cache_creation_input_tokens"].toInt()
        << "cache reads:" << usage["cache_read_input_tokens"].toInt()
        << "searches:" << searches;
    // Read stop_reason BEFORE any content gate, or the truncation branch is
    // unreachable for a reply that stopped with nothing to show.
    const QString stopReason = root["stop_reason"].toString();

    QJsonArray content = root["content"].toArray();
    if (content.isEmpty()) {
        PROVIDER_DEBUG("Anthropic") << "model" << diagnosticModel() << "no content blocks, stop_reason" << diagnosticCode(stopReason);
        emit analysisFailed(stopReason == QLatin1String("max_tokens")
            ? truncatedResponseError()
            : tr_("ai.anthropic.noResponse", "Anthropic returned no response"));
        return;
    }

    const QString text = AIRequestShape::anthropicReplyText(root);
    // Allow-list the two natural ends, which fails safe as Anthropic adds
    // reasons. "pause_turn" (a paused server-tool turn, reachable via
    // analyzeUrl's web_fetch) is partial by definition; "refusal" and
    // "model_context_window_exceeded" are not answers either.
    const bool unfinished = stopReason != QLatin1String("end_turn")
                         && stopReason != QLatin1String("stop_sequence");
    if (text.isEmpty() || unfinished) {
        // Content can be non-empty with no text block (a thinking-only reply,
        // #1691), indistinguishable from a refusal without the block types.
        // The model matters too: the thinking default differs BETWEEN models.
        QStringList blockTypes;
        for (const QJsonValue& block : content)
            blockTypes << block.toObject()["type"].toString();
        PROVIDER_DEBUG("Anthropic") << "model" << diagnosticModel() << "stop_reason" << diagnosticCode(stopReason)
                   << "block count" << blockTypes.size() << "text chars" << text.size()
                   << "output tokens" << root["usage"].toObject()["output_tokens"].toInt();
        if (dispatchTruncatedOrEmpty(text, unfinished,
                tr_("ai.anthropic.emptyContent", "Anthropic returned empty response content")))
            return;
    }
    emit analysisComplete(text);
}

void AnthropicProvider::testConnection()
{
    // Thinking off, or at the model's minimum: more would use up the 10-token
    // budget. This check only looks for an error, so it passed while every
    // real request failed (#1691).
    QJsonObject body;
    body["model"] = m_model;
    body["max_tokens"] = 10;
    minimizeAnthropicThinking(body, m_model);
    body["messages"] = QJsonArray{userMessage(QStringLiteral("Hi"))};

    sendConnectionTest(request(TEST_TIMEOUT_MS), body,
                       tr_("ai.anthropic.connected", "Connected to Anthropic successfully"), false);
}

// ============================================================================
// Gemini Provider
// ============================================================================

static QJsonObject geminiText(const QString& text, const QString& role = {})
{
    QJsonObject content{{"parts", QJsonArray{QJsonObject{{"text", text}}}}};
    if (!role.isEmpty())
        content["role"] = role;
    return content;
}

GeminiProvider::GeminiProvider(QNetworkAccessManager* networkManager,
                               const QString& apiKey,
                               QObject* parent)
    : CloudAIProvider(networkManager, apiKey, parent)
{
    m_model = defaultCatalogModel();
}

QList<AIProvider::ModelOption> GeminiProvider::availableModels() const
{
    // Every cheaper Gemini (3.5 and 3.1 Flash-Lite, 2.5 Flash) gave wrong grind
    // advice when replayed (tools/ai_model_eval/README.md).
    return {
        { "gemini-3.8-flash", "3.8 Flash" },
        { "gemini-helium", "Helium" },
    };
}

QString GeminiProvider::modelHint() const
{
    return QStringLiteral(
               "3.8 Flash gives sound, concise advice. Helium is newer, with more detailed replies, "
               "and costs about a tenth more per shot.");
}

QString GeminiProvider::notConfiguredMessage() const
{
    return tr_("ai.gemini.keyMissing", "Gemini API key not configured");
}

QString GeminiProvider::apiErrorText(const QString& message) const
{
    return tr_("ai.gemini.error", "Gemini error: %1").arg(message);
}

QNetworkRequest GeminiProvider::request(int timeoutMs) const
{
    return AIRequestShape::geminiRequest(m_baseUrl, m_apiKey, m_model, timeoutMs);
}

void GeminiProvider::sendRequest(QJsonObject requestBody, const QString& scanModel)
{
    const auto& model = scanModel.isEmpty() ? m_model : scanModel;
    requestBody["generationConfig"] = AIRequestShape::geminiGenerationConfig(model);
    postAnalysis(AIRequestShape::geminiRequest(m_baseUrl, m_apiKey, model, ANALYSIS_TIMEOUT_MS), requestBody,
                 [this](const QJsonObject& root) { onAnalysisReply(root); });
}

QJsonObject GeminiProvider::oneShotBody(const QString& systemPrompt, const QString& userPrompt) const
{
    QJsonObject body;
    body["system_instruction"] = geminiText(systemPrompt);
    body["contents"] = QJsonArray{geminiText(userPrompt, QStringLiteral("user"))};
    return body;
}

void GeminiProvider::analyze(const QString& systemPrompt, const QString& userPrompt)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;
    sendRequest(oneShotBody(systemPrompt, userPrompt));
}

void GeminiProvider::extract(const QString& systemPrompt, const QString& userPrompt, const QString& model)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;
    sendRequest(oneShotBody(systemPrompt, userPrompt), model);
}

static QJsonArray geminiSearchTools()
{
    return QJsonArray{QJsonObject{{"google_search", QJsonObject{}}}};
}

void GeminiProvider::extractImages(const QString& prompt, const QList<QByteArray>& jpeg, const QString& instruction)
{
    if (!beginAnalysis(TruncationPolicy::Fail, RetryPolicy::Never)) return;
    QJsonArray parts;
    for (const auto& image : jpeg)
        parts.append(QJsonObject{{"inline_data", QJsonObject{
            {"mime_type", "image/jpeg"}, {"data", QString::fromLatin1(image.toBase64())}}}});
    parts.append(QJsonObject{{"text", instruction}});
    const QJsonObject message{{"role", "user"}, {"parts", parts}};
    auto body = oneShotBody(prompt, QString());
    body["contents"] = QJsonArray{message};
    body["tools"] = geminiSearchTools();
    sendRequest(body, scanQuote().model);
}

void GeminiProvider::analyzeUrl(const QString& systemPrompt, const QString& userPrompt, const QString& model)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;

    QJsonObject body = oneShotBody(systemPrompt, userPrompt);
    QJsonObject urlContextTool;
    urlContextTool["url_context"] = QJsonObject{};
    body["tools"] = QJsonArray{urlContextTool};

    sendRequest(body, model);
}

void GeminiProvider::searchWeb(const QString& systemPrompt, const QString& userPrompt, const QString& model)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;

    QJsonObject body = oneShotBody(systemPrompt, userPrompt);
    body["tools"] = geminiSearchTools();
    sendRequest(body, model);
}

void GeminiProvider::analyzeConversation(const QString& systemPrompt, const QJsonArray& messages)
{
    if (!beginAnalysis(TruncationPolicy::ShowPartial)) return;

    QJsonArray contents;
    for (const auto& msg : messages) {
        QJsonObject m = msg.toObject();
        QString role = m["role"].toString();
        if (role != "user" && role != "assistant") {
            PROVIDER_WARN("GeminiProvider") << "Skipping message with unexpected role:" << role;
            continue;
        }
        contents.append(geminiText(m["content"].toString(),
                                   role == "assistant" ? QStringLiteral("model") : role));
    }

    QJsonObject body;
    body["system_instruction"] = geminiText(systemPrompt);
    body["contents"] = contents;
    sendRequest(body);
}

void GeminiProvider::onAnalysisReply(const QJsonObject& root)
{
    const QJsonObject usage = root["usageMetadata"].toObject();
    const QJsonArray candidates = root["candidates"].toArray();
    const auto queries = candidates.at(0).toObject()["groundingMetadata"].toObject()["webSearchQueries"].toArray();
    m_usedWebSearch = !queries.isEmpty();
    PROVIDER_DEBUG("AIProvider") << "Gemini usage — prompt:" << usage["promptTokenCount"].toInt()
            << "thoughts:" << usage["thoughtsTokenCount"].toInt()
            << "output:" << usage["candidatesTokenCount"].toInt()
            << "total:" << usage["totalTokenCount"].toInt()
            << "web queries:" << queries.size();

    if (candidates.isEmpty()) {
        // A prompt-level block returns promptFeedback.blockReason and no
        // candidates; that reason IS the explanation.
        const QString blockReason = root["promptFeedback"].toObject()["blockReason"].toString();
        PROVIDER_DEBUG("Gemini") << "model" << diagnosticModel() << "no candidates, blockReason" << diagnosticCode(blockReason);
        emit analysisFailed(blockReason.isEmpty()
            ? tr_("ai.gemini.noResponse", "Gemini returned no response")
            : tr_("ai.gemini.blocked", "Gemini refused the request (%1).").arg(blockReason));
        return;
    }

    // Read finishReason BEFORE the parts gate. Stopping on MAX_TOKENS while
    // still thinking (thinkingLevel "low" is on, not off) returns a
    // finishReason and NO content key: the #1691 shape. SAFETY/RECITATION/
    // PROHIBITED_CONTENT arrive the same way.
    const QString finishReason = candidates[0].toObject()["finishReason"].toString();
    const bool truncated = finishReason == QLatin1String("MAX_TOKENS");

    const QString text = AIRequestShape::geminiReplyText(root);
    if (text.isEmpty() || truncated) {
        // thoughtsTokenCount names a thinking-ate-the-budget failure on sight.
        PROVIDER_DEBUG("Gemini") << "model" << diagnosticModel() << "finishReason" << diagnosticCode(finishReason)
                   << "parts" << candidates[0].toObject()["content"].toObject()["parts"].toArray().size()
                   << "text chars" << text.size()
                   << "thought tokens" << usage["thoughtsTokenCount"].toInt()
                   << "output tokens" << usage["candidatesTokenCount"].toInt();
        if (dispatchTruncatedOrEmpty(text, truncated,
                tr_("ai.gemini.emptyContent", "Gemini returned empty response content")))
            return;
    }
    emit analysisComplete(text);
}

void GeminiProvider::testConnection()
{
    QJsonObject body;
    body["contents"] = QJsonArray{geminiText(QStringLiteral("Hi"), QStringLiteral("user"))};
    sendConnectionTest(request(TEST_TIMEOUT_MS), body,
                       tr_("ai.gemini.connected", "Connected to Gemini successfully"), true);
}

// ============================================================================
// OpenRouter Provider
// ============================================================================

OpenRouterProvider::OpenRouterProvider(QNetworkAccessManager* networkManager,
                                         const QString& apiKey,
                                         QObject* parent)
    : CloudAIProvider(networkManager, apiKey, parent)
{
    m_model = defaultCatalogModel();
}

QList<AIProvider::ModelOption> OpenRouterProvider::availableModels() const
{
    // The direct providers' models, Luna first as the default, plus the two
    // cheap models that gave right grind advice with reasoning on. The others
    // tried gave wrong advice or no reply (tools/ai_model_eval/README.md,
    // 2026-10-06).
    return {
        { AIRequestShape::kOpenRouterDefaultModel, "GPT-6 Luna" },
        { "openai/gpt-6.2-sol", "GPT-6.2 Sol" },
        { "anthropic/claude-sonnet-5.6", "Sonnet 5.6" },
        { "anthropic/claude-haiku-5.5", "Haiku 5.5" },
        { "google/gemini-3.8-flash", "Gemini 3.8 Flash" },
        { "z-ai/glm-5.3-flash", "GLM-5.3 Flash" },
        { AIRequestShape::kOpenRouterGemmaModel, "Gemma 4 31B" },
    };
}

QString OpenRouterProvider::modelHint() const
{
    return QStringLiteral(
               "GPT-6 Luna is the best value of any model tested. GPT-6.2 Sol, Sonnet 5.6, Haiku 5.5 "
               "and Gemini 3.8 Flash are the same models the direct providers offer, at the same "
               "per-token price. GLM-5.3 Flash and Gemma 4 31B cost about what Luna does, with less "
               "testing behind them. OpenRouter adds a 5.5% fee when you buy credits.");
}

QString OpenRouterProvider::notConfiguredMessage() const
{
    return tr_("ai.openrouter.keyMissing", "OpenRouter API key not configured");
}

QString OpenRouterProvider::apiErrorText(const QString& message) const
{
    return tr_("ai.openrouter.error", "OpenRouter error: %1").arg(message);
}

QNetworkRequest OpenRouterProvider::request(int timeoutMs) const
{
    QNetworkRequest req = AIRequestShape::jsonRequest(
        AIRequestShape::endpointUrl("https://openrouter.ai", m_baseUrl, QStringLiteral("/api/v1/chat/completions")),
        timeoutMs);
    req.setRawHeader("Authorization", ("Bearer " + m_apiKey).toUtf8());
    // Attribution headers for OpenRouter leaderboard
    req.setRawHeader("HTTP-Referer", "https://github.com/Kulitorum/Decenza");
    req.setRawHeader("X-Title", "Decenza");
    return req;
}

void OpenRouterProvider::sendChat(const QJsonArray& messages)
{
    QJsonObject requestBody;
    requestBody["model"] = m_model;
    requestBody["messages"] = messages;
    requestBody["max_tokens"] = MAX_OUTPUT_TOKENS;
    AIRequestShape::setOpenRouterAdvisorReasoning(requestBody, m_model);

    postAnalysis(request(ANALYSIS_TIMEOUT_MS), requestBody,
                 [this](const QJsonObject& root) { onAnalysisReply(root); });
}

void OpenRouterProvider::analyze(const QString& systemPrompt, const QString& userPrompt)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;
    sendChat(buildOpenAIMessages(systemPrompt, QJsonArray{userMessage(userPrompt)}));
}

void OpenRouterProvider::analyzeConversation(const QString& systemPrompt, const QJsonArray& messages)
{
    if (!beginAnalysis(TruncationPolicy::ShowPartial)) return;
    sendChat(buildOpenAIMessages(systemPrompt, messages));
}

void OpenRouterProvider::onAnalysisReply(const QJsonObject& root)
{
    QJsonArray choices = root["choices"].toArray();
    if (choices.isEmpty()) {
        emit analysisFailed(tr_("ai.openrouter.noResponse", "OpenRouter returned no response"));
        return;
    }

    const QJsonObject choice = choices[0].toObject();

    // OpenRouter reports an upstream provider failure as a 200 carrying an
    // error object on the CHOICE, which the shared root-level error check does
    // not see.
    const QJsonObject choiceError = choice["error"].toObject();
    if (!choiceError.isEmpty()) {
        const QString message = choiceError["message"].toString();
        PROVIDER_DEBUG("OpenRouter") << "model" << diagnosticModel() << "upstream error"
                   << "remoteErrorContentOmitted";
        emit analysisFailed(apiErrorText(message.isEmpty() ? tr_("ai.error.unknown", "unknown error") : message));
        return;
    }

    // "length" = hit max_tokens, e.g. hidden reasoning eating the cap (#1691);
    // content_filter and error also end the answer early.
    const QString finishReason = choice["finish_reason"].toString();
    const QJsonObject message = choice["message"].toObject();
    QString content = message["content"].toString();
    const bool truncated = finishReason == QLatin1String("length")
                        || finishReason == QLatin1String("content_filter")
                        || finishReason == QLatin1String("error");
    if (content.isEmpty() || truncated) {
        PROVIDER_DEBUG("OpenRouter") << "model" << diagnosticModel() << "finish_reason" << diagnosticCode(finishReason)
                   << "content chars" << content.size();
        const QString refusal = message["refusal"].toString();
        if (content.isEmpty() && !refusal.isEmpty()) {
            emit analysisFailed(tr_("ai.openrouter.refused",
                                    "OpenRouter's model declined the request: %1").arg(refusal));
            return;
        }
        if (dispatchTruncatedOrEmpty(content, truncated,
                tr_("ai.openrouter.emptyContent", "OpenRouter returned empty response content")))
            return;
    }
    emit analysisComplete(content);
}

void OpenRouterProvider::testConnection()
{
    QJsonObject body;
    body["model"] = m_model;
    body["messages"] = QJsonArray{userMessage(QStringLiteral("Hi"))};
    body["max_tokens"] = 10;
    AIRequestShape::setOpenRouterReasoning(body, m_model);

    sendConnectionTest(request(TEST_TIMEOUT_MS), body,
                       tr_("ai.openrouter.connected", "Connected to OpenRouter successfully"), false);
}

// ============================================================================
// Ollama Provider
// ============================================================================

OllamaProvider::OllamaProvider(QNetworkAccessManager* networkManager,
                               const QString& endpoint,
                               const QString& model,
                               QObject* parent)
    : AIProvider(networkManager, parent)
    , m_endpoint(endpoint)
    , m_model(model)
{
}

QString OllamaProvider::notConfiguredMessage() const
{
    return tr_("ai.ollama.notConfigured", "Ollama not configured (need endpoint and model)");
}

QString OllamaProvider::apiErrorText(const QString& message) const
{
    return tr_("ai.ollama.error", "Ollama error: %1").arg(message);
}

QUrl OllamaProvider::url(const char* path) const
{
    QString base = m_endpoint;
    if (!base.endsWith(QLatin1Char('/')))
        base += QLatin1Char('/');
    return QUrl(base + QLatin1String(path));
}

void OllamaProvider::sendRequest(const char* path, const QJsonObject& requestBody)
{
    postAnalysis(AIRequestShape::jsonRequest(url(path), LOCAL_ANALYSIS_TIMEOUT_MS), requestBody,
                 [this](const QJsonObject& root) { onAnalysisReply(root); });
}

void OllamaProvider::analyze(const QString& systemPrompt, const QString& userPrompt)
{
    if (!beginAnalysis(TruncationPolicy::Fail)) return;

    QJsonObject requestBody;
    requestBody["model"] = m_model;
    requestBody["prompt"] = userPrompt;
    requestBody["system"] = systemPrompt;
    requestBody["stream"] = false;
    sendRequest("api/generate", requestBody);
}

void OllamaProvider::analyzeConversation(const QString& systemPrompt, const QJsonArray& messages)
{
    if (!beginAnalysis(TruncationPolicy::ShowPartial)) return;

    QJsonObject requestBody;
    requestBody["model"] = m_model;
    requestBody["stream"] = false;
    requestBody["messages"] = buildOpenAIMessages(systemPrompt, messages);
    sendRequest("api/chat", requestBody);
}

void OllamaProvider::onAnalysisReply(const QJsonObject& root)
{
    // Support both /api/chat (message.content) and /api/generate (response) formats
    const QJsonObject message = root["message"].toObject();
    QString response = message["content"].toString();
    if (response.isEmpty()) {
        response = root["response"].toString();
        // Warn: this fallback can mask a legitimately-empty chat reply
        // (truncation, refusal, thinking-only) behind a shape probe.
        if (!response.isEmpty())
            PROVIDER_WARN("OllamaProvider") << "/api/chat message.content was empty; "
                          "fell back to the /api/generate response field";
    }

    // No token cap is set here, but num_predict and num_ctx in the USER's
    // Modelfile and server config can stop generation (done_reason "length").
    const QString doneReason = root["done_reason"].toString();
    const bool truncated = doneReason == QLatin1String("length");

    if (response.isEmpty() || truncated) {
        // Thinking models (deepseek-r1, qwen3) return reasoning in
        // message.thinking with a possibly-empty content: #1691's shape, locally.
        PROVIDER_DEBUG("Ollama") << "model" << diagnosticModel() << "done_reason" << diagnosticCode(doneReason)
                   << "content chars" << response.size()
                   << "thinking chars" << message["thinking"].toString().size()
                   << "eval_count" << root["eval_count"].toInt();
        if (dispatchTruncatedOrEmpty(response, truncated,
                tr_("ai.ollama.emptyResponse", "Ollama returned empty response")))
            return;
    }

    emit analysisComplete(response);
}

void OllamaProvider::testConnection()
{
    if (m_endpoint.isEmpty()) {
        emit testResult(false, tr_("ai.ollama.endpointMissing", "Ollama endpoint not configured"));
        return;
    }

    refreshModels();
}

void OllamaProvider::refreshModels()
{
    QNetworkRequest req(url("api/tags"));
    req.setTransferTimeout(TEST_TIMEOUT_MS);
    QNetworkReply* reply = m_networkManager->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onModelsReply(reply);
    });
}

void OllamaProvider::onModelsReply(QNetworkReply* reply)
{
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        emit testResult(false, tr_("ai.ollama.cannotList", "Cannot list Ollama models: %1").arg(reply->errorString()));
        emit modelsRefreshed({});
        return;
    }

    QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
    QJsonArray models = doc.object()["models"].toArray();

    QStringList modelNames;
    for (const auto& model : models) {
        modelNames.append(model.toObject()["name"].toString());
    }

    emit modelsRefreshed(modelNames);

    if (!modelNames.isEmpty()) {
        emit testResult(true, tr_("ai.ollama.foundModels", "Found %1 Ollama model(s)").arg(modelNames.size()));
    } else {
        emit testResult(false, tr_("ai.ollama.noModels", "No models found. Run: ollama pull llama3.2"));
    }
}
