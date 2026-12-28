#pragma once

#include "mcpservices.h"
#include "../core/dbutils.h"
#include "../history/shothistorystorage.h"
#include "../history/shotprojection.h"

#include <QCoreApplication>
#include <QSqlQuery>
#include <QThread>

// Loads a stored shot, the newest when `shotId` is not given, and runs `load(db, shot)` beside it on
// a worker thread; `answer(shot, loaded)` then runs on the main thread. A shot that cannot be read
// goes to `respond` as an error.
template <class Load, class Answer>
void mcpWithStoredShot(ShotHistoryStorage* history, qint64 shotId, const McpRespond& respond, Load load, Answer answer)
{
    if (!history->isReady()) {
        respond({{"error", "Shot history not available"}});
        return;
    }
    QThread* thread = QThread::create([=, dbPath = history->databasePath()] {
        ShotProjection shot;
        std::invoke_result_t<Load, QSqlDatabase&, const ShotProjection&> loaded;
        const bool opened = withTempDb(dbPath, "mcp_stored_shot", [&](QSqlDatabase& db) {
            qint64 id = shotId;
            QSqlQuery newest(db);
            if (id <= 0 && newest.exec("SELECT id FROM shots ORDER BY timestamp DESC LIMIT 1") && newest.next())
                id = newest.value(0).toLongLong();
            shot = ShotHistoryStorage::convertShotRecord(
                ShotHistoryStorage::loadShotRecordStatic(db, id, nullptr, Q_FUNC_INFO));
            if (shot.isValid())
                loaded = load(db, shot);
        });
        QMetaObject::invokeMethod(qApp, [=] {
            if (!opened)
                respond({{"error", "Could not open the shot history"}});
            else if (!shot.isValid())
                respond({{"error", shotId > 0 ? QStringLiteral("Shot not found: %1").arg(shotId)
                                              : QStringLiteral("There are no shots yet")}});
            else
                answer(shot, loaded);
        }, Qt::QueuedConnection);
    });
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}
