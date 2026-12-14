#pragma once

#include <QObject>
#include <QByteArray>
#include <QJSValue>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QJsonObject>
#include <QMap>
#include <QVariantMap>
#include <QPointer>
#include <QSet>
#include <QStringList>

class QQmlEngine;
class QThread;
class Settings;

class TranslationManager : public QObject {
    Q_OBJECT

    // Registered as a QML singleton at compile time by TranslationManagerForeign
    // (core/contextsingletons_qml.h), so qmllint, qmlcachegen and the language server resolve
    // its 3,668 QML references; a runtime qmlRegisterSingletonInstance() is invisible to all three.

    // Current language settings
    Q_PROPERTY(QString currentLanguage READ currentLanguage WRITE setCurrentLanguage NOTIFY currentLanguageChanged)
    Q_PROPERTY(bool editModeEnabled READ editModeEnabled WRITE setEditModeEnabled NOTIFY editModeEnabledChanged)

    // Translation status
    Q_PROPERTY(int untranslatedCount READ untranslatedCount NOTIFY untranslatedCountChanged)
    Q_PROPERTY(int totalStringCount READ totalStringCount NOTIFY totalStringCountChanged)
    Q_PROPERTY(QStringList availableLanguages READ availableLanguages NOTIFY availableLanguagesChanged)

    // Network status
    Q_PROPERTY(bool downloading READ isDownloading NOTIFY downloadingChanged)
    Q_PROPERTY(bool uploading READ isUploading NOTIFY uploadingChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

    // String scanning status
    Q_PROPERTY(bool scanning READ isScanning NOTIFY scanningChanged)
    Q_PROPERTY(int scanProgress READ scanProgress NOTIFY scanProgressChanged)
    Q_PROPERTY(int scanTotal READ scanTotal NOTIFY scanProgressChanged)

    // AI translation status
    Q_PROPERTY(bool autoTranslating READ isAutoTranslating NOTIFY autoTranslatingChanged)
    Q_PROPERTY(int autoTranslateProgress READ autoTranslateProgress NOTIFY autoTranslateProgressChanged)
    Q_PROPERTY(int autoTranslateTotal READ autoTranslateTotal NOTIFY autoTranslateProgressChanged)
    Q_PROPERTY(QString lastTranslatedText READ lastTranslatedText NOTIFY lastTranslatedTextChanged)

    Q_PROPERTY(int translationVersion READ translationVersion NOTIFY translationsChanged)

    // A PROPERTY holding a callable, not a Q_INVOKABLE: a binding calling an invokable records no
    // dependency, so the 3,248 bare `TranslationManager.translate(...)` call sites in qml/ would
    // freeze on the language active at construction. tests/tst_translationreactivity.cpp has a
    // negative control showing the invokable form does not update.
    Q_PROPERTY(QJSValue translate READ translateFn NOTIFY translationsChanged)

public:
    explicit TranslationManager(QNetworkAccessManager* networkManager, Settings* settings, QObject* parent = nullptr);
    ~TranslationManager() override;

    QString currentLanguage() const;
    void setCurrentLanguage(const QString& lang);
    bool editModeEnabled() const;
    void setEditModeEnabled(bool enabled);
    int untranslatedCount() const;
    int totalStringCount() const;
    QStringList availableLanguages() const;
    bool isDownloading() const;
    bool isUploading() const;
    QString lastError() const;
    bool isScanning() const;
    int scanProgress() const;
    int scanTotal() const;
    int translationVersion() const { return m_translationVersion; }
    quint64 catalogRevision() const { return m_catalogRevision; }
    QJsonObject exportTranslationCatalog(QString* error = nullptr) const;
    bool isAutoTranslating() const { return m_autoTranslating; }
    int autoTranslateProgress() const { return m_autoTranslateProgress; }
    int autoTranslateTotal() const { return m_autoTranslateTotal; }
    QString lastTranslatedText() const { return m_lastTranslatedText; }

    // Auto-registers the key. QML reaches it through `translate`.
    Q_INVOKABLE QString translateString(const QString& key, const QString& fallback);
    Q_INVOKABLE bool hasTranslation(const QString& key) const;

    // Call once, after the QML engine exists and before QML loads. The engine does not construct
    // this object (TranslationManagerForeign::create() in core/contextsingletons_qml.h), so
    // qmlEngine(this) is null, and `translate` needs an engine to build its callable.
    // A different second engine qFatal()s: bindings already hold a callable from the first and
    // there is no migration path. create() calls it only when nothing is bound yet and declines
    // the singleton to a second engine. Do not add an unconditional call.
    void setJsEngine(QJSEngine* engine);

    // Lets create() decline a second engine rather than call setJsEngine() speculatively.
    QJSEngine* boundJsEngine() const { return m_jsEngine; }

    QJSValue translateFn();

    // Language management
    Q_INVOKABLE bool addLanguage(const QString& langCode, const QString& displayName, const QString& nativeName = QString());
    Q_INVOKABLE bool deleteLanguage(const QString& langCode);
    Q_INVOKABLE QString getLanguageDisplayName(const QString& langCode) const;
    Q_INVOKABLE QString getLanguageNativeName(const QString& langCode) const;

    // --- String registry ---
    // Strings register when translate() runs, so unvisited screens are missing until
    // scanAllStrings() parses the QML; AI translation and upload need the full set. Patterns:
    //   1. translate("key", "fallback")
    //   2. translationKey: "..." + translationFallback: "..." (ActionButton)
    //   3. key: "..." + fallback: "..." (Tr)

    // Deliberately a SUBSET of QML's escapes: anything else is left byte-for-byte (the engine
    // would also decode \b \f \v \0 \xNN \u{...} and map \q -> q), so it can only fail to decode,
    // never invent a character. Scanner and runtime both write the registry and must agree:
    // fallbacks use \uXXXX (GraphLegend's superscript two, a degree sign), and a stored literal
    // backslash-u would make each see the other's value as a rewrite forever.
    static QString unescapeQmlLiteral(const QString& literal);

    Q_INVOKABLE void registerString(const QString& key, const QString& fallback);

    // Asynchronous: parses on a worker, writes the registry on the main thread, then emits
    // scanFinished().
    //
    // A synchronous scan pumping processEvents() per file crashed the app (#1692, SIGABRT). It is
    // started from SettingsLanguageTab's Component.onCompleted, incubated synchronously
    // (SettingsPage.qml: `asynchronous: false` on the tab Loaders) while SettingsPage's
    // TabBar.onCurrentIndexChanged handler is on the stack. The stack shows sendPostedEvents ->
    // QObject::event -> ~QQmlElement<QQuickPage>: the outgoing page died inside the pump
    // (DeferredDelete at qobject.cpp:1476-1477), and Qt aborts on destroy-during-handler
    // (qtdeclarative/src/qml/qml/qqmldata.cpp:415-441).
    //
    // NOT established: which posted event did it. A bare processEvents() normally withholds a
    // DeferredDelete (qcoreapplication.cpp:1862-1880; levels recorded at qobject.cpp:2549-2572),
    // so either one of those exceptions held or another queued event deleted synchronously.
    // Either way, a nested pump under a QML signal handler aborts. Do not reintroduce one.
    Q_INVOKABLE void scanAllStrings();

    struct ScannedString {
        QString key;
        QString fallback;
    };

    // Pure text → pairs, in SCAN order: all of pattern 1, then 2, then 3, each positional within
    // itself. Not file order — do not "fix" it to positional, because that changes which fallback
    // wins for a key used twice. Static and state-free so it can run on the scan's worker thread.
    static QList<ScannedString> parseTranslatableStrings(const QString& qmlSource);

    // Public + static so tst_aiproviders can assert these stay equal to each provider's first
    // catalog entry in aiprovider.cpp.
    static QString fallbackTranslationModel(const QString& providerId);

    // --- Community translation sharing ---

    // Keeps local translations the download lacks and never overwrites a user override. Both the
    // launch-time check and the Update button go through it.
    // False if it REFUSED: the local file failed to load, so merging into the empty map would
    // replace the user's translations with the server's. Callers must not report success.
    [[nodiscard]] bool mergeLanguageUpdate(const QJsonObject& newTranslations);

    Q_INVOKABLE void downloadLanguageList();
    Q_INVOKABLE void downloadLanguage(const QString& langCode);
    struct FileSnapshot {
        QString currentLanguage;
        quint64 revision = 0;
        QString directory;
        QMap<QString, QString> registry;
        QMap<QString, QString> translations;
        QSet<QString> aiGenerated;
        QSet<QString> userOverrides;
        QVariantMap metadata;
        bool loadFailed = false;
    };
    struct PreparedImport {
        QString baseLanguage;
        quint64 baseRevision = 0;
        QString language;
        QString destination;
        QByteArray payload;
        QMap<QString, QString> translations;
        QSet<QString> aiGenerated;
        QVariantMap metadata;
        QString reason;
        int importedEntries = 0;
        int untranslatedCount = 0;
        int uniqueStringCount = 0;
        int uniqueUntranslatedCount = 0;
    };
    FileSnapshot captureFileSnapshot() const;
    static PreparedImport prepareTranslationImport(const FileSnapshot& snapshot,
        const QString& filePath, const QString& expectedLanguage = {}, bool replace = false);
    QVariantMap commitTranslationImport(const PreparedImport& prepared);
    bool applyTransferredOverrides(const QStringList& keys, bool replace = false);
    static QString writeTranslationExport(const FileSnapshot& snapshot, const QString& filePath);
    static void addLanguageToBackup(QJsonObject& backup, const FileSnapshot& snapshot);
    static bool readBackupOverrides(const QJsonObject& language, const QJsonValue& value, QStringList* keys);
    static bool isValidLanguageCode(const QString& code);
    Q_INVOKABLE bool exportTranslation(const QString& filePath);
    Q_INVOKABLE QVariantMap importTranslation(const QString& filePath,
                                              const QString& expectedLanguage = QString());
    Q_INVOKABLE void submitTranslation();

    // Utility
    QVariantList getGroupedStringsPage(int offset, int limit) const;
    int groupedStringCount() const;
    Q_INVOKABLE QStringList getKeysForFallback(const QString& fallback) const;
    Q_INVOKABLE bool setGroupTranslation(const QString& fallback, const QString& translation);
    Q_INVOKABLE bool isRtlLanguage(const QString& langCode) const;
    Q_INVOKABLE bool isRemoteLanguage(const QString& langCode) const;  // Downloadable, not yet downloaded
    bool communityLanguageAvailable(const QString& langCode) const;
    bool needsCommunityDownload(const QString& langCode) const;
    Q_INVOKABLE int getTranslationPercent(const QString& langCode) const;
    Q_INVOKABLE int uniqueStringCount() const;  // Unique fallback texts
    Q_INVOKABLE int uniqueUntranslatedCount() const;  // Unique untranslated fallback texts

    // AI auto-translation
    Q_INVOKABLE void autoTranslate();
    void retranslateAll();
    Q_INVOKABLE void cancelAutoTranslate();
    Q_INVOKABLE bool canAutoTranslate() const;

    // Developer tool; selected provider only.
    Q_INVOKABLE void translateAndUploadAllLanguages();
    bool isBatchTranslateUploadActive() const { return m_batchProcessing || m_batchAwaitingScan; }

    // AI translation tracking
    Q_INVOKABLE bool isAiGenerated(const QString& key) const;  // Unmodified AI output
    Q_INVOKABLE bool copyAiToFinal(const QString& fallback);  // For every key with this fallback
    Q_INVOKABLE bool clearAiTranslation(const QString& fallback);
    Q_INVOKABLE bool clearAllAiTranslations();  // Current language only

    // Startup check
    void checkForLanguageUpdate();

signals:
    void currentLanguageChanged();
    void editModeEnabledChanged();
    void untranslatedCountChanged();
    void totalStringCountChanged();
    void availableLanguagesChanged();
    void downloadingChanged();
    void uploadingChanged();
    void lastErrorChanged();
    void translationSubmitted(bool success, const QString& message);
    void scanningChanged();
    void scanProgressChanged();
    void scanFinished(int stringsFound);

    void translationsChanged();
    void catalogRevisionChanged();
    void languageDownloaded(const QString& langCode, bool success, const QString& error);
    void languageListDownloaded(bool success);

    void autoTranslatingChanged();
    void autoTranslateProgressChanged();
    void autoTranslateFinished(bool success, const QString& message);
    void lastTranslatedTextChanged();
    void batchTranslateUploadFinished(bool success, const QString& message);

private slots:
    void onLanguageListFetched(QNetworkReply* reply);
    void onLanguageFileFetched(QNetworkReply* reply);
    void onAutoTranslateBatchReply(QNetworkReply* reply, const QVariantList& batch);
    void onUploadUrlReceived(QNetworkReply* reply);
    void onTranslationUploaded(QNetworkReply* reply);

private:
    void advanceCatalogRevision();

    void loadTranslations();
    // Seven bugs on one branch were a refused save whose caller reported success, hence
    // [[nodiscard]] below. A deliberate discard is `(void)call();` with a reason (in practice:
    // the data is rewritten next launch, and the helper has already warned and set lastError).
    //
    // Atomic. False if it refused (the local file failed to load, so the map is empty by failure)
    // or the write failed.
    [[nodiscard]] bool writeJsonFile(const QString& path, const QJsonDocument& doc, const QString& what);

    [[nodiscard]] bool saveTranslations();
    void loadLanguageMetadata();
    [[nodiscard]] bool saveLanguageMetadata();
    // Once per launch, as soon as the network is up.
    void scheduleLanguageUpdateCheck();

    void loadStringRegistry();
    [[nodiscard]] bool saveStringRegistry();

    // Records the CURRENT English for a key. The registry is what the AI translator is prompted
    // with and what the upload publishes, so English captured once and never revisited goes out
    // stale (`settings.ai.remoteMcp.setupGuidance` kept arrows QML had dropped).
    // True when the registry changed.
    bool noteSourceString(const QString& key, const QString& fallback);

    // Main-thread tail of scanAllStrings(); the worker never touches m_stringRegistry.
    // `unreadableFiles` make the registry short, and it is what gets translated and published,
    // so they are reported, not swallowed.
    void applyScanResults(const QList<ScannedString>& found, const QSet<QString>& seenInQml,
                          const QStringList& unreadableFiles);

    void propagateTranslationsToAllKeys();
    void recalculateUntranslatedCount();
    QString translationsDir() const;
    QString languageFilePath(const QString& langCode) const;

    // AI translation helpers
    void sendNextAutoTranslateBatch();
    // False when the reply was unusable (empty, or not the JSON object asked for): a FAILED
    // batch, not zero translations. Inside the bulk run a "success" triggers the upload.
    [[nodiscard]] bool parseAutoTranslateResponse(const QByteArray& data, const QVariantList& batch = {});
    void startAutoTranslate(bool retranslate);

    // {1, 2} for "%1 of %2". A translation may reorder them but not lose or invent one.
    static QSet<int> placeholderSet(const QString& text);
    // Empty when `translation` can stand in for `source` (or either is empty). Checked on the AI,
    // download and cached-AI paths, and on upload, which catches an unchecked manual edit
    // (setTranslation). Import checks placeholders only.
    static QString translationDefect(const QString& source, const QString& translation);
    // The language file as saved and uploaded.
    QJsonObject currentLanguageDocument(const QJsonObject& translations) const;
    QString buildTranslationPrompt(const QVariantList& strings) const;
    void loadAiTranslations();
    [[nodiscard]] bool saveAiTranslations();

    // Language update helpers
    void loadUserOverrides();
    [[nodiscard]] bool saveUserOverrides();

    Settings* m_settings;
    QNetworkAccessManager* m_networkManager;

    QJSEngine* m_jsEngine = nullptr;
    QJSValue m_translateFn;
    bool m_warnedNoEngine = false;

    QString m_currentLanguage;
    bool m_editModeEnabled = false;
    bool m_downloading = false;
    bool m_uploading = false;
    bool m_scanning = false;
    int m_scanProgress = 0;
    int m_scanTotal = 0;

    // The bulk translator needs the complete string list, so until a scan has finished it parks
    // itself on scanFinished().
    bool m_scanCompleted = false;
    bool m_batchAwaitingScan = false;

    // The destructor waits on a live worker, so a scan never outlives the object it posts to.
    QPointer<QThread> m_scanThread;
    QString m_lastError;
    QByteArray m_pendingUploadData;

    // The user can switch language mid-upload, so nothing after submit may re-derive this from
    // m_currentLanguage.
    QString m_uploadingLangCode;
    // Refused by translationDefect and left out; the success message says how many.
    int m_uploadWithheld = 0;

    QMap<QString, QString> m_translations;

    // The language file EXISTS but could not be read, so m_translations is empty by failure.
    // mergeLanguageUpdate() refuses then: merging and saving would be a whole-file replace.
    bool m_translationsLoadFailed = false;

    // key -> English fallback
    QMap<QString, QString> m_stringRegistry;

    // Reachability can flap; the launch update runs once.
    bool m_launchUpdateCheckDone = false;

    // {langCode: {displayName, nativeName, isRtl}}
    QMap<QString, QVariantMap> m_languageMetadata;
    QSet<QString> m_communityLanguages;
    bool m_communityCatalogKnown = false;

    // Local + community
    QStringList m_availableLanguages;

    int m_untranslatedCount = 0;
    int m_translationVersion = 0;
    quint64 m_catalogRevision = 1;

    QString m_downloadingLangCode;

    bool m_registryDirty = false;

    // AI auto-translation state
    bool m_autoTranslating = false;
    bool m_autoTranslateCancelled = false;
    bool m_retranslatingAll = false;
    int m_autoTranslateProgress = 0;

    // Any non-zero value makes the run a named failure, which also stops the bulk path from
    // uploading an untranslated file.
    int m_autoTranslateParseFailures = 0;

    // Refused by translationDefect this run.
    int m_autoTranslateRejected = 0;

    // The failure would recur for EVERY remaining language (provider error, cancel, failed save),
    // so a batch stops. A parse failure does not: one prose reply is no reason to abandon the
    // other eleven languages.
    bool m_autoTranslateFatal = false;
    int m_autoTranslateTotal = 0;
    int m_pendingBatchCount = 0;
    int m_translationRunId = 0;   // Identifies stale responses
    QVariantList m_stringsToTranslate;
    QString m_lastTranslatedText;
    static constexpr int AUTO_TRANSLATE_BATCH_SIZE = 25;

    // fallback -> AI translation; per fallback text, not per key
    QMap<QString, QString> m_aiTranslations;

    // Keys whose translation is unmodified AI output
    QSet<QString> m_aiGenerated;

    // Keys the user edited; preserved during language updates
    QSet<QString> m_userOverrides;

    // Batch translate+upload state
    QStringList m_batchLanguageQueue;
    QStringList m_batchProviderQueue;
    QString m_originalProvider;
    QString m_originalLanguage;   // restored when a batch finishes; see translateAndUploadAllLanguages

    // "code: reason", so a run that hits the hourly rate limit on its last languages does not
    // report success for work it did not do.
    QStringList m_batchFailedUploads;
    QString m_batchCurrentProvider;  // Bypasses QSettings cache during batch ops
    bool m_batchProcessing = false;

    // Only for telling the user roughly how long to wait. Mirrors RATE_LIMIT_WINDOW_SECONDS in
    // the shotmap backend.
    static constexpr int RATE_LIMIT_WINDOW_MINUTES = 60;

    // The user's configured model if set, else `fallback`.
    QString translationModelFor(const QString& provider, const QString& fallback) const;

    // For errors that must say which provider failed.
    QString selectedProviderLabel() const;

    // At most one entry: the SELECTED provider. Returning every provider holding a key bills a
    // user with OpenAI selected on Anthropic. A list because callers iterate.
    QStringList getConfiguredProviders() const;
    bool selectedProviderConfigured() const;

    // Separate from the reply slot so a test can drive the whole apply step, not just the merge.
    void applyFetchedLanguage(const QString& langCode, const QJsonObject& root);

    // For a language that is NOT loaded: reached only when the user switches language
    // mid-download. On false it has already warned and emitted languageDownloaded(..., false, reason).
    [[nodiscard]] bool mergeDownloadedLanguageFile(const QString& langCode, const QJsonObject& root);

    // The batch override when active, else the selected provider.
    QString getActiveProvider() const;

    static constexpr const char* TRANSLATION_API_BASE = "https://api.decenza.coffee";
    // Endpoints used:
    //   GET /v1/translations/upload-url?lang=  - returns pre-signed S3 URL for uploads
    //   GET /v1/translations/languages         - returns list of available languages
    //   GET /v1/translations/languages/{code}  - returns translation file for a language

#ifdef DECENZA_TESTING
    // getConfiguredProviders() decides whose API key gets spent; nothing else enforces that it
    // returns ONLY the selected provider.
    friend class TestTranslationSourceDrift;

    // The m_scanCompleted / scanFinished() ordering stops the parked bulk translator re-parking
    // forever; only a test reading both inside the signal enforces it.
    friend class TestTranslationScan;
    friend struct TranslationTestAccess;
#endif
};

// No TranslationManager is installed in tests and command-line tools.
inline QString translateOrFallback(TranslationManager* manager,
                                   const QString& key, const QString& fallback) {
    if (manager)
        return manager->translateString(key, fallback);
    return fallback;
}

inline QString translateOrFallback(TranslationManager* manager,
                                   const char* key, const char* fallback) {
    return translateOrFallback(manager, QString::fromUtf8(key), QString::fromUtf8(fallback));
}

