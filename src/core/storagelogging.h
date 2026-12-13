#pragma once

#include "core/logtags.h"

#include <QDebug>
#include <QString>

// Logging helpers for [Storage]: whether an edit the user made reached the
// database. Tiers and suffixes are in core/logtags.h.
//
//     [Storage][Drain] nothing queued at exit
//     [Storage][Worker] "CoffeeBagStorageWorker" destroyed with 2 DB task(s) still queued - those writes are being discarded
//     [Storage][Export] shot export threads still running at exit - the exported JSON for a just-edited shot may be stale
//
// (Copied from the format strings, so a grep finds the real line.)
//
// Writes are queued to a per-storage worker, and a worker destroyed with tasks
// still queued discards them: "I rated that shot and it came back blank". The
// story spans maincontroller.cpp (drain), dbutils.h (discard) and main.cpp
// (export wait). Separate from [Equipment], which answers what gear a shot was
// pulled on; this answers whether any write survived, for every kind of record.
//
// The ordinary outcome, including "nothing queued", is DEBUG: a drain that logs
// nothing cannot be told from one that never ran. WARN is work discarded, or not
// drained before exit.

#define STORAGE_LOG_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_STORAGE, tag, msg, qDebug)
#define STORAGE_INFO_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_STORAGE, tag, msg, qInfo)
#define STORAGE_WARN_TAGGED(tag, msg) \
    DECENZA_SUBSYS_LOG(DECENZA_LOG_MARKER_STORAGE, tag, msg, qWarning)

#define STORAGE_LOG_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_STORAGE, tag, msg, qDebug)
#define STORAGE_INFO_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_STORAGE, tag, msg, qInfo)
#define STORAGE_WARN_STDERR(tag, msg) \
    DECENZA_SUBSYS_LOG_STDERR(DECENZA_LOG_MARKER_STORAGE, tag, msg, qWarning)
