#include "core/diagnosticlogging.h"
#include <QJSEngine>
#include "translationmanager.h"
#include "translationcatalog.h"
#include "settings.h"
#include "settings_ai.h"
#include "settings_network.h"
#include "logpaths.h"
// Not aiprovider.h: see airequestshape.h.
#include "../ai/airequestshape.h"
#include <QStandardPaths>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QTextStream>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <QJsonArray>
#include <QDebug>
#include <QDesktopServices>
#include <QUrl>
#include <QUrlQuery>
#include <QTimer>
#include <QNetworkInformation>
#include <QSet>
#include <QRegularExpression>
#include <QThread>
#include <functional>
#include <memory>
#include <utility>

TranslationManager::TranslationManager(QNetworkAccessManager* networkManager, Settings* settings, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_networkManager(networkManager)
{
    Q_ASSERT(networkManager);
    connect(this, &TranslationManager::translationsChanged, this, [this]() {
        advanceCatalogRevision();
    });
    QDir dir(translationsDir());
    if (!dir.exists()) {
        dir.mkpath(".");
    }

    m_currentLanguage = m_settings->value("localization/language", "en").toString();

    loadLanguageMetadata();

    // Keep the existing "en" identity and file so existing customisations survive.
    const bool seedLanguageMetadata = !m_languageMetadata.contains("en")
        || !m_languageMetadata.contains("en-GB");
    m_languageMetadata["en"] = QVariantMap{
        {"displayName", "English (US)"}, {"nativeName", "English (US)"}, {"isRtl", false}
    };
    if (!m_languageMetadata.contains("en-GB")) {
        m_languageMetadata["en-GB"] = QVariantMap{
            {"displayName", "English (UK)"}, {"nativeName", "English (UK)"}, {"isRtl", false}
        };
    }
    if (seedLanguageMetadata)
        (void)saveLanguageMetadata(); // Re-seeded on the next launch if saving fails.

    m_availableLanguages = m_languageMetadata.keys();
    if (!m_availableLanguages.contains("en")) {
        m_availableLanguages.prepend("en");
    }

    loadStringRegistry();

    QStringList keysToRemove;
    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        if (it.key().trimmed().isEmpty() || it.value().trimmed().isEmpty()) {
            keysToRemove.append(it.key());
        }
    }
    if (!keysToRemove.isEmpty()) {
        for (const QString& key : keysToRemove) {
            m_stringRegistry.remove(key);
        }
        DIAG_DEBUG(APP, "TranslationManager") << "Cleaned up" << keysToRemove.size() << "empty registry entries";
        // Tolerable discard: this cleanup re-runs on every launch, so a failed write only
        // defers it. The helper has warned.
        (void)saveStringRegistry();
    }

    loadTranslations();

    loadUserOverrides();

    loadAiTranslations();

    recalculateUntranslatedCount();

    QTimer* registrySaveTimer = new QTimer(this);
    registrySaveTimer->setInterval(5000);
    connect(registrySaveTimer, &QTimer::timeout, this, [this]() {
        if (m_registryDirty) {
            // Tolerable discard: every string re-registers the next time it is drawn, so a lost
            // batch is rediscovered. Clearing the dirty flag regardless is deliberate: retrying a
            // broken disk every 5 seconds would toast the user at the same cadence.
            (void)saveStringRegistry();
            recalculateUntranslatedCount();
            m_registryDirty = false;
            emit totalStringCountChanged();
        }
    });
    registrySaveTimer->start();

    DIAG_DEBUG(APP, "TranslationManager") << "TranslationManager initialized. Language:" << m_currentLanguage
             << "Strings:" << m_stringRegistry.size()
             << "Translations:" << m_translations.size()
             << "AI Translations:" << m_aiTranslations.size();

    scheduleLanguageUpdateCheck();
}

TranslationManager::~TranslationManager()
{
    // The scan worker posts to this object, so it must not outlive it. The scan is pure parsing
    // over compiled-in qrc data, so the worst case is the remaining parse, not blocking I/O.
    // The bounded wait exists because Qt does not annotate wait()'s bool: a dropped `false`
    // would pass -Werror=unused-result while a thread posts to an object entering ~QObject.
    if (m_scanThread && m_scanThread->isRunning()) {
        if (!m_scanThread->wait(10000)) {
            DIAG_WARN(APP, "TranslationManager") << "the string-scan worker has not exited 10s into"
                       << "destruction. Waiting on it regardless — the alternative is a thread"
                       << "posting to a destroyed object.";
            (void)m_scanThread->wait();
        }
    }
    // Strings registered in the last batch interval. Tolerable discard: rendering
    // re-registers them next launch. The helper has warned.
    if (m_registryDirty)
        (void)saveStringRegistry();
}

// Not a fixed delay: any delay is too long on a warm desktop and too short on a tablet still
// associating with Wi-Fi. main.cpp loads the QNetworkInformation backend.
void TranslationManager::scheduleLanguageUpdateCheck()
{
    auto* info = QNetworkInformation::instance();
    if (!info) {
        // No backend on this platform, or constructed before main.cpp loaded one. Being offline
        // just fails the request, which is handled.
        checkForLanguageUpdate();
        return;
    }

    // Wait ONLY on Disconnected. macOS reports Unknown at startup on the test machine with no
    // reachabilityChanged ever following, so waiting for Online would wait forever.
    if (info->reachability() != QNetworkInformation::Reachability::Disconnected) {
        checkForLanguageUpdate();
        return;
    }

    connect(info, &QNetworkInformation::reachabilityChanged, this,
            [this](QNetworkInformation::Reachability reachability) {
        if (reachability != QNetworkInformation::Reachability::Disconnected)
            checkForLanguageUpdate();
    });
}

QString TranslationManager::translationsDir() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/translations";
}

QString TranslationManager::languageFilePath(const QString& langCode) const
{
    return translationsDir() + "/" + langCode + ".json";
}

// --- Properties ---

QString TranslationManager::currentLanguage() const
{
    return m_currentLanguage;
}

void TranslationManager::setCurrentLanguage(const QString& lang)
{
    if (m_autoTranslating && m_currentLanguage != lang) return;
    if (m_currentLanguage != lang) {
        m_currentLanguage = lang;
        m_settings->setValue("localization/language", lang);
        loadTranslations();
        loadUserOverrides();
        loadAiTranslations();
        recalculateUntranslatedCount();
        m_translationVersion++;
        emit translationsChanged();
        emit currentLanguageChanged();
    }
}

bool TranslationManager::editModeEnabled() const
{
    return m_editModeEnabled;
}

void TranslationManager::setEditModeEnabled(bool enabled)
{
    if (m_editModeEnabled != enabled) {
        m_editModeEnabled = enabled;
        emit editModeEnabledChanged();
    }
}

int TranslationManager::untranslatedCount() const
{
    return m_untranslatedCount;
}

int TranslationManager::totalStringCount() const
{
    return static_cast<int>(m_stringRegistry.size());
}

QStringList TranslationManager::availableLanguages() const
{
    return m_availableLanguages;
}

bool TranslationManager::isDownloading() const
{
    return m_downloading;
}

bool TranslationManager::isUploading() const
{
    return m_uploading;
}

bool TranslationManager::isScanning() const
{
    return m_scanning;
}

int TranslationManager::scanProgress() const
{
    return m_scanProgress;
}

int TranslationManager::scanTotal() const
{
    return m_scanTotal;
}

QString TranslationManager::lastError() const
{
    return m_lastError;
}

// --- Translation lookup ---

void TranslationManager::setJsEngine(QJSEngine* engine)
{
    if (m_jsEngine && m_jsEngine != engine) {
        // Bindings hold a callable from the PREVIOUS engine, invalid (worse than undefined) once
        // it is destroyed. No migration path, so fail at the wiring mistake.
        DIAG_FATAL(APP, "TranslationManager") << QString::asprintf("setJsEngine() called twice with different engines — 3,248 bindings "
               "hold a callable from the first one and cannot be migrated.");
    }

    m_jsEngine = engine;
    m_translateFn = QJSValue();

    if (!engine)
        return;

    // Eager, so a wiring fault surfaces here rather than 3,248 times from the getter.
    (void)translateFn();

    // translateFn() names translateString by STRING: a rename compiles clean and makes every
    // translated string a TypeError. tst_translationreactivity's indexOfMethod check catches
    // removal, not a consistent rename.
    Q_ASSERT_X(m_translateFn.isCallable(), "TranslationManager",
               "translateString not found on the QJSEngine wrapper — was it renamed?");

    // Anything evaluated before wiring is stale, and nothing else fires for this transition.
    emit translationsChanged();
}

QJSValue TranslationManager::translateFn()
{
    if (!m_jsEngine) {
        // Warn ONCE: this getter sits behind ~3,248 bindings, and a flood would bury the one
        // line explaining the blank UI in logs users' AI assistants read via MCP.
        if (!m_warnedNoEngine) {
            m_warnedNoEngine = true;
            DIAG_ERROR(APP, "TranslationManager") << "TranslationManager has no QJSEngine — EVERY translated "
                           "string in the app will be undefined. main.cpp must call "
                           "translationManager.setJsEngine(&engine) before engine.load(). "
                           "This message is logged once.";
        }
        return QJSValue();
    }

    if (m_translateFn.isUndefined() || m_translateFn.isNull()) {
        // CppOwnership is required: newQObject() hands the object to the JS GC by default, which
        // could collect this stack object in main() from under 3,248 live bindings.
        QJSEngine::setObjectOwnership(this, QJSEngine::CppOwnership);
        QJSValue wrapper = m_jsEngine->newQObject(this);
        m_translateFn = wrapper.property(QStringLiteral("translateString"));
    }
    return m_translateFn;
}

QString TranslationManager::translateString(const QString& key, const QString& fallback)
{
    if (key.trimmed().isEmpty() || fallback.trimmed().isEmpty()) {
        return fallback;
    }

    if (noteSourceString(key, fallback)) {
        m_registryDirty = true;  // saved by the batch timer

        // Borrow a translation from another key with the same English. A reword does NOT drop
        // the old translation (see noteSourceString; 26 keys carry two fallbacks in one build),
        // so reworded UI text needs a NEW key or it keeps rendering the old meaning.
        if (m_currentLanguage != "en") {
            QString normalizedFallback = fallback.trimmed();
            for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
                if (it.key() != key && it.value().trimmed() == normalizedFallback) {
                    QString existingTranslation = m_translations.value(it.key());
                    if (!existingTranslation.isEmpty()) {
                        m_translations[key] = existingTranslation;
                        if (m_aiGenerated.contains(it.key())) {
                            m_aiGenerated.insert(key);
                        }
                        break;
                    }
                }
            }
        }
    }

    // The resolution rule remote clients get; registry discovery above is native-only.
    return TranslationCatalog::resolve(fallback, m_translations.value(key));
}

QJsonObject TranslationManager::exportTranslationCatalog(QString* error) const
{
    const TranslationCatalog::ExportResult result = TranslationCatalog::exportSnapshot(
        m_currentLanguage, m_catalogRevision, m_stringRegistry, m_translations);
    if (error)
        *error = result.error;
    return result.payload;
}

void TranslationManager::advanceCatalogRevision()
{
    constexpr quint64 kMaximumExactJsonInteger = 9007199254740991ULL;
    if (m_catalogRevision < kMaximumExactJsonInteger)
        ++m_catalogRevision;
    emit catalogRevisionChanged();
}

bool TranslationManager::hasTranslation(const QString& key) const
{
    return m_translations.contains(key) && !m_translations.value(key).isEmpty();
}

// --- Language management ---

bool TranslationManager::addLanguage(const QString& langCode, const QString& displayName, const QString& nativeName)
{
    if (langCode.isEmpty() || m_languageMetadata.contains(langCode)) {
        return false;
    }

    static const QStringList rtlLanguages = {"ar", "he", "fa", "ur"};
    bool isRtl = rtlLanguages.contains(langCode);

    m_languageMetadata[langCode] = QVariantMap{
        {"displayName", displayName},
        {"nativeName", nativeName.isEmpty() ? displayName : nativeName},
        {"isRtl", isRtl}
    };

    // A language only in memory vanishes at restart, which reads as data loss.
    if (!saveLanguageMetadata()) {
        m_languageMetadata.remove(langCode);
        DIAG_WARN(APP, "TranslationManager") << "Language" << langCode << "was NOT added - its metadata could not be saved";
        return false;
    }

    // If the metadata file was lost, the language left the picker while its .json stayed on
    // disk; re-adding it, the obvious recovery, must not truncate that file.
    const QString newLangPath = languageFilePath(langCode);
    if (QFile::exists(newLangPath)) {
        DIAG_WARN(APP, "TranslationManager") << "Language" << langCode << "was missing from the metadata but its file"
                   << "exists — keeping the existing translations rather than overwriting them";
    } else {
        QJsonObject root;
        root["language"] = langCode;
        root["displayName"] = displayName;
        root["nativeName"] = nativeName.isEmpty() ? displayName : nativeName;
        root["translations"] = QJsonObject();
        // Tolerable discard: this file is an empty scaffold, and the first real save of a
        // translation writes the same path in full. The helper has warned.
        (void)writeJsonFile(newLangPath, QJsonDocument(root), tr("the new %1 language file").arg(langCode));
    }

    m_availableLanguages = m_languageMetadata.keys();
    emit availableLanguagesChanged();

    DIAG_DEBUG(APP, "TranslationManager") << "Added language:" << langCode << displayName;
    return true;
}

bool TranslationManager::deleteLanguage(const QString& langCode)
{
    if (langCode == "en" || langCode == "en-GB" || !m_languageMetadata.contains(langCode)) {
        return false;  // Built-in languages are always available.
    }

    const QVariantMap removed = m_languageMetadata.take(langCode);

    // Before deleting the file, or a failed save leaves the language listed and reappearing empty.
    if (!saveLanguageMetadata()) {
        m_languageMetadata[langCode] = removed;
        DIAG_WARN(APP, "TranslationManager") << "Language" << langCode << "was NOT deleted - the metadata could not be saved,"
                   << "so its translation file has been left in place";
        return false;
    }

    QFile::remove(languageFilePath(langCode));

    m_availableLanguages = m_languageMetadata.keys();
    emit availableLanguagesChanged();

    if (m_currentLanguage == langCode) {
        setCurrentLanguage("en");
    }

    DIAG_DEBUG(APP, "TranslationManager") << "Deleted language:" << langCode;
    return true;
}

QString TranslationManager::getLanguageDisplayName(const QString& langCode) const
{
    if (langCode == QLatin1String("en")) return QStringLiteral("English (US)");
    if (langCode == QLatin1String("en-GB")) return QStringLiteral("English (UK)");
    if (m_languageMetadata.contains(langCode)) {
        return m_languageMetadata[langCode]["displayName"].toString();
    }
    return langCode;
}

QString TranslationManager::getLanguageNativeName(const QString& langCode) const
{
    if (langCode == QLatin1String("en")) return QStringLiteral("English (US)");
    if (langCode == QLatin1String("en-GB")) return QStringLiteral("English (UK)");
    if (m_languageMetadata.contains(langCode)) {
        return m_languageMetadata[langCode]["nativeName"].toString();
    }
    return langCode;
}

// --- String registry ---

void TranslationManager::registerString(const QString& key, const QString& fallback)
{
    if (key.trimmed().isEmpty() || fallback.trimmed().isEmpty()) {
        return;
    }

    if (noteSourceString(key, fallback)) {
        // Batched: every Tr calls this from Component.onCompleted, so a synchronous write would
        // run once per new key on the main thread.
        m_registryDirty = true;
    }
}

void TranslationManager::scanAllStrings()
{
    // The in-flight scan's scanFinished() IS this caller's answer, so callers connect BEFORE
    // calling (as translateAndUploadAllLanguages() does); one connecting after can wait forever.
    if (m_scanning) {
        DIAG_DEBUG(APP, "TranslationManager") << "string scan already running; joining the in-flight scan.";
        return;
    }

    m_scanning = true;
    m_scanProgress = 0;
    emit scanningChanged();

    // Where qt_add_qml_module publishes, and what main.cpp loads. ":/qml" does not exist in a Qt 6
    // module build; scanning it silently registered nothing (machineStatus.idle and four siblings
    // absent, 446 keys with German translations the registry had never heard of).
    QStringList qmlFiles;
    // .js too: shared helpers (GrindSuggestionText.js) call translate("key", "fallback").
    QDirIterator it(QStringLiteral(":/qt/qml/Decenza/qml"), QStringList() << "*.qml" << "*.js",
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        qmlFiles.append(it.next());
    }

    m_scanTotal = static_cast<int>(qmlFiles.size());
    emit scanProgressChanged();

    // Always a bug: the QML is compiled into the binary.
    if (m_scanTotal == 0) {
        DIAG_WARN(APP, "TranslationManager") << "string scan found NO QML files under"
                   << ":/qt/qml/Decenza/qml — the resource root is wrong, so the registry will"
                   << "only ever contain strings this device has rendered. AI translation and"
                   << "community upload will be working from an incomplete list.";
    }
    DIAG_DEBUG(APP, "TranslationManager") << "Scanning" << m_scanTotal << "QML files for translatable strings...";

    // The worker only reads qrc and returns pairs; all state changes run in applyScanResults().
    QThread* worker = QThread::create([this, qmlFiles]() {
        QList<ScannedString> found;
        QSet<QString> seenInQml;
        QStringList unreadable;
        int filesDone = 0;

        for (const QString& filePath : qmlFiles) {
            QFile file(filePath);
            if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QString content = QString::fromUtf8(file.readAll());
                file.close();

                const QList<ScannedString> inFile = parseTranslatableStrings(content);
                for (const ScannedString& s : inFile) {
                    seenInQml.insert(s.key);
                    found.append(s);
                }
            } else {
                // Otherwise indistinguishable from a file with no strings: the scan would report
                // success over a short registry, which is then AI-translated and uploaded.
                unreadable << QStringLiteral("%1 (%2)").arg(filePath, file.errorString());
            }

            ++filesDone;
            QMetaObject::invokeMethod(this, [this, filesDone]() {
                m_scanProgress = filesDone;
                emit scanProgressChanged();
            }, Qt::QueuedConnection);
        }

        QMetaObject::invokeMethod(this, [this, found, seenInQml, unreadable]() {
            applyScanResults(found, seenInQml, unreadable);
        }, Qt::QueuedConnection);
    });

    m_scanThread = worker;

    // Results are queued AHEAD of finished(), so m_scanning still set here means the worker died
    // or never started (QThread::start() can fail and only warns). Otherwise the Language page's
    // scanning overlay never clears and everything parked on scanFinished() hangs.
    connect(worker, &QThread::finished, this, [this]() {
        if (!m_scanning)
            return;
        DIAG_WARN(APP, "TranslationManager") << "the string-scan worker exited without posting a result."
                   << "The registry was not updated, so AI translation and community upload will"
                   << "be working from an incomplete list.";
        m_scanning = false;
        emit scanningChanged();
        emit scanFinished(0);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
}

// Runs on the scan's worker thread: pure text in, pairs out. A member or signal here is a data race.
QList<TranslationManager::ScannedString> TranslationManager::parseTranslatableStrings(const QString& content)
{
    QList<ScannedString> found;

    // Per call, not static: QRegularExpression is reentrant, not thread-safe
    // (qtbase/src/corelib/text/qregularexpression.cpp:34). The compile is microseconds per file.
    //
    // `\"` does not end the body: stopping there registers `Profile "%1" is missing` as
    // `Profile \`, whose missing %1 gets the translation rejected. No raw newline either:
    // AISettingsPage's `fallback: "How to get an API key:"` ends in `key:`, so `\bkey\s*:\s*"`
    // matched and the capture ran 249 characters of QML source to the next quote.
    const QString body = QStringLiteral(R"(((?:[^"\\\n]|\\.)+))");
    const auto literal = [&body](const char* prefix) {
        return QRegularExpression(QLatin1String(prefix) + QStringLiteral("\"") + body + QStringLiteral("\""));
    };

    const QRegularExpression directCallRegex(QStringLiteral(R"(translate\s*\(\s*")") + body
        + QStringLiteral(R"("\s*,\s*")") + body + QStringLiteral(R"("\s*\))"));

    const QRegularExpression propKeyRegex = literal(R"(translationKey\s*:\s*)");
    const QRegularExpression propFallbackRegex = literal(R"(translationFallback\s*:\s*)");

    const QRegularExpression trKeyRegex = literal(R"(\bkey\s*:\s*)");
    const QRegularExpression trFallbackRegex = literal(R"(\bfallback\s*:\s*)");

    // Pattern 1 (see header)
    QRegularExpressionMatchIterator matchIt = directCallRegex.globalMatch(content);
    while (matchIt.hasNext()) {
        QRegularExpressionMatch match = matchIt.next();
        QString key = match.captured(1);
        QString fallback = match.captured(2);

        key = unescapeQmlLiteral(key);
        fallback = unescapeQmlLiteral(fallback);

        if (!key.trimmed().isEmpty() && !fallback.trimmed().isEmpty()) {
            found.append({key, fallback});
        }
    }

    // Pattern 2 (see header), paired by proximity
    QMap<qsizetype, QString> keyPositions;
    QMap<qsizetype, QString> fallbackPositions;

    QRegularExpressionMatchIterator keyIt = propKeyRegex.globalMatch(content);
    while (keyIt.hasNext()) {
        QRegularExpressionMatch match = keyIt.next();
        keyPositions[match.capturedStart()] = match.captured(1);
    }

    QRegularExpressionMatchIterator fallbackIt = propFallbackRegex.globalMatch(content);
    while (fallbackIt.hasNext()) {
        QRegularExpressionMatch match = fallbackIt.next();
        fallbackPositions[match.capturedStart()] = match.captured(1);
    }

    for (auto posIt = keyPositions.constBegin(); posIt != keyPositions.constEnd(); ++posIt) {
        qsizetype keyPos = posIt.key();
        QString key = posIt.value();

        for (auto fbIt = fallbackPositions.constBegin(); fbIt != fallbackPositions.constEnd(); ++fbIt) {
            qsizetype fbPos = fbIt.key();
            if (fbPos > keyPos && fbPos - keyPos < 200) {
                QString fallback = fbIt.value();

                key = unescapeQmlLiteral(key);
                fallback = unescapeQmlLiteral(fallback);

                if (!key.trimmed().isEmpty() && !fallback.trimmed().isEmpty()) {
                    found.append({key, fallback});
                }
                break;
            }
        }
    }

    // Pattern 3 (see header)
    QMap<qsizetype, QString> trKeyPositions;
    QMap<qsizetype, QString> trFallbackPositions;

    QRegularExpressionMatchIterator trKeyIt = trKeyRegex.globalMatch(content);
    while (trKeyIt.hasNext()) {
        QRegularExpressionMatch match = trKeyIt.next();
        trKeyPositions[match.capturedStart()] = match.captured(1);
    }

    QRegularExpressionMatchIterator trFallbackIt = trFallbackRegex.globalMatch(content);
    while (trFallbackIt.hasNext()) {
        QRegularExpressionMatch match = trFallbackIt.next();
        trFallbackPositions[match.capturedStart()] = match.captured(1);
    }

    // Nearest fallback in either direction
    for (auto posIt = trKeyPositions.constBegin(); posIt != trKeyPositions.constEnd(); ++posIt) {
        qsizetype keyPos = posIt.key();
        QString key = posIt.value();

        QString fallback;
        qsizetype minDistance = 200;

        for (auto fbIt = trFallbackPositions.constBegin(); fbIt != trFallbackPositions.constEnd(); ++fbIt) {
            qsizetype fbPos = fbIt.key();
            qsizetype distance = qAbs(fbPos - keyPos);
            if (distance < minDistance) {
                minDistance = distance;
                fallback = fbIt.value();
            }
        }

        if (!fallback.trimmed().isEmpty()) {
            QString keyClean = key;
            QString fallbackClean = fallback;
            keyClean = unescapeQmlLiteral(keyClean);
            fallbackClean = unescapeQmlLiteral(fallbackClean);

            if (!keyClean.trimmed().isEmpty() && !fallbackClean.trimmed().isEmpty()) {
                found.append({keyClean, fallbackClean});
            }
        }
    }

    return found;
}

void TranslationManager::applyScanResults(const QList<ScannedString>& found, const QSet<QString>& seenInQml,
                                          const QStringList& unreadableFiles)
{
    int stringsFound = 0;
    const qsizetype initialCount = m_stringRegistry.size();

    // In scan order, so a key used with two fallbacks resolves as it did when this loop was
    // interleaved with the parsing.
    for (const ScannedString& s : found) {
        if (noteSourceString(s.key, s.fallback)) {
            stringsFound++;
        }
    }

    // Strings in C++ TABLES (widget catalog labels, Custom-widget actions): the QML scan cannot
    // see them, and translate() only registers them once their screen is opened, so a bulk
    // translation or upload would publish them missing and they would stay English everywhere.
    // A SECOND C++ file with such tables aggregates into layoutCatalogTranslationStrings()'s
    // neighbourhood; a second loop here is the copy that drifts.
    for (const auto& s : SettingsNetwork::layoutCatalogTranslationStrings()) {
        if (noteSourceString(s.first, s.second)) {
            stringsFound++;
        }
    }

    if (stringsFound > 0) {
        // Tolerable discard: the scan can be rerun, and rendering re-registers strings.
        (void)saveStringRegistry();
        recalculateUntranslatedCount();
        emit totalStringCountChanged();
    }

    if (!unreadableFiles.isEmpty()) {
        DIAG_WARN(APP, "TranslationManager").noquote() << "string scan could not read"
                             << unreadableFiles.size() << "of" << m_scanTotal << "QML files. The"
                             << "registry is INCOMPLETE — AI translation and community upload will"
                             << "be working from a short list:"
                             << "\n    " + unreadableFiles.join(QStringLiteral("\n    "));
    }

    // Both flags settle BEFORE the signal: translateAndUploadAllLanguages() re-enters from this
    // emit and re-tests m_scanCompleted, else it loops scan -> translate -> scan forever.
    // tst_translationscan pins the order.
    m_scanning = false;
    m_scanCompleted = true;
    emit scanningChanged();
    emit scanFinished(static_cast<int>(m_stringRegistry.size() - initialCount));

    DIAG_DEBUG(APP, "TranslationManager") << "Scan complete. Found" << stringsFound << "new strings. Total:" << m_stringRegistry.size();

    // Reported, never removed: live strings registered from C++ (blemanager, aimanager,
    // updatechecker, visualizer*, main.cpp's model hints) appear nowhere in QML. Keys for deleted
    // UI do accumulate (settings.ai.remoteMcp.adminFunnel/.adminHttps), but telling them apart
    // needs a human, and deleting a live one untranslates it in every language.
    QStringList notInQml;
    for (auto regIt = m_stringRegistry.constBegin(); regIt != m_stringRegistry.constEnd(); ++regIt) {
        if (!seenInQml.contains(regIt.key()))
            notInQml << regIt.key();
    }
    if (!notInQml.isEmpty()) {
        notInQml.sort();

        // The LIST goes to a file: joined into one qDebug(), 560 keys (of 3,858) are 561 lines,
        // more than the whole 500-line in-memory ring, for any user opening the Language tab.
        //
        // Beside debug.log, not AppDataLocation: on Android only the logs directory (external
        // storage via StorageHelper.getLogsPath()) is reachable without adb.
        const QString dumpPath = DecenzaPaths::logsDirectory()
                                 + QStringLiteral("/translation-keys-not-in-qml.txt");

        // QSaveFile keeps the PREVIOUS dump on a failed write. commit() is also the honest
        // success signal: QFile::flush() returns true while QTextStream still holds the payload.
        QString written;
        QString failure;
        QSaveFile dump(dumpPath);
        if (dump.open(QIODevice::WriteOnly | QIODevice::Text)) {
            {
                QTextStream out(&dump);
                out << notInQml.join(QLatin1Char('\n')) << '\n';
            }  // stream destroyed -> its buffer is in the file's
            if (dump.commit())
                written = dumpPath;
            else
                failure = dump.errorString();
        } else {
            failure = dump.errorString();
        }

        const QString where = written.isEmpty()
            ? QStringLiteral("could not be written to %1 - %2").arg(dumpPath, failure)
            : written;
        DIAG_DEBUG(APP, "TranslationManager").noquote()
            << notInQml.size() << "of" << m_stringRegistry.size()
            << "registry keys were not found in any QML file. Live C++-registered strings look"
            << "like this too, so this is a candidate list and not garbage — verify before"
            << "removing any. Full list:" << where;
    }
}

// --- Community translations ---

void TranslationManager::downloadLanguageList()
{
    if (m_downloading) {
        return;
    }

    m_downloading = true;
    emit downloadingChanged();

    QString url = QString("%1/v1/translations/languages").arg(TRANSLATION_API_BASE);
    DIAG_DEBUG(APP, "TranslationManager") << "Fetching language list from:" << url;

    QNetworkRequest request{QUrl(url)};
    QNetworkReply* reply = m_networkManager->get(request);

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onLanguageListFetched(reply);
    });
}

void TranslationManager::downloadLanguage(const QString& langCode)
{
    if (m_downloading || langCode == "en") {
        return;
    }

    m_downloading = true;
    m_downloadingLangCode = langCode;
    emit downloadingChanged();

    QString url = QString("%1/v1/translations/languages/%2").arg(TRANSLATION_API_BASE, langCode);
    DIAG_DEBUG(APP, "TranslationManager") << "Fetching language file from:" << url;

    QNetworkRequest request{QUrl(url)};
    QNetworkReply* reply = m_networkManager->get(request);

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onLanguageFileFetched(reply);
    });
}

void TranslationManager::onLanguageListFetched(QNetworkReply* reply)
{
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        m_downloading = false;
        emit downloadingChanged();

        m_lastError = QString("Failed to fetch language list: %1").arg(reply->errorString());
        emit lastErrorChanged();
        emit languageListDownloaded(false);
        DIAG_WARN(APP, "TranslationManager") << m_lastError;
        return;
    }

    m_downloading = false;
    emit downloadingChanged();

    QByteArray data = reply->readAll();
    QJsonDocument doc = QJsonDocument::fromJson(data);

    if (!doc.isObject()) {
        m_lastError = "Invalid language list format";
        emit lastErrorChanged();
        emit languageListDownloaded(false);
        return;
    }

    QJsonObject root = doc.object();
    if (!root.value(QStringLiteral("languages")).isArray()) {
        m_lastError = QStringLiteral("Invalid language list format");
        emit lastErrorChanged();
        emit languageListDownloaded(false);
        return;
    }
    QJsonArray languages = root["languages"].toArray();
    QSet<QString> communityLanguages;

    for (const QJsonValue& val : languages) {
        QJsonObject lang = val.toObject();
        QString code = lang["code"].toString();
        QString displayName = lang["name"].toString();
        QString nativeName = lang["nativeName"].toString();
        bool isRtl = lang["isRtl"].toBool(false);

        if (!code.isEmpty()) communityLanguages.insert(code);

        if (!code.isEmpty() && !m_languageMetadata.contains(code)) {
            m_languageMetadata[code] = QVariantMap{
                {"displayName", displayName},
                {"nativeName", nativeName.isEmpty() ? displayName : nativeName},
                {"isRtl", isRtl},
                {"isRemote", true}
            };
        }
    }

    m_communityLanguages = std::move(communityLanguages);
    m_communityCatalogKnown = true;

    // Tolerable discard: this is a cache of the server's language list, refetched on the next
    // visit to the language page. The helper has warned.
    (void)saveLanguageMetadata();
    m_availableLanguages = m_languageMetadata.keys();
    emit availableLanguagesChanged();
    emit languageListDownloaded(true);

    DIAG_DEBUG(APP, "TranslationManager") << "Language list updated. Available:" << m_availableLanguages;
}

bool TranslationManager::mergeDownloadedLanguageFile(const QString& langCode, const QJsonObject& root)
{
    // A file that exists but is locked, denied or corrupt is not "no local file": an empty
    // `merged` there is a failed read, and writing the server's copy over it destroys it.
    const QString path = languageFilePath(langCode);
    QJsonObject merged;
    QFile existing(path);
    if (existing.exists()) {
        if (!existing.open(QIODevice::ReadOnly)) {
            DIAG_WARN(APP, "TranslationManager") << "Language merge ABORTED for" << langCode << "- cannot read"
                       << path << ":" << existing.errorString()
                       << "- refusing to overwrite it with the server copy";
            m_lastError = tr("Could not read the existing %1 file, so the update was not applied "
                             "(your local translations are untouched).").arg(langCode);
            emit lastErrorChanged();
            emit languageDownloaded(langCode, false, m_lastError);
            return false;
        }
        QJsonParseError parseError;
        const QJsonDocument localDoc = QJsonDocument::fromJson(existing.readAll(), &parseError);
        existing.close();
        if (parseError.error != QJsonParseError::NoError) {
            DIAG_WARN(APP, "TranslationManager") << "Language merge ABORTED for" << langCode << "- local file is not"
                       << "valid JSON:" << parseError.errorString()
                       << "- refusing to overwrite it";
            m_lastError = tr("The existing %1 file could not be parsed, so the update was not "
                             "applied.").arg(langCode);
            emit lastErrorChanged();
            emit languageDownloaded(langCode, false, m_lastError);
            return false;
        }
        merged = localDoc.object().value(QStringLiteral("translations")).toObject();
    }

    // Same translationDefect rule as mergeLanguageUpdate.
    const QJsonObject incoming = root["translations"].toObject();
    int skippedBroken = 0;
    for (auto it = incoming.constBegin(); it != incoming.constEnd(); ++it) {
        if (it.value().toString().isEmpty())
            continue;
        const QString sourceEnglish = m_stringRegistry.value(it.key());
        if (const QString defect = translationDefect(sourceEnglish, it.value().toString());
            !defect.isEmpty()) {
            DIAG_WARN(APP, "TranslationManager").noquote() << "Skipping community translation for" << it.key()
                                 << "-" << defect << ". source=" << sourceEnglish
                                 << "incoming=" << it.value().toString();
            skippedBroken++;
            continue;
        }
        merged[it.key()] = it.value();
    }
    if (skippedBroken > 0)
        DIAG_WARN(APP, "TranslationManager") << "Language file merge for" << langCode << "skipped"
                   << skippedBroken << "broken string(s)";

    QJsonObject out = root;
    out["translations"] = merged;

    // QSaveFile, not QFile: a QFile opened WriteOnly TRUNCATES, so a full disk or crash would
    // leave an empty or half-written file.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        DIAG_WARN(APP, "TranslationManager") << "Failed to write merged language file" << path << ":" << file.errorString();
        m_lastError = tr("Could not save the updated %1 file.").arg(langCode);
        emit lastErrorChanged();
        emit languageDownloaded(langCode, false, m_lastError);
        return false;
    }
    const QByteArray payload = QJsonDocument(out).toJson();
    file.write(payload);
    if (!file.commit()) {   // commit() reports short writes and rename failures alike
        DIAG_WARN(APP, "TranslationManager") << "Failed to commit merged language file" << path << ":" << file.errorString()
                   << "- the existing file is unchanged";
        m_lastError = tr("Could not save the updated %1 file (your existing translations are "
                         "unchanged).").arg(langCode);
        emit lastErrorChanged();
        emit languageDownloaded(langCode, false, m_lastError);
        return false;
    }

    return true;
}

// Tested AT THIS FRAME: twice a frame above a tested guard undid it (never running it, then
// emitting success after its refusal).
void TranslationManager::applyFetchedLanguage(const QString& langCode, const QJsonObject& root)
{
    // MERGE, never replace: the server holds whatever was last submitted, and a machine that has
    // since AI-translated the gaps holds more (a replace swapped 3429 German strings for the
    // server's 1515). The overrides file stores only KEY NAMES, so it needs this text kept.
    if (langCode == m_currentLanguage) {
        // Falling through on a refusal would emit success, which offers to AI-translate and
        // writes the file the refusal just protected.
        if (!mergeLanguageUpdate(root["translations"].toObject())) {
            emit languageDownloaded(langCode, false, m_lastError);
            return;
        }
    } else {
        if (!mergeDownloadedLanguageFile(langCode, root))
            return;   // helper has already warned and emitted languageDownloaded(false, ...)
    }

    m_languageMetadata[langCode] = QVariantMap{
        {"displayName", root["displayName"].toString(langCode)},
        {"nativeName", root["nativeName"].toString(langCode)},
        {"isRtl", root["isRtl"].toBool(false)},
        {"isRemote", false}
    };
    // Warn, not refuse: the translations persisted. A lost metadata write can hide the language
    // after restart, but re-adding it recovers the file (addLanguage() keeps an orphan).
    if (!saveLanguageMetadata()) {
        DIAG_WARN(APP, "TranslationManager") << "Downloaded" << langCode << "but its metadata could not be saved -"
                   << "the language may be missing from the picker after a restart";
    }

    m_availableLanguages = m_languageMetadata.keys();
    emit availableLanguagesChanged();

    // mergeLanguageUpdate() already refreshed the counts for the current language.
    if (langCode != m_currentLanguage) {
        recalculateUntranslatedCount();
    }

    // Even for another language: the language list shows its percentage.
    m_translationVersion++;
    emit translationsChanged();

    emit languageDownloaded(langCode, true, QString());
    DIAG_DEBUG(APP, "TranslationManager") << "Downloaded language:" << langCode;
}

void TranslationManager::onLanguageFileFetched(QNetworkReply* reply)
{
    reply->deleteLater();
    QString langCode = m_downloadingLangCode;

    if (reply->error() != QNetworkReply::NoError) {
        m_downloading = false;
        m_downloadingLangCode.clear();
        emit downloadingChanged();

        m_lastError = QString("Failed to download %1: %2").arg(langCode, reply->errorString());
        emit lastErrorChanged();
        emit languageDownloaded(langCode, false, m_lastError);
        DIAG_WARN(APP, "TranslationManager") << m_lastError;
        return;
    }

    m_downloading = false;
    m_downloadingLangCode.clear();
    emit downloadingChanged();

    QByteArray data = reply->readAll();
    QJsonDocument doc = QJsonDocument::fromJson(data);

    if (!doc.isObject()) {
        m_lastError = "Invalid translation file format";
        emit lastErrorChanged();
        emit languageDownloaded(langCode, false, m_lastError);
        return;
    }

    const QJsonObject root = doc.object();

    applyFetchedLanguage(langCode, root);
}

namespace {
int propagateTranslationValues(const QMap<QString, QString>& registry,
                               QMap<QString, QString>& translations, QSet<QString>& aiGenerated)
{
    // normalized fallback -> (first translation found, isAiGenerated)
    QMap<QString, QPair<QString, bool>> fallbackToTranslation;

    for (auto it = registry.constBegin(); it != registry.constEnd(); ++it) {
        QString normalizedFallback = it.value().trimmed();
        if (normalizedFallback.isEmpty()) continue;
        if (!fallbackToTranslation.contains(normalizedFallback)) {
            QString translation = translations.value(it.key());
            if (!translation.isEmpty()) {
                bool isAiGen = aiGenerated.contains(it.key());
                fallbackToTranslation[normalizedFallback] = qMakePair(translation, isAiGen);
            }
        }
    }

    int propagated = 0;
    for (auto it = registry.constBegin(); it != registry.constEnd(); ++it) {
        QString normalizedFallback = it.value().trimmed();
        if (normalizedFallback.isEmpty()) continue;
        if (translations.value(it.key()).isEmpty()) {
            if (fallbackToTranslation.contains(normalizedFallback)) {
                auto& pair = fallbackToTranslation[normalizedFallback];
                translations[it.key()] = pair.first;
                if (pair.second) {
                    aiGenerated.insert(it.key());
                }
                propagated++;
            }
        }
    }

    return propagated;
}

QString writeTranslationPayload(const QString& path, const QByteArray& payload)
{
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(payload) != payload.size() || !file.commit())
        return QStringLiteral("writeFailed");
    return {};
}

QString validateTranslationFile(const QJsonObject& root)
{
    static const QSet<QString> fields{QStringLiteral("language"), QStringLiteral("displayName"),
        QStringLiteral("nativeName"), QStringLiteral("isRtl"), QStringLiteral("translations")};
    for (auto it = root.begin(); it != root.end(); ++it)
        if (!fields.contains(it.key())) return QStringLiteral("invalidSchema");
    if (!root.value(QStringLiteral("language")).isString()
        || !TranslationManager::isValidLanguageCode(root.value(QStringLiteral("language")).toString()))
        return QStringLiteral("invalidLanguage");
    for (const QString& field : {QStringLiteral("displayName"), QStringLiteral("nativeName")}) {
        const QJsonValue value = root.value(field);
        if (!value.isUndefined() && (!value.isString() || value.toString().isEmpty()
            || value.toString().size() > 128 || value.toString().contains(QChar::Null)))
            return QStringLiteral("invalidSchema");
    }
    if ((root.contains(QStringLiteral("isRtl")) && !root.value(QStringLiteral("isRtl")).isBool())
        || !root.value(QStringLiteral("translations")).isObject())
        return QStringLiteral("invalidSchema");
    const QJsonObject translations = root.value(QStringLiteral("translations")).toObject();
    if (translations.size() > TranslationCatalog::MaximumEntries)
        return QStringLiteral("sizeLimit");
    qsizetype textUnits = 0;
    for (auto it = translations.begin(); it != translations.end(); ++it) {
        if (it.key().isEmpty() || it.key().size() > TranslationCatalog::MaximumKeyLength
            || it.key().contains(QChar::Null) || !it.value().isString()
            || it.value().toString().size() > TranslationCatalog::MaximumTextLength)
            return QStringLiteral("invalidSchema");
        textUnits += it.key().size() + it.value().toString().size();
        if (textUnits > TranslationCatalog::MaximumCombinedTextUnits)
            return QStringLiteral("sizeLimit");
    }
    return {};
}
}

bool TranslationManager::isValidLanguageCode(const QString& code)
{
    static const QRegularExpression pattern(QStringLiteral("^[a-z]{2,3}(?:-[A-Za-z0-9]{2,8})*$"));
    return code.size() <= TranslationCatalog::MaximumLanguageLength && pattern.match(code).hasMatch();
}

TranslationManager::FileSnapshot TranslationManager::captureFileSnapshot() const
{
    return {m_currentLanguage, m_catalogRevision, translationsDir(), m_stringRegistry, m_translations,
        m_aiGenerated, m_userOverrides, {{QStringLiteral("displayName"), getLanguageDisplayName(m_currentLanguage)},
                       {QStringLiteral("nativeName"), getLanguageNativeName(m_currentLanguage)},
                       {QStringLiteral("isRtl"), isRtlLanguage(m_currentLanguage)}}, m_translationsLoadFailed};
}

bool TranslationManager::applyTransferredOverrides(const QStringList& keys, bool replace)
{
    if (m_autoTranslating) return false;
    if (m_currentLanguage == QLatin1String("en")) return true;
    const QSet<QString> previous = m_userOverrides;
    const QSet<QString> previousGenerated = m_aiGenerated;
    const auto previousAiTranslations = m_aiTranslations;
    if (replace) {
        m_userOverrides.clear();
        m_aiGenerated.clear();
        m_aiTranslations.clear();
    }
    for (const QString& key : keys) {
        if (m_translations.contains(key)) {
            m_userOverrides.insert(key);
            m_aiGenerated.remove(key);
        }
    }
    if (saveUserOverrides() && saveAiTranslations()) {
        ++m_translationVersion;
        emit translationsChanged();
        return true;
    }
    m_userOverrides = previous;
    m_aiGenerated = previousGenerated;
    m_aiTranslations = previousAiTranslations;
    return false;
}

QString TranslationManager::writeTranslationExport(const FileSnapshot& snapshot, const QString& filePath)
{
    if (snapshot.loadFailed) return QStringLiteral("failedLoad");
    QJsonObject translations;
    for (auto it = snapshot.translations.constBegin(); it != snapshot.translations.constEnd(); ++it)
        translations.insert(it.key(), it.value());
    QJsonObject root = QJsonObject::fromVariantMap(snapshot.metadata);
    root.insert(QStringLiteral("language"), snapshot.currentLanguage);
    root.insert(QStringLiteral("translations"), translations);
    const QString error = validateTranslationFile(root);
    if (!error.isEmpty()) return error;
    const QByteArray payload = QJsonDocument(root).toJson();
    if (payload.size() > TranslationCatalog::MaximumPayloadBytes) return QStringLiteral("sizeLimit");
    return writeTranslationPayload(filePath, payload);
}

void TranslationManager::addLanguageToBackup(QJsonObject& backup, const FileSnapshot& snapshot)
{
    QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("language.json"));
    const QString error = directory.isValid() ? writeTranslationExport(snapshot, path)
                                               : QStringLiteral("writeFailed");
    QFile file(path);
    if (error.isEmpty() && file.open(QIODevice::ReadOnly)) {
        const QJsonDocument language = QJsonDocument::fromJson(file.readAll());
        if (language.isObject()) {
            QJsonArray overrides;
            for (const QString& key : snapshot.userOverrides)
                if (snapshot.translations.contains(key)) overrides.append(key);
            backup.insert(QStringLiteral("language"), snapshot.currentLanguage);
            backup.insert(QStringLiteral("languageTranslation"), language.object());
            backup.insert(QStringLiteral("languageOverrides"), overrides);
        }
    }
    if (!backup.contains(QStringLiteral("languageTranslation")))
        backup.insert(QStringLiteral("languageTranslationError"), true);
}

bool TranslationManager::readBackupOverrides(const QJsonObject& language, const QJsonValue& value,
                                             QStringList* keys)
{
    if (!keys || !value.isArray()) return false;
    const QJsonArray array = value.toArray();
    const QJsonObject translations = language.value(QStringLiteral("translations")).toObject();
    if (array.size() > TranslationCatalog::MaximumEntries) return false;
    for (const QJsonValue& item : array) {
        if (!item.isString() || item.toString().size() > TranslationCatalog::MaximumKeyLength
            || !translations.contains(item.toString())) return false;
        keys->append(item.toString());
    }
    return true;
}

bool TranslationManager::exportTranslation(const QString& filePath)
{
    const QString error = writeTranslationExport(captureFileSnapshot(), filePath);
    if (error.isEmpty()) return true;
    m_lastError = tr("The translations could not be exported. Check the language file and destination.");
    emit lastErrorChanged();
    return false;
}

TranslationManager::PreparedImport TranslationManager::prepareTranslationImport(
    const FileSnapshot& snapshot, const QString& filePath, const QString& expectedLanguage, bool replace)
{
    PreparedImport prepared;
    prepared.baseLanguage = snapshot.currentLanguage;
    prepared.baseRevision = snapshot.revision;
    const auto refuse = [&prepared](const QString& reason) {
        prepared.reason = reason;
        return prepared;
    };
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0
        || file.size() > TranslationCatalog::MaximumPayloadBytes)
        return refuse(QStringLiteral("readFailed"));
    const QByteArray data = file.read(TranslationCatalog::MaximumPayloadBytes + 1);
    const bool inputRead = file.error() == QFileDevice::NoError
        && data.size() <= TranslationCatalog::MaximumPayloadBytes && data.size() == file.size();
    file.close();
    if (!inputRead)
        return refuse(QStringLiteral("readFailed"));
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return refuse(QStringLiteral("invalidSchema"));
    const QJsonObject root = document.object();
    const QString schemaError = validateTranslationFile(root);
    if (!schemaError.isEmpty())
        return refuse(schemaError);
    const QString langCode = root.value(QStringLiteral("language")).toString();
    prepared.language = langCode;
    if (!expectedLanguage.isEmpty() && langCode != expectedLanguage)
        return refuse(QStringLiteral("languageMismatch"));
    const QJsonObject incoming = root.value(QStringLiteral("translations")).toObject();
    for (auto it = incoming.begin(); it != incoming.end(); ++it) {
        const QString source = snapshot.registry.value(it.key());
        const QString text = it.value().toString();
        // Placeholders only: a symbols-only value may be the user's own choice, and refusing
        // here fails a whole backup restore.
        if (!source.isEmpty() && !text.isEmpty() && placeholderSet(source) != placeholderSet(text))
            return refuse(QStringLiteral("invalidPlaceholders"));
    }
    const QString destPath = snapshot.directory + QLatin1Char('/') + langCode + QStringLiteral(".json");
    QJsonObject merged;
    QFile existing(destPath);
    if (!replace && existing.exists()) {
        if (!existing.open(QIODevice::ReadOnly) || existing.size() <= 0
            || existing.size() > TranslationCatalog::MaximumPayloadBytes)
            return refuse(QStringLiteral("existingFileInvalid"));
        const QByteArray localData = existing.read(TranslationCatalog::MaximumPayloadBytes + 1);
        const bool localRead = existing.error() == QFileDevice::NoError
            && localData.size() <= TranslationCatalog::MaximumPayloadBytes && localData.size() == existing.size();
        existing.close();
        const QJsonDocument localDocument = QJsonDocument::fromJson(localData, &parseError);
        if (!localRead || parseError.error != QJsonParseError::NoError || !localDocument.isObject()
            || !validateTranslationFile(localDocument.object()).isEmpty()
            || localDocument.object().value(QStringLiteral("language")).toString() != langCode)
            return refuse(QStringLiteral("existingFileInvalid"));
        merged = localDocument.object().value(QStringLiteral("translations")).toObject();
    }
    // Missing keys remain local; importing an older backup never deletes later work.
    for (auto it = incoming.begin(); it != incoming.end(); ++it)
        merged.insert(it.key(), it.value());
    prepared.destination = destPath;
    prepared.importedEntries = static_cast<int>(incoming.size());
    prepared.aiGenerated = replace ? QSet<QString>{} : snapshot.aiGenerated;
    prepared.metadata = {{QStringLiteral("displayName"), root.value(QStringLiteral("displayName")).toString(langCode)},
        {QStringLiteral("nativeName"), root.value(QStringLiteral("nativeName")).toString(langCode)},
        {QStringLiteral("isRtl"), root.value(QStringLiteral("isRtl")).toBool(false)},
        {QStringLiteral("isRemote"), false}};
    for (auto it = merged.constBegin(); it != merged.constEnd(); ++it)
        prepared.translations.insert(it.key(), it.value().toString());
    if (langCode == snapshot.currentLanguage && langCode != QLatin1String("en"))
        propagateTranslationValues(snapshot.registry, prepared.translations, prepared.aiGenerated);
    QMap<QString, bool> unique;
    for (auto it = snapshot.registry.constBegin(); it != snapshot.registry.constEnd(); ++it) {
        const bool translated = !prepared.translations.value(it.key()).isEmpty();
        if (!it.value().trimmed().isEmpty() && !translated) ++prepared.untranslatedCount;
        unique[it.value()] = unique.value(it.value(), false) || translated;
    }
    prepared.uniqueStringCount = static_cast<int>(unique.size());
    for (bool translated : std::as_const(unique))
        if (!translated) ++prepared.uniqueUntranslatedCount;
    QJsonObject output = root;
    merged = {};
    for (auto it = prepared.translations.constBegin(); it != prepared.translations.constEnd(); ++it)
        merged.insert(it.key(), it.value());
    output.insert(QStringLiteral("translations"), merged);
    const QString mergedError = validateTranslationFile(output);
    if (!mergedError.isEmpty()) return refuse(mergedError);
    prepared.payload = QJsonDocument(output).toJson();
    if (prepared.payload.size() > TranslationCatalog::MaximumPayloadBytes)
        return refuse(QStringLiteral("sizeLimit"));
    return prepared;
}

QVariantMap TranslationManager::commitTranslationImport(const PreparedImport& prepared)
{
    QVariantMap result{{QStringLiteral("success"), false}, {QStringLiteral("reason"), QString()},
        {QStringLiteral("language"), prepared.language}, {QStringLiteral("translationsSaved"), false},
        {QStringLiteral("metadataSaved"), false}, {QStringLiteral("importedEntries"), 0}};
    QString error = prepared.reason;
    if (m_autoTranslating)
        error = QStringLiteral("busy");
    if (prepared.baseLanguage != m_currentLanguage || prepared.baseRevision != m_catalogRevision)
        error = QStringLiteral("staleContext");
    // Discrete guarded commit only; parsing/merging/serialization run off-thread.
    // Mac populated-registry fixture, 4k/10k entries: median/worst core commit
    // 3.360/3.907 ms and 8.069/8.989 ms (tst_translationsourcedrift, 2026-10-23).
    if (error.isEmpty()) error = writeTranslationPayload(prepared.destination, prepared.payload);
    if (!error.isEmpty()) {
        result.insert(QStringLiteral("reason"), error);
        m_lastError = tr("The translation file could not be imported. The language data is unchanged.");
        emit lastErrorChanged();
        return result;
    }
    result.insert(QStringLiteral("translationsSaved"), true);
    result.insert(QStringLiteral("importedEntries"), prepared.importedEntries);
    m_languageMetadata[prepared.language] = prepared.metadata;
    const bool metadataSaved = saveLanguageMetadata();
    result.insert(QStringLiteral("metadataSaved"), metadataSaved);
    result.insert(QStringLiteral("success"), metadataSaved);
    result.insert(QStringLiteral("reason"), metadataSaved ? QString() : QStringLiteral("metadataWriteFailed"));
    m_availableLanguages = m_languageMetadata.keys();
    if (prepared.language == m_currentLanguage) {
        m_translations = prepared.translations;
        m_aiGenerated = prepared.aiGenerated;
        m_translationsLoadFailed = false;
        m_untranslatedCount = prepared.untranslatedCount;
        ++m_translationVersion;
        emit untranslatedCountChanged();
        emit translationsChanged();
    }
    emit availableLanguagesChanged();
    return result;
}

QVariantMap TranslationManager::importTranslation(const QString& filePath, const QString& expectedLanguage)
{
    return commitTranslationImport(prepareTranslationImport(captureFileSnapshot(), filePath, expectedLanguage));
}

QJsonObject TranslationManager::currentLanguageDocument(const QJsonObject& translations) const
{
    QJsonObject root;
    root["language"] = m_currentLanguage;
    root["displayName"] = getLanguageDisplayName(m_currentLanguage);
    root["nativeName"] = getLanguageNativeName(m_currentLanguage);
    root["isRtl"] = isRtlLanguage(m_currentLanguage);
    root["translations"] = translations;
    return root;
}

void TranslationManager::submitTranslation()
{
    if (m_uploading) {
        // A silent return would stall a batch with m_batchProcessing stuck true for the process.
        DIAG_WARN(APP, "TranslationManager") << "submitTranslation ignored - an upload is already in progress for"
                   << m_currentLanguage;
        emit translationSubmitted(false, tr("An upload is already in progress."));
        return;
    }

    // The upload replaces the SERVER's copy for every user of this language, and the batch
    // uploads without asking.
    if (m_translationsLoadFailed) {
        DIAG_WARN(APP, "TranslationManager") << "Refusing to upload" << m_currentLanguage
                   << "- its local file could not be read, so the in-memory map is empty by"
                   << "failure. Publishing it would overwrite the community copy with nothing.";
        m_lastError = tr("The %1 file could not be read, so nothing was uploaded.")
                          .arg(m_currentLanguage);
        emit lastErrorChanged();
        emit translationSubmitted(false, m_lastError);
        return;
    }

    if (m_currentLanguage == "en") {
        m_lastError = "Cannot submit English - it's the base language";
        emit lastErrorChanged();
        emit translationSubmitted(false, m_lastError);
        return;
    }

    // A value the merge would refuse is not sent, or a stale local one outlives any server repair.
    QJsonObject translations;
    int withheld = 0;
    for (auto it = m_translations.constBegin(); it != m_translations.constEnd(); ++it) {
        if (const QString defect = translationDefect(m_stringRegistry.value(it.key()), it.value());
            !defect.isEmpty()) {
            DIAG_WARN(APP, "TranslationManager").noquote() << "Not uploading translation for" << it.key()
                                 << "-" << defect << ". source=" << m_stringRegistry.value(it.key())
                                 << "value=" << it.value();
            ++withheld;
            continue;
        }
        translations[it.key()] = it.value();
    }
    if (withheld > 0)
        DIAG_WARN(APP, "TranslationManager") << "Upload of" << m_currentLanguage << "withheld"
                                             << withheld << "broken string(s)";
    if (translations.isEmpty() && withheld > 0) {
        m_lastError = tr("None of the %1 translations fit the English text, so nothing was uploaded.")
                          .arg(m_currentLanguage);
        emit lastErrorChanged();
        emit translationSubmitted(false, m_lastError);
        return;
    }
    m_uploadWithheld = withheld;
    const QJsonObject root = currentLanguageDocument(translations);

    m_pendingUploadData = QJsonDocument(root).toJson();
    m_uploadingLangCode = m_currentLanguage;

    m_uploading = true;
    emit uploadingChanged();

    QString uploadUrlEndpoint = QString("%1/v1/translations/upload-url?lang=%2").arg(TRANSLATION_API_BASE, m_currentLanguage);
    QNetworkRequest request{QUrl(uploadUrlEndpoint)};
    QNetworkReply* reply = m_networkManager->get(request);

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onUploadUrlReceived(reply);
    });

    DIAG_DEBUG(APP, "TranslationManager") << "Requesting upload URL from:" << uploadUrlEndpoint;
}

void TranslationManager::onUploadUrlReceived(QNetworkReply* reply)
{
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        m_uploading = false;
        const int statusCodeFinal = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        m_lastError = statusCodeFinal == 429
            ? QString("Upload limit reached. The server allows a limited number of translation "
                      "uploads per hour — try again in up to %1 minutes.")
                  .arg(RATE_LIMIT_WINDOW_MINUTES)
            : QString("Failed to get upload URL: %1").arg(reply->errorString());
        emit uploadingChanged();
        emit lastErrorChanged();
        emit translationSubmitted(false, m_lastError);
        DIAG_WARN(APP, "TranslationManager") << m_lastError;
        return;
    }

    QByteArray data = reply->readAll();
    QJsonDocument doc = QJsonDocument::fromJson(data);

    if (!doc.isObject()) {
        m_uploading = false;
        m_lastError = "Invalid response from upload server";
        emit uploadingChanged();
        emit lastErrorChanged();
        emit translationSubmitted(false, m_lastError);
        return;
    }

    QJsonObject root = doc.object();
    QString uploadUrl = root["url"].toString();

    if (uploadUrl.isEmpty()) {
        m_uploading = false;
        m_lastError = "No upload URL in response";
        emit uploadingChanged();
        emit lastErrorChanged();
        emit translationSubmitted(false, m_lastError);
        return;
    }

    QNetworkRequest uploadRequest{QUrl(uploadUrl)};
    uploadRequest.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkReply* uploadReply = m_networkManager->put(uploadRequest, m_pendingUploadData);

    connect(uploadReply, &QNetworkReply::finished, this, [this, uploadReply]() {
        onTranslationUploaded(uploadReply);
    });

    DIAG_DEBUG(APP, "TranslationManager") << "Uploading translation to S3...";
}

void TranslationManager::onTranslationUploaded(QNetworkReply* reply)
{
    reply->deleteLater();
    m_uploading = false;
    m_pendingUploadData.clear();
    emit uploadingChanged();

    if (reply->error() != QNetworkReply::NoError) {
        m_lastError = QString("Failed to upload translation: %1").arg(reply->errorString());
        emit lastErrorChanged();
        emit translationSubmitted(false, m_lastError);
        DIAG_WARN(APP, "TranslationManager") << m_lastError;
        return;
    }

    // Name the language that was uploaded, not the one selected now.
    QString message = tr("Translation for %1 submitted successfully! Thank you for contributing.")
                          .arg(getLanguageDisplayName(m_uploadingLangCode.isEmpty() ? m_currentLanguage : m_uploadingLangCode));
    if (m_uploadWithheld > 0)
        message += QLatin1Char(' ') + tr("%1 string(s) were not uploaded because they do not fit the English text.")
                                          .arg(m_uploadWithheld);
    emit translationSubmitted(true, message);
    DIAG_DEBUG(APP, "TranslationManager") << message;
}

// --- Utility ---

bool TranslationManager::isRtlLanguage(const QString& langCode) const
{
    if (m_languageMetadata.contains(langCode)) {
        return m_languageMetadata[langCode]["isRtl"].toBool();
    }

    static const QStringList rtlLanguages = {"ar", "he", "fa", "ur"};
    return rtlLanguages.contains(langCode);
}

bool TranslationManager::isRemoteLanguage(const QString& langCode) const
{
    if (m_languageMetadata.contains(langCode)) {
        return m_languageMetadata[langCode]["isRemote"].toBool();
    }
    return false;
}

bool TranslationManager::communityLanguageAvailable(const QString& langCode) const
{
    return !m_communityCatalogKnown || m_communityLanguages.contains(langCode);
}

bool TranslationManager::needsCommunityDownload(const QString& langCode) const
{
    if (langCode == QLatin1String("en")) return false;
    return isRemoteLanguage(langCode)
        || (m_communityCatalogKnown && m_communityLanguages.contains(langCode)
            && !QFile::exists(languageFilePath(langCode)));
}

int TranslationManager::getTranslationPercent(const QString& langCode) const
{
    if (langCode == "en") {
        return 100;
    }

    int total = 0;
    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        if (!it.value().trimmed().isEmpty()) {
            total++;
        }
    }
    if (total == 0) return 0;

    if (langCode == m_currentLanguage) {
        int translated = total - m_untranslatedCount;
        return (translated * 100) / total;
    }

    QFile file(languageFilePath(langCode));
    if (!file.open(QIODevice::ReadOnly)) {
        return 0;
    }

    QByteArray data = file.readAll();
    file.close();

    QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) {
        return 0;
    }

    QJsonObject root = doc.object();
    QJsonObject translations = root["translations"].toObject();

    int translated = 0;
    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        if (it.value().trimmed().isEmpty()) continue;
        if (translations.contains(it.key()) && !translations.value(it.key()).toString().isEmpty()) {
            translated++;
        }
    }

    return (translated * 100) / total;
}

QVariantList TranslationManager::getGroupedStringsPage(int offset, int limit) const
{
    QVariantList result;
    if (offset < 0 || limit <= 0)
        return result;
    int eligibleIndex = 0;
    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        QString key = it.key();
        QString fallback = it.value();

        if (fallback.trimmed().isEmpty()) continue;
        if (eligibleIndex++ < offset) continue;
        if (result.size() >= limit) break;

        QString translation = m_translations.value(key);
        bool isAiGen = m_aiGenerated.contains(key);

        QString aiTranslation = m_aiTranslations.value(fallback.trimmed());
        if (aiTranslation.isEmpty()) {
            aiTranslation = m_aiTranslations.value(fallback);
        }

        result.append(QVariantMap{
            {"key", key},
            {"fallback", fallback},
            {"translation", translation},
            {"aiTranslation", aiTranslation},
            {"isTranslated", !translation.isEmpty()},
            {"isAiGenerated", isAiGen},
            // Keep these for compatibility with QML that might use them
            {"keyCount", 1},
            {"isSplit", false}
        });
    }

    return result;
}

int TranslationManager::groupedStringCount() const
{
    int count = 0;
    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        if (!it.value().trimmed().isEmpty())
            ++count;
    }
    return count;
}

QStringList TranslationManager::getKeysForFallback(const QString& fallback) const
{
    QStringList keys;
    QString normalizedFallback = fallback.trimmed();
    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        if (it.value().trimmed() == normalizedFallback) {
            keys.append(it.key());
        }
    }
    return keys;
}

bool TranslationManager::setGroupTranslation(const QString& fallback, const QString& translation)
{
    QStringList keys = getKeysForFallback(fallback);
    if (keys.isEmpty())
        return false;

    QMap<QString, QString> previous;
    QSet<QString> previouslyAiGenerated;
    const QSet<QString> previousOverrides = m_userOverrides;
    for (const QString& key : keys) {
        if (m_translations.contains(key))
            previous[key] = m_translations.value(key);
        if (m_aiGenerated.contains(key))
            previouslyAiGenerated.insert(key);
    }

    // An override is what stops the startup language update from replacing the edit.
    // Clearing a translation gives the key back to the community file.
    for (const QString& key : keys) {
        if (translation.isEmpty()) {
            m_translations.remove(key);
            m_userOverrides.remove(key);
        } else {
            m_translations[key] = translation;
            m_userOverrides.insert(key);
        }
        m_aiGenerated.remove(key);
    }

    if (!saveTranslations()) {
        // Roll back rather than display an edit that was not kept.
        for (const QString& key : keys) {
            if (previous.contains(key))
                m_translations[key] = previous.value(key);
            else
                m_translations.remove(key);
            if (previouslyAiGenerated.contains(key))
                m_aiGenerated.insert(key);
        }
        m_userOverrides = previousOverrides;
        DIAG_WARN(APP, "TranslationManager") << "Edit of" << fallback.left(40) << "was NOT saved and has been rolled back";
        emit translationsChanged();
        return false;
    }
    if (!saveUserOverrides()) {
        DIAG_WARN(APP, "TranslationManager") << "Edit of" << fallback.left(40) << "was saved but its user-override marker was"
                   << "NOT; a language update could overwrite it";
    }

    // Here, not in the caller: the synchronous translationsChanged() below makes
    // StringBrowserPage refresh its model, destroying the calling delegate mid-function
    // ("TranslationManager is not defined"), so caller code after this call cannot run.
    if (!translation.isEmpty() && m_currentLanguage != QLatin1String("en"))
        clearAiTranslation(fallback);

    recalculateUntranslatedCount();
    m_translationVersion++;
    emit translationsChanged();
    return true;
}

int TranslationManager::uniqueStringCount() const
{
    QSet<QString> uniqueFallbacks;
    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        uniqueFallbacks.insert(it.value());
    }
    return static_cast<int>(uniqueFallbacks.size());
}

int TranslationManager::uniqueUntranslatedCount() const
{
    // Untranslated means NO key with that fallback is translated.
    QMap<QString, bool> fallbackTranslated;

    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        QString fallback = it.value();
        QString translation = m_translations.value(it.key());

        if (!fallbackTranslated.contains(fallback)) {
            fallbackTranslated[fallback] = !translation.isEmpty();
        } else if (!translation.isEmpty()) {
            fallbackTranslated[fallback] = true;
        }
    }

    int untranslated = 0;
    for (auto it = fallbackTranslated.constBegin(); it != fallbackTranslated.constEnd(); ++it) {
        if (!it.value()) {
            untranslated++;
        }
    }

    return untranslated;
}

// --- Private helpers ---

void TranslationManager::loadTranslations()
{
    m_translations.clear();

    // "No file" and "unreadable file" must stay distinguishable: merging a download into a
    // wrongly-empty map REPLACES the user's file, and a corrupt file shows 0%, which invites Update.
    m_translationsLoadFailed = false;

    // English too: it holds customizations.
    QFile file(languageFilePath(m_currentLanguage));
    if (!file.exists()) {
        DIAG_DEBUG(APP, "TranslationManager") << "No translation file for:" << m_currentLanguage;
        return;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        DIAG_WARN(APP, "TranslationManager") << "Translation file for" << m_currentLanguage << "exists but cannot be read:"
                   << file.errorString() << "- refusing to treat it as empty";
        m_translationsLoadFailed = true;
        return;
    }

    QByteArray data = file.readAll();
    file.close();

    QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) {
        DIAG_WARN(APP, "TranslationManager") << "Invalid translation file for:" << m_currentLanguage
                   << "- refusing to treat it as empty";
        m_translationsLoadFailed = true;
        return;
    }

    QJsonObject root = doc.object();
    QJsonObject translations = root["translations"].toObject();

    for (auto it = translations.constBegin(); it != translations.constEnd(); ++it) {
        m_translations[it.key()] = it.value().toString();
    }

    DIAG_DEBUG(APP, "TranslationManager") << "Loaded" << m_translations.size() << "translations for:" << m_currentLanguage;
}

// QSaveFile: a plain QFile opened WriteOnly truncates before the first new byte is written.
bool TranslationManager::writeJsonFile(const QString& path, const QJsonDocument& doc,
                                       const QString& what)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        DIAG_WARN(APP, "TranslationManager") << "Failed to open" << path << "for writing:" << file.errorString()
                   << "-" << what << "NOT saved";
        m_lastError = tr("Could not save %1.").arg(what);
        emit lastErrorChanged();
        return false;
    }
    file.write(doc.toJson());
    if (!file.commit()) {
        DIAG_WARN(APP, "TranslationManager") << "Failed to commit" << path << ":" << file.errorString()
                   << "-" << what << "NOT saved; the previous file is intact";
        m_lastError = tr("Could not save %1 (the previous file is unchanged).").arg(what);
        emit lastErrorChanged();
        return false;
    }
    return true;
}

bool TranslationManager::saveTranslations()
{
    // A corrupt file shows 0%, and both things the UI invites at 0% (editing a string, AI
    // Translate after spending money) land here.
    if (m_translationsLoadFailed) {
        DIAG_WARN(APP, "TranslationManager") << "Refusing to save" << m_currentLanguage
                   << "- its local file could not be read, so the in-memory map is empty by"
                   << "failure rather than by fact. Writing it would replace the file with"
                   << "nothing. Repair or delete" << languageFilePath(m_currentLanguage);
        m_lastError = tr("The %1 file could not be read earlier, so nothing was saved over it. "
                         "Repair or delete that file, then restart.").arg(m_currentLanguage);
        emit lastErrorChanged();
        return false;
    }

    QJsonObject translations;
    for (auto it = m_translations.constBegin(); it != m_translations.constEnd(); ++it) {
        translations[it.key()] = it.value();
    }
    const QJsonObject root = currentLanguageDocument(translations);

    // QSaveFile: this writer runs on every edit and AI pass, so it is the likeliest to produce
    // the truncated file the load guard has to detect.
    const QString path = languageFilePath(m_currentLanguage);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        DIAG_WARN(APP, "TranslationManager") << "Failed to open" << path << "for writing:" << file.errorString()
                   << "- translations NOT saved";
        m_lastError = tr("Could not save translations for %1.").arg(m_currentLanguage);
        emit lastErrorChanged();
        return false;
    }
    file.write(QJsonDocument(root).toJson());
    if (!file.commit()) {
        DIAG_WARN(APP, "TranslationManager") << "Failed to commit" << path << ":" << file.errorString()
                   << "- the previous file is intact";
        m_lastError = tr("Could not save translations for %1 (the previous file is unchanged).")
                          .arg(m_currentLanguage);
        emit lastErrorChanged();
        return false;
    }
    return true;
}

void TranslationManager::loadLanguageMetadata()
{
    QString metaPath = translationsDir() + "/languages_meta.json";
    QFile file(metaPath);

    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }

    QByteArray data = file.readAll();
    file.close();

    QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) {
        return;
    }

    QJsonObject root = doc.object();
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        m_languageMetadata[it.key()] = it.value().toObject().toVariantMap();
    }
}

bool TranslationManager::saveLanguageMetadata()
{
    QJsonObject root;
    for (auto it = m_languageMetadata.constBegin(); it != m_languageMetadata.constEnd(); ++it) {
        root[it.key()] = QJsonObject::fromVariantMap(it.value());
    }

    QString metaPath = translationsDir() + "/languages_meta.json";
    return writeJsonFile(metaPath, QJsonDocument(root), tr("the language list"));
}

void TranslationManager::loadStringRegistry()
{
    QString regPath = translationsDir() + "/string_registry.json";
    QFile file(regPath);

    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }

    QByteArray data = file.readAll();
    file.close();

    QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) {
        return;
    }

    QJsonObject root = doc.object();
    QJsonObject strings = root["strings"].toObject();

    for (auto it = strings.constBegin(); it != strings.constEnd(); ++it) {
        QString key = it.key();
        QString fallback = it.value().toString();
        if (key.trimmed().isEmpty() || fallback.trimmed().isEmpty()) {
            continue;
        }
        m_stringRegistry[key] = fallback;
    }
}

QString TranslationManager::unescapeQmlLiteral(const QString& literal)
{
    QString out;
    out.reserve(literal.size());
    for (qsizetype i = 0; i < literal.size(); ++i) {
        if (literal[i] != u'\\' || i + 1 >= literal.size()) {
            out += literal[i];
            continue;
        }
        const QChar esc = literal[++i];
        switch (esc.unicode()) {
        case u'n':  out += u'\n'; break;
        case u't':  out += u'\t'; break;
        case u'r':  out += u'\r'; break;
        case u'"':  out += u'"';  break;
        case u'\'': out += u'\''; break;
        case u'\\': out += u'\\'; break;
        case u'u': {
            bool ok = false;
            const char16_t cp = literal.mid(i + 1, 4).toUShort(&ok, 16);
            if (ok && i + 4 < literal.size()) {
                out += QChar(cp);
                i += 4;
                break;
            }
            out += u'\\';
            out += esc;
            break;
        }
        default:
            // Deliberately verbatim; see the header.
            out += u'\\';
            out += esc;
            break;
        }
    }
    return out;
}

bool TranslationManager::noteSourceString(const QString& key, const QString& fallback)
{
    const auto existing = m_stringRegistry.constFind(key);
    if (existing == m_stringRegistry.constEnd()) {
        m_stringRegistry[key] = fallback;
        advanceCatalogRevision();
        return true;
    }

    // Exact compare first: this runs for every string on every render, and trimmed() allocates
    // twice. Trimming keeps a re-indented multi-line fallback from counting as a rewrite.
    const QString previous = existing.value();
    if (previous == fallback || previous.trimmed() == fallback.trimmed())
        return false;

    m_stringRegistry[key] = fallback;
    advanceCatalogRevision();

    // No save here (the 5 s batch does it): this runs inside text bindings, a full registry write measured 14 ms on an
    // M-series Mac debug build, and a Tr whose key and fallback switched on one condition passed
    // a mismatched pair through here on every flip (#1976 follow-up).

    // Report, do NOT touch the translation. 26 keys have two fallbacks in the SAME build (every
    // beanbase.details.* label, "Elevation" vs "Elevation:" between BeanBaseDetailsPopup and
    // ChangeBeansDialog; common.accessibility.dismissDialog, "Close dialog" vs "Dismiss dialog"
    // across eleven files). They oscillate, so dropping would destroy their translations every
    // launch (11 German strings on the first real run). Measured: 52 keys of genuine drift,
    // mostly cosmetic, against 26 keys of permanent damage from dropping.
    if (m_translations.contains(key)) {
        DIAG_WARN(APP, "TranslationManager").noquote()
            << "source text changed for" << key
            << "— its" << m_currentLanguage << "translation still renders the OLD text."
            << "Repeats for the same key mean two QML sites disagree about this key's English,"
            << "not that it was rewritten."
            << "\n    was:" << previous.left(80)
            << "\n    now:" << fallback.left(80);
    }
    return true;
}

bool TranslationManager::saveStringRegistry()
{
    QJsonObject root;
    root["version"] = "1.0";

    QJsonObject strings;
    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        if (it.key().trimmed().isEmpty() || it.value().trimmed().isEmpty()) {
            continue;
        }
        strings[it.key()] = it.value();
    }
    root["strings"] = strings;

    QString regPath = translationsDir() + "/string_registry.json";
    return writeJsonFile(regPath, QJsonDocument(root), tr("the string registry"));
}

void TranslationManager::propagateTranslationsToAllKeys()
{
    if (m_currentLanguage == "en") return;

    const int propagated = propagateTranslationValues(m_stringRegistry, m_translations, m_aiGenerated);

    if (propagated > 0) {
        // Runs during a recount with no translationsChanged emit, but remote readers see the copies.
        advanceCatalogRevision();
        DIAG_DEBUG(APP, "TranslationManager") << "Propagated translations to" << propagated << "keys";
        // Tolerable discard: the copies are recomputed at every launch, and their sources are
        // already on disk.
        (void)saveTranslations();
    }
}

void TranslationManager::recalculateUntranslatedCount()
{
    // Covers keys registered after AI translation ran.
    propagateTranslationsToAllKeys();

    // For English this counts uncustomized strings.
    int count = 0;
    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        if (it.value().trimmed().isEmpty()) continue;

        if (!m_translations.contains(it.key()) || m_translations.value(it.key()).isEmpty()) {
            count++;
        }
    }
    m_untranslatedCount = count;
    emit untranslatedCountChanged();
}

// --- AI Auto-Translation ---

bool TranslationManager::canAutoTranslate() const
{
    if (m_currentLanguage == "en") return false;
    if (m_autoTranslating) return false;

    return selectedProviderConfigured();
}

// The same test as each provider's isConfigured(), which this file cannot reach.
bool TranslationManager::selectedProviderConfigured() const
{
    const auto* ai = m_settings->ai();
    const QString provider = ai->aiProvider();
    if (provider == QLatin1String("openai")) return !ai->openaiApiKey().isEmpty();
    if (provider == QLatin1String("anthropic")) return !ai->anthropicApiKey().isEmpty();
    if (provider == QLatin1String("gemini")) return !ai->geminiApiKey().isEmpty();
    if (provider == QLatin1String("ollama")) return !ai->ollamaEndpoint().isEmpty() && !ai->ollamaModel().isEmpty();
    return false;
}

void TranslationManager::autoTranslate()
{
    startAutoTranslate(false);
}

void TranslationManager::retranslateAll()
{
    startAutoTranslate(true);
}

void TranslationManager::startAutoTranslate(bool retranslate)
{
    if (!canAutoTranslate()) {
        m_lastError = "AI provider not configured. Set up an AI provider in Settings.";
        emit lastErrorChanged();
        emit autoTranslateFinished(false, m_lastError);
        return;
    }
    m_retranslatingAll = retranslate;

    // Unique trimmed fallbacks: translate once, apply to all keys.
    QSet<QString> seenFallbacks;
    m_stringsToTranslate.clear();

    for (auto it = m_stringRegistry.constBegin(); it != m_stringRegistry.constEnd(); ++it) {
        QString fallback = it.value();
        QString normalizedFallback = fallback.trimmed();

        bool hasTranslation = false;
        for (auto keyIt = m_stringRegistry.constBegin(); keyIt != m_stringRegistry.constEnd(); ++keyIt) {
            if (keyIt.value().trimmed() == normalizedFallback && !m_translations.value(keyIt.key()).isEmpty()) {
                hasTranslation = true;
                break;
            }
        }

        if ((m_retranslatingAll || !hasTranslation) && !normalizedFallback.isEmpty()
            && !seenFallbacks.contains(normalizedFallback)) {
            seenFallbacks.insert(normalizedFallback);
            m_stringsToTranslate.append(QVariantMap{
                {"key", normalizedFallback},  // grouped by fallback, not by registry key
                {"fallback", normalizedFallback}
            });
        }
    }

    if (m_stringsToTranslate.isEmpty()) {
        emit autoTranslateFinished(true, "All strings are already translated!");
        return;
    }

    m_translationRunId++;
    m_autoTranslating = true;
    m_autoTranslateCancelled = false;
    m_autoTranslateProgress = 0;
    m_autoTranslateParseFailures = 0;
    m_autoTranslateRejected = 0;
    m_autoTranslateFatal = false;
    m_autoTranslateTotal = static_cast<int>(m_stringsToTranslate.size());
    m_pendingBatchCount = 0;
    emit autoTranslatingChanged();
    emit autoTranslateProgressChanged();

    QString provider = getActiveProvider();
    DIAG_DEBUG(APP, "TranslationManager") << "=== AUTO-TRANSLATE START (run" << m_translationRunId << ") ===";
    DIAG_DEBUG(APP, "Language") << m_currentLanguage;
    DIAG_DEBUG(APP, "Provider") << provider << (m_batchProcessing ? "(batch mode)" : "(single mode)");
    DIAG_DEBUG(APP, "TranslationManager") << "Registry total:" << m_stringRegistry.size() << "keys";
    DIAG_DEBUG(APP, "TranslationManager") << "Translations loaded:" << m_translations.size();
    DIAG_DEBUG(APP, "TranslationManager") << "AI cache loaded:" << m_aiTranslations.size();
    DIAG_DEBUG(APP, "TranslationManager") << "Unique fallbacks:" << uniqueStringCount();
    DIAG_DEBUG(APP, "TranslationManager") << "Unique untranslated:" << uniqueUntranslatedCount();
    DIAG_DEBUG(APP, "TranslationManager") << "Strings to translate:" << m_autoTranslateTotal;

    while (!m_stringsToTranslate.isEmpty() && !m_autoTranslateCancelled) {
        sendNextAutoTranslateBatch();
    }

    DIAG_DEBUG(APP, "TranslationManager") << "Fired" << m_pendingBatchCount << "parallel batch requests";
}

void TranslationManager::cancelAutoTranslate()
{
    if (m_autoTranslating) {
        m_autoTranslateCancelled = true;
        // Fatal to the whole run, or the batch starts the NEXT language on the user's paid key.
        m_autoTranslateFatal = true;
        m_autoTranslating = false;
        emit autoTranslatingChanged();
        emit autoTranslateFinished(false, "Translation cancelled");
    }
}

void TranslationManager::sendNextAutoTranslateBatch()
{
    if (m_autoTranslateCancelled || m_stringsToTranslate.isEmpty()) {
        return;
    }

    QVariantList batch;
    int batchSize = static_cast<int>(qMin(static_cast<qsizetype>(AUTO_TRANSLATE_BATCH_SIZE), m_stringsToTranslate.size()));
    for (int i = 0; i < batchSize; i++) {
        batch.append(m_stringsToTranslate.takeFirst());
    }

    QString prompt = buildTranslationPrompt(batch);
    QString provider = getActiveProvider();

    DIAG_DEBUG(APP, "TranslationManager") << "Sending batch of" << batch.size() << "strings to" << provider
             << "for language" << m_currentLanguage;

    QNetworkRequest request;
    QByteArray postData;

    if (provider == "openai") {
        request = AIRequestShape::openAIRequest(m_settings->ai()->openaiEndpoint(), m_settings->ai()->openaiApiKey(),
                                                QStringLiteral("/v1/chat/completions"), 0);

        QJsonObject json;
        const QString openaiModel = translationModelFor(provider, QString());
        json["model"] = openaiModel;
        // A rejected sampling parameter 400s every batch; see airequestshape.h.
        AIRequestShape::setOpenAITemperature(json, openaiModel, 0.3);
        QJsonArray messages;
        QJsonObject msg;
        msg["role"] = "user";
        msg["content"] = prompt;
        messages.append(msg);
        json["messages"] = messages;
        // Same reasoning-off rule the advisor applies.
        AIRequestShape::disableOpenAIReasoning(json, openaiModel);
        postData = QJsonDocument(json).toJson();

    } else if (provider == "anthropic") {
        request = AIRequestShape::anthropicRequest(m_settings->ai()->anthropicEndpoint(),
                                                   m_settings->ai()->anthropicApiKey(), 0);

        QJsonObject json;
        const QString anthropicModel = translationModelFor(provider, QString());
        json["model"] = anthropicModel;
        json["max_tokens"] = AIRequestShape::kMaxOutputTokens;
        QJsonArray messages;
        QJsonObject msg;
        msg["role"] = "user";
        msg["content"] = prompt;
        messages.append(msg);
        json["messages"] = messages;
        // Thinking OFF, explicitly (#1691); see airequestshape.h.
        AIRequestShape::disableAnthropicThinking(json, anthropicModel);
        postData = QJsonDocument(json).toJson();

    } else if (provider == "gemini") {
        const QString geminiModel = translationModelFor(provider, QString());
        request = AIRequestShape::geminiRequest(QString(), m_settings->ai()->geminiApiKey(), geminiModel, 0);

        QJsonObject json;
        QJsonArray contents;
        QJsonObject content;
        QJsonArray parts;
        QJsonObject part;
        part["text"] = prompt;
        parts.append(part);
        content["parts"] = parts;
        contents.append(content);
        json["contents"] = contents;
        // Same as the advisor; without it thinking runs at the model default, billed at the output rate.
        json["generationConfig"] = AIRequestShape::geminiGenerationConfig(geminiModel);
        postData = QJsonDocument(json).toJson();

    } else if (provider == "ollama") {
        QString endpoint = m_settings->ai()->ollamaEndpoint();
        if (!endpoint.endsWith("/")) endpoint += "/";
        request.setUrl(QUrl(endpoint + "api/generate"));
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

        QJsonObject json;
        json["model"] = m_settings->ai()->ollamaModel();
        json["prompt"] = prompt;
        json["stream"] = false;
        postData = QJsonDocument(json).toJson();
    }

    m_pendingBatchCount++;
    int runId = m_translationRunId;
    QNetworkReply* reply = m_networkManager->post(request, postData);
    connect(reply, &QNetworkReply::finished, this, [this, reply, runId, batch]() {
        if (runId != m_translationRunId) {
            DIAG_DEBUG(APP, "TranslationManager") << "Stale response from run" << runId
                     << "(current run:" << m_translationRunId << ") - ignoring";
            reply->deleteLater();
            return;
        }
        onAutoTranslateBatchReply(reply, batch);
    });
}

QString TranslationManager::buildTranslationPrompt(const QVariantList& strings) const
{
    QString langName = getLanguageDisplayName(m_currentLanguage);
    QString nativeName = getLanguageNativeName(m_currentLanguage);

    QString prompt = QString(
        "Translate the following English strings to %1 (%2).\n"
        "Return ONLY a JSON object with the translations, no explanation.\n"
        "The format must be exactly: {\"key\": \"translated text\", ...}\n"
        "Copy every key exactly as given; translate only the values. Return every key.\n"
        "Be natural and idiomatic in %1.\n"
    ).arg(langName, nativeName);

    prompt += QStringLiteral("Keep formatting like %1, %2, \\n exactly as-is.\n");

    if (m_currentLanguage == QLatin1String("en-GB")) {
        prompt += QStringLiteral("Use British spelling and natural UK terminology in context; "
                                 "for example, a milk pitcher is a milk jug. Preserve coffee "
                                 "terms, placeholders and meaning. Keep text unchanged when "
                                 "it is already natural in UK English.\n\n");
    }

    prompt += QStringLiteral("\nStrings to translate:\n");

    QJsonObject input;
    for (const QVariant& v : strings) {
        QVariantMap item = v.toMap();
        input.insert(item["key"].toString(), item["fallback"].toString());
    }
    prompt += QString::fromUtf8(QJsonDocument(input).toJson(QJsonDocument::Compact));

    return prompt;
}

void TranslationManager::onAutoTranslateBatchReply(QNetworkReply* reply, const QVariantList& batch)
{
    reply->deleteLater();
    m_pendingBatchCount--;

    QString provider = getActiveProvider();
    int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    DIAG_DEBUG(APP, "TranslationManager") << "Response from" << provider
             << "HTTP:" << httpStatus
             << "pending:" << m_pendingBatchCount
             << "run:" << m_translationRunId;

    if (m_autoTranslateCancelled) {
        DIAG_DEBUG(APP, "TranslationManager") << "Response ignored (cancelled), waiting for" << m_pendingBatchCount << "more";
        if (m_pendingBatchCount == 0) {
            DIAG_DEBUG(APP, "TranslationManager") << "All batches drained after cancellation";
            m_autoTranslating = false;
            emit autoTranslatingChanged();

            // Applied batches are paid for: ten good batches then one transport error must not
            // leave the user billed for eleven and holding none.
            bool drainSaved = true;
            if (m_autoTranslateProgress > 0) {
                DIAG_DEBUG(APP, "TranslationManager") << "Persisting" << m_autoTranslateProgress << "strings applied before the stop";
                drainSaved = saveTranslations();
                if (drainSaved && m_retranslatingAll && !saveUserOverrides())
                    drainSaved = false;
                if (!drainSaved)
                    m_autoTranslateFatal = true;
                // EVEN IF the main save failed: _ai.json is then the only record of the paid
                // output, re-applicable via copyAiToFinal after repair.
                if (!saveAiTranslations() && drainSaved)
                    DIAG_WARN(APP, "TranslationManager") << "Stopped run saved, but the AI cache file did not";
                recalculateUntranslatedCount();
                m_translationVersion++;
                emit translationsChanged();
            }

            // A user cancel sets no error.
            QString finishMessage = m_lastError;
            if (!drainSaved) {
                DIAG_WARN(APP, "TranslationManager").noquote() << "AI translation stopped and could NOT persist"
                                     << m_autoTranslateProgress << "applied strings:" << m_lastError;
            } else if (finishMessage.isEmpty()) {
                finishMessage = tr("Translation stopped. %1 strings were translated and saved.")
                                    .arg(m_autoTranslateProgress);
            }
            emit autoTranslateFinished(false, finishMessage);
        }
        return;
    }

    if (reply->error() != QNetworkReply::NoError) {
        // Finish only once in-flight responses drain.
        m_autoTranslateCancelled = true;
        m_autoTranslateFatal = true;   // later languages would fail identically
        m_lastError = QString("AI request failed (%1): %2").arg(provider, reply->errorString());
        DIAG_WARN(APP, "TranslationManager") << m_lastError;
        DIAG_WARN(APP, "TranslationManager") << "Response body:" << reply->readAll().left(500);
        emit lastErrorChanged();

        if (m_pendingBatchCount == 0) {
            DIAG_DEBUG(APP, "TranslationManager") << "Error on last batch, finishing";
            if (m_autoTranslateProgress > 0) {
                const bool saved = saveTranslations();
                if (saved && m_retranslatingAll)
                    (void)saveUserOverrides();
                (void)saveAiTranslations();
                recalculateUntranslatedCount();
                ++m_translationVersion;
                emit translationsChanged();
            }
            m_autoTranslating = false;
            emit autoTranslatingChanged();
            emit autoTranslateFinished(false, m_lastError);
        } else {
            DIAG_DEBUG(APP, "TranslationManager") << "Error occurred, waiting for" << m_pendingBatchCount << "batches to drain";
        }
        return;
    }

    QByteArray data = reply->readAll();
    if (!parseAutoTranslateResponse(data, batch))
        m_autoTranslateParseFailures++;

    if (m_pendingBatchCount == 0) {
        DIAG_DEBUG(APP, "TranslationManager") << "All batches complete for" << m_currentLanguage;
        m_autoTranslating = false;
        emit autoTranslatingChanged();
        // A user whose file was corrupt sees 0%, pays for the whole language, and would lose
        // every string at restart while being told "Translated 3429 strings".
        bool saved = saveTranslations();
        if (saved && m_retranslatingAll && !saveUserOverrides())
            saved = false;
        // EVEN IF the main save failed: _ai.json is then the only record of the paid output.
        if (!saveAiTranslations() && saved)
            // Translations survive a restart but lose their "AI generated" marking.
            DIAG_WARN(APP, "TranslationManager") << "Completed run saved, but the AI cache file did not";
        recalculateUntranslatedCount();
        m_translationVersion++;
        emit translationsChanged();
        // Inside the bulk run success triggers submitTranslation(), so an unusable batch must be
        // a FAILURE. A cancel cannot arrive here: it reaches cancelAutoTranslate() through a
        // queued LanguageService call, never from inside the parser.
        if (!saved) {
            m_autoTranslateFatal = true;
            DIAG_WARN(APP, "TranslationManager").noquote() << "AI translation: applied" << m_autoTranslateProgress
                                 << "strings but could NOT persist them -" << m_lastError;
            emit autoTranslateFinished(false, m_lastError);
        } else if (m_autoTranslateParseFailures > 0) {
            m_lastError = tr("%1 returned %2 unusable response(s); %3 strings were "
                             "translated. Nothing was uploaded.")
                              .arg(selectedProviderLabel())
                              .arg(m_autoTranslateParseFailures)
                              .arg(m_autoTranslateProgress);
            emit lastErrorChanged();
            DIAG_WARN(APP, "TranslationManager").noquote() << "AI translation:" << m_lastError;
            emit autoTranslateFinished(false, m_lastError);
        } else {
            QString okMsg = tr("Translated %1 strings").arg(m_autoTranslateProgress);
            if (m_autoTranslateRejected > 0) {
                // Not a failed run, but the user must learn why these stayed English.
                okMsg += QLatin1Char(' ') + tr("(%1 rejected: placeholders did not match or no text)")
                             .arg(m_autoTranslateRejected);
                DIAG_WARN(APP, "TranslationManager").noquote() << "AI translation:" << m_autoTranslateRejected
                                     << "string(s) rejected by translationDefect";
            }
            emit autoTranslateFinished(true, okMsg);
        }
    }
}

// A set, not a list: QString::arg replaces every occurrence, so repeating one is harmless.
// The corpus uses only %1-%9. QString::arg reads one OR TWO digits (qstring.cpp:8603-8611,
// Qt 6.12), so Turkish "%90" (90%) is escape 90, prose, not counted; "%15" for "%1" still fails.
QSet<int> TranslationManager::placeholderSet(const QString& text)
{
    static const QRegularExpression re(QStringLiteral("%L?(\\d)(\\d?)"));
    QSet<int> found;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        if (match.capturedLength(2) == 0)
            found.insert(match.captured(1).toInt());
    }
    return found;
}

QString TranslationManager::translationDefect(const QString& source, const QString& translation)
{
    if (source.isEmpty() || translation.isEmpty())
        return {};
    if (placeholderSet(translation) != placeholderSet(source))
        return QStringLiteral("placeholders do not match");
    // A value with no letter or digit standing in for words: what a source cut off at an
    // escaped quote translated to ("\\" for a string that starts with a quote).
    const auto hasText = [](const QString& s) {
        return std::any_of(s.cbegin(), s.cend(), [](QChar c) { return c.isLetterOrNumber(); });
    };
    if (!hasText(translation) && hasText(source))
        return QStringLiteral("it has no letters or digits");
    return {};
}

bool TranslationManager::parseAutoTranslateResponse(const QByteArray& data, const QVariantList& batch)
{
    QString provider = getActiveProvider();
    QString content;

    QJsonDocument doc = QJsonDocument::fromJson(data);
    QJsonObject root = doc.object();

    if (provider == "openai") {
        QJsonArray choices = root["choices"].toArray();
        if (!choices.isEmpty()) {
            content = choices[0].toObject()["message"].toObject()["content"].toString();
        }
    } else if (provider == "anthropic") {
        QJsonArray contentArr = root["content"].toArray();
        if (!contentArr.isEmpty()) {
            content = contentArr[0].toObject()["text"].toString();
        }
    } else if (provider == "gemini") {
        QJsonArray candidates = root["candidates"].toArray();
        if (!candidates.isEmpty()) {
            QJsonArray parts = candidates[0].toObject()["content"].toObject()["parts"].toArray();
            if (!parts.isEmpty()) {
                content = parts[0].toObject()["text"].toString();
            }
        }
    } else if (provider == "ollama") {
        content = root["response"].toString();
    }

    if (content.isEmpty()) {
        // Several providers answer HTTP 200 with nothing for quota and content-policy conditions.
        DIAG_WARN(APP, "TranslationManager") << "Empty AI response for provider:" << provider
                   << "- treating this batch as FAILED, not as zero translations";
        return false;
    }

    // Models may wrap the JSON in a markdown code block.
    qsizetype jsonStart = content.indexOf('{');
    qsizetype jsonEnd = content.lastIndexOf('}');
    if (jsonStart >= 0 && jsonEnd > jsonStart) {
        content = content.mid(jsonStart, jsonEnd - jsonStart + 1);
    }

    // The response's keys are fallback texts, not registry keys.
    QJsonDocument transDoc = QJsonDocument::fromJson(content.toUtf8());
    if (transDoc.isObject()) {
        QJsonObject translations = transDoc.object();
        QSet<QString> missing;
        for (const QVariant& item : batch)
            missing.insert(item.toMap().value(QStringLiteral("key")).toString());
        int count = 0;
        int appliedCount = 0;
        int rejectedHere = 0;
        for (auto it = translations.constBegin(); it != translations.constEnd(); ++it) {
            QString fallbackText = it.key();
            QString translation = it.value().toString().trimmed();
            if (!batch.isEmpty() && !missing.contains(fallbackText))
                continue;

            // "%1 frames" back as "Bilder" leaves QString::arg nowhere to put the number, and the
            // string is then UPLOADED, so one bad completion becomes everyone's. A swap ("%2 of
            // %1" for "%1 of %2") looks like a legitimate reorder and is not caught.
            if (const QString defect = translationDefect(fallbackText, translation); !defect.isEmpty()) {
                DIAG_WARN(APP, "TranslationManager").noquote()
                    << "Rejecting AI translation -" << defect << ". source="
                    << fallbackText << "translation=" << translation;
                m_autoTranslateRejected++;
                // Answered, so the reply is usable: a rejection must not fail the whole batch.
                missing.remove(fallbackText);
                rejectedHere++;
                continue;
            }

            if (!translation.isEmpty()) {
                missing.remove(fallbackText);
                m_aiTranslations[fallbackText] = translation;

                QStringList keys = getKeysForFallback(fallbackText);
                if (keys.isEmpty()) {
                    DIAG_DEBUG(APP, "TranslationManager") << "No keys found for fallback:" << fallbackText.left(50);
                }

                for (const QString& key : keys) {
                    if (m_retranslatingAll || m_translations.value(key).isEmpty()) {
                        m_translations[key] = translation;
                        m_aiGenerated.insert(key);
                        if (m_retranslatingAll)
                            m_userOverrides.remove(key);
                        appliedCount++;
                    }
                }

                m_lastTranslatedText = fallbackText + " → " + translation;
                emit lastTranslatedTextChanged();

                count++;
            }
        }
        m_autoTranslateProgress += batch.isEmpty() ? count : batch.size() - missing.size() - rejectedHere;
        emit autoTranslateProgressChanged();

        DIAG_DEBUG(APP, "TranslationManager") << "AI translated" << count << "unique texts," << appliedCount << "keys applied, progress:" << m_autoTranslateProgress << "/" << m_autoTranslateTotal;
        // A reply whose every answer was rejected did no work: fail it, or the run uploads.
        return missing.isEmpty() && !(count == 0 && rejectedHere > 0);
    }

    // Prose, a reply truncated at max_tokens, or an echo of the prompt.
    DIAG_WARN(APP, "TranslationManager") << "Failed to parse AI translation response:" << content.left(200);
    return false;
}

// --- AI Translation Management ---

bool TranslationManager::isAiGenerated(const QString& key) const
{
    return m_aiGenerated.contains(key);
}

bool TranslationManager::copyAiToFinal(const QString& fallback)
{
    QString aiTranslation = m_aiTranslations.value(fallback);
    if (aiTranslation.isEmpty()) return false;

    QStringList keys = getKeysForFallback(fallback);
    // An _ai.json may predate translationDefect, and this pushes into the main file, which uploads.
    const QString sourceEnglish = m_stringRegistry.value(keys.isEmpty() ? QString() : keys.first());
    if (const QString defect = translationDefect(sourceEnglish, aiTranslation); !defect.isEmpty()) {
        DIAG_WARN(APP, "TranslationManager").noquote() << "Refusing to copy AI translation for" << fallback
                             << "-" << defect << ". source=" << sourceEnglish
                             << "ai=" << aiTranslation;
        m_lastError = tr("That AI translation does not fit the English text, so it was not used.");
        emit lastErrorChanged();
        return false;
    }

    QMap<QString, QString> previous;
    QSet<QString> previouslyAi;
    for (const QString& key : keys) {
        if (m_translations.contains(key)) previous[key] = m_translations.value(key);
        if (m_aiGenerated.contains(key)) previouslyAi.insert(key);
    }

    for (const QString& key : keys) {
        m_translations[key] = aiTranslation;
        m_aiGenerated.insert(key);
    }

    if (!saveTranslations()) {
        for (const QString& key : keys) {
            if (previous.contains(key)) m_translations[key] = previous.value(key);
            else m_translations.remove(key);
            if (!previouslyAi.contains(key)) m_aiGenerated.remove(key);
        }
        DIAG_WARN(APP, "TranslationManager") << "Copy of the AI translation was NOT saved and has been rolled back";
        emit translationsChanged();
        return false;
    }
    recalculateUntranslatedCount();
    m_translationVersion++;
    emit translationsChanged();
    return true;
}

bool TranslationManager::clearAiTranslation(const QString& fallback)
{
    // setGroupTranslation() calls this on its SUCCESS path, so an unchecked save failure would
    // leave the main file and _ai.json silently disagreeing.
    if (!m_aiTranslations.contains(fallback)) return false;

    const QMap<QString, QString> previousAiTranslations = m_aiTranslations;
    const QStringList keys = getKeysForFallback(fallback);
    QSet<QString> previouslyAiGenerated;
    for (const QString& key : keys) {
        if (m_aiGenerated.contains(key))
            previouslyAiGenerated.insert(key);
    }

    m_aiTranslations.remove(fallback);

    for (const QString& key : keys) {
        m_aiGenerated.remove(key);
    }

    if (!saveAiTranslations()) {
        m_aiTranslations = previousAiTranslations;
        for (const QString& key : keys) {
            if (previouslyAiGenerated.contains(key))
                m_aiGenerated.insert(key);
            else
                m_aiGenerated.remove(key);
        }
        DIAG_WARN(APP, "TranslationManager") << "AI translation cleared in memory but the AI file was NOT saved for"
                   << fallback << "- the previous suggestion remains available";
        emit translationsChanged();
        return false;
    }
    m_translationVersion++;
    emit translationsChanged();
    return true;
}

bool TranslationManager::clearAllAiTranslations()
{
    if (m_currentLanguage == "en") return false;

    qsizetype aiCacheCount = m_aiTranslations.size();
    int clearedFromMain = 0;
    int preservedUserEdits = 0;

    QStringList keysToRemove;
    for (auto it = m_translations.constBegin(); it != m_translations.constEnd(); ++it) {
        if (m_aiGenerated.contains(it.key()) && !m_userOverrides.contains(it.key())) {
            keysToRemove.append(it.key());
        } else if (m_userOverrides.contains(it.key())) {
            preservedUserEdits++;
        }
    }

    for (const QString& key : keysToRemove) {
        m_translations.remove(key);
        clearedFromMain++;
    }

    m_aiTranslations.clear();
    m_aiGenerated.clear();

    QString aiPath = translationsDir() + "/" + m_currentLanguage + "_ai.json";
    // Save BEFORE deleting the AI cache, or a corrupt language file loses the cache irreversibly
    // while the clear never persists.
    if (!saveTranslations()) {
        DIAG_WARN(APP, "TranslationManager") << "Refusing to clear AI translations - the main file could not be saved";
        loadAiTranslations();
        loadTranslations();
        emit translationsChanged();
        return false;
    }
    QFile::remove(aiPath);
    recalculateUntranslatedCount();

    DIAG_DEBUG(APP, "TranslationManager") << "Cleared AI translations for" << m_currentLanguage
             << "- AI cache:" << aiCacheCount
             << "- Removed from main:" << clearedFromMain
             << "- Preserved user edits:" << preservedUserEdits;

    m_translationVersion++;
    emit translationsChanged();
    return true;
}

void TranslationManager::loadAiTranslations()
{
    m_aiTranslations.clear();
    m_aiGenerated.clear();

    if (m_currentLanguage == "en") {
        return;
    }

    QString aiPath = translationsDir() + "/" + m_currentLanguage + "_ai.json";
    QFile file(aiPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }

    QByteArray data = file.readAll();
    file.close();

    QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject()) {
        return;
    }

    QJsonObject root = doc.object();

    QJsonObject translations = root["translations"].toObject();
    for (auto it = translations.constBegin(); it != translations.constEnd(); ++it) {
        m_aiTranslations[it.key()] = it.value().toString();
    }

    QJsonArray generated = root["generated"].toArray();
    for (const QJsonValue& val : generated) {
        m_aiGenerated.insert(val.toString());
    }

    DIAG_DEBUG(APP, "TranslationManager") << "Loaded" << m_aiTranslations.size() << "AI translations for:" << m_currentLanguage;
}

bool TranslationManager::saveAiTranslations()
{
    if (m_currentLanguage == "en") {
        return true;
    }

    QString aiPath = translationsDir() + "/" + m_currentLanguage + "_ai.json";

    if (m_aiTranslations.isEmpty()) {
        QFile::remove(aiPath);   // an empty set is represented by absence
        return true;
    }

    QJsonObject root;
    root["language"] = m_currentLanguage;

    QJsonObject translations;
    for (auto it = m_aiTranslations.constBegin(); it != m_aiTranslations.constEnd(); ++it) {
        translations[it.key()] = it.value();
    }
    root["translations"] = translations;

    QJsonArray generated;
    for (const QString& key : m_aiGenerated) {
        generated.append(key);
    }
    root["generated"] = generated;

    return writeJsonFile(aiPath, QJsonDocument(root), tr("the AI translations"));
}

// --- User Overrides (preserved during language updates) ---

void TranslationManager::loadUserOverrides()
{
    m_userOverrides.clear();

    if (m_currentLanguage == "en") {
        return;  // English has no remote updates
    }

    QString overridesPath = translationsDir() + "/" + m_currentLanguage + "_overrides.json";
    QFile file(overridesPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }

    QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    file.close();

    if (!doc.isObject()) {
        return;
    }

    QJsonArray overrides = doc.object()["overrides"].toArray();
    for (const QJsonValue& val : overrides) {
        m_userOverrides.insert(val.toString());
    }

    DIAG_DEBUG(APP, "TranslationManager") << "Loaded" << m_userOverrides.size() << "user overrides for:" << m_currentLanguage;
}

bool TranslationManager::saveUserOverrides()
{
    if (m_currentLanguage == "en") {
        return true;
    }

    QString overridesPath = translationsDir() + "/" + m_currentLanguage + "_overrides.json";

    if (m_userOverrides.isEmpty()) {
        QFile::remove(overridesPath);   // an empty set is represented by absence
        return true;
    }

    QJsonObject root;
    QJsonArray overrides;
    for (const QString& key : m_userOverrides) {
        overrides.append(key);
    }
    root["overrides"] = overrides;

    return writeJsonFile(overridesPath, QJsonDocument(root), tr("your customised strings"));
}

void TranslationManager::checkForLanguageUpdate()
{
    // Set before any early return: reachabilityChanged can fire repeatedly on a flapping link.
    if (m_launchUpdateCheckDone) {
        return;
    }
    m_launchUpdateCheckDone = true;

    if (m_currentLanguage == "en") {
        return;
    }

    if (!m_languageMetadata.contains(m_currentLanguage)) {
        return;
    }
    QVariantMap metadata = m_languageMetadata.value(m_currentLanguage);

    if (metadata.value("isRemote", false).toBool()) {
        return;
    }

    QFile localFile(languageFilePath(m_currentLanguage));
    if (!localFile.exists()) {
        return;
    }

    DIAG_DEBUG(APP, "TranslationManager") << "Checking for language update:" << m_currentLanguage;

    QString url = QString("%1/v1/translations/languages/%2").arg(TRANSLATION_API_BASE, m_currentLanguage);
    QNetworkRequest request{QUrl(url)};
    QNetworkReply* reply = m_networkManager->get(request);

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();

        if (reply->error() != QNetworkReply::NoError) {
            DIAG_DEBUG(APP, "TranslationManager") << "Language update check failed:" << reply->errorString();
            return;
        }

        QByteArray data = reply->readAll();
        QJsonDocument doc = QJsonDocument::fromJson(data);

        if (!doc.isObject()) {
            DIAG_DEBUG(APP, "TranslationManager") << "Invalid language update response";
            return;
        }

        QJsonObject root = doc.object();
        QJsonObject newTranslations = root["translations"].toObject();

        if (newTranslations.isEmpty()) {
            return;
        }

        // Tolerable discard: a silent launch-time check with nothing to abort; a manual Update
        // from the language page surfaces the refusal.
        (void)mergeLanguageUpdate(newTranslations);
    });
}

bool TranslationManager::mergeLanguageUpdate(const QJsonObject& newTranslations)
{
    // Both UI buttons take this in-memory path: they set currentLanguage to the language first.
    if (m_translationsLoadFailed) {
        // Retry: nothing else reloads when the user repairs the file and presses Update again
        // (setCurrentLanguage(sameLanguage) is a no-op), so the fix would wait for a restart.
        DIAG_WARN(APP, "TranslationManager") << "Local" << m_currentLanguage << "file previously failed to load - retrying"
                   << "before deciding whether to merge";
        loadTranslations();
    }
    if (m_translationsLoadFailed) {
        DIAG_WARN(APP, "TranslationManager") << "Refusing to merge into" << m_currentLanguage
                   << "- its local file still cannot be read, so an empty in-memory map is not"
                   << "evidence of an empty language. Repair or delete the file, then retry.";
        m_lastError = tr("The existing %1 file could not be read, so the update was not applied "
                         "(your local translations are untouched).").arg(m_currentLanguage);
        emit lastErrorChanged();
        return false;
    }

    int added = 0;
    int updated = 0;
    int preserved = 0;
    int skippedBroken = 0;

    for (auto it = newTranslations.constBegin(); it != newTranslations.constEnd(); ++it) {
        const QString& key = it.key();
        const QString& newValue = it.value().toString();

        // Anyone can upload to the community server unauthenticated. The check found seven
        // shipped translations missing placeholders, including "Background image %1 of %2" as
        // just "Hintergrundbild": VoiceOver users in German, French, Arabic or Danish heard no
        // position at all.
        if (newValue.isEmpty())
            continue;
        const QString source = m_stringRegistry.value(key);
        if (const QString defect = translationDefect(source, newValue); !defect.isEmpty()) {
            DIAG_WARN(APP, "TranslationManager").noquote() << "Skipping community translation for" << key
                                 << "-" << defect << ". source=" << source
                                 << "incoming=" << newValue;
            skippedBroken++;
            continue;
        }

        if (m_userOverrides.contains(key)) {
            preserved++;
            continue;
        }

        if (!m_translations.contains(key)) {
            m_translations[key] = newValue;
            added++;
        } else if (m_translations[key] != newValue) {
            m_translations[key] = newValue;
            updated++;
        }
    }

    if (skippedBroken > 0)
        DIAG_WARN(APP, "TranslationManager") << "Language update for" << m_currentLanguage << "skipped"
                   << skippedBroken << "broken string(s); the local values were kept";
    if (added > 0 || updated > 0) {
        DIAG_DEBUG(APP, "TranslationManager") << "Language update merged:" << added << "new," << updated << "updated,"
                 << preserved << "preserved user overrides,"
                 << skippedBroken << "skipped as broken";
        // On true the UI offers to AI-translate, over data that would never have been persisted.
        if (!saveTranslations())
            return false;
        recalculateUntranslatedCount();
        m_translationVersion++;
        emit translationsChanged();
    } else {
        DIAG_DEBUG(APP, "TranslationManager") << "Language is up to date";
    }
    return true;
}

// --- Batch Translate and Upload All Languages ---

// tst_aiproviders asserts each is that provider's FIRST catalog entry in aiprovider.cpp.
// A literal, not a call into AIProvider: decenza_testlib compiles this file but not the AI
// stack, which would otherwise reach all 106 test targets to read one string. (A hard-coded
// model went stale here once: claude-3-5-haiku-20241022, RETIRED 2026-02-19, 404ed every
// Anthropic translation.)
QString TranslationManager::fallbackTranslationModel(const QString& providerId)
{
    if (providerId == QLatin1String("openai"))    return QStringLiteral("gpt-6.1-sol");
    if (providerId == QLatin1String("anthropic")) return QStringLiteral("claude-sonnet-5-5");
    if (providerId == QLatin1String("gemini"))    return QStringLiteral("gemini-3.8-flash");
    return {};   // ollama has no catalog — its model is user-supplied
}

// Translation is bulk (2400+ strings, 25 to a request), so a configured model can be
// expensive; that is the user's call, and a surprising bill is more visible than a wrong model.
QString TranslationManager::translationModelFor(const QString& provider,
                                                const QString& fallback) const
{
    const QString configured = m_settings->ai()->providerModel(provider).trimmed();
    if (!configured.isEmpty())
        return configured;
    const QString catalogued = fallbackTranslationModel(provider);
    return catalogued.isEmpty() ? fallback : catalogued;
}

QString TranslationManager::selectedProviderLabel() const
{
    const QString id = m_settings->ai()->aiProvider();
    if (id == QLatin1String("anthropic")) return QStringLiteral("Claude");
    if (id == QLatin1String("openai"))    return QStringLiteral("OpenAI");
    if (id == QLatin1String("gemini"))    return QStringLiteral("Gemini");
    if (id == QLatin1String("ollama"))    return QStringLiteral("Ollama");
    return id.isEmpty() ? QStringLiteral("No AI provider") : id;
}

QStringList TranslationManager::getConfiguredProviders() const
{
    // No substitution: a fallback to whatever else had a key hid a retired Anthropic model ID for
    // months, every Anthropic request 404ing while the batch quietly finished on OpenAI.
    QStringList providers;
    if (selectedProviderConfigured())
        providers << m_settings->ai()->aiProvider();
    return providers;
}

QString TranslationManager::getActiveProvider() const
{
    if (m_batchProcessing && !m_batchCurrentProvider.isEmpty()) {
        return m_batchCurrentProvider;
    }
    return m_settings->ai()->aiProvider();
}

void TranslationManager::translateAndUploadAllLanguages()
{
    if (m_batchProcessing || m_autoTranslating || m_uploading) {
        DIAG_DEBUG(APP, "TranslationManager") << "Batch processing already in progress";
        return;
    }

    m_batchProviderQueue = getConfiguredProviders();
    if (m_batchProviderQueue.isEmpty()) {
        m_lastError = QStringLiteral("%1 is selected as the AI provider but is not configured. "
                                     "Set it up in Settings, or select another provider.")
                          .arg(selectedProviderLabel());
        emit lastErrorChanged();
        emit batchTranslateUploadFinished(false, m_lastError);
        return;
    }

    // The batch must translate the COMPLETE string list, so park on the async scan and restart.
    if (!m_scanCompleted) {
        if (!m_batchAwaitingScan) {
            m_batchAwaitingScan = true;
            connect(this, &TranslationManager::scanFinished, this, [this](int) {
                m_batchAwaitingScan = false;

                // Otherwise the re-entry hits the guard above silently, its single shot spent.
                if (m_batchProcessing || m_autoTranslating || m_uploading) {
                    m_lastError = QStringLiteral(
                        "The batch translate and upload was waiting for the QML string scan to "
                        "finish, but %1 started in the meantime. Wait for that to finish, then "
                        "press the button again.")
                        .arg(m_autoTranslating ? QStringLiteral("an AI translation")
                                               : QStringLiteral("an upload"));
                    emit lastErrorChanged();
                    emit batchTranslateUploadFinished(false, m_lastError);
                    return;
                }
                translateAndUploadAllLanguages();
            }, Qt::SingleShotConnection);
        }
        if (!m_scanning) {
            scanAllStrings();
        }
        return;
    }

    // The batch switches both.
    m_originalProvider = m_settings->ai()->aiProvider();
    m_originalLanguage = m_currentLanguage;

    QStringList allLanguages;
    for (const QString& langCode : m_availableLanguages) {
        if (langCode != "en" && !isRemoteLanguage(langCode)) {
            allLanguages.append(langCode);
        }
    }

    if (allLanguages.isEmpty()) {
        emit batchTranslateUploadFinished(true, "No local languages to process");
        return;
    }

    m_batchProcessing = true;
    m_batchFailedUploads.clear();
    DIAG_DEBUG(APP, "TranslationManager") << "=== BATCH TRANSLATE+UPLOAD START ===";
    DIAG_DEBUG(APP, "Languages") << allLanguages.size() << allLanguages;
    DIAG_DEBUG(APP, "TranslationManager") << "AI Providers:" << m_batchProviderQueue.size() << m_batchProviderQueue;

    QString firstProvider = m_batchProviderQueue.takeFirst();
    m_batchCurrentProvider = firstProvider;  // Bypass QSettings cache
    m_settings->ai()->setAiProvider(firstProvider);  // Still set for UI consistency
    m_batchLanguageQueue = allLanguages;

    DIAG_DEBUG(APP, "Batch") << "Starting with provider:" << firstProvider << "(m_batchCurrentProvider set)";

    QMetaObject::Connection* autoConn = new QMetaObject::Connection();
    QMetaObject::Connection* submitConn = new QMetaObject::Connection();

    // shared_ptr so the lambda can recurse and survive async calls
    auto processNext = std::make_shared<std::function<void()>>();
    *processNext = [this, autoConn, submitConn, processNext]() {
        if (!m_batchProcessing) return;

        if (!m_batchLanguageQueue.isEmpty()) {
            QString nextLang = m_batchLanguageQueue.takeFirst();
            DIAG_DEBUG(APP, "Batch") << "Processing language:" << nextLang << "with provider:" << m_batchCurrentProvider;
            setCurrentLanguage(nextLang);

            int untranslated = uniqueUntranslatedCount();
            DIAG_DEBUG(APP, "Batch") << "Language status -"
                     << "Registry:" << m_stringRegistry.size()
                     << "Translations:" << m_translations.size()
                     << "Unique untranslated:" << untranslated;
            if (m_translations.size() < m_stringRegistry.size()) {
                DIAG_DEBUG(APP, "TranslationManager") << "****************** MISSING TRANSLATIONS:" << (m_stringRegistry.size() - m_translations.size()) << "******************";
            }
            if (untranslated == 0) {
                // Still upload: a skipped de at 100% once left the server 2200 strings poorer.
                DIAG_DEBUG(APP, "Batch") << nextLang << "is fully translated — uploading as-is";
                submitTranslation();
            } else {
                DIAG_DEBUG(APP, "Batch") << nextLang << "has" << untranslated << "untranslated strings, translating...";
                autoTranslate();
            }
        } else {
            m_batchCurrentProvider.clear();
            m_settings->ai()->setAiProvider(m_originalProvider);
            if (!m_originalLanguage.isEmpty() && m_originalLanguage != m_currentLanguage) {
                DIAG_DEBUG(APP, "Batch") << "restoring language to" << m_originalLanguage;
                setCurrentLanguage(m_originalLanguage);
            }
            m_batchProcessing = false;
            disconnect(*autoConn);
            disconnect(*submitConn);
            delete autoConn;
            delete submitConn;
            DIAG_DEBUG(APP, "TranslationManager") << "=== BATCH TRANSLATE+UPLOAD COMPLETE ===";
            DIAG_DEBUG(APP, "TranslationManager") << "Restored provider:" << m_originalProvider;

            // Uploads fail for ordinary reasons (the hourly rate limit above all).
            if (m_batchFailedUploads.isEmpty()) {
                emit batchTranslateUploadFinished(true, "Batch processing complete");
            } else {
                const QString failed = m_batchFailedUploads.join(QStringLiteral("; "));
                DIAG_WARN(APP, "Batch") << "uploads FAILED for" << failed;
                emit batchTranslateUploadFinished(
                    false, QStringLiteral("Uploaded all but %1 language(s). Failed: %2")
                               .arg(m_batchFailedUploads.size()).arg(failed));
            }
            m_batchFailedUploads.clear();
        }
    };

    *autoConn = connect(this, &TranslationManager::autoTranslateFinished, this, [this, processNext, autoConn, submitConn](bool success, const QString& message) {
        if (!m_batchProcessing) return;

        DIAG_DEBUG(APP, "Batch") << "autoTranslateFinished for" << m_currentLanguage
                 << "success:" << success << "message:" << message
                 << "provider:" << m_batchCurrentProvider;

        if (success) {
            if (message.contains("already translated")) {
                // Same as the untranslated == 0 branch.
                DIAG_DEBUG(APP, "Batch") << "nothing new for" << m_currentLanguage << "— uploading as-is";
                submitTranslation();
            } else {
                DIAG_DEBUG(APP, "Batch") << "Uploading" << m_currentLanguage << "...";
                submitTranslation();
            }
        } else if (!m_autoTranslateFatal) {
            // A bad completion, not an unusable provider: record it and carry on.
            DIAG_WARN(APP, "Batch").noquote() << "translation of" << m_currentLanguage
                                 << "failed but the provider is usable — continuing." << message;
            m_batchFailedUploads << QStringLiteral("%1 (%2)").arg(m_currentLanguage, message);
            (*processNext)();
        } else {
            // Terminal: no other provider is tried, and no later language.
            m_batchProcessing = false;
            m_batchCurrentProvider.clear();
            m_batchLanguageQueue.clear();
            m_batchProviderQueue.clear();
            m_settings->ai()->setAiProvider(m_originalProvider);
            if (!m_originalLanguage.isEmpty() && m_originalLanguage != m_currentLanguage)
                setCurrentLanguage(m_originalLanguage);
            m_lastError = QStringLiteral("Translation failed on %1 for %2: %3")
                              .arg(selectedProviderLabel(), m_currentLanguage, message);

            // Translation and upload share the hourly quota, so this branch is the likelier one.
            if (!m_batchFailedUploads.isEmpty()) {
                m_lastError += QStringLiteral(" Uploads had already failed for: %1.")
                                   .arg(m_batchFailedUploads.join(QStringLiteral("; ")));
                m_batchFailedUploads.clear();
            }
            emit lastErrorChanged();
            DIAG_WARN(APP, "Batch").noquote() << m_lastError
                                 << "— stopping. The selected provider is the only one used;"
                                 << "nothing was silently retried elsewhere.";

            // Otherwise the NEXT batch's handlers run alongside these stale ones and processNext()
            // fires twice per completion, silently skipping about half the languages.
            disconnect(*autoConn);
            disconnect(*submitConn);
            delete autoConn;
            delete submitConn;

            emit batchTranslateUploadFinished(false, m_lastError);
            return;
        }
    });

    *submitConn = connect(this, &TranslationManager::translationSubmitted, this, [this, processNext](bool success, const QString& message) {
        if (!m_batchProcessing) return;

        DIAG_DEBUG(APP, "Batch") << "Upload" << (success ? "SUCCEEDED" : "FAILED")
                 << "for" << m_currentLanguage << "-" << message;

        // A failed upload does not stop the batch, but the final result names it.
        if (!success)
            m_batchFailedUploads << QStringLiteral("%1 (%2)").arg(m_currentLanguage, message);

        (*processNext)();
    });

    QString firstLang = m_batchLanguageQueue.takeFirst();
    DIAG_DEBUG(APP, "Batch") << "Starting with language:" << firstLang;
    setCurrentLanguage(firstLang);

    int untranslated = uniqueUntranslatedCount();
    DIAG_DEBUG(APP, "Batch") << "Language status -"
             << "Registry:" << m_stringRegistry.size()
             << "Translations:" << m_translations.size()
             << "Unique untranslated:" << untranslated;
    if (m_translations.size() < m_stringRegistry.size()) {
        DIAG_DEBUG(APP, "TranslationManager") << "****************** MISSING TRANSLATIONS:" << (m_stringRegistry.size() - m_translations.size()) << "******************";
    }
    if (untranslated == 0) {
        DIAG_DEBUG(APP, "Batch") << firstLang << "is fully translated — uploading as-is";
        submitTranslation();
    } else {
        DIAG_DEBUG(APP, "Batch") << firstLang << "has" << untranslated << "untranslated strings, translating...";
        autoTranslate();
    }
}
