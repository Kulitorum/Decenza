#pragma once

#include "ai/advisornextshot.h"
#include "rep_conversationsession_source.h"

#include <QHash>
#include <QPointer>
#include <QSet>
#include <QVariantMap>

class AIConversation;
class AIManager;
class ShotHistoryStorage;
class OpaqueFileBundleStore;

class ConversationSessionSource final : public ConversationSessionStateSimpleSource
{
    Q_OBJECT
public:
    ConversationSessionSource(AIManager& manager, AdvisorNextShot& nextShot,
                              ShotHistoryStorage* shotHistory, QObject* parent = nullptr);
    void openClient(const QString& clientId);

    // The native window keeps its existing AIConversation object. This binds
    // that object to the same RPC contract used by remote clients.
    void bindNativeSession(const QString& clientId);

    void requestState(QString clientId, QString requestId) override;
    void loadMostRecent(QString clientId, QString requestId) override;
    void openShot(QString clientId, QString requestId, QVariantMap shot,
                  qint64 shotId, QString shotLabel) override;
    void sendMessage(QString clientId, QString requestId, QString text) override;
    void retry(QString clientId, QString requestId) override;
    void clear(QString clientId, QString requestId) override;
    void dismissShot(QString clientId, QString requestId) override;
    void save(QString clientId, QString requestId) override;
    void updateNextShot(QString clientId, QString requestId, QString offerId) override;
    void undoNextShot(QString clientId, QString requestId) override;
    void acknowledgeNextShot(QString clientId, QString requestId) override;
    void archive(QString clientId, QString requestId, QString operation, QVariantMap fields) override;
    void closeClient(QString clientId) override;

private:
#ifdef DECENZA_TESTING
    friend class tst_AIManager;
#endif
    struct Session {
        QPointer<AIConversation> conversation;
        QVariantMap publishedState;
        bool hasPublishedState = false;
        AIConversation* conversationIdentity = nullptr;
        QVariantMap shot;
        qint64 shotId = 0;
        QString shotLabel;
        QString beverageType = QStringLiteral("espresso");
        QString pendingShotSummary;  // Kept until a question about the shot has been answered.
        bool isMistakeShot = false;
        bool contextLoading = false;
        bool tasteIntakeEnabled = false;
        bool native = false;
        bool closeWhenIdle = false;
        // The setup the next shot must share for advice to be offered: that of the shot the window
        // was opened for, or in Continue Chat of the last shot named in the conversation.
        QString setupKey;
        qint64 setupRecipeId = 0;
        QString setupProfile;
        bool repliedSinceOpened = false;
        quint64 contextGeneration = 0;
        QPointer<AIConversation> contextConversation;
        QString contextRequestId;
        QString contextRequestOperation;
    };
    struct PendingShotLoad {
        QString clientId;
        QString requestId;  // empty for the shot Continue Chat is about, which no client waits for
        QPointer<AIConversation> conversation;
        quint64 generation = 0;
        qint64 shotId = 0;
        QString shotLabel;
        QVariantMap overrides;
        bool tasteIntakeEnabled = false;
    };

    Session* ensureSession(const QString& clientId);
    void attachConversation(const QString& clientId, AIConversation* conversation);
    AdvisorNextShot::Advice adviceFor(const Session& session) const;
    QVariantMap stateFor(const Session& session) const;
    void publishState(const QString& clientId);
    void finish(const QString& clientId, const QString& requestId,
                const QString& operation, bool success,
                const QVariantMap& result = {}, const QString& reason = {});
    void fail(const QString& clientId, const QString& requestId,
              const QString& operation, const QString& reason);
    void contextReady(AIConversation* conversation);
    void includeShot(Session& session);
    void setSetupShot(Session& session, const QVariantMap& shot);
    void nextShotChanged();
    void storedShotReady(const QString& internalRequestId, qint64 shotId,
                         const QVariantMap& shot, const QString& reason);
    void prepareShotConversation(const QString& clientId, const QString& requestId,
                                Session& session, QVariantMap shot, qint64 shotId,
                                QString shotLabel, bool tasteIntakeEnabled);
    void conversationChanged(AIConversation* conversation);
    void maybeCloseSession(const QString& clientId);
    void forgetShotLoads(const QString& clientId);
    bool beginRequest(const QString& clientId, const QString& requestId,
                      const QString& operation);
    void endRequest(const QString& clientId, const QString& requestId);

    AIManager& m_manager;
    AdvisorNextShot& m_nextShot;
    QSet<QString> m_openClients;
    QPointer<ShotHistoryStorage> m_shotHistory;
    QString m_nativeSessionId;
    QHash<QString, Session> m_sessions;
    QHash<AIConversation*, QString> m_clientByConversation;
    QHash<QString, QSet<QString>> m_pendingRequestIds;
    QHash<QString, PendingShotLoad> m_pendingShotLoads;
    QHash<QString, QPointer<OpaqueFileBundleStore>> m_archiveFiles;
    QSet<QString> m_preparingArchive;
    static constexpr int MaxRemoteSessions = 8;
    static constexpr int MaxPendingRequestsPerClient = 32;
};
