#pragma once

#include <QObject>
#include <QJsonArray>
#include <QHash>
#include <QSet>
#include <QJsonObject>
#include <QRegularExpression>
#include <optional>
#include <QtQmlIntegration/qqmlintegration.h>

class AIManager;
class TranslationManager;
class AppSettings;

#ifdef DECENZA_TESTING
class tst_AIManager;
#endif

class AIConversation : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("AIConversation is created in C++ and reached via AIManager")
#ifdef DECENZA_TESTING
    friend class tst_AIManager;
#endif
    friend class AIManager;

    Q_PROPERTY(bool busy READ isBusy NOTIFY busyChanged)
    Q_PROPERTY(bool hasHistory READ hasHistory NOTIFY historyChanged)
    Q_PROPERTY(QString providerName READ providerName NOTIFY providerChanged)
    Q_PROPERTY(int messageCount READ messageCount NOTIFY historyChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorOccurred)
    Q_PROPERTY(bool canRetry READ canRetry NOTIFY canRetryChanged)
    Q_PROPERTY(QString contextLabel READ contextLabel NOTIFY contextLabelChanged)

public:
    explicit AIConversation(AIManager* aiManager, QObject* parent = nullptr);

    void setTranslationManager(TranslationManager* tm) { m_translationManager = tm; }

    bool isBusy() const { return m_busy; }
    bool hasHistory() const { return !m_messages.isEmpty(); }
    QString providerName() const;
    int messageCount() const { return static_cast<int>(m_messages.size()); }
    QString errorMessage() const { return m_errorMessage; }
    // Last turn is an unanswered user message and no request is in flight.
    bool canRetry() const;
    QString contextLabel() const { return m_contextLabel; }

    QString storageKey() const { return m_storageKey; }
    void setStorageKey(const QString& key);
    // Built by AIManager::ConversationEntry::label() — the single producer.
    void setContextLabel(const QString& label);

    // `nextShotSetup` is stored beside the message and joined to it only as it is sent, so what
    // reads stored messages sees what the user typed.
    //
    // ask() clears any existing history.
    Q_INVOKABLE void ask(const QString& systemPrompt, const QString& userMessage,
                         const QJsonObject& nextShotSetup = {});
    Q_INVOKABLE bool followUp(const QString& userMessage, const QJsonObject& nextShotSetup = {});

    // Valid only when canRetry(). Re-sends the stored turn verbatim and does
    // not re-run the per-follow-up rating/metadata-capture hooks.
    Q_INVOKABLE void retry();

    Q_INVOKABLE void clearHistory();

    void resetInMemory();

    Q_INVOKABLE QString getConversationText() const;

    // Empty when there is no previous shot; `anyChange: false` when nothing
    // moved, which separates "your change did nothing" from "you changed nothing".
    QJsonObject changesFromPreviousShot(const QString& shotLabel,
                                        const QString& shotPayload) const;

    Q_INVOKABLE QString multiShotSystemPrompt(const QString& beverageType = "espresso",
                                               const QString& profileTitle = QString(),
                                               const QString& profileType = QString(),
                                               const QString& profileKbId = QString());

    // Before a follow-up. A saved thread holds the prompt it was started with, which an update of the
    // app may have changed, or none if ai_advisor action=invoke started it. Without a profile title the
    // prompt would lose the profile's section, so a saved one is kept.
    void ensureSystemPrompt(const QString& beverageType, const QString& profileTitle);

    Q_INVOKABLE void saveToStorage();
    Q_INVOKABLE void loadFromStorage();

    /**
     * Drops turn `shotId`s that no longer name a shot in this device's database.
     * Called by loadFromStorage, and again by AIManager::setShotHistoryStorage
     * for the conversation loaded before any storage was wired; without that
     * call the most recently used conversation loads unrepaired on every launch.
     *
     * A no-op when no storage is wired yet, and when the database cannot answer
     * (see ShotHistoryStorage::existingShotIds).
     */
    void repairStaleTurnShotIds();

    // `index` is into m_messages. nullopt for a clarifying question, a legacy
    // conversation or a non-assistant turn.
    std::optional<QJsonObject> structuredNextForTurn(qsizetype index) const;

    /**
     * Call BEFORE the assistant message is appended: the id is applied to a
     * user turn still waiting for its answer AND latched onto the turns added next.
     * Without it recentAdvice cannot attribute a prior recommendation to its
     * shot (#1053).
     */
    Q_INVOKABLE void setShotIdForCurrentTurn(qint64 shotId);

    struct HistoricalAssistantTurn {
        qint64 shotId = 0;
        QString content;
        QJsonObject structuredNext;
    };

    // Most-recent-first. Only turns with BOTH a non-zero shotId AND a stored
    // structuredNext qualify; others do not consume a slot.
    QList<HistoricalAssistantTurn> recentAssistantTurns(qsizetype max) const;

    // The newest assistant turn, even with an empty structuredNext. Continue Chat sends its
    // follow-ups without a shotId: they are about the last shot named before them.
    HistoricalAssistantTurn latestReply() const;

    /**
     * For `ai_advisor` action=invoke. It does NOT go through repairStaleTurnShotIds, so on an install carrying
     * pre-remap conversations the ids can still name the source database.
     * That is bounded: DialingBlocks::buildRecentAdviceBlock, the only
     * consumer, drops a turn whose shot row is missing or whose profile_kb_id
     * does not match. What survives is a stale id that hits an existing shot
     * on the SAME profile, and there is no id to correct it to from here.
     */
    static QList<HistoricalAssistantTurn> loadRecentAssistantTurnsForKey(
        const QString& storageKey, qsizetype max);

    /**
     * Lets `ai_advisor` action=invoke (MCP) turns reach `recentAdvice` without
     * mutating the user's active in-app conversation.
     *
     * When the live in-app `AIConversation` has the same `storageKey()`
     * loaded, the caller must refresh it via `loadFromStorage()` afterwards,
     * or its next `saveToStorage` overwrites the just-written turn.
     */
    static void appendAssistantTurnForKey(
        const QString& storageKey,
        qint64 shotId,
        const QString& userPrompt,
        const QString& assistantResponse,
        const std::optional<QJsonObject>& structuredNext);

    /**
     * The first three fields count CONVERSATIONS, the last two count TURNS.
     * Duplicates and malformed entries are only logged: neither names a remedy.
     */
    struct ImportTally {
        int conversationsImported = 0;
        // Named a package this device could not identify, because no equipment
        // accompanied them. Remedy: import the shots too — the shot import is
        // what carries equipment across and produces the id map.
        int refusedNeedShots = 0;
        // Keyed before the equipment package joined the key. No shot on this
        // device derives that key, so the thread could never be opened again.
        // No remedy; stated so the count is not mistaken for the one above.
        int refusedLegacyKey = 0;
        int turnsRemapped = 0;          // turn shotIds rewritten to a destination id
        int turnsCleared = 0;           // turn shotIds dropped, source shot not in the map

        int refused() const { return refusedNeedShots + refusedLegacyKey; }
    };

    /**
     * Empty when the import refused nothing; callers add their own lead-in.
     *
     * `tm` may be null, which yields the English fallback. NOT QObject::tr():
     * this app installs no QTranslator, so tr() would stay English AND render
     * "%n" literally. Main thread only, like everything reaching
     * TranslationManager.
     */
    static QString importRefusalNote(const ImportTally& tally, TranslationManager* tm);

    /**
     * For conversations never handed to the importer because the shot import
     * was refused. Same null-`tm` and main-thread contract. Empty when `count`
     * is 0.
     */
    static QString importHeldBackNote(qsizetype count, TranslationManager* tm);

    /**
     * `shotIdMap` maps SOURCE shot ids to their ids in THIS device's database
     * (from ShotHistoryStorage::importDatabaseStatic). Each turn's `shotId` is
     * rewritten through it; an id the map lacks is REMOVED, leaving the turn
     * in the documented null state rather than naming a foreign database.
     * nullptr (conversations-only import) clears every `shotId`.
     *
     * DO NOT call this when the shot import was REFUSED
     * (ShotHistoryStorage::ImportResult::refused()). A refusal comes from a
     * transient condition (a mid-scan SQLITE_BUSY), so the user will retry;
     * importing now with every id cleared makes the retry skip these keys as
     * duplicates and the linkage is lost permanently.
     *
     * Replace-mode pre-clearing, sync() and reloading the live conversation
     * stay with the caller.
     *
     * `equipmentIdMap` (from ShotHistoryStorage::ImportResult::equipmentIdMap)
     * is needed because the conversation KEY is derived from the package id:
     * imported unchanged, it opens no thread here, or collides with a
     * destination package sharing the source's row id. So each conversation
     * is RE-KEYED through the map, and two shapes are refused:
     *   - a carried key that these fields do not derive (an archive from
     *     before the key included the package): no shot here would open it;
     *   - a package the map lacks: bucket 0 would put a thread about one
     *     basket into the unpackaged pool.
     * Both are counted on ImportTally.
     */
    static ImportTally importConversationsStatic(
        AppSettings& settings,
        const QJsonArray& conversations,
        const QHash<qint64, qint64>* shotIdMap,
        const QHash<qint64, qint64>* equipmentIdMap);

    // A conversation with no `ai/conversations/index` entry is not exported.
    static QJsonArray exportConversationsStatic(AppSettings& settings, const QString& onlyKey = {});
    static QString archivedConversationText(const QJsonObject& conversation, bool includeSystemPrompt = true);

    /**
     * Repairs conversations imported before the remap above existed: their
     * ids name the source database, and since shot ids only increase, a stale
     * id eventually names an unrelated shot. Returns how many it cleared.
     *
     * The drop is permanent (the next saveToStorage() writes the array
     * verbatim), so never pass a set that might merely be UNANSWERED; see
     * ShotHistoryStorage::existingShotIds, which returns nullopt for that.
     */
    static int dropUnresolvableShotIds(QJsonArray& messages,
                                       const QSet<qint64>& existingShotIds);

signals:
    void responseReceived(const QString& response);
    void errorOccurred(const QString& error);
    void busyChanged();
    void historyChanged();
    void canRetryChanged();
    void contextLabelChanged();
    void providerChanged();

private slots:
    void onAnalysisComplete(const QString& response);
    void onAnalysisFailed(const QString& error);

private:
    void sendRequest();
    // Falls back to the English source when no TranslationManager is set.
    QString tr_(const char* key, const char* fallback) const;
    // The user turn onAnalysisFailed kept for retry. Dropped before the next question, so two
    // consecutive user-role messages are never sent.
    static void dropUnansweredQuestion(QJsonArray& messages);
    void addUserMessage(const QString& message, const QJsonObject& nextShotSetup = {});
    // nullopt writes no `structuredNext` key (add-structured-next-shot).
    void addAssistantMessage(const QString& message,
                             const std::optional<QJsonObject>& structuredNext = std::nullopt);
    // m_messages, with all but the last MAX_VERBATIM_PAIRS pairs replaced by a summary.
    QJsonArray requestMessages() const;
    static QString summarizeShotMessage(const QString& content);
    static QString summarizeAdvice(const QString& response);
    static QString stripStructuredNextBlock(const QString& content);

    // Numeric fields are kept as `QString` so the change-detection output preserves the
    // precision the payload carried. Empty string means "field absent" — the
    // diff skips fields absent on either side.
    struct ShotFields {
        QString shotLabel;
        QString doseG;
        QString yieldG;
        QString durationSec;
        QString grinder;            // pre-formatted "<brand> <model> with <burrs> @ <setting> <rpm> RPM"
        QString profileTitle;
        QString score;
        QString notes;
        bool channelingDetected = false;
    };

    // The message IS a JSON object; fields come from its `shot` /
    // `currentBean` / `profile` blocks.
    static ShotFields extractShotFields(const QString& content);

    struct PreviousShotInfo { QString content; QString shotLabel; };
    PreviousShotInfo findPreviousShot(const QString& excludeLabel = QString()) const;

    static constexpr int MAX_VERBATIM_PAIRS = 2;

    AIManager* m_aiManager;
    TranslationManager* m_translationManager = nullptr;
    QString m_systemPrompt;
    // Array of {role, content[, shotId?, structuredNext?]} objects.
    // shotId is the shot the advisor was asked about for the turn pair
    // (#1053); structuredNext is present only on assistant turns ending with
    // a parseable nextShot block (#1054). Legacy conversations lack both and
    // the readers return 0 / nullopt.
    QJsonArray m_messages;
    // Messages this object appended since the last loadFromStorage()/
    // saveToStorage(), i.e. not yet confirmed on disk. saveToStorage() uses it
    // to detect another writer (appendAssistantTurnForKey, the MCP path) and
    // splice these onto the disk copy instead of overwriting it.
    QJsonArray m_unsyncedMessages;

    // Turn shotIds repairStaleTurnShotIds() dropped this session. Kept so
    // saveToStorage can strip them again after reconciling against another
    // writer's on-disk copy, which still carries them.
    QSet<qint64> m_forgottenShotIds;
    // Latch for setShotIdForCurrentTurn: the next addAssistantMessage stamps
    // it, then resets it so a free-form followUp produces an unstamped turn.
    qint64 m_pendingShotId = 0;
    QString m_errorMessage;
    bool m_busy = false;
    QString m_storageKey;
    QString m_contextLabel;   // Display label e.g. "Ethiopian Sidamo / D-Flow"
};
