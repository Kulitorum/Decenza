#include "shotuploads.h"

#include "core/settings_upload.h"
#include "core/diagnosticlogging.h"
#include "history/shothistorystorage.h"
#include "network/shotpayloadhelpers.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QPointer>
#include <QSqlError>
#include <QSqlQuery>
#include "core/dbutils.h"

#include <QTimer>
#include <algorithm>
#include <limits>

ShotUploads::ShotUploads(SettingsUpload* settings, ShotHistoryStorage* storage,
                         QList<ShotUploadDestination*> destinations, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_storage(storage)
    , m_destinations(std::move(destinations))
{
    for (ShotUploadDestination* destination : std::as_const(m_destinations)) {
        m_owners.insert(destination, destination->account());
        // Queued: the attempt's own signals run before anything follows it.
        destination->setAttemptCallback([this, destination](Attempt attempt) {
            QMetaObject::invokeMethod(this, [this, destination, attempt]() { onAttempt(destination, attempt); },
                                      Qt::QueuedConnection);
        });
    }
    connect(storage, &ShotHistoryStorage::shotMetadataUpdated, this, &ShotUploads::onShotEdited);
    connect(storage, &ShotHistoryStorage::shotPulledFromVisualizer, this, &ShotUploads::onShotPulled);
    // Whatever can change what a destination is missing.
    for (auto changed : {&ShotHistoryStorage::readyChanged, &ShotHistoryStorage::historyDataChanged})
        connect(storage, changed, this, &ShotUploads::refreshMissing);
    for (auto changed : {&ShotHistoryStorage::shotSaved, &ShotHistoryStorage::shotDeleted})
        connect(storage, changed, this, &ShotUploads::refreshMissing);
    connect(storage, &ShotHistoryStorage::shotMetadataUpdated, this, &ShotUploads::refreshMissing);
    for (auto changed : {&ShotHistoryStorage::visualizerInfoUpdated,
                         &ShotHistoryStorage::uploadOutcomeUpdated, &ShotHistoryStorage::decentUploadStateUpdated})
        connect(storage, changed, this, &ShotUploads::refreshMissing);
    connect(storage, &ShotHistoryStorage::shotsDeleted, this, &ShotUploads::refreshMissing);
    connect(storage, &ShotHistoryStorage::shotPulledFromVisualizer, this, &ShotUploads::refreshMissing);
    connect(settings, &SettingsUpload::minDurationChanged, this, &ShotUploads::refreshMissing);
    connect(settings, &SettingsUpload::rateLimitedUntilChanged, this, [this](const QString& name) {
        if (ShotUploadDestination* destination = destinationNamed(name)) followRateLimit(destination);
    });
    // A wait stored before a restart still holds.
    for (ShotUploadDestination* destination : std::as_const(m_destinations)) followRateLimit(destination);
    // The history may already be ready (MainController initializes it first): readyChanged would not come.
    refreshMissing();
}

void ShotUploads::uploadNow(qint64 shotId) {
    if (shotId <= 0) return;
    // The page's saves so far, including those still being written, go with this
    // upload: it reads the row after every queued write.
    const auto held = m_held.find(shotId);
    if (held != m_held.end()) {
        held->edited.clear();
        for (auto& taken : held->pending) taken = true;
    }
    enqueue(shotId, Send::UploadOrUpdate);
}

void ShotUploads::shotSaved(qint64 shotId) {
    if (shotId > 0 && m_settings->autoUpload()) enqueue(shotId, Send::UploadOrUpdate);
}

QStringList ShotUploads::activeDestinations() const {
    QStringList names;
    for (const ShotUploadDestination* destination : m_destinations)
        if (destination->isActive()) names << destination->name();
    return names;
}

static bool affected(const ShotUploadDestination* destination, ShotUploadChange change) {
    return change == ShotUploadChange::Both
        || (change == ShotUploadChange::DecentOnly && destination->name() == QLatin1String("decent"));
}

QStringList ShotUploads::destinationsHolding(QSqlDatabase& db, qint64 shotId, ShotUploadChange change) const {
    QStringList names;
    for (const ShotUploadDestination* destination : m_destinations)
        if (affected(destination, change) && destination->holdsShot(db, shotId)) names << destination->name();
    return names;
}

QStringList ShotUploads::autoUpdateDestinations(const QStringList& holding) const {
    QStringList names;
    if (!m_settings->autoUpdate()) return names;
    for (const QString& name : activeDestinations())
        if (holding.contains(name)) names << name;
    return names;
}

void ShotUploads::holdUpdates(qint64 shotId) {
    if (shotId <= 0) return;
    auto& held = m_held[shotId];
    held.released = false;
    if (!held.owners.isEmpty()) return;
    for (auto* destination : std::as_const(m_destinations))
        held.owners.insert(destination, destination->account());
}

void ShotUploads::expectHeldEdit(qint64 shotId, const QString& requestId) {
    const auto held = m_held.find(shotId);
    if (held != m_held.end() && !requestId.isEmpty()) held->pending.insert(requestId, false);
}

void ShotUploads::releaseUpdates(qint64 shotId) {
    auto it = m_held.find(shotId);
    if (it == m_held.end()) return;
    if (!it->pending.isEmpty()) {
        it->released = true;
        return;
    }
    const Held held = m_held.take(shotId);
    if (!m_settings->autoUpdate()) return;
    for (auto* destination : held.edited)
        if (destination->isActive() && held.owners.value(destination) == destination->account())
            enqueueTo(destination, shotId, Send::UpdateOnly, false);
}

void ShotUploads::onShotEdited(qint64 shotId, bool success, ShotUploadChange change, const QString& requestId) {
    if (shotId <= 0) return;
    // A concurrent MCP edit must not consume a pending review save.
    const auto held = m_held.find(shotId);
    const bool pageSave = held != m_held.end() && held->pending.contains(requestId);
    const bool takenByUpload = pageSave && held->pending.take(requestId);
    const bool release = pageSave && held->released && held->pending.isEmpty();
    if (success && !takenByUpload) dispatchEdit(shotId, change, pageSave);
    if (release) releaseUpdates(shotId);
}

void ShotUploads::onShotPulled(qint64 shotId, const QVariantMap&, const QVariantMap& written) {
    if (shotId > 0 && !written.isEmpty())
        dispatchEdit(shotId, ShotUploadChange::DecentOnly, m_held.contains(shotId));
}

// Storage has already cleared only the rejections affected by the edit.
// A pull must never wake a pending Visualizer PATCH or supersede its receipt.
void ShotUploads::dispatchEdit(qint64 shotId, ShotUploadChange change, bool defer) {
    for (auto* destination : std::as_const(m_destinations)) {
        if (!affected(destination, change)) continue;
        auto current = m_current.find(destination);
        if (current != m_current.end() && current->shotId == shotId) current->superseded = true;
        m_storage->requestRecordUploadOutcome(shotId, destination->name(), ShotHistoryStorage::UploadOutcome::Edited);
        destination->noteEdited(shotId);
        if (defer) m_held[shotId].edited.insert(destination);
        else if (m_settings->autoUpdate() && destination->isActive())
            enqueueTo(destination, shotId, Send::UpdateOnly, false);
    }
}

void ShotUploads::enqueue(qint64 shotId, Send how) {
    for (ShotUploadDestination* destination : std::as_const(m_destinations))
        if (destination->isActive()) enqueueTo(destination, shotId, how, false);
}

// A queued upload belongs to the account that requested it. Keep an
// in-flight attempt until its callback drains so it cannot finish a new job.
void ShotUploads::checkAccount(ShotUploadDestination* destination) {
    const auto account = destination->account();
    if (m_owners.value(destination) == account) return;
    m_owners.insert(destination, account);
    auto current = m_current.find(destination);
    if (current != m_current.end()) current->cancelled = true;
    dropQueue(destination, QStringLiteral("account changed"));
    if (m_settings->missingRunStartedAt(destination->name()))
        m_settings->setMissingRunStartedAt(destination->name(), 0);
}

void ShotUploads::enqueueTo(ShotUploadDestination* destination, qint64 shotId, Send how, bool background) {
    checkAccount(destination);
    QList<Job>& queue = m_queues[destination];
    auto queued = std::find_if(queue.begin(), queue.end(), [shotId](const Job& job) { return job.shotId == shotId; });
    const auto pacing = m_pacing.constFind(destination);
    // An explicit upload takes precedence. An edit alone must never turn a
    // create-only job into an unconditional replacement.
    const auto merged = [how](Send existing) {
        return how == Send::UploadOrUpdate || existing == Send::UpdateOnly ? how : existing;
    };
    if (!background && pacing != m_pacing.cend() && pacing->shotId == shotId) {
        // Asked for now while it waits for a background turn: it goes now, once.
        queue.prepend({shotId, merged(pacing->how), false});
        m_pacing.erase(pacing);
    } else if (queued == queue.end()) {
        queue.append({shotId, how, background});
    } else {
        queued->how = merged(queued->how);
        queued->background = queued->background && background;
    }
    pump(destination);
}

// The run's lines go under the destination's own marker, so [Decent] or
// [Visualizer] at INFO tells the whole story of its uploads.
static void logUploads(const QString& destination, const QString& text, bool warn = false) {
    if (destination == QLatin1String("decent")) {
        if (warn) DIAG_WARN(DECENT, "ShotUploads") << text;
        else DIAG_INFO(DECENT, "ShotUploads") << text;
    } else {
        if (warn) DIAG_WARN(VISUALIZER, "ShotUploads") << text;
        else DIAG_INFO(VISUALIZER, "ShotUploads") << text;
    }
}

void ShotUploads::pump(ShotUploadDestination* destination) {
    sendNext(destination);
    noteWaitingUntilReady(destination);
}

void ShotUploads::sendNext(ShotUploadDestination* destination) {
    checkAccount(destination);
    if (m_current.value(destination).shotId != 0) return;
    if (!destination->isActive()) {
        dropQueue(destination, QStringLiteral("switched off or signed out"));
        return;
    }
    if (m_rateLimitWaits.contains(destination)) return;   // followRateLimit() pumps when the wait ends
    QList<Job>& queue = m_queues[destination];
    // A background send goes only when its pacer turn comes, one at a time, and not while the machine
    // is operating (setMachineOperating(false) pumps again); sends the user asked for go meanwhile.
    const bool backgroundMayGo = !m_machineOperating && !m_pacing.contains(destination);
    const bool uploadReady = backgroundMayGo && destination->backgroundSendReady(Send::CreateOnly);
    const bool updateReady = backgroundMayGo && destination->backgroundSendReady(Send::UpdateOnly);
    const auto next = std::find_if(queue.begin(), queue.end(), [uploadReady, updateReady](const Job& job) {
        return !job.background || (job.how == Send::UpdateOnly ? updateReady : uploadReady);
    });
    if (next == queue.end()) return;
    const Job job = *next;
    queue.erase(next);
    if (!job.background) {
        m_current.insert(destination, Current{job.shotId, job.how, 1, {}, false});
        destination->attemptSavedShot(job.shotId, job.how);
        return;
    }
    m_pacing.insert(destination, job);
    destination->paceBackground(this, [this, destination, shotId = job.shotId, owner = destination->account()]() {
        checkAccount(destination);
        if (owner != destination->account()) return;
        const auto pacing = m_pacing.find(destination);
        if (pacing == m_pacing.end() || pacing->shotId != shotId) return;   // sent now, or dropped
        const Job turn = m_pacing.take(destination);
        if (m_current.value(destination).shotId != 0 || m_rateLimitWaits.contains(destination)
            || m_machineOperating || !destination->isActive() || !destination->backgroundSendReady(turn.how)) {
            // Not its moment after all: back to the front for pump() to decide.
            m_queues[destination].prepend(turn);
            pump(destination);
            return;
        }
        m_current.insert(destination, Current{turn.shotId, turn.how, 1, {}, true});
        destination->attemptSavedShot(turn.shotId, turn.how);
    });
}

void ShotUploads::dropQueue(ShotUploadDestination* destination, const QString& why) {
    QList<Job>& queue = m_queues[destination];
    if (!queue.isEmpty())
        logUploads(destination->name(), QStringLiteral("%1 queued shot(s) not sent (%2); Upload missing shots offers them")
                                            .arg(queue.size()).arg(why));
    queue.clear();
    m_pacing.remove(destination);
    if (m_runs.contains(destination)) endRun(destination, why);
}

void ShotUploads::onAttempt(ShotUploadDestination* destination, Attempt attempt) {
    checkAccount(destination);
    const auto current = m_current.find(destination);
    if (current == m_current.end() || current->shotId == 0) return;
    if (current->cancelled) return finishSend(destination, {Outcome::NothingToSend, 0});
    attempt.attempts = current->attempt;
    attempt.background = current->background;
    // A retry seconds later cannot get past a rate limit measured in minutes.
    const bool rateLimited = attempt.outcome == Outcome::Transient && attempt.httpStatus == 429;
    if (attempt.outcome == Outcome::Transient && !rateLimited && current->attempt < kAttempts) {
        const int delayMs = m_retryDelayMs * current->attempt;
        ++current->attempt;
        current->last = attempt;
        QTimer::singleShot(delayMs, this, [this, destination]() {
            checkAccount(destination);
            const Current retry = m_current.value(destination);
            if (retry.shotId == 0) return;
            if (retry.cancelled) return finishSend(destination, {Outcome::NothingToSend, 0});
            // Switched off during the wait: the send ends on the attempt that failed.
            if (!destination->isActive())
                finishSend(destination, retry.last);
            else {
                m_current[destination].superseded = false;
                destination->attemptSavedShot(retry.shotId, retry.how);
            }
        });
        return;
    }
    finishSend(destination, attempt);
}

void ShotUploads::finishSend(ShotUploadDestination* destination, Attempt last) {
    const auto completed = m_current.take(destination);
    const qint64 shotId = completed.shotId;
    using Record = ShotHistoryStorage::UploadOutcome;
    switch (last.outcome) {
    case Outcome::Sent:
        m_storage->requestRecordUploadOutcome(shotId, destination->name(), Record::Sent);
        break;
    case Outcome::Transient:
        m_storage->requestRecordUploadOutcome(shotId, destination->name(), Record::Failed, last.httpStatus);
        break;
    case Outcome::Rejected:
        if (!completed.superseded)
            m_storage->requestRecordUploadOutcome(shotId, destination->name(), Record::Rejected, last.httpStatus);
        break;
    case Outcome::NothingToSend:
    case Outcome::AuthFailed:
    case Outcome::AccountRefused:
        break;
    }
    destination->sendFinished(shotId, last);
    // Before the run moves on, so its next batch waits with the rest of the queue.
    if (last.outcome == Outcome::Transient && last.httpStatus == 429)
        m_settings->noteRateLimited(destination->name());
    const bool refused = last.outcome == Outcome::AuthFailed || last.outcome == Outcome::AccountRefused;
    const auto run = m_runs.find(destination);
    if (!completed.cancelled && run != m_runs.end() && run->outstanding.remove(shotId)) {
        ++run->done;
        if (last.outcome == Outcome::Sent) ++run->sent;
        else if (last.outcome != Outcome::NothingToSend) ++run->failed;
        emit missingChanged();
        if (!refused && run->outstanding.isEmpty()) nextBatch(destination);
    }
    // The account needs attention: nothing queued for it can succeed until then,
    // whichever send was refused.
    if (refused)
        dropQueue(destination, last.outcome == Outcome::AuthFailed ? QStringLiteral("the account needs signing in again")
                                                                    : QStringLiteral("the account refused the upload"));
    QMetaObject::invokeMethod(this, [this, destination]() { pump(destination); }, Qt::QueuedConnection);
}

ShotUploadDestination* ShotUploads::destinationNamed(const QString& name) const {
    for (ShotUploadDestination* destination : m_destinations)
        if (destination->name() == name) return destination;
    return nullptr;
}

bool ShotUploads::uploadMissing(const QString& name) {
    ShotUploadDestination* destination = destinationNamed(name);
    if (!destination) return false;
    checkAccount(destination);
    if (!destination->isActive() || m_runs.contains(destination)) return false;
    m_settings->setMissingRunStartedAt(name, QDateTime::currentSecsSinceEpoch());
    startRun(destination, 0);
    return true;
}

void ShotUploads::resumeMissingRuns() {
    if (!m_storage->isReady()) return;   // MainController calls again on readyChanged
    for (ShotUploadDestination* destination : std::as_const(m_destinations)) {
        checkAccount(destination);
        const qint64 startedAt = m_settings->missingRunStartedAt(destination->name());
        if (startedAt > 0 && destination->isActive() && !m_runs.contains(destination))
            startRun(destination, startedAt);
    }
}

void ShotUploads::setMachineOperating(bool operating) {
    m_machineOperating = operating;
    if (operating) return;
    for (ShotUploadDestination* destination : std::as_const(m_destinations)) pump(destination);
    for (ShotUploadDestination* destination : m_runs.keys()) nextBatch(destination);
}

void ShotUploads::readinessChanged() {
    for (ShotUploadDestination* destination : std::as_const(m_destinations)) pump(destination);
}

// Background sends are queued, nothing is in flight, and none of them may go
// until the destination is ready (Decent: no DE1 for a first upload).
void ShotUploads::noteWaitingUntilReady(ShotUploadDestination* destination) {
    const auto run = m_runs.find(destination);
    if (run == m_runs.end()) return;
    const QString waitingFor = waitingUntilReady(destination) ? destination->notReadyStatus() : QString();
    if (waitingFor == run->waitingFor) return;
    run->waitingFor = waitingFor;
    logUploads(destination->name(),
               waitingFor == QLatin1String("waitingForSerial")
                   ? QStringLiteral("Upload missing shots waiting: the DE1 reports no serial number and the account "
                                    "settled none for it")
               : !waitingFor.isEmpty() ? QStringLiteral("Upload missing shots waiting for the machine to connect")
                                       : QStringLiteral("Upload missing shots no longer waiting for the machine"));
    emit missingChanged();
}

bool ShotUploads::waitingUntilReady(ShotUploadDestination* destination) const {
    if (m_current.value(destination).shotId != 0 || m_pacing.contains(destination)) return false;
    bool anyBackground = false;
    for (const Job& job : m_queues.value(destination)) {
        if (!job.background) continue;
        if (destination->backgroundSendReady(job.how)) return false;
        anyBackground = true;
    }
    return anyBackground;
}

QVariantMap ShotUploads::missing() const {
    QVariantMap all;
    for (ShotUploadDestination* destination : m_destinations) {
        const auto count = m_counts.constFind(destination->name());
        const auto run = m_runs.constFind(destination);
        const bool held = m_rateLimitWaits.contains(destination);
        if (count == m_counts.constEnd() && run == m_runs.constEnd() && !held) continue;
        QVariantMap entry;
        if (count != m_counts.constEnd()) {
            entry[QStringLiteral("count")] = int(count->shotIds.size());
            entry[QStringLiteral("failed")] = count->failed;
            entry[QStringLiteral("unsentEdits")] = count->unsentEdits;
        }
        const bool running = run != m_runs.constEnd();
        entry[QStringLiteral("running")] = running;
        const int skipped = m_skipped.value(destination->name());
        entry[QStringLiteral("skipped")] = qMax(0, skipped);
        if (running) {
            entry[QStringLiteral("done")] = run->done;
            entry[QStringLiteral("sent")] = run->sent;
            entry[QStringLiteral("total")] = run->total;
        }
        if (held) entry[QStringLiteral("resumeAtMs")] = m_settings->rateLimitedUntilMs(destination->name());
        const int failed = count != m_counts.constEnd() ? count->failed : 0;
        entry[QStringLiteral("status")] = !running && skipped < 0              ? QStringLiteral("checkFailed")
                                        : held                                 ? QStringLiteral("slowedDown")
                                        : running && run->selecting && destination->name() == QLatin1String("visualizer")
                                                                                ? QStringLiteral("checkingHistory")
                                        : running && !run->waitingFor.isEmpty() ? run->waitingFor
                                        : running                              ? QStringLiteral("uploading")
                                        : failed > 0                           ? QStringLiteral("failedBefore")
                                                                                : QString();
        all[destination->name()] = entry;
    }
    return all;
}

void ShotUploads::refreshMissing() {
    if (m_counting) {
        m_countAgain = true;
        return;
    }
    if (!m_storage->isReady()) return;   // readyChanged counts once the history is readable
    struct Target { QString name, held, unsent; };
    QList<Target> targets;
    for (const ShotUploadDestination* destination : std::as_const(m_destinations))
        if (destination->isActive())
            targets.append({destination->name(), destination->heldCondition(), destination->unsentEditCondition()});
    m_counting = true;
    const QString dbPath = m_storage->databasePath();
    const double minDuration = m_settings->minDuration();
    QPointer<ShotUploads> self(this);
    m_storage->runAfterQueuedWrites([self, dbPath, minDuration, targets]() {
        QHash<QString, Missing> counts;
        withTempDb(dbPath, "missing_count", [&](QSqlDatabase& db) {
            for (const Target& t : targets) counts.insert(t.name, findMissingFor(db, t.name, t.held, t.unsent, minDuration, 0));
        });
        QMetaObject::invokeMethod(qApp, [self, counts, targets]() {
            if (!self) return;
            self->m_counting = false;
            // A count that could not be read keeps the last one rather than reading as nothing missing.
            QHash<QString, Missing> next;
            for (const Target& t : targets) {
                const Missing counted = counts.value(t.name);
                if (counted.readable)
                    next.insert(t.name, counted);
                else if (self->m_counts.contains(t.name))
                    next.insert(t.name, self->m_counts.value(t.name));
            }
            self->m_counts = next;
            emit self->missingChanged();
            if (self->m_countAgain) {
                self->m_countAgain = false;
                self->refreshMissing();
            }
        }, Qt::QueuedConnection);
    });
}

void ShotUploads::startRun(ShotUploadDestination* destination, qint64 skipFailedSince) {
    Run started;
    started.id = ++m_nextRunId;
    m_skipped.remove(destination->name());
    m_runs.insert(destination, started);
    emit missingChanged();
    const QString dbPath = m_storage->databasePath();
    const double minDuration = m_settings->minDuration();
    const QString name = destination->name(), held = destination->heldCondition(),
                  unsent = destination->unsentEditCondition();
    QPointer<ShotUploads> self(this);
    // After every queued write, so outcomes just recorded are read.
    m_storage->runAfterQueuedWrites([self, destination, dbPath, minDuration, skipFailedSince, name, held, unsent, id = started.id]() {
        Missing missing;
        withTempDb(dbPath, "missing_shots", [&](QSqlDatabase& db) {
            missing = findMissingFor(db, name, held, unsent, minDuration, skipFailedSince, true);
        });
        QMetaObject::invokeMethod(qApp, [self, destination, missing, name, skipFailedSince, id]() {
            if (!self) return;
            self->checkAccount(destination);
            const auto run = self->m_runs.find(destination);
            if (run == self->m_runs.end() || run->id != id) return;
            if (!missing.readable) {
                // Kept for the next press or launch: one bad read must not lose the run.
                self->m_runs.erase(run);
                emit self->missingChanged();
                logUploads(name, QStringLiteral("Upload missing shots not started: the history could not be read"), true);
                return;
            }
            const auto ready = [self, destination, missing, id, resumed = skipFailedSince > 0](std::optional<QSet<qint64>> skip) {
                if (self) self->finishSelection(destination, id, resumed, missing, std::move(skip));
            };
            if (missing.starts.isEmpty()) ready(QSet<qint64>{});
            else destination->checkMissing(missing.starts, ready);
        }, Qt::QueuedConnection);
    });
}

void ShotUploads::finishSelection(ShotUploadDestination* destination, int id, bool resumed,
                                  const Missing& missing, std::optional<QSet<qint64>> skip) {
    checkAccount(destination);
    const QString name = destination->name();
    auto current = m_runs.find(destination);
    if (current == m_runs.end() || current->id != id) return;
    if (!destination->isActive()) {
        endRun(destination, QStringLiteral("switched off or signed out"));
        return;
    }
    if (!skip) {
        m_skipped[name] = -1;
        endRun(destination, QStringLiteral("could not verify remote history"));
        return;
    }
    skip->unite(missing.ambiguous);
    m_skipped[name] = int(skip->size());
    current->pending = missing.shotIds;
    current->pending.removeIf([&](qint64 shot) { return skip->contains(shot); });
    current->unsentLeft = missing.unsentEdits;
    current->total = int(current->pending.size());
    current->selecting = false;
    logUploads(name, QStringLiteral("Upload missing shots %1: %2 shot(s), %3 of them unsent edits, %4 skipped")
                     .arg(resumed ? QStringLiteral("resumed after a restart") : QStringLiteral("started"))
                     .arg(current->total).arg(missing.unsentEdits).arg(skip->size()));
    emit missingChanged();
    nextBatch(destination);
}

void ShotUploads::nextBatch(ShotUploadDestination* destination) {
    checkAccount(destination);
    const auto run = m_runs.find(destination);
    if (run == m_runs.end() || run->selecting || run->waiting || !run->outstanding.isEmpty()) return;
    if (!destination->isActive()) {
        endRun(destination, QStringLiteral("switched off or signed out"));
        return;
    }
    if (run->pending.isEmpty()) {
        endRun(destination, QStringLiteral("finished"));
        return;
    }
    if (m_machineOperating) {   // setMachineOperating(false) comes back here
        if (!run->paused) logUploads(destination->name(), QStringLiteral("Upload missing shots paused while the machine is operating"));
        run->paused = true;
        return;
    }
    if (run->sinceBatch.isValid()) {
        const qint64 wait = m_batchSpacingMs - run->sinceBatch.elapsed();
        if (wait > 0) {
            waitBeforeNextBatch(destination, *run, wait);
            return;
        }
    }
    run->paused = false;
    run->sinceBatch.start();
    const auto current = m_current.value(destination);
    const qint64 sending = current.cancelled ? 0 : current.shotId;
    const qint64 pacing = m_pacing.value(destination).shotId;
    for (int i = 0; i < kBatchSize && !run->pending.isEmpty(); ++i) {
        const qint64 shotId = run->pending.takeFirst();
        // Unsent edits come first, and go as updates: only their edited fields, so
        // edits made on the destination's side are not overwritten.
        const Send how = run->unsentLeft > 0 ? Send::UpdateOnly : Send::CreateOnly;
        if (run->unsentLeft > 0) --run->unsentLeft;
        run->outstanding.insert(shotId);
        // Already being sent: its finish counts for the run, and a second send would repeat it.
        if (shotId != sending && shotId != pacing) enqueueTo(destination, shotId, how, true);
    }
}

void ShotUploads::endRun(ShotUploadDestination* destination, const QString& why) {
    const Run run = m_runs.take(destination);
    m_settings->setMissingRunStartedAt(destination->name(), 0);
    emit missingChanged();
    QString tally = QStringLiteral("%1 of %2 sent").arg(run.sent).arg(run.total);
    if (run.failed > 0) tally += QStringLiteral(", %1 failed").arg(run.failed);
    if (const int skipped = run.done - run.sent - run.failed; skipped > 0)
        tally += QStringLiteral(", %1 had nothing to send").arg(skipped);
    logUploads(destination->name(), QStringLiteral("Upload missing shots ended (%1): %2").arg(why, tally));
}

void ShotUploads::waitBeforeNextBatch(ShotUploadDestination* destination, Run& run, qint64 ms) {
    run.waiting = true;
    QTimer::singleShot(int(ms), this, [this, destination, id = run.id]() {
        const auto waited = m_runs.find(destination);
        if (waited == m_runs.end() || waited->id != id) return;
        waited->waiting = false;
        nextBatch(destination);
    });
}

void ShotUploads::followRateLimit(ShotUploadDestination* destination) {
    const QString name = destination->name();
    const qint64 left = m_settings->rateLimitRemainingMs(name);
    if (left > SettingsUpload::kRateLimitWaitMs) {   // the clock went back since it was stored
        m_settings->setRateLimitedUntilMs(name, QDateTime::currentMSecsSinceEpoch() + SettingsUpload::kRateLimitWaitMs);
        return;   // the change signal brings it back here
    }
    if (left > 0) {
        QTimer*& timer = m_rateLimitWaits[destination];
        const bool started = !timer;
        if (started) {
            timer = new QTimer(this);
            timer->setSingleShot(true);
            connect(timer, &QTimer::timeout, this, [this, destination]() { followRateLimit(destination); });
        }
        timer->start(int(left));
        if (started) {
            emit missingChanged();
            logUploads(name, QStringLiteral("uploads wait %1 min: the server asked to slow down (HTTP 429); "
                                            "%2 queued shot(s) go when it ends")
                                 .arg((left + 59999) / 60000).arg(m_queues.value(destination).size()));
        }
        return;
    }
    QTimer* timer = m_rateLimitWaits.take(destination);
    if (m_settings->rateLimitedUntilMs(name) > 0)
        m_settings->setRateLimitedUntilMs(name, 0);   // the change signal finds nothing held
    if (!timer) return;
    timer->deleteLater();
    emit missingChanged();
    logUploads(name, QStringLiteral("uploads continuing after the server's wait"));
    pump(destination);
}

ShotUploads::Missing ShotUploads::findMissingFor(QSqlDatabase& db, const QString& name, const QString& held,
                                                 const QString& unsent, double minDurationSec, qint64 skipFailedSince, bool collectStarts) {
    Missing missing;
    // On the DB worker. Measured 2026-10-05 (MacBook Pro, warm cache, rows
    // rewritten so these late-added columns follow profile_json/debug_log):
    // 1,217 shots / 21 MB median 1.3 ms, worst 4.3 ms; 4,962 shots / 57 MB
    // median 5.0 ms, worst 7.2 ms. It grows with the history's bytes.
    // profile_json is read only where beverage_type is empty (uploadBeverageType's
    // fallback); migration 6 and the import fill that column.
    QSqlQuery q(db);
    const QString sql = QStringLiteral(
        "SELECT id, beverage_type, duration_seconds, "
        "CASE WHEN COALESCE(beverage_type, '') = '' THEN profile_json END, "
        "((%3) AND (%2)) AS unsent, %1_failed_at IS NOT NULL, timestamp, %4 "
        "FROM shots WHERE %1_rejected_at IS NULL AND (NOT (%3) OR (%2)) "
        "AND (%1_failed_at IS NULL OR %1_failed_at < :since) "
        "ORDER BY unsent DESC, timestamp DESC, id DESC").arg(name, unsent, held,
            // Only a run needs this indexed lookup. Two local rows at the same
            // second are ambiguous even if one already has a destination id.
            collectStarts ? QStringLiteral("EXISTS (SELECT 1 FROM shots other WHERE other.timestamp = shots.timestamp AND other.id <> shots.id)")
                          : QStringLiteral("0"));
    const bool prepared = q.prepare(sql);
    q.bindValue(":since", skipFailedSince > 0 ? skipFailedSince : std::numeric_limits<qint64>::max());
    if (!prepared || !q.exec()) {
        logUploads(name, QStringLiteral("missing shots could not be read - %1").arg(q.lastError().text()), true);
        return missing;
    }
    while (q.next()) {
        ShotProjection shot;
        shot.beverageType = q.value(1).toString();
        shot.durationSec = q.value(2).toDouble();
        shot.profileJson = q.value(3).toString();
        if (uploadIneligibility(shot, minDurationSec) != UploadIneligible::None) continue;
        missing.shotIds.append(q.value(0).toLongLong());
        if (q.value(4).toBool())
            ++missing.unsentEdits;
        else {
            if (collectStarts) {
                const qint64 id = q.value(0).toLongLong();
                if (q.value(7).toBool()) missing.ambiguous.insert(id);
                else missing.starts.insert(id, q.value(6).toLongLong());
            }
            if (q.value(5).toBool()) ++missing.failed;
        }
    }
    if (q.lastError().isValid()) {
        logUploads(name, QStringLiteral("missing shots could not be read - %1").arg(q.lastError().text()), true);
        return {};
    }
    missing.readable = true;
    return missing;
}
