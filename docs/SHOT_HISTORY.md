# Shot History & Comparison

Local storage, review, and comparison system for DE1 shots.

## Overview

[MainController](../src/controllers/maincontroller.cpp) saves qualifying extractions after completion. Maintenance cycles and discarded shots are excluded. Steam and hot-water operations alone do not start extraction history. Browsing, comparison and annotation work offline. Uploads require a connection.

## Storage backend

**SQLite** (WAL mode) — chosen for fast indexed queries on old Android tablets, efficient filtering without loading full samples, FTS5 search, and single-file backup.

Database path: under the app's writable directory as `shots.db`. Resolve at runtime via `ShotHistoryStorage::initialize()` rather than hard-coding — the path is platform-dependent and has changed between Android versions.

### Schema

[ShotHistoryStorage](../src/history/shothistorystorage.cpp) owns the tables
and migrations. `shots` stores metadata and references, `shot_samples` the
compressed curves and `shot_phases` the phase markers. The legacy
`yield_override` column holds the effective target in grams. For the original
yield selection and recipe identity see [recipes](CLAUDE_MD/RECIPES.md).

[Filter queries](../src/history/shothistorystorage_queries.cpp) combine
full-text search with linked records. Keep list reads paged and avoid loading
sample blobs for each visible row.

### Upgrades and worker connections

`probeUpgradeFloor()` refuses unsupported databases untouched. The baseline in `createTables()` matches [schema41.db](../tests/data/db/schema41.db). Before raising the [upgrade floor](../src/history/upgradefloor.h), capture the replacement fixture and verify equivalence with `tst_dbmigration` before retiring older steps.

`initialize()` runs migrations synchronously before signaling readiness. Keep the `schema_version` delete and insert in one transaction. Tables, columns and required backfills affect correctness. An optional performance index can fail with a logged warning when query results remain identical.

Follow `requestShot()` for background reads and queued delivery. Use `withTempDb()` in [dbutils.h](../src/core/dbutils.h) for worker connections, busy timeout, foreign keys and cleanup.

## Tracing a request

| Task | Entry points |
|---|---|
| List, filter or open a shot | [ShotHistoryPage](../qml/pages/ShotHistoryPage.qml), [detail and badge persistence](SHOT_REVIEW.md#4-persistence-semantics) |
| Compare shots | [ShotComparisonPage](../qml/pages/ShotComparisonPage.qml), [ShotComparisonModel](../src/models/shotcomparisonmodel.cpp) |
| Trace extraction events | [ShotDebugLogger](../src/history/shotdebuglogger.cpp) and [logging](CLAUDE_MD/LOGGING.md) |
| Read or write individual files | [ShotImporter](../src/history/shotimporter.cpp), [ShotHistoryExporter](../src/history/shothistoryexporter.cpp) |

## Write path (shot save)

`ShotDataModel` collects samples during extraction. [ShotTimingController](../src/controllers/shottimingcontroller.cpp) emits `shotProcessingReady` after any stop-at-weight settling. `MainController::onShotEnded()` assembles metadata and submits the recording to `ShotHistoryStorage::saveShot()`.

The completion handler for `shotSavedWithUuid` checks the returned ID. Only a successful save emits `shotPersisted` and passes the ID to the upload service. The history page requests summaries in pages so it can display the list without fetching every sample series.

## Data retention & backup

No automatic purge — user manages their own history. `DatabaseBackupManager` (`src/core/databasebackupmanager.*`) creates backups, including the daily auto-backup.

## Related docs

- [Device migration](CLAUDE_MD/DATA_MIGRATION.md) covers transfer and import options.
- [Visualizer](CLAUDE_MD/VISUALIZER.md) covers shot uploads and metadata.
- [Testing](CLAUDE_MD/TESTING.md) covers storage verification.
- [AI advisor](CLAUDE_MD/AI_ADVISOR.md) describes how the advisor uses shot history.
