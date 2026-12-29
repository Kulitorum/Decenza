#include <algorithm>
#include <utility>
#include "core/diagnosticlogging.h"
#include "aimanager.h"
#include "core/appsettings.h"
#include "core/beanbaselogging.h"
#include "aiprovider.h"
#include "aiconversation.h"
#include "advisornextshot.h"
#include "conversationkey.h"
#include "shotsummarizer.h"
#include "../core/settings.h"
#include "../core/settings_ai.h"
#include "../core/grinderaliases.h"
#include "../controllers/profilemanager.h"
#include "dialing_blocks.h"
#include "../models/shotdatamodel.h"
#include "../profile/profile.h"
#include "../network/visualizeruploader.h"
#include "../history/bagjoin.h"
#include "../history/shothistorystorage.h"
#include "../core/translationmanager.h"

#include <QNetworkAccessManager>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QDateTime>
#include <QLocale>
#include <QDebug>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QJsonParseError>
#include <QThread>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include "../core/dbutils.h"
#include <QPointer>
#include <QCoreApplication>
#include <QRegularExpression>
#include <cmath>

namespace {
// QML passes either a real ShotProjection or a plain JS object (the edit clone
// from PostShotReviewPage.clonePersistedShot(), a QVariantMap). In Qt 6.11 a JS
// object does NOT convert to a `const ShotProjection&` parameter ("Could not
// convert argument 0 from [object Object] to ShotProjection"), #1298.
// clonePersistedShot copies every field, curves included, so fromVariantMap
// rebuilds a complete shot.
ShotProjection coerceShot(const QVariant& v)
{
    if (v.userType() == qMetaTypeId<ShotProjection>())
        return v.value<ShotProjection>();
    const QVariantMap m = v.toMap();
    // null/undefined or a scalar gives a default shot (durationSec=0), which
    // isMistakeShot reads as a mistake and suppresses the AI summary.
    if (m.isEmpty())
        DIAG_WARN(AI, "AIManager") << "coerceShot: empty/non-map shot arg (type"
                   << v.typeName() << ") — shot will read as a mistake";
    return ShotProjection::fromVariantMap(m);
}
}

AIManager::AIManager(QNetworkAccessManager* networkManager, Settings* settings, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_networkManager(networkManager)
    , m_summarizer(std::make_unique<ShotSummarizer>(this))
{
    Q_ASSERT(networkManager);
    createProviders();

    m_conversation = new AIConversation(this, this);

    loadConversationIndex();
    loadMostRecentConversation();

    connect(m_settings->ai(), &SettingsAI::configurationChanged, this, &AIManager::onSettingsChanged);
    connect(this, &AIManager::configurationChanged, this, &AIManager::modelSummaryChanged);
}

AIManager::~AIManager()
{
    if (m_logOperation)
        m_logOperation->finish(QStringLiteral("cancelled"), QStringLiteral("managerDestroyed"));
}

AIOperationLog::Ptr AIManager::requestDiagnostic(const QString& operationId, const QString& kind,
                                                bool bag, qint64 shotId)
{
    const auto previous = AIOperationLog::find(operationId);
    // A page fetch may hand off its unfinished context once. A second entry
    // using an active/completed id is a separate request: its rejection must
    // not terminate the original, and a completed id cannot record a new result.
    if (previous && !previous->terminal && previous != m_logOperation)
        return previous;
    return AIOperationLog::begin(kind, bag, previous ? previous->bagId : 0,
                                previous && previous->shotId ? previous->shotId : shotId);
}

void AIManager::dispatchDiagnostic(const AIOperationLog::Ptr& operation, AIProvider* provider,
                                    const QString& stage)
{
    m_logOperation = operation;
    operation->useProvider(selectedProvider(), provider->modelName(), stage);
    provider->setDiagnosticOperation(operation);
}

// A saved model the catalog no longer offers is cleared first, so the picker, the advisor and the translator (which reads the raw
// setting) all fall back to the same default rather than splitting.
QString AIManager::savedModelFor(const AIProvider* provider)
{
    const QString saved = m_settings->ai()->providerModel(provider->id());
    const QList<AIProvider::ModelOption> models = provider->availableModels();
    if (saved.isEmpty() || std::any_of(models.cbegin(), models.cend(),
                                       [&saved](const AIProvider::ModelOption& m) { return m.id == saved; }))
        return saved;
    DIAG_INFO(AI, "AIManager") << provider->id() << "model" << saved << "is no longer offered; using"
                               << provider->availableModels().value(0).id;
    m_settings->ai()->setProviderModel(provider->id(), QString());
    return QString();
}

void AIManager::createProviders()
{
    m_openaiProvider.reset(new OpenAIProvider(m_networkManager, QString(), this));
    m_anthropicProvider.reset(new AnthropicProvider(m_networkManager, QString(), this));
    m_geminiProvider.reset(new GeminiProvider(m_networkManager, QString(), this));
    m_openrouterProvider.reset(new OpenRouterProvider(m_networkManager, QString(), this));
    auto* ollama = new OllamaProvider(m_networkManager, QString(), QString(), this);
    m_ollamaProvider.reset(ollama);
    for (AIProvider* p : { m_openaiProvider.get(), m_anthropicProvider.get(), m_geminiProvider.get(),
                           m_openrouterProvider.get(), m_ollamaProvider.get() }) {
        connect(p, &AIProvider::analysisComplete, this, &AIManager::onAnalysisComplete);
        connect(p, &AIProvider::analysisFailed, this, &AIManager::onAnalysisFailed);
        connect(p, &AIProvider::testResult, this, &AIManager::onTestResult);
    }
    connect(ollama, &OllamaProvider::modelsRefreshed, this, &AIManager::onOllamaModelsRefreshed);
    applyProviderSettings();
}

// A provider a test has swapped for a fake is skipped.
void AIManager::applyProviderSettings()
{
    const auto* ai = m_settings->ai();
    const auto cloud = [this](AIProvider* provider, const QString& key, const QString& baseUrl) {
        auto* p = dynamic_cast<CloudAIProvider*>(provider);
        if (!p) return;
        p->setApiKey(key);
        p->setModel(savedModelFor(p));  // empty -> default
        p->setBaseUrl(baseUrl);
    };
    cloud(m_openaiProvider.get(), ai->openaiApiKey(), ai->openaiEndpoint());
    cloud(m_anthropicProvider.get(), ai->anthropicApiKey(), ai->anthropicEndpoint());
    cloud(m_geminiProvider.get(), ai->geminiApiKey(), QString());
    cloud(m_openrouterProvider.get(), ai->openrouterApiKey(), QString());
    if (auto* ollama = dynamic_cast<OllamaProvider*>(m_ollamaProvider.get())) {
        ollama->setEndpoint(ai->ollamaEndpoint());
        ollama->setModel(ai->ollamaModel());
    }
}

void AIManager::setTranslationManager(TranslationManager* tm)
{
    m_translationManager = tm;
    for (AIProvider* p : { m_openaiProvider.get(), m_anthropicProvider.get(),
                           m_geminiProvider.get(), m_openrouterProvider.get(),
                           m_ollamaProvider.get() }) {
        if (p) p->setTranslationManager(tm);
    }
    if (m_conversation) m_conversation->setTranslationManager(tm);
    // The cost hint is translated C++-side.
    if (tm)
        connect(tm, &TranslationManager::translationsChanged, this, &AIManager::modelSummaryChanged,
                Qt::UniqueConnection);
}

QString AIManager::tr_(const char* key, const char* fallback) const {
    return translateOrFallback(m_translationManager, key, fallback);
}

QString AIManager::selectedProvider() const
{
    return m_settings->ai()->aiProvider();
}

bool AIManager::tasteIntakeOnAsk() const
{
    return m_settings && m_settings->ai()->tasteIntakeOnAsk();
}

QString AIManager::currentModelName() const
{
    AIProvider* provider = currentProvider();
    return provider ? provider->modelName() : QString();
}

QString AIManager::modelDisplayName(const QString& providerId) const
{
    AIProvider* provider = providerById(providerId);
    return provider ? provider->shortModelName() : QString();
}

QVariantMap AIManager::modelDisplayNames() const
{
    QVariantMap names;
    for (const QString& providerId : availableProviders())
        names.insert(providerId, modelDisplayName(providerId));
    return names;
}

QVariantList AIManager::availableModels(const QString& providerId) const
{
    QVariantList out;
    AIProvider* provider = providerById(providerId);
    if (!provider) return out;
    const QList<AIProvider::ModelOption> models = provider->availableModels();
    for (const AIProvider::ModelOption& opt : models) {
        // Keys are a contract with SettingsAITab.qml and the ShotServer
        // settings page JS (providerModelCatalogs).
        QVariantMap entry;
        entry["id"] = opt.id;
        entry["name"] = opt.displayName;
        out.append(entry);
    }
    return out;
}

QString AIManager::modelHint(const QString& providerId) const
{
    AIProvider* provider = providerById(providerId);
    return provider ? provider->modelHint() : QString();
}

QString AIManager::costHint(const QString& providerId, const QString& modelId) const
{
    AIProvider* provider = providerById(providerId);
    if (!provider)
        return {};
    return modelId.isEmpty() ? provider->costHint() : provider->costHintFor(modelId);
}

void AIManager::setSelectedProvider(const QString& provider)
{
    if (selectedProvider() != provider) {
        m_settings->ai()->setAiProvider(provider);
        emit providerChanged();
        emit configurationChanged();
    }
}

QStringList AIManager::availableProviders() const
{
    return {"openai", "anthropic", "gemini", "openrouter", "ollama"};
}

bool AIManager::isConfigured() const
{
    AIProvider* provider = currentProvider();
    return provider && provider->isConfigured();
}

AIProvider* AIManager::providerById(const QString& providerId) const
{
    if (providerId == "openai") return m_openaiProvider.get();
    if (providerId == "anthropic") return m_anthropicProvider.get();
    if (providerId == "gemini") return m_geminiProvider.get();
    if (providerId == "openrouter") return m_openrouterProvider.get();
    if (providerId == "ollama") return m_ollamaProvider.get();
    return nullptr;
}

AIProvider* AIManager::currentProvider() const
{
    // No silent substitution for an unrecognised id: a user must never be
    // billed on a provider they did not select. Callers report null as
    // "no provider configured".
    AIProvider* provider = providerById(selectedProvider());
    if (!provider && !selectedProvider().isEmpty())
        DIAG_WARN(AI, "AIManager") << "no provider for selected id" << selectedProvider();
    return provider;
}

std::optional<QJsonObject> AIManager::parseStructuredNext(const QString& assistantMessage)
{
    // Mid-message blocks (e.g. the model echoing a user snippet) are ignored:
    // the recommendation block always trails the prose.
    if (assistantMessage.isEmpty()) return std::nullopt;

    QList<qsizetype> fenceStarts;
    fenceStarts.reserve(8);
    qsizetype searchFrom = 0;
    while (true) {
        const qsizetype pos = assistantMessage.indexOf(QStringLiteral("```"), searchFrom);
        if (pos < 0) break;
        fenceStarts.append(pos);
        searchFrom = pos + 3;
    }
    if (fenceStarts.size() < 2) return std::nullopt;

    // The last two fences unconditionally: a stray ``` earlier in the prose
    // must not drop a valid trailing block.
    const qsizetype openerStart = fenceStarts.at(fenceStarts.size() - 2);
    const qsizetype closerStart = fenceStarts.at(fenceStarts.size() - 1);

    const qsizetype closerEnd = closerStart + 3;
    for (qsizetype i = closerEnd; i < assistantMessage.size(); ++i) {
        if (!assistantMessage[i].isSpace()) return std::nullopt;
    }

    const qsizetype tagStart = openerStart + 3;
    const qsizetype newlineAfterOpener = assistantMessage.indexOf(QLatin1Char('\n'), tagStart);
    if (newlineAfterOpener < 0 || newlineAfterOpener >= closerStart) return std::nullopt;
    const QString tag = assistantMessage.mid(tagStart, newlineAfterOpener - tagStart).trimmed();
    if (tag.compare(QStringLiteral("json"), Qt::CaseInsensitive) != 0) return std::nullopt;

    const QString inner = assistantMessage.mid(newlineAfterOpener + 1, closerStart - newlineAfterOpener - 1).trimmed();
    if (inner.isEmpty()) return std::nullopt;

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(inner.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError) {
        DIAG_WARN(AI, "AIManager") << "parseStructuredNext: structuredNext parse failed —" << err.errorString();
        return std::nullopt;
    }
    if (!doc.isObject()) return std::nullopt;
    return doc.object();
}

QJsonArray AIManager::sanitizeApiMessages(const QJsonArray& messages)
{
    // shotId (#1053 shot latching) and structuredNext must never reach a
    // provider: Anthropic answers HTTP 400 ("messages.N.shotId: Extra inputs
    // are not permitted"). Content is copied verbatim, except that a follow-up
    // stored with a nextShotSetup becomes JSON holding both, like a shot's
    // payload. Providers do their own cache-block wrapping.
    QJsonArray out;
    for (const QJsonValue& v : messages) {
        const QJsonObject msg = v.toObject();
        QJsonObject clean;
        clean["role"] = msg.value("role");
        clean["content"] = msg.value("content");
        const QJsonValue setup = msg.value("nextShotSetup");
        if (setup.isObject())
            clean["content"] = ShotSummarizer::serializePayload(
                {{"question", msg.value("content")}, {"nextShotSetup", setup}});
        out.append(clean);
    }
    return out;
}

// Conservative: a false negative only skips auto-persist (the user can still
// rate in the editor), while a false positive writes the user's next prose
// number as a rating. So the markers are taste-specific (bare "score" / "how
// did" are common in recommendation prose) and the message must end in a
// question.
static bool priorAssistantAskedAboutTaste(const QString& priorAssistantMessage)
{
    if (priorAssistantMessage.isEmpty()) return false;
    // Allow the trailing structuredNext fenced block (#1054).
    QString trimmed = priorAssistantMessage.trimmed();
    if (trimmed.endsWith(QStringLiteral("```"))) {
        const qsizetype openerStart = trimmed.lastIndexOf(QStringLiteral("```"),
            trimmed.length() - 4);
        if (openerStart > 0) trimmed = trimmed.left(openerStart).trimmed();
    }
    if (!trimmed.endsWith(QLatin1Char('?'))) return false;

    const QString lc = priorAssistantMessage.toLower();
    static const QStringList markers{
        QStringLiteral("how did it taste"),
        QStringLiteral("how did this taste"),
        QStringLiteral("how did this shot taste"),
        QStringLiteral("how does it taste"),
        QStringLiteral("how does this taste"),
        QStringLiteral("how would you rate"),
        QStringLiteral("rate this shot"),
        QStringLiteral("rate the shot"),
        QStringLiteral("score from 1"),
        QStringLiteral("score 1-100"),
        QStringLiteral("score 1 to 100"),
        QStringLiteral("tasting notes"),
        QStringLiteral("what did you think of the taste"),
    };
    for (const QString& m : markers) {
        if (lc.contains(m)) return true;
    }
    return false;
}

void AIManager::maybePersistRatingFromReply(const QString& userReply,
                                             const QString& priorAssistantMessage,
                                             qint64 shotId)
{
    if (shotId <= 0) return;
    if (!m_shotHistory) return;
    if (!priorAssistantAskedAboutTaste(priorAssistantMessage)) return;

    const auto parsed = parseUserRatingReply(userReply);
    if (!parsed.has_value()) return;

    QVariantMap metadata;
    metadata.insert(QStringLiteral("enjoyment"), parsed->score);
    if (!parsed->notes.isEmpty()) {
        metadata.insert(QStringLiteral("espressoNotes"), parsed->notes);
    }
    DIAG_DEBUG(AI, "AIManager") << "conversational rating capture — writing"
             << parsed->score << "to shot" << shotId
             << "(notes" << (parsed->notes.isEmpty() ? "absent" : "present") << ")";
    // The user's own rating: a write that lands nowhere must not pass unnoticed.
    m_pendingMetadataWrites[shotId]++;
    m_shotHistory->requestUpdateShotMetadata(shotId, metadata);
}

static bool priorAssistantAskedAboutBean(const QString& priorAssistantMessage)
{
    if (priorAssistantMessage.isEmpty()) return false;
    QString trimmed = priorAssistantMessage.trimmed();
    if (trimmed.endsWith(QStringLiteral("```"))) {
        const qsizetype openerStart = trimmed.lastIndexOf(QStringLiteral("```"),
            trimmed.length() - 4);
        if (openerStart > 0) trimmed = trimmed.left(openerStart).trimmed();
    }
    if (!trimmed.endsWith(QLatin1Char('?'))) return false;

    const QString lc = priorAssistantMessage.toLower();
    static const QStringList markers{
        QStringLiteral("roast level"),
        QStringLiteral("how dark"),
        QStringLiteral("how light"),
        QStringLiteral("light or dark"),
        QStringLiteral("light, medium"),
        QStringLiteral("medium or dark"),
        QStringLiteral("what kind of bean"),
        QStringLiteral("what bean"),
        QStringLiteral("which bean"),
        QStringLiteral("describe the bean"),
        QStringLiteral("tell me about the bean"),
        QStringLiteral("what roaster"),
        QStringLiteral("which roaster"),
        QStringLiteral("when was it roasted"),
        QStringLiteral("when were they roasted"),
        QStringLiteral("roast date"),
    };
    for (const QString& m : markers) {
        if (lc.contains(m)) return true;
    }
    return false;
}

// The second gate, alongside priorAssistantAskedAboutBean. Openers like "this
// is a great shot" or "it's really good" deliberately do NOT qualify: paired
// with the roast-level patterns they would cause false-positive writes.
static bool userReplyVolunteersBeanCorrection(const QString& reply)
{
    const QString lc = reply.toLower();
    static const QStringList markers{
        QStringLiteral("actually it"),
        QStringLiteral("actually this"),
        QStringLiteral("actually the"),
        QStringLiteral("actually, it"),
        QStringLiteral("actually, this"),
        QStringLiteral("actually, the"),
        QStringLiteral("the coffee is"),
        QStringLiteral("the coffee was"),
        QStringLiteral("the bean is"),
        QStringLiteral("the bean was"),
        QStringLiteral("the beans are"),
        QStringLiteral("the beans were"),
        QStringLiteral("the roast is"),
        QStringLiteral("the roast was"),
        QStringLiteral("the roaster is"),
        QStringLiteral("the roaster was"),
        QStringLiteral("roasted on "),
    };
    for (const QString& m : markers) {
        if (lc.contains(m)) return true;
    }
    // "roasted YYYY-MM-DD" without "on". A bare "roasted " would fire on
    // "roasted chocolate notes".
    static const QRegularExpression rxRoastedDate(
        QStringLiteral("roasted\\s+\\d{4}-\\d{2}-\\d{2}"),
        QRegularExpression::CaseInsensitiveOption);
    return rxRoastedDate.match(reply).hasMatch();
}

// Empty when the token matches no known level.
static QString canonicalRoastLevel(const QString& raw)
{
    QString collapsed = raw.toLower().trimmed();
    collapsed.replace(QRegularExpression(QStringLiteral("[\\s\\-]+")), QString());
    if (collapsed == QLatin1String("light")) return QStringLiteral("Light");
    if (collapsed == QLatin1String("mediumlight") || collapsed == QLatin1String("lightmedium"))
        return QStringLiteral("Medium-Light");
    if (collapsed == QLatin1String("medium")) return QStringLiteral("Medium");
    if (collapsed == QLatin1String("mediumdark") || collapsed == QLatin1String("darkmedium"))
        return QStringLiteral("Medium-Dark");
    if (collapsed == QLatin1String("dark")) return QStringLiteral("Dark");
    return QString();
}

std::optional<AIManager::BeanCorrection>
AIManager::parseBeanCorrectionsFromReply(const QString& reply)
{
    if (reply.trimmed().isEmpty()) return std::nullopt;

    BeanCorrection out;

    // A general coffee description can be about taste ("light and sour").
    // Accept a level there only at a clause boundary or before "roast".
    static const QString level = QStringLiteral(
        "(light|medium[\\s\\-]?light|light[\\s\\-]?medium|medium[\\s\\-]?dark|dark[\\s\\-]?medium|medium|dark)");
    static const QString modifiers = QStringLiteral("(?:a\\s+|really\\s+|very\\s+|pretty\\s+|quite\\s+)");
    static const QRegularExpression rxRoastStrong(
        QStringLiteral("(?:the\\s+(?:beans?|roast(?:\\s*level)?)|roast\\s+level)\\s+(?:is|was|are|were)\\s+")
            + modifiers + QStringLiteral("{0,2}") + level + QStringLiteral("\\b"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression rxCoffee(
        QStringLiteral("(?:the\\s+coffee\\s+(?:is|was)|actually[,\\s]+(?:it'?s|this\\s+is))\\s+")
            + modifiers + QStringLiteral("{0,2}") + level
            + QStringLiteral("(?:\\s+roast\\b|(?=\\s*(?:[.,;:!?]|$)))"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression rxRoastLooseRequiresRoastSuffix(
        QStringLiteral("(?:this|it|it's|its|that)\\s+(?:is|was)\\s+")
            + modifiers + QStringLiteral("{1,3}") + level + QStringLiteral("\\s+roast\\b"),
        QRegularExpression::CaseInsensitiveOption);
    {
        QRegularExpressionMatch m = rxRoastStrong.match(reply);
        if (!m.hasMatch()) m = rxCoffee.match(reply);
        if (!m.hasMatch()) m = rxRoastLooseRequiresRoastSuffix.match(reply);
        if (m.hasMatch()) {
            const QString canon = canonicalRoastLevel(m.captured(1));
            if (!canon.isEmpty()) out.roastLevel = canon;
        }
    }

    // --- beanBrand ----------------------------------------------------------
    // Capture is bounded to 1-4 words, and the brand must start uppercase, so
    // "the roaster is having problems with the new burr today" is no brand.
    static const QRegularExpression rxBrand(
        QStringLiteral(
            "(?:"
              "(?:actually[,\\s]+)?(?:it'?s|this\\s+is|the\\s+coffee\\s+is|the\\s+bean\\s+is|the\\s+beans\\s+are)\\s+from\\s+"
            "|"
              "the\\s+(?:roaster|brand)\\s+(?:is|was)\\s+"
            ")"
            "(\\w[\\w&'.\\-]{0,30}(?:\\s+\\w[\\w&'.\\-]{0,30}){0,3})"),
        QRegularExpression::CaseInsensitiveOption);
    {
        const QRegularExpressionMatch m = rxBrand.match(reply);
        if (m.hasMatch()) {
            QString brand = m.captured(1).trimmed();
            static const QRegularExpression suffix(
                QStringLiteral("\\s+(?:roast|coffee|beans?|espresso)\\s*$"),
                QRegularExpression::CaseInsensitiveOption);
            brand.replace(suffix, QString());
            if (!brand.isEmpty() && brand.at(0).isUpper()) out.beanBrand = brand;
        }
    }

    // --- roastDate ----------------------------------------------------------
    // ISO form takes precedence; "<Month> <Day>" without a year means this year.
    static const QRegularExpression rxIso(
        QStringLiteral("roasted\\s+(?:on\\s+)?(\\d{4}-\\d{2}-\\d{2})"),
        QRegularExpression::CaseInsensitiveOption);
    {
        const QRegularExpressionMatch m = rxIso.match(reply);
        if (m.hasMatch()) {
            const QDate d = QDate::fromString(m.captured(1), QStringLiteral("yyyy-MM-dd"));
            if (d.isValid()) out.roastDate = d.toString(QStringLiteral("yyyy-MM-dd"));
        }
    }
    if (!out.roastDate) {
        static const QRegularExpression rxNatural(
            QStringLiteral(
                "roasted\\s+(?:on\\s+)?"
                "(january|february|march|april|may|june|july|august|september|october|november|december|"
                 "jan|feb|mar|apr|jun|jul|aug|sep|sept|oct|nov|dec)\\s+"
                "(\\d{1,2})"
                "(?:[,\\s]+(\\d{4}))?"),
            QRegularExpression::CaseInsensitiveOption);
        const QRegularExpressionMatch m = rxNatural.match(reply);
        if (m.hasMatch()) {
            const QString monthRaw = m.captured(1).toLower();
            const int day = m.captured(2).toInt();
            int year = m.captured(3).toInt();
            if (year < 1900) year = QDate::currentDate().year();
            static const QHash<QString, int> monthMap{
                {QStringLiteral("january"), 1}, {QStringLiteral("jan"), 1},
                {QStringLiteral("february"), 2}, {QStringLiteral("feb"), 2},
                {QStringLiteral("march"), 3}, {QStringLiteral("mar"), 3},
                {QStringLiteral("april"), 4}, {QStringLiteral("apr"), 4},
                {QStringLiteral("may"), 5},
                {QStringLiteral("june"), 6}, {QStringLiteral("jun"), 6},
                {QStringLiteral("july"), 7}, {QStringLiteral("jul"), 7},
                {QStringLiteral("august"), 8}, {QStringLiteral("aug"), 8},
                {QStringLiteral("september"), 9}, {QStringLiteral("sep"), 9},
                {QStringLiteral("sept"), 9},
                {QStringLiteral("october"), 10}, {QStringLiteral("oct"), 10},
                {QStringLiteral("november"), 11}, {QStringLiteral("nov"), 11},
                {QStringLiteral("december"), 12}, {QStringLiteral("dec"), 12},
            };
            const int month = monthMap.value(monthRaw, 0);
            if (month > 0) {
                const QDate d(year, month, day);
                if (d.isValid()) out.roastDate = d.toString(QStringLiteral("yyyy-MM-dd"));
            }
        }
    }

    if (out.isEmpty()) return std::nullopt;
    return out;
}

void AIManager::maybePersistBeanCorrectionFromReply(const QString& userReply,
                                                     const QString& priorAssistantMessage,
                                                     qint64 shotId)
{
    if (shotId <= 0) return;
    if (!m_shotHistory) return;

    const auto parsed = parseBeanCorrectionsFromReply(userReply);
    if (!parsed.has_value()) return;

    const bool gated = priorAssistantAskedAboutBean(priorAssistantMessage)
                    || userReplyVolunteersBeanCorrection(userReply);
    if (!gated) return;

    QVariantMap metadata;
    if (parsed->roastLevel) metadata.insert(QStringLiteral("roastLevel"), *parsed->roastLevel);
    if (parsed->beanBrand)  metadata.insert(QStringLiteral("beanBrand"),  *parsed->beanBrand);
    if (parsed->roastDate)  metadata.insert(QStringLiteral("roastDate"),  *parsed->roastDate);
    if (metadata.isEmpty()) return;

    DIAG_DEBUG(AI, "AIManager") << "conversational bean-metadata capture — writing"
             << metadata.keys() << "to shot" << shotId;
    // Tracked so the outcome is read: this carries something the USER just said.
    m_pendingMetadataWrites[shotId]++;
    m_shotHistory->requestUpdateShotMetadata(shotId, metadata);
}

std::optional<AIManager::UserRatingReply> AIManager::parseUserRatingReply(const QString& reply)
{
    if (reply.trimmed().isEmpty()) return std::nullopt;

    static const QRegularExpression rx(QStringLiteral(
        "(\\d+(?:\\.\\d+)?)\\s*"
        "(/\\s*100|out\\s*of\\s*100|%)?"),
        QRegularExpression::CaseInsensitiveOption);

    qsizetype firstNonWs = 0;
    while (firstNonWs < reply.size() && reply.at(firstNonWs).isSpace()) ++firstNonWs;

    QRegularExpressionMatchIterator it = rx.globalMatch(reply);
    while (it.hasNext()) {
        QRegularExpressionMatch m = it.next();
        bool ok = false;
        const double raw = m.captured(1).toDouble(&ok);
        if (!ok) continue;
        const int rounded = static_cast<int>(std::round(raw));
        if (rounded < 1 || rounded > 100) continue;

        // Reject negatives: the regex captures digits without the minus.
        const qsizetype matchStartCheck = m.capturedStart(1);
        if (matchStartCheck > 0) {
            const QChar prev = reply.at(matchStartCheck - 1);
            if (prev == QLatin1Char('-') || prev == QChar(0x2212)) continue;
        }

        const bool hasSuffix = !m.captured(2).isEmpty();
        const bool isLeadingToken = m.capturedStart(0) == firstNonWs;
        if (!hasSuffix && !isLeadingToken) continue;

        UserRatingReply out;
        out.score = rounded;
        const qsizetype matchStart = m.capturedStart(0);
        const qsizetype matchEnd = m.capturedEnd(0);
        QString remaining = reply.left(matchStart) + reply.mid(matchEnd);
        static const QRegularExpression edgeTrim(QStringLiteral(
            "^[\\s,;:\\-—.!?]+|[\\s,;:\\-—.!?]+$"));
        remaining.replace(edgeTrim, QString());
        out.notes = remaining.trimmed();
        return out;
    }
    return std::nullopt;
}

QJsonObject AIManager::buildUserPromptObjectForShot(const ShotProjection& shotData)
{
    ShotSummary summary = m_summarizer->summarizeFromHistory(shotData);
    QJsonObject payload = m_summarizer->buildUserPromptObject(summary);
    const QJsonObject setup = nextShotSetup(conversationKey(shotData), qMax<qint64>(0, shotData.recipeId));
    if (!setup.isEmpty()) payload["nextShotSetup"] = setup;
    return payload;
}

QJsonObject AIManager::nextShotSetup(const QString& conversationKey, qint64 recipeId) const
{
    if (!m_settings || !m_profileManager) return {};
    return AdvisorNextShot::setupFor(*m_profileManager, *m_settings, {{}, conversationKey, recipeId});
}

QJsonObject AIManager::buildDialingContextForShot(const ShotProjection& shotData) const
{
    return m_summarizer->buildDialingContext(m_summarizer->summarizeFromHistory(shotData));
}

QString AIManager::buildShotAnalysisProseForShot(const QVariant& shotVariant)
{
    const ShotProjection shotData = coerceShot(shotVariant);
    ShotSummary summary = m_summarizer->summarizeFromHistory(shotData);
    return m_summarizer->buildShotAnalysisProse(summary);
}

void AIManager::enrichUserPromptObject(QJsonObject& payload,
                                       const ShotProjection& shotData,
                                       const DialingBlocks::AdvisorContextBlocks& blocks) const
{
    if (!blocks.dialInSessions.isEmpty())
        payload["dialInSessions"] = blocks.dialInSessions;
    // Mutually exclusive with dialInSessions by construction — the builder only
    // fills this one when the history query ran and matched nothing.
    if (!blocks.noDialInHistory.isEmpty())
        payload["noDialInHistory"] = blocks.noDialInHistory;
    if (!blocks.bestRecentShot.isEmpty())
        payload["bestRecentShot"] = blocks.bestRecentShot;
    if (!blocks.grinderContext.isEmpty())
        payload["grinderContext"] = blocks.grinderContext;
    if (!blocks.grinderCalibration.isEmpty())
        payload["grinderCalibration"] = blocks.grinderCalibration;
    // Closed-loop coaching (#1053).
    if (!blocks.recentAdvice.isEmpty())
        payload["recentAdvice"] = blocks.recentAdvice;
    if (shotData.isValid()) {
        const QJsonObject sawPrediction = DialingBlocks::buildSawPredictionBlock(
            m_settings, m_profileManager, shotData);
        if (!sawPrediction.isEmpty())
            payload["sawPrediction"] = sawPrediction;
    }
}

void AIManager::setShotHistoryStorage(ShotHistoryStorage* storage)
{
    if (m_shotHistory == storage) return;
    if (m_shotHistory)
        disconnect(m_shotHistory, &ShotHistoryStorage::shotMetadataUpdated, this, nullptr);

    m_shotHistory = storage;

    // The constructor loads the most recent conversation BEFORE MainController
    // wires the storage, so its repairStaleTurnShotIds had nothing to check
    // against. Catch up now.
    if (m_shotHistory && m_conversation)
        m_conversation->repairStaleTurnShotIds();

    // Watch the outcome of OUR OWN metadata writes; every other subsystem's
    // arrive on the same signal. A REFCOUNT, not a set: one reply can drive a
    // rating and a bean write for the same shot, and a set would let the first
    // outcome consume the entry and discard the second as "not ours".
    if (m_shotHistory) {
        connect(m_shotHistory, &ShotHistoryStorage::shotMetadataUpdated, this,
                [this](qint64 shotId, bool success) {
            const auto it = m_pendingMetadataWrites.find(shotId);
            if (it == m_pendingMetadataWrites.end()) return;
            if (--it.value() <= 0)
                m_pendingMetadataWrites.erase(it);
            if (success) return;
            // Do NOT assert a cause: `success == false` also comes from a
            // not-ready database, no valid fields, or a prepare/exec failure.
            // Users' own AI assistants act on field logs, so a confident wrong
            // diagnosis costs more than a neutral one.
            DIAG_WARN(AI, "AIManager") << "metadata write to shot" << shotId
                       << "did not land, so what the user told the advisor was not saved."
                       << "Leading candidate is a conversation turn still naming a shot id"
                       << "from a database this device no longer has; a database that was"
                       << "not ready, or an SQL failure, produce the same result.";
            emit shotMetadataCaptureFailed(shotId);
        });
    }
}

void AIManager::requestRecentShotContext(AIConversation* conversation,
                                         const QVariant& shotData,
                                         qint64 contextShotId)
{
    if (!conversation)
        return;
    if (!m_conversationContexts.contains(conversation)) {
        connect(conversation, &QObject::destroyed, this, [this, conversation] {
            m_conversationContexts.remove(conversation);
        });
    }
    const ShotProjection shot = coerceShot(shotData);
    if (!m_shotHistory || (shot.beanBrand.isEmpty() && shot.profileName.isEmpty())) {
        auto& context = m_conversationContexts[conversation];
        context.blocks = {};
        context.shotId = 0;
        context.serial = ++m_contextSerial;
        emit conversationContextReady(conversation);
        return;
    }

    const QString dbPath = m_shotHistory->databasePath();
    QPointer<AIManager> self(this);
    QPointer<AIConversation> owner(conversation);
    const int serial = ++m_contextSerial;
    m_conversationContexts[conversation].serial = serial;

    // QPointer is NOT thread-safe: the worker captures `self` but MUST NOT
    // dereference it; only the queued callback on the main thread does.
    // `shot` is NOT captured: the worker re-reads it whole from the database,
    // the same record ai_advisor action=invoke resolves, so both surfaces feed the
    // assembler identical input.
    QThread* thread = QThread::create([self, owner, dbPath, contextShotId, serial]() {
        DialingBlocks::AdvisorContextBlocks blocks;
        withTempDb(dbPath, "ai_advisor_ctx", [&](QSqlDatabase& db) {
            const ShotRecord record =
                ShotHistoryStorage::loadShotRecordStatic(db, contextShotId, nullptr, Q_FUNC_INFO);
            const ShotProjection ctxShot = ShotHistoryStorage::convertShotRecord(record);
            // loadShotRecordStatic returns a default record for BOTH a failed
            // query and a miss; empty blocks would otherwise look exactly like
            // a successful empty result. The bare "ready" still fires below.
            if (!ctxShot.isValid()) {
                DIAG_WARN(AI, "AIManager") << "requestRecentShotContext: shot" << contextShotId
                           << "did not resolve — advisor context will be empty";
                return;
            }

            // Loaded here rather than inside the assembler: see
            // buildAdvisorContextBlocks on why it is a parameter.
            QList<AIConversation::HistoricalAssistantTurn> turns;
            if (!ctxShot.profileKbId.isEmpty()) {
                turns = AIConversation::loadRecentAssistantTurnsForKey(
                    AIManager::conversationKey(ctxShot), DialingBlocks::kRecentAdviceTurns);
            }
            blocks = DialingBlocks::buildAdvisorContextBlocks(
                db, ctxShot, contextShotId, turns);
        });

        QMetaObject::invokeMethod(qApp, [self, owner, serial, contextShotId, blocks]() {
            if (!self || !owner) return;
            self->emitRecentShotContext(owner, blocks, contextShotId, serial);
        }, Qt::QueuedConnection);
    });

    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void AIManager::emitRecentShotContext(AIConversation* conversation,
                                      const DialingBlocks::AdvisorContextBlocks& blocks,
                                      qint64 contextShotId, int serial)
{
    auto it = m_conversationContexts.find(conversation);
    if (it == m_conversationContexts.end())
        return;
    if (serial != it->serial) {
        emit conversationContextReady(conversation);
        return;
    }
    it->blocks = blocks;
    it->shotId = contextShotId;

    // A bare "ready": the payload is assembled once, by
    // buildConversationUserPromptFor, from this conversation's cache.
    emit conversationContextReady(conversation);
}

QString AIManager::buildConversationUserPromptFor(AIConversation* conversation,
                                                  const QVariant& shotData,
                                                  const QString& question,
                                                  const QString& shotLabel)
{
    const ShotProjection shot = coerceShot(shotData);
    if (!shot.isValid()) return question;

    // The shot's own payload, from the same builder ai_advisor action=invoke uses.
    QJsonObject payload = buildUserPromptObjectForShot(shot);

    // Context blocks only when resolved for THIS shot: another shot's history
    // would be worse than none.
    const ConversationContext context = m_conversationContexts.value(conversation);
    if (context.shotId == shot.id) {
        enrichUserPromptObject(payload, shot, context.blocks);
    } else {
        // sawPrediction does not come from the DB pass, so it is available either way.
        const QJsonObject sawPrediction =
            DialingBlocks::buildSawPredictionBlock(m_settings, m_profileManager, shot);
        if (!sawPrediction.isEmpty()) payload["sawPrediction"] = sawPrediction;
    }

    if (!shotLabel.isEmpty()) payload["shotLabel"] = shotLabel;

    // A field, not a banner prepended to the text, so the payload stays pure JSON.
    if (conversation) {
        const QString soFar = ShotSummarizer::serializePayload(payload);
        const QJsonObject changes = conversation->changesFromPreviousShot(shotLabel, soFar);
        if (!changes.isEmpty()) payload["changesFromPreviousShotInConversation"] = changes;
    }

    if (!question.isEmpty()) payload["question"] = question;

    return ShotSummarizer::serializePayload(payload);
}

void AIManager::testConnection()
{
    AIProvider* provider = currentProvider();
    if (!provider) {
        m_lastTestResult = tr_("ai.error.noProviderSelected", "No AI provider selected");
        m_lastTestSuccess = false;
        emit testResultChanged();
        return;
    }

    provider->testConnection();
}

void AIManager::analyze(const QString& systemPrompt, const QString& userPrompt, qint64 shotId,
                        const QString& operationId)
{
    const auto operation = requestDiagnostic(operationId, QStringLiteral("advisor"), false, shotId);

    if (m_analyzing) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("busy"));
        m_lastError = tr_("ai.error.analysisInProgress", "Analysis already in progress");
        emit errorOccurred(m_lastError);
        return;
    }

    AIProvider* provider = currentProvider();
    if (!provider) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("noProvider"));
        m_lastError = tr_("ai.error.noProviderConfigured", "No AI provider configured");
        emit errorOccurred(m_lastError);
        return;
    }

    if (!isConfigured()) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("notConfigured"));
        m_lastError = tr_("ai.error.providerNotConfigured", "AI provider not configured");
        emit errorOccurred(m_lastError);
        return;
    }

    dispatchDiagnostic(operation, provider, QStringLiteral("provider"));
    m_analyzing = true;
    m_isConversationRequest = false;
    m_conversationRequestOwner = nullptr;
    m_isProductPageSearch = false;
    m_isBeanResearch = false;
    m_isBagExtractionRequest = false;
    emit analyzingChanged();

    m_lastSystemPrompt = systemPrompt;
    m_lastUserPrompt = userPrompt;

    logPrompt(m_logOperation ? m_logOperation->provider : selectedProvider(), systemPrompt, userPrompt);
    provider->analyze(systemPrompt, userPrompt);
}

void AIManager::extractCoffeeBagDetails(const QString& requestToken, const QString& pageText,
                                        const QString& kind, const QString& operationId)
{
    const auto operation = requestDiagnostic(operationId, QStringLiteral("bagExtraction"), true);

    if (m_analyzing) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("busy"));
        emit bagDetailsExtractionFailed(requestToken, QStringLiteral("busy"));
        return;
    }
    AIProvider* provider = currentProvider();
    if (!provider || !isConfigured()) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("notConfigured"));
        emit bagDetailsExtractionFailed(requestToken, QStringLiteral("notConfigured"));
        return;
    }

    // Mirrors Visualizer's "Get info". Keys = the blob vocabulary so the caller
    // can merge without remapping.
    static const QString kCoffeePrompt = QStringLiteral(
        "You extract coffee bag details from the plain text of a roaster's product page. "
        "Reply with ONLY a JSON object - no markdown, no commentary. Use exactly these keys, "
        "omitting any the page does not clearly state: origin (country), region, farm, "
        "producer (person or company that grew it), variety, elevation (display string, e.g. "
        "\"1900-2100 m\"), process (e.g. \"Washed\", \"Natural\"), harvest (e.g. \"Late 2025\"), "
        "roastLevel (one of: Light, Medium-Light, Medium, Medium-Dark, Dark - map the page's "
        "wording), tastingNotes (comma-separated flavor descriptors from the page). "
        "Never guess or infer a value the text does not state. For blends without a stated "
        "origin, leave origin out and describe the blend in variety if stated.");
    // add-recipe-wizard-tea: STRUCTURED brewing numbers seed the recipe wizard.
    static const QString kTeaPrompt = QStringLiteral(
        "You extract loose-leaf tea details from the plain text of a tea vendor's product page. "
        "Reply with ONLY a JSON object - no markdown, no commentary. Use exactly these keys, "
        "omitting any the page does not clearly state: teaType (one of: black, green, oolong, "
        "white, herbal, pu-erh - map the page's wording; a tisane or infusion is herbal), "
        "origin (country), region, garden (the estate or garden name), cultivar, flush (the "
        "harvest or flush, e.g. \"First flush 2026\", \"Spring 2026\"), tastingNotes "
        "(comma-separated flavor descriptors from the page), brewTempC (NUMBER, Celsius - "
        "convert Fahrenheit, e.g. 212 -> 100; \"boiling\" or \"freshly-boiled\" -> 100), "
        "leafGramsPer100Ml (NUMBER - normalize the stated leaf dose to grams per 100 ml of "
        "water; treat one cup as 237 ml unless the page defines a cup), steepTime (display "
        "string, e.g. \"3-5 minutes\"). "
        "Never guess or infer a value the text does not state - in particular, never invent "
        "brewing numbers the page does not give.");

    const QString& systemPrompt =
        (kind == QLatin1String("tea")) ? kTeaPrompt : kCoffeePrompt;

    dispatchDiagnostic(operation, provider, QStringLiteral("providerText"));
    m_analyzing = true;
    m_isConversationRequest = false;
    m_conversationRequestOwner = nullptr;
    m_isBagExtractionRequest = true;
    m_isProductPageSearch = false;
    m_isBeanResearch = false;
    m_bagExtractionToken = requestToken;
    emit analyzingChanged();

    m_lastSystemPrompt = systemPrompt;
    m_lastUserPrompt = QStringLiteral("[Bag page text from %1, %2 chars]")
                           .arg(requestToken).arg(pageText.size());
    logPrompt(m_logOperation ? m_logOperation->provider : selectedProvider(), systemPrompt, m_lastUserPrompt);
    provider->extract(systemPrompt, pageText);
}

bool AIManager::supportsUrlExtraction() const
{
    AIProvider* provider = const_cast<AIManager*>(this)->currentProvider();
    return provider && provider->supportsUrlAnalysis();
}

void AIManager::extractCoffeeBagDetailsFromUrl(const QString& requestToken, const QString& url,
                                               const QString& kind, const QString& operationId)
{
    const auto operation = requestDiagnostic(operationId, QStringLiteral("bagExtraction"), true);

    if (m_analyzing) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("busy"));
        emit bagDetailsExtractionFailed(requestToken, QStringLiteral("busy"));
        return;
    }
    AIProvider* provider = currentProvider();
    if (!provider || !isConfigured()) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("notConfigured"));
        emit bagDetailsExtractionFailed(requestToken, QStringLiteral("notConfigured"));
        return;
    }
    if (!provider->supportsUrlAnalysis()) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("urlFetchUnsupported"));
        emit bagDetailsExtractionFailed(requestToken, QStringLiteral("urlFetchUnsupported"));
        return;
    }

    // extractCoffeeBagDetails' prompts (function-local statics there) plus the
    // stage-2 addendum; keep in sync with the keys parseBagExtraction whitelists.
    const QString base = (kind == QLatin1String("tea"))
        ? QStringLiteral(
            "You extract loose-leaf tea details from a tea vendor's product page. "
            "Reply with ONLY a JSON object - no markdown, no commentary. Use exactly these keys, "
            "omitting any the page does not clearly state: teaType (one of: black, green, oolong, "
            "white, herbal, pu-erh - map the page's wording; a tisane or infusion is herbal), "
            "origin (country), region, garden (the estate or garden name), cultivar, flush (the "
            "harvest or flush, e.g. \"First flush 2026\", \"Spring 2026\"), tastingNotes "
            "(comma-separated flavor descriptors from the page), brewTempC (NUMBER, Celsius - "
            "convert Fahrenheit, e.g. 212 -> 100; \"boiling\" or \"freshly-boiled\" -> 100), "
            "leafGramsPer100Ml (NUMBER - normalize the stated leaf dose to grams per 100 ml of "
            "water; treat one cup as 237 ml unless the page defines a cup), steepTime (display "
            "string, e.g. \"3-5 minutes\"). "
            "Never guess or infer a value the text does not state - in particular, never invent "
            "brewing numbers the page does not give.")
        : QStringLiteral(
            "You extract coffee bag details from a roaster's product page. "
            "Reply with ONLY a JSON object - no markdown, no commentary. Use exactly these keys, "
            "omitting any the page does not clearly state: origin (country), region, farm, "
            "producer (person or company that grew it), variety, elevation (display string, e.g. "
            "\"1900-2100 m\"), process (e.g. \"Washed\", \"Natural\"), harvest (e.g. \"Late 2025\"), "
            "roastLevel (one of: Light, Medium-Light, Medium, Medium-Dark, Dark - map the page's "
            "wording), tastingNotes (comma-separated flavor descriptors from the page). "
            "Never guess or infer a value the text does not state. For blends without a stated "
            "origin, leave origin out and describe the blend in variety if stated.");
    const QString systemPrompt = base + QStringLiteral(
        " Retrieve the product page URL in the user message yourself with your web tool first. "
        "Additionally include the key imageUrl (the MAIN product photo's absolute URL from the "
        "fetched page, when one is shown - an image file URL, never the page URL itself, and "
        "never a logo or banner).");
    const QString userPrompt = QStringLiteral(
        "Fetch this product page and extract the details: %1").arg(url);

    dispatchDiagnostic(operation, provider, QStringLiteral("providerUrl"));
    m_analyzing = true;
    m_isConversationRequest = false;
    m_conversationRequestOwner = nullptr;
    m_isBagExtractionRequest = true;
    m_isProductPageSearch = false;
    m_isBeanResearch = false;
    m_bagExtractionToken = requestToken;
    emit analyzingChanged();

    m_lastSystemPrompt = systemPrompt;
    m_lastUserPrompt = userPrompt;
    logPrompt(m_logOperation ? m_logOperation->provider : selectedProvider(), systemPrompt, userPrompt);
    provider->analyzeUrl(systemPrompt, userPrompt);
}

bool AIManager::supportsProductPageSearch() const
{
    AIProvider* provider = const_cast<AIManager*>(this)->currentProvider();
    return provider && provider->supportsWebSearch();
}

void AIManager::logProductPageSearchDeclined(const QString& reason) const
{
    BEANBASE_INFO_STDERR("FindPage", QStringLiteral("Automatic search declined - %1").arg(reason));
}

QString AIManager::findProductPage(const QString& requestToken, const QString& roaster,
                                const QString& coffee, const QString& kind, qint64 bagId)
{
    auto operation = AIOperationLog::begin(QStringLiteral("productPageSearch"), true, bagId);

    // A SUGGESTION the caller confirms before storing: a model's guess in
    // `link` would be read by every downstream consumer as fact.
    if (m_analyzing) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("busy"));
        emit productPageSearchFailed(requestToken, QStringLiteral("busy"));
        return operation->id;
    }
    AIProvider* provider = currentProvider();
    if (!provider || !isConfigured()) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("notConfigured"));
        emit productPageSearchFailed(requestToken, QStringLiteral("notConfigured"));
        return operation->id;
    }
    // SEARCH, not fetch: Anthropic's web_fetch and Gemini's url_context only
    // open a URL the prompt already names.
    if (!provider->supportsWebSearch()) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("webSearchUnsupported"));
        emit productPageSearchFailed(requestToken, QStringLiteral("webSearchUnsupported"));
        return operation->id;
    }

    const QString what = (kind == QLatin1String("tea"))
        ? QStringLiteral("loose-leaf tea") : QStringLiteral("coffee");
    const QString systemPrompt = QStringLiteral(
        "You find the vendor's own product page for a named %1 using web search. "
        "Reply with ONLY a JSON object: {\"url\": \"<absolute https URL>\"} for the page that sells "
        "or describes exactly that product, or {} when you cannot find one you are confident in. "
        "The URL MUST be the vendor's own product page - never a marketplace listing, a review, a "
        "blog post, a category or search page, or a page for a different lot or roast of the same "
        "name. Never guess a URL by pattern; only report a page you actually found. No markdown, "
        "no commentary.").arg(what);
    const QString userPrompt = QStringLiteral("Vendor: %1\nProduct: %2").arg(roaster, coffee);

    dispatchDiagnostic(operation, provider, QStringLiteral("providerSearch"));
    m_analyzing = true;
    m_isConversationRequest = false;
    m_conversationRequestOwner = nullptr;
    m_isBagExtractionRequest = false;
    m_isProductPageSearch = true;
    m_isBeanResearch = false;
    m_productPageToken = requestToken;
    emit analyzingChanged();

    m_lastSystemPrompt = systemPrompt;
    m_lastUserPrompt = userPrompt;
    logPrompt(m_logOperation ? m_logOperation->provider : selectedProvider(), systemPrompt, userPrompt);
    provider->searchWeb(systemPrompt, userPrompt);
    return operation->id;
}

void AIManager::abandonDiagnosticOperation(const QString& id)
{
    if (const auto operation = AIOperationLog::find(id))
        operation->finish(QStringLiteral("superseded"), QStringLiteral("consumerStoppedWaiting"));
}

QString AIManager::beanResearchUserPrompt(const QString& roaster, const QString& coffee,
                                          const QString& productUrl)
{
    QString p = QStringLiteral("Roaster: %1\nCoffee: %2\n").arg(roaster, coffee);
    const QString host = QUrl(productUrl).host();
    // A bare site: with no host would scope to nothing.
    if (!host.isEmpty())
        p += QStringLiteral("Search these sources: site:%1 site:decentespresso.com\n").arg(host);
    p += QStringLiteral("Find practical espresso dialing advice (dose, ratio/yield, temperature, "
                        "grind direction, flavour) for THIS coffee.");
    return p;
}

bool AIManager::currentProviderSupportsWebSearch() const
{
    const AIProvider* provider = currentProvider();
    return provider && provider->supportsWebSearch();
}

QString AIManager::researchBean(const QString& requestToken, const QString& roaster,
                                const QString& coffee, const QString& productUrl)
{
    auto operation = AIOperationLog::begin(QStringLiteral("beanWebResearch"), true, 0);

    // Shown as CITED ADVICE, never applied or mixed into the community numbers.
    if (m_analyzing) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("busy"));
        emit beanResearchFailed(requestToken, QStringLiteral("busy"));
        return operation->id;
    }
    AIProvider* provider = currentProvider();
    if (!provider || !isConfigured()) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("notConfigured"));
        emit beanResearchFailed(requestToken, QStringLiteral("notConfigured"));
        return operation->id;
    }
    if (!provider->supportsWebSearch()) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("webSearchUnsupported"));
        emit beanResearchFailed(requestToken, QStringLiteral("webSearchUnsupported"));
        return operation->id;
    }

    const QString systemPrompt = QStringLiteral(
        "You research espresso dialing advice for ONE specific coffee using web search. Write 2-4 "
        "short sentences of practical advice (dose, ratio/yield, temperature, grind direction, "
        "flavour) grounded in what you find. Cite each claim inline with its source URL, and end with "
        "a 'Sources:' list of the URLs you used. Prefer the roaster's own product page and "
        "decentespresso.com; say explicitly when a claim comes from elsewhere. If you find nothing "
        "specific to this coffee, say so plainly. Plain text with URLs — no markdown headings.");
    const QString userPrompt = beanResearchUserPrompt(roaster, coffee, productUrl);

    dispatchDiagnostic(operation, provider, QStringLiteral("providerBeanResearch"));
    m_analyzing = true;
    m_isConversationRequest = false;
    m_isBagExtractionRequest = false;
    m_isProductPageSearch = false;
    m_isBeanResearch = true;
    m_beanResearchToken = requestToken;
    emit analyzingChanged();

    m_lastSystemPrompt = systemPrompt;
    m_lastUserPrompt = userPrompt;
    logPrompt(m_logOperation ? m_logOperation->provider : selectedProvider(), systemPrompt, userPrompt);
    provider->searchWeb(systemPrompt, userPrompt);
    return operation->id;
}

QString AIManager::parseProductPageUrl(const QString& response)
{
    const qsizetype start = response.indexOf(QLatin1Char('{'));
    const qsizetype end = response.lastIndexOf(QLatin1Char('}'));
    if (start < 0 || end <= start)
        return {};
    const QJsonDocument doc =
        QJsonDocument::fromJson(response.mid(start, end - start + 1).toUtf8());
    if (!doc.isObject())
        return {};
    const QString url = doc.object().value(QStringLiteral("url")).toString().trimmed();
    // https only: the URL is about to be fetched and handed to a provider, and
    // an http (or file, or data) URL must never reach either.
    if (!url.startsWith(QLatin1String("https://")))
        return {};
    const QUrl parsed(url);
    return (parsed.isValid() && !parsed.host().isEmpty()) ? url : QString();
}

QVariantMap AIManager::parseBagExtraction(const QString& response, bool* ok)
{
    if (ok)
        *ok = false;
    // Tolerate markdown fences / prose around the object.
    const qsizetype start = response.indexOf(QLatin1Char('{'));
    const qsizetype end = response.lastIndexOf(QLatin1Char('}'));
    if (start < 0 || end <= start)
        return {};
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(
        response.mid(start, end - start + 1).toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return {};

    static const QStringList kKeys{
        QStringLiteral("origin"), QStringLiteral("region"), QStringLiteral("farm"),
        QStringLiteral("producer"), QStringLiteral("variety"), QStringLiteral("elevation"),
        QStringLiteral("process"), QStringLiteral("harvest"), QStringLiteral("roastLevel"),
        QStringLiteral("tastingNotes"),
        // Tea vocabulary (add-recipe-wizard-tea). A union: the prompt chosen
        // by bag kind decides which keys come back.
        QStringLiteral("teaType"), QStringLiteral("garden"), QStringLiteral("cultivar"),
        QStringLiteral("flush"), QStringLiteral("brewTempC"),
        QStringLiteral("leafGramsPer100Ml"), QStringLiteral("steepTime"),
        // Stage-2 only (extractCoffeeBagDetailsFromUrl): the product photo's
        // URL, consumed by the image cache — never a form field.
        QStringLiteral("imageUrl")};
    const QJsonObject obj = doc.object();
    QVariantMap fields;
    for (const QString& key : kKeys) {
        const QJsonValue raw = obj.value(key);
        QString value;
        if (raw.isArray()) {
            // Models often return tasting notes as an array despite the prompt.
            QStringList parts;
            const QJsonArray arr = raw.toArray();
            for (const QJsonValue& v : arr) {
                const QString part = v.toVariant().toString().trimmed();
                if (!part.isEmpty())
                    parts << part;
            }
            value = parts.join(QStringLiteral(", "));
        } else if (raw.isObject()) {
            DIAG_WARN(BEANBASE, "AIManager") << "bag extraction returned an object for" << key << "- skipped";
        } else {
            value = raw.toVariant().toString().trimmed();
        }
        // Cap per value: a prompt-injected page must not push multi-KB text
        // through a form field into the DB blob.
        if (!value.isEmpty())
            fields.insert(key, value.left(500));
    }
    // A non-empty object that yielded nothing usable is a response we could
    // not read, NOT an honest "the page states nothing" ({} stays a success).
    if (fields.isEmpty() && !obj.isEmpty())
        return {};
    if (ok)
        *ok = true;
    return fields;
}

void AIManager::analyzeConversation(AIConversation* owner, const QString& systemPrompt,
                                   const QJsonArray& messages, qint64 shotId)
{
    auto operation = AIOperationLog::begin(QStringLiteral("advisorConversation"), false, 0, shotId);

    if (m_analyzing) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("busy"));
        if (owner)
            owner->onAnalysisFailed(tr_("ai.error.analysisInProgress", "Analysis already in progress"));
        return;
    }

    AIProvider* provider = currentProvider();
    if (!provider) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("noProvider"));
        m_lastError = tr_("ai.error.noProviderConfigured", "No AI provider configured");
        if (owner)
            owner->onAnalysisFailed(m_lastError);
        return;
    }

    if (!isConfigured()) {
        operation->finish(QStringLiteral("rejected"), QStringLiteral("notConfigured"));
        m_lastError = tr_("ai.error.providerNotConfigured", "AI provider not configured");
        if (owner)
            owner->onAnalysisFailed(m_lastError);
        return;
    }

    m_conversationRequestOwner = owner;
    dispatchDiagnostic(operation, provider, QStringLiteral("provider"));
    m_analyzing = true;
    m_isConversationRequest = true;
    m_isProductPageSearch = false;
    m_isBeanResearch = false;
    m_isBagExtractionRequest = false;
    emit analyzingChanged();

    m_lastSystemPrompt = systemPrompt;
    m_lastUserPrompt = QString("[Conversation with %1 messages]").arg(messages.size());

    logPrompt(m_logOperation ? m_logOperation->provider : selectedProvider(), systemPrompt, m_lastUserPrompt);
    provider->analyzeConversation(systemPrompt, sanitizeApiMessages(messages));
}

void AIManager::refreshOllamaModels()
{
    auto* ollama = dynamic_cast<OllamaProvider*>(m_ollamaProvider.get());
    if (ollama) {
        ollama->refreshModels();
    }
}

void AIManager::onAnalysisComplete(const QString& response)
{
    const auto operation = std::exchange(m_logOperation, {});
    bool bagParsed = false;
    const QVariantMap bagFields = m_isBagExtractionRequest
        ? parseBagExtraction(response, &bagParsed) : QVariantMap();
    const QString foundUrl = m_isProductPageSearch ? parseProductPageUrl(response) : QString();
    if (operation) {
        operation->stage = QStringLiteral("interpretation");
        if (m_isBagExtractionRequest) {
            operation->finish(bagParsed ? (bagFields.isEmpty() ? QStringLiteral("empty") : QStringLiteral("success"))
                                        : QStringLiteral("failed"),
                              bagParsed ? QStringLiteral("extractionParsed") : QStringLiteral("invalidExtractionOutput"),
                              bagFields.size());
        } else if (m_isProductPageSearch) {
            const auto start = response.indexOf(QLatin1Char('{'));
            const auto end = response.lastIndexOf(QLatin1Char('}'));
            const auto doc = start >= 0 && end > start
                ? QJsonDocument::fromJson(response.mid(start, end - start + 1).toUtf8()) : QJsonDocument();
            const bool empty = start >= 0 && end > start && doc.isObject() && doc.object().isEmpty();
            operation->finish(!foundUrl.isEmpty() ? QStringLiteral("success")
                              : empty ? QStringLiteral("empty") : QStringLiteral("failed"),
                              !foundUrl.isEmpty() ? QStringLiteral("productPageFound")
                              : empty ? QStringLiteral("noProductPage") : QStringLiteral("invalidSearchOutput"),
                              foundUrl.isEmpty() ? 0 : 1);
        } else {
            operation->finish(response.trimmed().isEmpty() ? QStringLiteral("failed") : QStringLiteral("success"),
                              response.trimmed().isEmpty() ? QStringLiteral("emptyAdvice") : QStringLiteral("adviceReady"));
        }
    }
    m_analyzing = false;
    m_lastError.clear();

    // File receipt records provider delivery; the main-log verdict above records interpretation.
    logResponse(operation ? operation->provider : selectedProvider(), response, true, operation);

    emit analyzingChanged();

    if (m_isProductPageSearch) {
        m_isProductPageSearch = false;
        const QString token = m_productPageToken;
        m_productPageToken.clear();
        const QString url = foundUrl;
        if (url.isEmpty())
            emit productPageSearchFailed(token, QStringLiteral("notFound"));
        else
            emit productPageFound(token, url);
    } else if (m_isBeanResearch) {
        m_isBeanResearch = false;
        const QString token = m_beanResearchToken;
        m_beanResearchToken.clear();
        if (response.trimmed().isEmpty())
            emit beanResearchFailed(token, QStringLiteral("empty"));
        else
            emit beanResearchReady(token, response);
    } else if (m_isBagExtractionRequest) {
        m_isBagExtractionRequest = false;
        const QString token = m_bagExtractionToken;
        m_bagExtractionToken.clear();
        if (bagParsed)
            emit bagDetailsExtracted(token, bagFields);
        else
            emit bagDetailsExtractionFailed(token, QStringLiteral("unreadable"));
    } else if (m_isConversationRequest) {
        const QPointer<AIConversation> owner = std::exchange(m_conversationRequestOwner, {});
        if (owner)
            owner->onAnalysisComplete(response);
    } else {
        emit recommendationReceived(response);
    }
}

void AIManager::onAnalysisFailed(const QString& error)
{
    const auto operation = std::exchange(m_logOperation, {});
    if (operation)
        operation->finish(QStringLiteral("failed"), QStringLiteral("providerFailure"));
    m_analyzing = false;
    m_lastError = error;

    logResponse(operation ? operation->provider : selectedProvider(), error, false, operation);

    emit analyzingChanged();

    if (m_isProductPageSearch) {
        m_isProductPageSearch = false;
        const QString token = m_productPageToken;
        m_productPageToken.clear();
        emit productPageSearchFailed(token, error);
    } else if (m_isBeanResearch) {
        m_isBeanResearch = false;
        const QString token = m_beanResearchToken;
        m_beanResearchToken.clear();
        emit beanResearchFailed(token, error);
    } else if (m_isBagExtractionRequest) {
        m_isBagExtractionRequest = false;
        const QString token = m_bagExtractionToken;
        m_bagExtractionToken.clear();
        emit bagDetailsExtractionFailed(token, error);
    } else if (m_isConversationRequest) {
        const QPointer<AIConversation> owner = std::exchange(m_conversationRequestOwner, {});
        if (owner)
            owner->onAnalysisFailed(error);
    } else {
        emit errorOccurred(error);
    }
}

void AIManager::onTestResult(bool success, const QString& message)
{
    m_lastTestSuccess = success;
    m_lastTestResult = message;
    emit testResultChanged();
}

void AIManager::onOllamaModelsRefreshed(const QStringList& models)
{
    m_ollamaModels = models;
    emit ollamaModelsChanged();
}

void AIManager::onSettingsChanged()
{
    applyProviderSettings();
    emit configurationChanged();
}

// ============================================================================
// Conversation Routing
// ============================================================================

QString AIManager::ConversationEntry::label() const
{
    const QString bean = BagJoin::beanLabel(beanBrand, beanType);

    QStringList parts;
    if (!bean.isEmpty()) parts << bean;
    if (!profileName.isEmpty()) parts << profileName;
    if (!equipmentLabel.isEmpty()) parts << equipmentLabel;
    return parts.join(QStringLiteral(" / "));
}

QJsonObject AIManager::ConversationEntry::toJson() const
{
    QJsonObject obj;
    obj["key"] = key;
    obj["beanBrand"] = beanBrand;
    obj["beanType"] = beanType;
    obj["profileName"] = profileName;
    obj["equipmentLabel"] = equipmentLabel;
    obj["equipmentId"] = equipmentId;
    obj["timestamp"] = timestamp;
    return obj;
}

AIManager::ConversationEntry AIManager::ConversationEntry::fromJson(const QJsonObject& obj)
{
    ConversationEntry entry;
    entry.key = obj["key"].toString();
    entry.beanBrand = obj["beanBrand"].toString();
    entry.beanType = obj["beanType"].toString();
    entry.profileName = obj["profileName"].toString();
    entry.equipmentLabel = obj["equipmentLabel"].toString();
    entry.equipmentId = obj["equipmentId"].toVariant().toLongLong();
    entry.timestamp = obj["timestamp"].toVariant().toLongLong();
    return entry;
}

AIManager::ConversationEntry AIManager::conversationEntry(const QString& key) const
{
    for (const auto& entry : m_conversationIndex) {
        if (entry.key == key)
            return entry;
    }
    return {};
}

QString AIManager::conversationKey(const ShotProjection& shot)
{
    // ConversationKey::derive is shared with the import path, which re-derives
    // after renumbering the equipment package; a second copy of the hash would
    // orphan every restored thread.
    return ConversationKey::derive(shot.beanBrand, shot.beanType,
                                   shot.profileName, shot.equipmentId);
}

void AIManager::loadConversationIndex()
{
    AppSettings settings;
    QByteArray indexJson = settings.value("ai/conversations/index").toByteArray();
    m_conversationIndex.clear();

    if (!indexJson.isEmpty()) {
        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(indexJson, &parseError);
        if (parseError.error != QJsonParseError::NoError) {
            DIAG_WARN(AI, "AIManager") << "loadConversationIndex: JSON parse error:" << parseError.errorString();
        } else if (doc.isArray()) {
            QJsonArray arr = doc.array();
            for (const QJsonValue& val : arr) {
                ConversationEntry entry = ConversationEntry::fromJson(val.toObject());
                if (entry.key.isEmpty()) {
                    DIAG_WARN(AI, "AIManager") << "loadConversationIndex: Skipping entry with empty key";
                    continue;
                }
                // Versions up to 2.2.3 indexed a conversation when it was opened, answered or not.
                if (!settings.value("ai/conversations/" + entry.key + "/messages")
                         .toByteArray().contains("\"assistant\""))
                    continue;
                m_conversationIndex.append(entry);
            }
        }
    }
    DIAG_DEBUG(AI, "AIManager") << "Loaded conversation index with" << m_conversationIndex.size() << "entries";
}

void AIManager::saveConversationIndex()
{
    QJsonArray arr;
    for (const auto& entry : m_conversationIndex) {
        arr.append(entry.toJson());
    }
    AppSettings settings;
    settings.setValue("ai/conversations/index", QJsonDocument(arr).toJson(QJsonDocument::Compact));
    emit conversationIndexChanged();
}

bool AIManager::touchConversationEntry(const QString& key)
{
    qint64 now = QDateTime::currentSecsSinceEpoch();
    for (int i = 0; i < m_conversationIndex.size(); i++) {
        if (m_conversationIndex[i].key == key) {
            m_conversationIndex[i].timestamp = now;
            if (i > 0) {
                auto entry = m_conversationIndex.takeAt(i);
                m_conversationIndex.prepend(entry);
            }
            saveConversationIndex();
            return true;
        }
    }
    return false;
}

void AIManager::listConversation(const QString& key)
{
    if (touchConversationEntry(key) || !m_openedConversations.contains(key)) return;
    evictOldestConversation();
    ConversationEntry entry = m_openedConversations.value(key);
    entry.timestamp = QDateTime::currentSecsSinceEpoch();
    m_conversationIndex.prepend(entry);
    saveConversationIndex();
}

void AIManager::evictOldestConversation()
{
    if (m_conversationIndex.size() < MAX_CONVERSATIONS) return;

    ConversationEntry oldest = m_conversationIndex.takeLast();

    AppSettings settings;
    QString prefix = "ai/conversations/" + oldest.key + "/";
    settings.remove(prefix + "systemPrompt");
    settings.remove(prefix + "messages");
    settings.remove(prefix + "timestamp");

    DIAG_DEBUG(AI, "AIManager") << "Evicted oldest conversation:" << oldest.beanBrand << oldest.beanType << oldest.profileName;
    saveConversationIndex();
}

QString AIManager::switchConversationFor(AIConversation* conversation, const QVariant& shotData)
{
    if (!conversation)
        return {};
    const ShotProjection shot = coerceShot(shotData);
    const QString key = conversationKey(shot);
    ConversationEntry entry;
    entry.key = key;
    entry.beanBrand = shot.beanBrand;
    entry.beanType = shot.beanType;
    entry.profileName = shot.profileName;
    entry.equipmentLabel = shot.equipmentLabel();
    entry.equipmentId = shot.equipmentId;
    m_openedConversations.insert(key, entry);

    // A failed question is only in memory, where it can still be retried.
    if (conversation->storageKey() == key && conversation->canRetry())
        return key;

    if (conversation->isBusy()) {
        DIAG_WARN(AI, "AIManager") << "Cannot switch conversation while busy";
        return conversation->storageKey();
    }

    if (conversation->hasHistory()) {
        conversation->saveToStorage();
    }

    // Not clearHistory(), which would delete stored data.
    conversation->resetInMemory();

    // Load from disk whether or not the thread is indexed: the index lists only threads answered
    // in the app, while ai_advisor action=invoke's appendAssistantTurnForKey writes turns straight to
    // QSettings. Otherwise hasHistory() reads false, ConversationSessionSource::sendMessage calls
    // ask() instead of followUp(), and the next saveToStorage() destroys those turns
    // (fix-multishot-advice-tracking).
    conversation->setStorageKey(key);
    conversation->setContextLabel(entry.label());
    conversation->loadFromStorage();
    touchConversationEntry(key);

    DIAG_DEBUG(AI, "AIManager") << "Switched to conversation key:" << key << "(" << entry.label() << ")";
    return key;
}

void AIManager::loadMostRecentConversation()
{
    if (m_conversationIndex.isEmpty()) {
        m_conversation->setStorageKey(QString());
        m_conversation->setContextLabel(QString());
        return;
    }

    const auto& entry = m_conversationIndex.first();
    m_conversation->setStorageKey(entry.key);
    m_conversation->setContextLabel(entry.label());
    m_conversation->loadFromStorage();
    DIAG_DEBUG(AI, "AIManager") << "Loaded most recent conversation:" << entry.key
             << "(" << entry.label() << ")";
}

void AIManager::clearConversationFor(AIConversation* conversation)
{
    if (!conversation || conversation->isBusy())
        return;
    const QString key = conversation->storageKey();
    conversation->clearHistory();

    if (!key.isEmpty()) {
        for (int i = 0; i < m_conversationIndex.size(); i++) {
            if (m_conversationIndex[i].key == key) {
                m_conversationIndex.removeAt(i);
                saveConversationIndex();
                break;
            }
        }
    }
}

bool AIManager::isSupportedBeverageType(const QString& beverageType) const
{
    QString bev = beverageType.toLower().trimmed();
    return bev.isEmpty() || bev == "espresso" || bev == "filter" || bev == "pourover";
}

bool AIManager::isMistakeShot(const QVariant& shotVariant) const
{
    const ShotProjection shotData = coerceShot(shotVariant);
    if (shotData.durationSec < 10.0) return true;
    if (shotData.finalWeightG < 5.0) return true;
    if (shotData.targetWeightG > 0.0 && shotData.finalWeightG < shotData.targetWeightG / 3.0) return true;
    return false;
}

// ============================================================================
// Logging
// ============================================================================

QString AIManager::logPath() const
{
    QString basePath = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (basePath.isEmpty()) {
        basePath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }
    QString aiLogPath = basePath + "/ai_logs";
    QDir().mkpath(aiLogPath);
    return aiLogPath;
}

void AIManager::logPrompt(const QString& provider, const QString& systemPrompt, const QString& userPrompt)
{
    const auto operation = m_logOperation;
    m_lastSystemPrompt = systemPrompt;
    m_lastUserPrompt = userPrompt;

    QString path = logPath();
    QString timestamp = QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss");

    QString promptFile = path + "/prompt_" + timestamp + ".txt";
    QFile file(promptFile);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);
        out << "=== AI PROMPT LOG ===\n";
        out << "Timestamp: " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
        out << "Provider: " << provider << "\n";
        out << "\n=== SYSTEM PROMPT ===\n\n";
        out << systemPrompt << "\n";
        out << "\n=== USER PROMPT ===\n\n";
        out << userPrompt << "\n";
        file.close();
    } else {
        DECENZA_SUBSYS_VALUE_STREAM(operation ? operation->owner() : QStringLiteral(DECENZA_LOG_MARKER_AI), "Files", qWarning) << (operation ? operation->fields() : QString()) << "Failed to write prompt log:" << file.errorString();
    }

    QString historyFile = path + "/conversation_history.txt";
    QFile history(historyFile);
    if (history.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream out(&history);
        out << "\n" << QString("=").repeated(80) << "\n";
        out << "PROMPT - " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
        out << "Provider: " << provider << "\n";
        out << QString("-").repeated(40) << "\n";
        out << userPrompt << "\n";
        history.close();
    } else {
        DECENZA_SUBSYS_VALUE_STREAM(operation ? operation->owner() : QStringLiteral(DECENZA_LOG_MARKER_AI), "Files", qWarning) << (operation ? operation->fields() : QString()) << "Failed to append to conversation history:" << history.errorString();
    }
}

void AIManager::logResponse(const QString& provider, const QString& response, bool success,
                            const AIOperationLog::Ptr& operation)
{
    QString path = logPath();
    QString timestamp = QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss");

    QString responseFile = path + "/response_" + timestamp + ".txt";
    QFile file(responseFile);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&file);
        out << "=== AI RESPONSE LOG ===\n";
        out << "Timestamp: " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
        out << "Provider: " << provider << "\n";
        out << "Success: " << (success ? "Yes" : "No") << "\n";
        out << "\n=== RESPONSE ===\n\n";
        out << response << "\n";
        file.close();
    } else {
        DECENZA_SUBSYS_VALUE_STREAM(operation ? operation->owner() : QStringLiteral(DECENZA_LOG_MARKER_AI), "Files", qWarning) << (operation ? operation->fields() : QString()) << "Failed to write response log:" << file.errorString();
    }

    QString qaFile = path + "/qa_" + timestamp + ".txt";
    QFile qa(qaFile);
    if (qa.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream out(&qa);
        out << "=== AI Q&A LOG ===\n";
        out << "Timestamp: " << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
        out << "Provider: " << provider << "\n";
        out << "Success: " << (success ? "Yes" : "No") << "\n";
        out << "\n" << QString("=").repeated(60) << "\n";
        out << "SYSTEM PROMPT\n";
        out << QString("=").repeated(60) << "\n\n";
        out << m_lastSystemPrompt << "\n";
        out << "\n" << QString("=").repeated(60) << "\n";
        out << "USER PROMPT\n";
        out << QString("=").repeated(60) << "\n\n";
        out << m_lastUserPrompt << "\n";
        out << "\n" << QString("=").repeated(60) << "\n";
        out << "AI RESPONSE\n";
        out << QString("=").repeated(60) << "\n\n";
        out << response << "\n";
        qa.close();
    } else {
        DECENZA_SUBSYS_VALUE_STREAM(operation ? operation->owner() : QStringLiteral(DECENZA_LOG_MARKER_AI), "Files", qWarning) << (operation ? operation->fields() : QString()) << "Failed to write Q&A log:" << qa.errorString();
    }

    QString historyFile = path + "/conversation_history.txt";
    QFile history(historyFile);
    if (history.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream out(&history);
        out << QString("-").repeated(40) << "\n";
        out << "RESPONSE - " << (success ? "SUCCESS" : "FAILED") << "\n";
        out << QString("-").repeated(40) << "\n";
        out << response << "\n";
        history.close();
    } else {
        DECENZA_SUBSYS_VALUE_STREAM(operation ? operation->owner() : QStringLiteral(DECENZA_LOG_MARKER_AI), "Files", qWarning) << (operation ? operation->fields() : QString()) << "Failed to append to conversation history:" << history.errorString();
    }
}
