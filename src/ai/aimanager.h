#pragma once
#include "operationlog.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QJsonArray>
#include <QJsonObject>
#include <QVariantMap>
#include <QVariantList>
#include <QHash>
#include <QPair>
#include <QPointer>
#include <memory>
#include <optional>

#include "../history/shotprojection.h"
#include "../history/shothistory_types.h"
#include "dialing_blocks.h"

#include <QtQmlIntegration/qqmlintegration.h>
class QNetworkAccessManager;
class AIProvider;
class AIConversation;
class ShotSummarizer;
class ShotDataModel;
class Profile;
class Settings;
class ShotHistoryStorage;
class TranslationManager;
class ProfileManager;

class AIManager : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("AIManager is created in C++ and reached via MainController")

    Q_PROPERTY(QString selectedProvider READ selectedProvider WRITE setSelectedProvider NOTIFY providerChanged)
    Q_PROPERTY(QStringList availableProviders READ availableProviders CONSTANT)
    Q_PROPERTY(bool isConfigured READ isConfigured NOTIFY configurationChanged)
    Q_PROPERTY(bool isAnalyzing READ isAnalyzing NOTIFY analyzingChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY errorOccurred)
    Q_PROPERTY(QString lastTestResult READ lastTestResult NOTIFY testResultChanged)
    Q_PROPERTY(bool lastTestSuccess READ lastTestSuccess NOTIFY testResultChanged)
    Q_PROPERTY(QStringList ollamaModels READ ollamaModels NOTIFY ollamaModelsChanged)
    Q_PROPERTY(QString currentModelName READ currentModelName NOTIFY providerChanged)
    Q_PROPERTY(bool currentProviderSupportsWebSearch READ currentProviderSupportsWebSearch NOTIFY providerChanged)
    // Provider-card text for QML. Properties, not the methods they wrap, so a binding
    // re-evaluates when the selected model or the language changes.
    Q_PROPERTY(QVariantMap modelDisplayNames READ modelDisplayNames NOTIFY modelSummaryChanged)
    Q_PROPERTY(QString selectedCostHint READ selectedCostHint NOTIFY modelSummaryChanged)
    Q_PROPERTY(AIConversation* conversation READ conversation CONSTANT)
    Q_PROPERTY(bool hasAnyConversation READ hasAnyConversation NOTIFY conversationIndexChanged)

public:
    explicit AIManager(QNetworkAccessManager* networkManager, Settings* settings, QObject* parent = nullptr);
    ~AIManager();

    static constexpr int MAX_CONVERSATIONS = 5;

    struct ConversationEntry {
        QString key;
        QString beanBrand;
        QString beanType;
        QString profileName;
        // Snapshot, not a live reference: two threads for one bean differ only
        // by equipment, so without this they are indistinguishable in lists.
        QString equipmentLabel;
        qint64 equipmentId = 0;
        qint64 timestamp = 0;

        // The one display join; every surface naming a conversation calls this.
        QString label() const;

        QJsonObject toJson() const;
        static ConversationEntry fromJson(const QJsonObject& obj);
    };

    // Properties
    QString selectedProvider() const;
    void setSelectedProvider(const QString& provider);
    QStringList availableProviders() const;
    bool isConfigured() const;
    bool currentProviderSupportsWebSearch() const;
    bool isAnalyzing() const { return m_analyzing; }
    QString lastError() const { return m_lastError; }
    QString lastTestResult() const { return m_lastTestResult; }
    bool lastTestSuccess() const { return m_lastTestSuccess; }
    QStringList ollamaModels() const { return m_ollamaModels; }
    QString currentModelName() const;
    bool tasteIntakeOnAsk() const;
    QString modelDisplayName(const QString& providerId) const;
    QVariantMap modelDisplayNames() const;  // providerId -> modelDisplayName()
    QString selectedCostHint() const { return costHint(selectedProvider()); }
    // { "id", "name" } maps in UI order (first = recommended default). Empty when
    // the provider has a single fixed model.
    Q_INVOKABLE QVariantList availableModels(const QString& providerId) const;
    // Empty when the provider has no hint.
    Q_INVOKABLE QString modelHint(const QString& providerId) const;
    // Translation key for modelHint(). Bump its version when a hint is reworded:
    // TranslationManager keeps the old translation under an unchanged key.
    Q_INVOKABLE QString modelHintKey(const QString& providerId) const
    {
        if (providerId == QLatin1String("openai"))
            return QStringLiteral("settings.ai.modelHint.v6.openai");
        return QStringLiteral("settings.ai.modelHint.v4.") + providerId;
    }
    // Empty modelId prices the current selection; re-read it when the selection
    // changes, since a catalog spans 10x. Empty when the provider has no catalog.
    QString costHint(const QString& providerId, const QString& modelId = QString()) const;
    AIConversation* conversation() const { return m_conversation; }
    bool hasAnyConversation() const { return !m_conversationIndex.isEmpty(); }
    QList<ConversationEntry> conversationIndex() const { return m_conversationIndex; }

    // Returns a default entry when the key has no index record — legacy or
    // MCP-written conversations are valid without one.
    ConversationEntry conversationEntry(const QString& key) const;

    // Conversation routing
    // Takes the shot, not its fields, so the MCP tools and the in-app overlay —
    // which SHARE one conversation — derive the same key. QVariant as for
    // isMistakeShot below.
    QString switchConversationFor(AIConversation* conversation, const QVariant& shotData);
    Q_INVOKABLE void loadMostRecentConversation();
    void clearConversationFor(AIConversation* conversation);
    // QVariant, not const ShotProjection&, so QML can pass the plain-JS edit
    // clone from PostShotReviewPage.clonePersistedShot, which cannot bind to a
    // ShotProjection parameter (#1298). Coerced via coerceShot() in the .cpp.
    Q_INVOKABLE bool isMistakeShot(const QVariant& shotData) const;
    Q_INVOKABLE bool isSupportedBeverageType(const QString& beverageType) const;
    // The one place a conversation key is derived. Identity includes the
    // equipment package: a saved thread replays its turns, so a thread must
    // describe one equipment set for its whole life.
    static QString conversationKey(const ShotProjection& shot);

    // An object so `ai_advisor` action=invoke's bg-thread closure can append the
    // dialing-context blocks before serializing. Empty when summarization fails.
    QJsonObject buildUserPromptObjectForShot(const ShotProjection& shotData);
    QJsonObject buildDialingContextForShot(const ShotProjection& shotData) const;

    // The `nextShotSetup` field, for a shot's payload and for a follow-up without one. Main thread
    // only; empty when another setup than the one loaded is asked about.
    QJsonObject nextShotSetup(const QString& conversationKey, qint64 recipeId) const;

    // Identical to the `shotAnalysis` field of buildUserPromptObjectForShot().
    // QVariant as for isMistakeShot.
    Q_INVOKABLE QString buildShotAnalysisProseForShot(const QVariant& shotData);

    // Main thread only: `sawPrediction` touches `Settings::calibration()` and
    // `ProfileManager`, so cannot come from the DB pass. Empty blocks get no key.
    // Takes the struct, not one argument per block, so a block added to
    // AdvisorContextBlocks reaches both surfaces by construction.
    void enrichUserPromptObject(QJsonObject& payload,
                                const ShotProjection& shotData,
                                const DialingBlocks::AdvisorContextBlocks& blocks) const;

    void setShotHistoryStorage(ShotHistoryStorage* storage);
    // True while a metadata write THIS class started is awaiting its outcome.
    // main.qml uses it to suppress ShotHistoryStorage's generic "please try
    // again" toast, emitted just before shotMetadataCaptureFailed, which a
    // screen reader would otherwise announce in full. Retrying cannot help when
    // the shot does not exist.
    // Approximate: errorOccurred carries no shot id, so another subsystem's
    // failure while one of ours is in flight is suppressed too. The window is
    // one queued block wide.
    Q_INVOKABLE bool hasPendingShotMetadataWrite() const { return !m_pendingMetadataWrites.isEmpty(); }

    // Null until wired (and in tests that never wire it) — callers must check.
    ShotHistoryStorage* shotHistoryStorage() const { return m_shotHistory; }

    // Forwards to every owned provider and the conversation. Wired in main.cpp
    // after MainController::setAiManager, since MainController's own
    // setTranslationManager runs before the AIManager is attached.
    void setTranslationManager(TranslationManager* tm);
    TranslationManager* translationManager() const { return m_translationManager; }
    // Optional: the SAW prediction block is omitted when null.
    void setProfileManager(ProfileManager* profileManager) { m_profileManager = profileManager; }
    // `contextShotId` is the shot to BUILD the context for — the worker loads it whole.
    void requestRecentShotContext(AIConversation* conversation, const QVariant& shotData,
                                  qint64 contextShotId);
    QString buildConversationUserPromptFor(AIConversation* conversation,
                                            const QVariant& shotData,
                                            const QString& question,
                                            const QString& shotLabel);

    // Provider testing
    Q_INVOKABLE void testConnection();

    Q_INVOKABLE void analyze(const QString& systemPrompt, const QString& userPrompt, qint64 shotId = 0,
                             const QString& operationId = {});

    // Completes via bagDetailsExtracted / -Failed so the advisor's
    // recommendationReceived listeners never see extraction JSON. requestToken
    // (the page URL) is echoed on both so the caller can discard a stale result.
    // Guard failures use stable codes ("busy", "notConfigured", "unreadable")
    // the QML layer translates; provider errors pass through as text.
    // `kind` is "coffee" (default) or "tea"; tea adds teaType/garden/cultivar/
    // flush plus brewTempC (Celsius), leafGramsPer100Ml (normalized from
    // per-cup wordings) and steepTime (add-bag-detail-editing,
    // add-recipe-wizard-tea).
    Q_INVOKABLE void extractCoffeeBagDetails(const QString& requestToken, const QString& pageText,
                                             const QString& kind = QStringLiteral("coffee"),
                                             const QString& operationId = QString());
    // Stage-2 fallback when the local fetch got nothing (a JS-rendered shop):
    // the provider fetches the URL with its server-side tool (Anthropic
    // web_fetch, OpenAI Responses web_search, Gemini url_context;
    // Ollama/OpenRouter report "urlFetchUnsupported"). Same signals and JSON as
    // stage 1, plus imageUrl (SPA pages have no og:image). Gate calls on
    // supportsUrlExtraction().
    void extractBagPhotos(const QString& token, const QList<QByteArray>& jpeg, const QString& kind);
    QVariantMap bagScanQuote() const;
    Q_INVOKABLE bool supportsUrlExtraction() const;
    Q_INVOKABLE void extractCoffeeBagDetailsFromUrl(const QString& requestToken, const QString& url,
                                                    const QString& kind = QStringLiteral("coffee"),
                                                    const QString& operationId = QString());
    // Tolerates markdown fences; string arrays are joined ", "; objects are
    // skipped; values are capped at 500 chars. ok=false when nothing parses OR the object had
    // content but no usable whitelisted values — distinct from an honest empty
    // object ("the page states nothing"). Static + public for tests.
    static QVariantMap parseBagExtraction(const QString& response, bool* ok = nullptr, const QString& labelKind = {},
                                          bool* reportedError = nullptr);

    // Diagnostic abandonment only; never cancels or reschedules provider work.
    Q_INVOKABLE void abandonDiagnosticOperation(const QString& id);
    // Last rung of the photo/details ladder: ask the SELECTED provider (never
    // a substitute) to find a product page with its own web tool. Completes via
    // productPageFound / -Failed. The result is a suggestion the caller must
    // confirm before storing (bag-detail-editing spec).
    Q_INVOKABLE QString findProductPage(const QString& requestToken, const QString& roaster,
                                     const QString& coffee, const QString& kind, qint64 bagId = 0,
                                     const QString& roastDate = {});
    // Whether the SELECTED provider can search the web. Distinct from
    // supportsUrlExtraction(), which fetches a URL already known.
    Q_INVOKABLE bool supportsProductPageSearch() const;
    // Logs which condition declined the AUTOMATIC search, so a submitted log
    // answers "did the app try?".
    Q_INVOKABLE void logProductPageSearchDeclined(const QString& reason) const;
    // The URL out of that reply's JSON, or empty when the model found none or
    // answered with something that is not an https URL. Static + public for tests.
    static QString parseProductPageUrl(const QString& response, bool* empty = nullptr);

    // SELECTED provider only, never a substitute. Scoped by prompt to
    // productUrl's host + decentespresso.com. The advice is SHOWN, never parsed
    // into numbers or applied.
    Q_INVOKABLE QString researchBean(const QString& requestToken, const QString& roaster,
                                     const QString& coffee, const QString& productUrl);
    // Static + public so a test can assert the scoping without a provider.
    // Empty productUrl → no site: hints.
    static QString beanResearchUserPrompt(const QString& roaster, const QString& coffee,
                                          const QString& productUrl);

    void analyzeConversation(AIConversation* owner, const QString& systemPrompt,
                            const QJsonArray& messages, qint64 shotId = 0);

    // Parse the trailing fenced ```json block (the `nextShot` object the
    // shot-analysis prompt asks for) from an assistant message; std::nullopt
    // when absent or unparseable. Only a block whose closing ``` is the last
    // non-whitespace content qualifies. Static so callers without an AIManager
    // (tests, ai_advisor action=invoke before the provider hop) can use it.
    static std::optional<QJsonObject> parseStructuredNext(const QString& assistantMessage);

    // Strip Decenza-internal per-turn keys (shotId, structuredNext), leaving
    // only {role, content}: the Anthropic Messages API 400s on unknown
    // per-message fields. Static so tests can assert it directly.
    static QJsonArray sanitizeApiMessages(const QJsonArray& messages);

    // A numeric score + remaining notes from the user's reply to "how did this
    // taste?" (#1055 Layer 1), persisted to enjoyment0to100 and espressoNotes.
    struct UserRatingReply {
        int score = 0;     // 1-100
        QString notes;     // remaining text after the score token, trimmed
    };

    // A number in [1, 100] is a score only as the reply's first token or with a
    // `/100`, `out of 100` or `%` suffix ("I dosed 18 grams" is no rating).
    // Decimals round; the first qualifying match wins.
    static std::optional<UserRatingReply> parseUserRatingReply(const QString& reply);

    // #1055 Layer 1: only when the prior assistant message asked about taste
    // and the reply has a score. shotId 0 is a legacy conversation or a
    // free-form follow-up. Called before the follow-up request is dispatched.
    void maybePersistRatingFromReply(const QString& userReply,
                                     const QString& priorAssistantMessage,
                                     qint64 shotId);

    // A bean-metadata correction pulled from the user's reply (capability
    // shot-metadata-capture), e.g. "the coffee is dark" when roastLevel was
    // saved as "Medium-Dark". Sparse: only explicitly corrected fields are set.
    struct BeanCorrection {
        std::optional<QString> roastLevel;  // canonical: Light/Medium-Light/Medium/Medium-Dark/Dark
        std::optional<QString> beanBrand;
        std::optional<QString> roastDate;   // ISO yyyy-MM-dd
        bool isEmpty() const {
            return !roastLevel && !beanBrand && !roastDate;
        }
    };

    // Compound phrases like "dark chocolate notes" yield no roastLevel: a
    // context word ("the coffee/bean/roast is X", "actually X") must bind the
    // adjective to roast level.
    static std::optional<BeanCorrection> parseBeanCorrectionsFromReply(const QString& reply);

    // Persist a BeanCorrection to the anchored shot. ShotHistoryStorage
    // re-points that shot to the row "Finding a bag for a bean" returns
    // (bean-values), which may add a finished bag or a values row but changes
    // no existing bag's current values and no other shot. Skipped when the
    // reply has no explicit corrective phrasing AND the prior assistant message
    // did not ask about beans (keeps false positives low).
    void maybePersistBeanCorrectionFromReply(const QString& userReply,
                                              const QString& priorAssistantMessage,
                                              qint64 shotId);

    // Ollama-specific
    Q_INVOKABLE void refreshOllamaModels();

signals:
    void providerChanged();
    void configurationChanged();
    void modelSummaryChanged();
    void analyzingChanged();
    void recommendationReceived(const QString& recommendation);
    void errorOccurred(const QString& error);
    void bagDetailsExtracted(const QString& requestToken, const QVariantMap& fields);
    void bagDetailsExtractionFailed(const QString& requestToken, const QString& error);

    // findProductPage outcome. `url` is a SUGGESTION, not a link: it is probed
    // and confirmed by the user before anything stores it.
    void productPageFound(const QString& requestToken, const QString& url, const QVariantMap& fields);
    void productPageSearchFailed(const QString& requestToken, const QString& error);
    // researchBean outcome. A dedicated pair so recommendationReceived
    // listeners never see it.
    void beanResearchReady(const QString& requestToken, const QString& advice);
    void beanResearchFailed(const QString& requestToken, const QString& error);
    // A metadata write capturing something the user told the advisor landed on
    // a shot id that does not exist, so the value was discarded. What to DO
    // about it is deliberately not decided here.
    void shotMetadataCaptureFailed(qint64 shotId);
    void testResultChanged();
    void ollamaModelsChanged();
    void conversationIndexChanged();
    void conversationContextReady(AIConversation* conversation);

private slots:
    void onAnalysisComplete(const QString& response);
    void onAnalysisFailed(const QString& error);
    void onTestResult(bool success, const QString& message);
    void onOllamaModelsRefreshed(const QStringList& models);
    void onSettingsChanged();

private:
    void createProviders();
    void applyProviderSettings();
    QString savedModelFor(const AIProvider* provider);
    // Falls back to the English source when no TranslationManager is set.
    QString tr_(const char* key, const char* fallback) const;
    AIProvider* providerById(const QString& providerId) const;
    AIProvider* currentProvider() const;

    // Logging
    AIOperationLog::Ptr requestDiagnostic(const QString& operationId, const QString& kind,
                                         bool bag, qint64 shotId = 0);
    void dispatchDiagnostic(const AIOperationLog::Ptr& operation, AIProvider* provider,
                            const QString& stage, const QString& model = {});
    AIOperationLog::Ptr m_logOperation;
    QString logPath() const;
    void logPrompt(const QString& provider, const QString& systemPrompt, const QString& userPrompt);
    void logResponse(const QString& provider, const QString& response, bool success,
                     const AIOperationLog::Ptr& operation = {});

    Settings* m_settings = nullptr;
    QNetworkAccessManager* m_networkManager = nullptr;
    std::unique_ptr<ShotSummarizer> m_summarizer;
    ShotHistoryStorage* m_shotHistory = nullptr;
    // Shot ids this class has a metadata write in flight for, REFCOUNTED: one
    // reply can drive two writes for the same shot, and shotMetadataUpdated
    // carries every subsystem's writes. See setShotHistoryStorage.
    QHash<qint64, int> m_pendingMetadataWrites;
    ProfileManager* m_profileManager = nullptr;

    // Providers
    std::unique_ptr<AIProvider> m_openaiProvider;
    std::unique_ptr<AIProvider> m_anthropicProvider;
    std::unique_ptr<AIProvider> m_geminiProvider;
    std::unique_ptr<AIProvider> m_openrouterProvider;
    std::unique_ptr<AIProvider> m_ollamaProvider;

    // State
    bool m_analyzing = false;
    QString m_lastError;
    QString m_lastTestResult;
    bool m_lastTestSuccess = false;
    QStringList m_ollamaModels;

    // Paired with the response in logResponse.
    QString m_lastSystemPrompt;
    QString m_lastUserPrompt;

    // Discards stale requestRecentShotContext results.
    int m_contextSerial = 0;

public:
    void reloadConversations() { loadConversationIndex(); emit conversationIndexChanged(); }
    // Makes a saved conversation the most recent one, adding it to the index if it is new.
    void listConversation(const QString& key);
private:
    void loadConversationIndex();
    void saveConversationIndex();
    bool touchConversationEntry(const QString& key);  // false if the key is not indexed
    void evictOldestConversation();

    // Main thread, after `requestRecentShotContext`'s DB work resolves.
    void emitRecentShotContext(AIConversation* conversation,
                               const DialingBlocks::AdvisorContextBlocks& blocks,
                               qint64 contextShotId, int serial);

    // The last resolved blocks and the shot they belong to. Guarded by the id:
    // the request is asynchronous and the user can open another shot meanwhile.
    struct ConversationContext {
        DialingBlocks::AdvisorContextBlocks blocks;
        qint64 shotId = 0;
        int serial = 0;
    };
    QHash<AIConversation*, ConversationContext> m_conversationContexts;

    AIConversation* m_conversation = nullptr;
    QPointer<AIConversation> m_conversationRequestOwner;
    TranslationManager* m_translationManager = nullptr;
    QList<ConversationEntry> m_conversationIndex;
    // By key. A conversation is indexed only once it has an answer, so that one opened and left
    // is not what Continue Chat opens and does not evict another.
    QHash<QString, ConversationEntry> m_openedConversations;
    bool m_isConversationRequest = false;
    void extractBag(const QString& requestToken, const QString& pageText, const QString& kind,
                    const QString& operationId, const QList<QByteArray>& jpeg);
    QString m_labelKind;  // Empty for page extraction.
    bool m_isBagExtractionRequest = false;
    QString m_bagExtractionToken;
    bool m_isProductPageSearch = false;
    bool m_searchCoffee = false;
    QString m_productPageToken;
    bool m_isBeanResearch = false;
    QString m_beanResearchToken;

#ifdef DECENZA_TESTING
    friend class tst_AIManager;
#endif
};
