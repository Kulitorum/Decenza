#pragma once

#include <QObject>
#include <QString>
#include <atomic>
#include <memory>

class Settings;
class ProfileStorage;
class ShotHistoryStorage;

// ShotHistoryExporter mirrors shots from the SQLite DB into individual
// visualizer-format JSON files under ProfileStorage::userHistoryPath(),
// driven by Settings::exportShotsToFile.
//
// Design:
//  * Stateless when off: no tracking of "which shots have been exported."
//  * Toggle off -> on, and app startup with the toggle already on:
//    bulk pass that self-heals anything missing or out of date. Each shot's
//    existing file is kept if its mtime is >= the shot's updated_at column,
//    so a warm run with no DB changes performs no writes and no shot-record
//    load / JSON parse.
//  * Shot deletions always remove matching exported files regardless of the
//    toggle state, so files don't become orphaned if the user turns the
//    toggle off and later deletes shots from the DB.
//  * All disk and DB I/O runs on background threads.
class ShotHistoryExporter : public QObject {
    Q_OBJECT
public:
    explicit ShotHistoryExporter(Settings* settings,
                                 ProfileStorage* profileStorage,
                                 ShotHistoryStorage* storage,
                                 QObject* parent = nullptr);
    ~ShotHistoryExporter() override;

signals:
    // Emitted on the main thread after the initial bulk export finishes.
    // "skipped" counts shots whose on-disk export was already current.
    void bulkExportFinished(int written, int skipped, int failed);

public:
    // True when no export thread is running. The shutdown drain waits on this:
    // a metadata write finishing during shutdown emits shotMetadataUpdated and
    // spawns an export thread, and this object (a stack local declared AFTER
    // MainController in main()) is destroyed FIRST, with every thread body
    // starting `if (*destroyed) return;`. Without the wait the DB row is current
    // and the exported JSON silently stale.
    bool isExportWorkIdle() const {
        return m_exportThreads->load(std::memory_order_acquire) == 0;
    }

private slots:
    void onExportToggleChanged();
    void onShotSaved(qint64 shotId);
    void onShotMetadataUpdated(qint64 shotId, bool success);
    void onShotDeleted(qint64 shotId);

private:
    void startBulkExport();
    void exportSingleShot(qint64 shotId);
    void deleteExportedShot(qint64 shotId);

    Settings* m_settings;
    ProfileStorage* m_profileStorage;
    ShotHistoryStorage* m_storage;

    std::shared_ptr<std::atomic<bool>> m_destroyed;
    // shared_ptr for the same reason m_destroyed is: the guard's decrement can
    // outlive this object, and a leaked count would make isExportWorkIdle()
    // permanently false — hanging every future drain until its timeout.
    std::shared_ptr<std::atomic<int>> m_exportThreads =
        std::make_shared<std::atomic<int>>(0);
    std::atomic<bool> m_bulkRunning{false};
};
