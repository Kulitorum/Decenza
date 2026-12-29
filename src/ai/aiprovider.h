#pragma once
#include "operationlog.h"
#include "airequestshape.h"

#include <QObject>
#include <QString>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <functional>

class TranslationManager;

class AIProvider : public QObject {
    Q_OBJECT

public:
    enum class Status { Ready, Busy, Error };
    Q_ENUM(Status)

    // `id` is the wire model string; `displayName` is the short UI label.
    struct ModelOption {
        QString id;
        QString displayName;
    };

    explicit AIProvider(QNetworkAccessManager* networkManager, QObject* parent = nullptr);
    virtual ~AIProvider() = default;

    void setTranslationManager(TranslationManager* tm) { m_translationManager = tm; }

    virtual QString name() const = 0;
    virtual QString id() const = 0;
    virtual QString modelName() const = 0;
    // The catalog display name for modelName(), else modelName() itself.
    virtual QString shortModelName() const;
    virtual bool isConfigured() const = 0;
    virtual bool isLocal() const { return false; }

    // The models this provider offers, first = default; the source of the UI
    // list and shortModelName(). The pickers show only for more than one entry.
    // Empty (Ollama) means a free-form model of the provider's own.
    virtual QList<ModelOption> availableModels() const { return {}; }

    // Shown in the app's AI settings and on the ShotServer page. Empty = no hint.
    virtual QString modelHint() const { return {}; }

    // Empty for a model it does not offer or has no line for. Takes the model
    // explicitly so the ShotServer page can price the whole catalog up front.
    QString costHintFor(const QString& modelId) const;

    QString costHint() const { return costHintFor(modelName()); }

    Status status() const { return m_status; }
    void setDiagnosticOperation(const AIOperationLog::Ptr& operation) { m_logOperation = operation; }

    virtual void analyze(const QString& systemPrompt, const QString& userPrompt) = 0;

    // One-shot extraction (the recipe wizard's stage-1 bag text). Not advisor
    // analysis, so thinking stays at the model's minimum here.
    virtual void extract(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) { analyze(systemPrompt, userPrompt); }

    // `messages` is an array of {role, content} objects.
    virtual void analyzeConversation(const QString& systemPrompt, const QJsonArray& messages) = 0;

    struct ScanQuote {
        QString model;
        QString name;
        double onePhotoUsd = 0;
        double twoPhotosUsd = 0;
        double searchUsd = 0;
    };
    ScanQuote scanQuote() const;
    virtual bool supportsImages() const { return false; }
    virtual void extractImages(const QString&, const QList<QByteArray>&, const QString&) {
        emit analysisFailed(QStringLiteral("imagesUnsupported"));
    }
    // Stage-2 extraction via the provider’s URL tool for JS-rendered shops.
    virtual bool supportsUrlAnalysis() const { return false; }

    // Searching is NOT fetching a URL the prompt names. Anthropic's web_fetch
    // and Gemini's url_context are fetch-only — asked to FIND a page they
    // answer from memory with a hallucinated URL. So search gets its own tool:
    // web_search_20250305 (Anthropic), web_search on the Responses API
    // (OpenAI), google_search grounding (Gemini).
    virtual bool supportsWebSearch() const { return false; }
    // Same contract as analyzeUrl (completes via analysisComplete/-Failed);
    // the difference is the tool attached to the request.
    virtual void searchWeb(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) {
        Q_UNUSED(systemPrompt);
        Q_UNUSED(userPrompt);
        emit analysisFailed(QStringLiteral("webSearchUnsupported"));
    }
    virtual void analyzeUrl(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) {
        Q_UNUSED(systemPrompt); Q_UNUSED(userPrompt);
        emit analysisFailed(tr_("ai.error.urlNotSupported", "URL analysis not supported by this provider"));
    }

    virtual void testConnection() = 0;
    bool usedWebSearch() const { return m_usedWebSearch; }

signals:
    void analysisComplete(const QString& response);
    void analysisFailed(const QString& error);
    void statusChanged(Status status);
    void testResult(bool success, const QString& message);

protected:
    QString diagnosticOwner() const {
        const auto op = m_logOperation.lock();
        return op ? op->owner() : QString::fromLatin1(DECENZA_LOG_MARKER_AI);
    }
    QString diagnosticFields() const {
        const auto op = m_logOperation.lock();
        return op ? op->fields() : QString();
    }
    QString diagnosticModel() const {
        const auto op = m_logOperation.lock();
        return op ? op->model : AIOperationLog::field(modelName());
    }
    static QString diagnosticCode(const QString& value) {
        static const QStringList known{
            "completed", "incomplete", "failed", "cancelled", "max_output_tokens",
            "stop", "length", "content_filter", "error", "end_turn", "max_tokens",
            "stop_sequence", "tool_use", "pause_turn", "refusal", "STOP", "MAX_TOKENS",
            "SAFETY", "RECITATION", "OTHER", "BLOCKLIST", "PROHIBITED_CONTENT", "IMAGE_SAFETY"};
        return known.contains(value) ? value : QStringLiteral("other-or-unspecified");
    }
    std::weak_ptr<AIOperationLog> m_logOperation;
    void setStatus(Status status);

    // For providers with a catalog: the first entry is the recommended default,
    // so the C++ default and the pickers' "unset → first entry" are one fact.
    QString defaultCatalogModel() const;
    bool offersModel(const QString& modelId) const;
    // Empty (unset) selects the default, as the pickers show it; an id the catalog
    // does not offer is logged and ignored, so a stale stored value can't break a request.
    void selectCatalogModel(QString& model, const QString& modelId);

    // Falls back to the English source when no TranslationManager is set.
    QString tr_(const char* key, const char* fallback) const;

    static QJsonArray buildOpenAIMessages(const QString& systemPrompt, const QJsonArray& messages);
    static QJsonObject userMessage(const QString& text);

    // What to do when a reply hits the output cap. A one-shot analysis is
    // parsed by machine for a trailing fenced `nextShot` block (#1054,
    // AIManager::parseStructuredNext), which a cut-off reply has lost, so it
    // fails. A conversation turn is prose, so the partial is shown with a
    // notice.
    enum class TruncationPolicy { Fail, ShowPartial };

    // Every analyze*() opens with this. False (after emitting
    // notConfiguredMessage()) when the provider has no key or endpoint.
    enum class RetryPolicy { TransientErrors, Never };
    bool beginAnalysis(TruncationPolicy policy, RetryPolicy retry = RetryPolicy::TransientErrors);
    virtual QString notConfiguredMessage() const = 0;
    // "<Provider> error: %1", for an error the API itself reported.
    virtual QString apiErrorText(const QString& message) const = 0;

    // Posts an analysis request; a retry resends this same request, with the
    // key, endpoint and model it was first sent with. Transport errors and a
    // root-level API error are reported here, so parse never sees either.
    using ReplyParser = std::function<void(const QJsonObject& root)>;
    void postAnalysis(const QNetworkRequest& request, const QJsonObject& body, const ReplyParser& parse);

    // For a reply that hit MAX_OUTPUT_TOKENS; the remedy is the same on every API.
    QString truncatedResponseError() const;

    // Notice appended to a partial reply under TruncationPolicy::ShowPartial.
    QString truncationNotice() const;

    // Shared exit for an empty or cut-off reply. True when it has emitted
    // (analysisComplete for an allowed partial, analysisFailed otherwise) and
    // the caller must return; false when the caller should emit the reply.
    bool dispatchTruncatedOrEmpty(const QString& text, bool truncated,
                                  const QString& emptyMessage);

    static constexpr int ANALYSIS_TIMEOUT_MS = 60000;
    static constexpr int TEST_TIMEOUT_MS = 15000;
    static constexpr int MAX_RETRIES = 3;                // max retries for 429/502/503/504

    // Output cap for every analysis request, on every provider. 1024 was too
    // tight: a dial-in reply plus the `nextShot` block (#1054) lands at that
    // edge. #1691 was the acute form, on Anthropic (see
    // minimizeAnthropicThinking() in airequestshape.h). The cap is a ceiling,
    // not a reservation: billing is on tokens produced.
    static constexpr int MAX_OUTPUT_TOKENS = AIRequestShape::kMaxOutputTokens;

    bool m_usedWebSearch = false;
    QNetworkAccessManager* m_networkManager = nullptr;

    // The API's own error text: an object carrying `message`, or a plain
    // string as Ollama sends. Empty when the reply carries none.
    static QString apiErrorMessage(const QJsonObject& root);

private:
    QString friendlyNetworkError(QNetworkReply* reply) const;
    // Error bodies can echo prompts and secrets in any field. Log only shape
    // and byte count; numeric HTTP/network status is carried by the operation.
    static QString logSafeErrorBody(const QByteArray& body);
    bool tryScheduleRetry(QNetworkReply* reply);
    static bool isRetryableHttpStatus(int httpStatus, int retryCount);
    static int computeRetryDelayMs(int retryCount, QNetworkReply* reply);

    TranslationManager* m_translationManager = nullptr;
    Status m_status = Status::Ready;
    TruncationPolicy m_truncationPolicy = TruncationPolicy::Fail;
    RetryPolicy m_retryPolicy = RetryPolicy::TransientErrors;
    std::function<void()> m_retryFn;  // set by postAnalysis() to re-send the pending request
    int m_retryCount = 0;
    int m_reqGen = 0;                 // guards against stale retry timers
};

// The four cloud providers: an API key, an optional base URL, and a model from
// the provider's catalog.
class CloudAIProvider : public AIProvider {
    Q_OBJECT

public:
    QString modelName() const override { return m_model; }
    bool isConfigured() const override { return !m_apiKey.isEmpty(); }

    void setApiKey(const QString& key) { m_apiKey = key; }
    // Empty keeps the provider's own host. Tests point it at a canned-response server.
    void setBaseUrl(const QString& url) { m_baseUrl = url; }
    void setModel(const QString& modelId) { selectCatalogModel(m_model, modelId); }

protected:
    CloudAIProvider(QNetworkAccessManager* networkManager, const QString& apiKey, QObject* parent)
        : AIProvider(networkManager, parent), m_apiKey(apiKey) {}

    // An empty body sends a GET. Gemini answers a bad key with 403, the others
    // with 401, hence forbiddenMeansBadKey.
    void sendConnectionTest(QNetworkRequest request, const QJsonObject& body,
                            const QString& connectedMessage, bool forbiddenMeansBadKey);

    QString m_apiKey;
    QString m_baseUrl;
    // Each constructor sets defaultCatalogModel(): this one cannot, since a base
    // constructor does not see the derived catalog.
    QString m_model;

private:
    void reportConnectionTest(QNetworkReply* reply, const QString& connectedMessage,
                              bool forbiddenMeansBadKey);
};

class OpenAIProvider : public CloudAIProvider {
    Q_OBJECT

public:
    explicit OpenAIProvider(QNetworkAccessManager* networkManager,
                            const QString& apiKey,
                            QObject* parent = nullptr);

    QString name() const override { return "OpenAI"; }
    QString id() const override { return "openai"; }
    QList<ModelOption> availableModels() const override;
    QString modelHint() const override;

    void extract(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) override;
    void analyze(const QString& systemPrompt, const QString& userPrompt) override;
    void analyzeConversation(const QString& systemPrompt, const QJsonArray& messages) override;
    // Web search on the Responses API (chat/completions has no web tool); it
    // opens a URL from the prompt via open_page. Reasoning effort "low", the
    // lowest gpt-6.2-sol accepts and so valid across the catalog.
    bool supportsImages() const override { return true; }
    void extractImages(const QString& prompt, const QList<QByteArray>& jpeg, const QString& instruction) override;
    bool supportsUrlAnalysis() const override { return true; }
    void analyzeUrl(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) override;
    bool supportsWebSearch() const override { return true; }
    void searchWeb(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) override;
    void testConnection() override;

protected:
    QString notConfiguredMessage() const override;
    QString apiErrorText(const QString& message) const override;

private:
    QNetworkRequest request(const QString& path, int timeoutMs) const;
    void sendChat(const QJsonArray& messages, const QString& scanModel = {});
    void onChatReply(const QJsonObject& root);
    void sendWebRequest(const QString& systemPrompt, const QJsonValue& input, const QString& model);
    void onResponsesReply(const QJsonObject& root);
};

class AnthropicProvider : public CloudAIProvider {
    Q_OBJECT

public:
    explicit AnthropicProvider(QNetworkAccessManager* networkManager,
                               const QString& apiKey,
                               QObject* parent = nullptr);

    QString name() const override { return "Anthropic"; }
    QString id() const override { return "anthropic"; }
    QList<ModelOption> availableModels() const override;
    QString modelHint() const override;

    void analyze(const QString& systemPrompt, const QString& userPrompt) override;
    void extract(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) override;
    void analyzeConversation(const QString& systemPrompt, const QJsonArray& messages) override;
    // web_fetch_20250910 server tool. It requires the URL to appear in the
    // message, which the extraction prompt guarantees.
    bool supportsImages() const override { return true; }
    void extractImages(const QString& prompt, const QList<QByteArray>& jpeg, const QString& instruction) override;
    bool supportsUrlAnalysis() const override { return true; }
    void analyzeUrl(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) override;
    bool supportsWebSearch() const override { return true; }
    void searchWeb(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) override;
    void testConnection() override;

protected:
    QString notConfiguredMessage() const override;
    QString apiErrorText(const QString& message) const override;

private:
    QNetworkRequest request(int timeoutMs) const;
    QJsonObject requestBody(const QString& systemPrompt, const QJsonArray& messages,
                            bool advisorThinking, const QString& scanModel = {}) const;
    // betaFeature sets `anthropic-beta` for a body carrying a beta tool
    // (web_fetch); empty for the GA paths.
    void sendRequest(const QJsonObject& requestBody, const QByteArray& betaFeature = {});
    void onAnalysisReply(const QJsonObject& root);
    static QJsonArray buildCachedSystemPrompt(const QString& systemPrompt);

    // Wrap the first user message's content in a structured block carrying
    // cache_control when its content is a plain string, so follow-up turns on
    // the same shot read the per-shot payload from cache (TTL: ephemeralCache()).
    static QJsonArray messagesWithCachedFirstUser(const QJsonArray& messages);
};

class GeminiProvider : public CloudAIProvider {
    Q_OBJECT

public:
    explicit GeminiProvider(QNetworkAccessManager* networkManager,
                            const QString& apiKey,
                            QObject* parent = nullptr);

    QString name() const override { return "Google Gemini"; }
    QString id() const override { return "gemini"; }
    QList<ModelOption> availableModels() const override;
    QString modelHint() const override;

    void extract(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) override;
    void analyze(const QString& systemPrompt, const QString& userPrompt) override;
    void analyzeConversation(const QString& systemPrompt, const QJsonArray& messages) override;
    // Gemini url_context server tool: the API fetches URLs named in the
    // prompt during generateContent.
    bool supportsImages() const override { return true; }
    void extractImages(const QString& prompt, const QList<QByteArray>& jpeg, const QString& instruction) override;
    bool supportsUrlAnalysis() const override { return true; }
    void analyzeUrl(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) override;
    bool supportsWebSearch() const override { return true; }
    void searchWeb(const QString& systemPrompt, const QString& userPrompt, const QString& = {}) override;
    void testConnection() override;

protected:
    QString notConfiguredMessage() const override;
    QString apiErrorText(const QString& message) const override;

private:
    QNetworkRequest request(int timeoutMs) const;
    QJsonObject oneShotBody(const QString& systemPrompt, const QString& userPrompt) const;
    void sendRequest(QJsonObject requestBody, const QString& scanModel = {});
    void onAnalysisReply(const QJsonObject& root);
};

// Multiple models via an OpenAI-compatible API.
class OpenRouterProvider : public CloudAIProvider {
    Q_OBJECT

public:
    explicit OpenRouterProvider(QNetworkAccessManager* networkManager,
                                 const QString& apiKey,
                                 QObject* parent = nullptr);

    QString name() const override { return "OpenRouter"; }
    QString id() const override { return "openrouter"; }
    QList<ModelOption> availableModels() const override;
    QString modelHint() const override;

    void analyze(const QString& systemPrompt, const QString& userPrompt) override;
    void analyzeConversation(const QString& systemPrompt, const QJsonArray& messages) override;
    void testConnection() override;

protected:
    QString notConfiguredMessage() const override;
    QString apiErrorText(const QString& message) const override;

private:
    QNetworkRequest request(int timeoutMs) const;
    void sendChat(const QJsonArray& messages);
    void onAnalysisReply(const QJsonObject& root);
};

class OllamaProvider : public AIProvider {
    Q_OBJECT

public:
    explicit OllamaProvider(QNetworkAccessManager* networkManager,
                            const QString& endpoint,
                            const QString& model,
                            QObject* parent = nullptr);

    QString name() const override { return "Ollama"; }
    QString id() const override { return "ollama"; }
    QString modelName() const override { return m_model; }
    QString shortModelName() const override { return "Local"; }
    bool isConfigured() const override { return !m_endpoint.isEmpty() && !m_model.isEmpty(); }
    bool isLocal() const override { return true; }

    void setEndpoint(const QString& endpoint) { m_endpoint = endpoint; }
    void setModel(const QString& model) { m_model = model; }

    void analyze(const QString& systemPrompt, const QString& userPrompt) override;
    void analyzeConversation(const QString& systemPrompt, const QJsonArray& messages) override;
    void testConnection() override;

    void refreshModels();

signals:
    void modelsRefreshed(const QStringList& models);

protected:
    QString notConfiguredMessage() const override;
    QString apiErrorText(const QString& message) const override;

private:
    QUrl url(const char* path) const;
    void sendRequest(const char* path, const QJsonObject& requestBody);
    void onAnalysisReply(const QJsonObject& root);
    void onModelsReply(QNetworkReply* reply);

    static constexpr int LOCAL_ANALYSIS_TIMEOUT_MS = 120000;
    QString m_endpoint;
    QString m_model;
};
