#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QString>
#include <QUrl>

// Request-shape rules every caller of a cloud AI provider must apply: the
// advisor (aiprovider.cpp) and the bulk translator (translationmanager.cpp).
//
// Header-only, depending on nothing but Qt types, on purpose:
// decenza_testlib compiles translationmanager.cpp but not the AI stack, and
// aiprovider.h would drag the provider classes into every test target that
// links it (count: `grep -c "^add_decenza_test(" tests/CMakeLists.txt`).

namespace AIRequestShape {

// The output cap every cloud request shares (AIProvider::MAX_OUTPUT_TOKENS is this).
constexpr int kMaxOutputTokens = 4096;

// The thinking/reasoning setting, sent explicitly on every request and per
// model, because the accepted values differ and a wrong one 400s every request.
// Routine callers use the lowest supported setting; advisor exceptions below
// are backed by replays. Hidden thinking is billed at the output rate, and on
// older OpenAI models reasoning cost the advisor its nextShot block (counts in
// tools/ai_model_eval/README.md, 2026-07-30). Omitting the field is not an
// option on Anthropic: newer models then think adaptively, which can use the
// whole max_tokens budget and return no text (#1691).
//
// The direct-provider values were verified live on 2026-10-05, OpenRouter's on
// 2026-10-06, Terra/Luna advisor efforts on 2026-10-30, and Sonnet 5.6,
// Sol 6.2 and Helium on 2026-12-22 (tools/ai_model_eval).
// A model added to a catalog must be probed and added here and to
// tst_aiproviders' verified table.

inline void setAnthropicLowEffortThinking(QJsonObject& requestBody)
{
    requestBody["thinking"] = QJsonObject{{QStringLiteral("type"), QStringLiteral("adaptive")}};
    requestBody["output_config"] = QJsonObject{{QStringLiteral("effort"), QStringLiteral("low")}};
}

// Off, or the least the model accepts: claude-sonnet-5-6 400s on "disabled" and
// "between_tools". At low effort it still returned text at Test Connection's 10 tokens.
inline void minimizeAnthropicThinking(QJsonObject& requestBody, const QString& model)
{
    if (model == QLatin1String("claude-sonnet-5-6"))
        setAnthropicLowEffortThinking(requestBody);
    else
        requestBody["thinking"] = QJsonObject{{QStringLiteral("type"), QStringLiteral("disabled")}};
}

// The advisor's analysis requests only. With thinking off, claude-haiku-5-5 gave
// bad grind advice on 4 of 12 replayed shots; with adaptive thinking at low effort,
// on none of 12, using 1-2.6K of the 4,096 cap (tools/ai_model_eval, 2026-10-07).
// Test Connection's 10-token budget cannot hold thinking (#1691), so every other
// caller keeps minimizeAnthropicThinking.
inline void setAnthropicAdvisorThinking(QJsonObject& requestBody, const QString& model)
{
    if (model == QLatin1String("claude-haiku-5-5"))
        setAnthropicLowEffortThinking(requestBody);
    else
        minimizeAnthropicThinking(requestBody, model);
}

// The reply's text. Thinking and server-tool blocks can precede it, so content[0] can miss it.
inline QString anthropicReplyText(const QJsonObject& reply)
{
    QString text;
    for (const QJsonValue& block : reply["content"].toArray()) {
        const QJsonObject obj = block.toObject();
        if (obj["type"].toString() == QLatin1String("text"))
            text += obj["text"].toString();
    }
    return text;
}

// The reply's text. It can be split across parts, and thought parts are hidden reasoning.
inline QString geminiReplyText(const QJsonObject& reply)
{
    QString text;
    const QJsonObject candidate = reply["candidates"].toArray().at(0).toObject();
    for (const QJsonValue& partVal : candidate["content"].toObject()["parts"].toArray()) {
        const QJsonObject part = partVal.toObject();
        if (!part["thought"].toBool())
            text += part["text"].toString();
    }
    return text;
}

// gpt-6.2-sol cannot turn reasoning off; Luna and Terra 6.1 take "none".
inline void minimizeOpenAIReasoning(QJsonObject& requestBody, const QString& model)
{
    requestBody["reasoning_effort"] = model == QLatin1String("gpt-6.2-sol") ? QStringLiteral("low")
                                                                             : QStringLiteral("none");
}

// The 2026-10-30 replay: Terra low and Luna medium each emitted usable
// next-shot blocks on 8/8 tasted cases. Translation keeps none for both.
inline void setOpenAIAdvisorReasoning(QJsonObject& requestBody, const QString& model)
{
    minimizeOpenAIReasoning(requestBody, model);
    if (model == QLatin1String("gpt-6.1-terra"))
        requestBody["reasoning_effort"] = QStringLiteral("low");
    else if (model == QLatin1String("gpt-6-luna"))
        requestBody["reasoning_effort"] = QStringLiteral("medium");
}

// A non-default temperature, where the model takes one: gpt-6.2-sol at its
// lowest effort accepts only the default (1) and 400s on anything else.
inline void setOpenAITemperature(QJsonObject& requestBody, const QString& model, double temperature)
{
    if (model != QLatin1String("gpt-6.2-sol"))
        requestBody["temperature"] = temperature;
}

// generationConfig.thinkingConfig. The 2.x family takes an integer budget (0 =
// off); 3.x takes thinkingLevel, whose legal values vary by model —
// gemini-3.8-flash rejects "minimal" and reports no thinking at "low";
// gemini-helium advised as well at "minimal" as at "low", for less (2026-12-22).
inline QJsonObject geminiThinkingConfig(const QString& model)
{
    QJsonObject config;
    if (model.startsWith(QLatin1String("gemini-2")))
        config["thinkingBudget"] = 0;
    else
        config["thinkingLevel"] = model == QLatin1String("gemini-helium") ? QStringLiteral("minimal")
                                                                           : QStringLiteral("low");
    return config;
}

// The generationConfig both Gemini callers send; maxOutputTokens bounds thinking too.
inline QJsonObject geminiGenerationConfig(const QString& model)
{
    return QJsonObject{{QStringLiteral("thinkingConfig"), geminiThinkingConfig(model)},
                       {QStringLiteral("maxOutputTokens"), kMaxOutputTokens}};
}

// OpenRouter's minimal connection settings: Luna takes "none" (1.1-1.4K
// reasoning tokens per reply without it). Its advisor override is below.
// Sol, Sonnet, 3.8 Flash and GLM-5.3 Flash make reasoning mandatory and 400 on
// "none". GLM, Gemma 4 and Haiku 5.5 were judged at these settings. Only
// catalog models reach here.
inline const QString kOpenRouterDefaultModel = QStringLiteral("openai/gpt-6-luna");
inline const QString kOpenRouterGemmaModel = QStringLiteral("google/gemma-4-31b-it");
inline void setOpenRouterReasoning(QJsonObject& requestBody, const QString& model)
{
    if (model == kOpenRouterGemmaModel)
        requestBody["reasoning"] = QJsonObject{{QStringLiteral("enabled"), true}};
    else
        requestBody["reasoning"] = QJsonObject{{QStringLiteral("effort"),
            model == kOpenRouterDefaultModel ? QStringLiteral("none") : QStringLiteral("low")}};
}

// Match direct Luna's advisor effort (live-probed 2026-10-30); Test Connection
// keeps none at its 10-token cap.
inline void setOpenRouterAdvisorReasoning(QJsonObject& requestBody, const QString& model)
{
    setOpenRouterReasoning(requestBody, model);
    if (model == kOpenRouterDefaultModel)
        requestBody["reasoning"] = QJsonObject{{QStringLiteral("effort"), QStringLiteral("medium")}};
}
// timeoutMs 0 defers to the network manager's timeout.
inline QNetworkRequest jsonRequest(const QUrl& url, int timeoutMs)
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(timeoutMs);
    return req;
}

inline QUrl endpointUrl(const char* host, QString baseUrl, const QString& path)
{
    if (baseUrl.isEmpty()) baseUrl = QString::fromLatin1(host);
    if (baseUrl.endsWith(QLatin1Char('/'))) baseUrl.chop(1);
    return QUrl(baseUrl + path);
}

inline QNetworkRequest openAIRequest(const QString& baseUrl, const QString& apiKey, const QString& path,
                                     int timeoutMs)
{
    QNetworkRequest req = jsonRequest(endpointUrl("https://api.openai.com", baseUrl, path), timeoutMs);
    req.setRawHeader("Authorization", ("Bearer " + apiKey).toUtf8());
    return req;
}

inline QNetworkRequest anthropicRequest(const QString& baseUrl, const QString& apiKey, int timeoutMs)
{
    QNetworkRequest req = jsonRequest(
        endpointUrl("https://api.anthropic.com", baseUrl, QStringLiteral("/v1/messages")), timeoutMs);
    req.setRawHeader("x-api-key", apiKey.toUtf8());
    req.setRawHeader("anthropic-version", "2023-06-01");
    return req;
}

// The key goes in a header, not the URL. Gemini carries the model in the path.
inline QNetworkRequest geminiRequest(const QString& baseUrl, const QString& apiKey, const QString& model,
                                     int timeoutMs)
{
    QNetworkRequest req = jsonRequest(
        endpointUrl("https://generativelanguage.googleapis.com", baseUrl,
                    QStringLiteral("/v1beta/models/%1:generateContent").arg(model)),
        timeoutMs);
    req.setRawHeader("x-goog-api-key", apiKey.toUtf8());
    return req;
}
}  // namespace AIRequestShape
