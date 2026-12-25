#include "pistonpurge.h"

#include <utility>

namespace {

using Cause = PistonPurgeState::Cause;
using Result = PistonPurgeState::Result;

QString causeName(Cause cause)
{
    switch (cause) {
    case Cause::None: return QStringLiteral("none");
    case Cause::Transport: return QStringLiteral("transport");
    case Cause::Service: return QStringLiteral("service");
    case Cause::ReadFailure: return QStringLiteral("readFailure");
    case Cause::Unknown: break;
    }
    return QStringLiteral("unknown");
}

// Also the page's key for the text that says what to do.
QString resultName(Result result)
{
    switch (result) {
    case Result::None: return QStringLiteral("none");
    case Result::Done: return QStringLiteral("done");
    case Result::TimeLimit: return QStringLiteral("timeLimit");
    case Result::Stopped: return QStringLiteral("stopped");
    case Result::Interrupted: return QStringLiteral("interrupted");
    case Result::SetupNeeded: return QStringLiteral("setupNeeded");
    case Result::NotReady: return QStringLiteral("notReady");
    case Result::OldFirmware: return QStringLiteral("oldFirmware");
    case Result::StepFailed: return QStringLiteral("stepFailed");
    case Result::Overpressure: return QStringLiteral("overpressure");
    case Result::OutletBlocked: return QStringLiteral("outletBlocked");
    case Result::SensorFault: return QStringLiteral("sensorFault");
    case Result::LowWater: return QStringLiteral("lowWater");
    case Result::PumpFault: return QStringLiteral("pumpFault");
    case Result::Unknown: break;
    }
    return QStringLiteral("unknown");
}

QString inWords(const std::optional<PistonPurgeState::Status>& status)
{
    if (!status) return QStringLiteral("no status");
    return QStringLiteral("purge %1, cause %2, last result %3 (0x%4)")
        .arg(status->required ? QStringLiteral("required") : QStringLiteral("not required"),
             causeName(status->cause), resultName(status->result))
        .arg(status->raw, 8, 16, QLatin1Char('0'));
}

} // namespace

PistonPurge::PistonPurge(DE1Device* machine, QObject* parent)
    : ReportedMachineFeature(machine, QStringLiteral("pistonPurge"), parent)
    , m_machineState(machine->state())
    , m_machineSubState(machine->subState())
{
    connect(machine, &DE1Device::stateChanged, this, &PistonPurge::onMachineMoved);
    connect(machine, &DE1Device::subStateChanged, this, &PistonPurge::onMachineMoved);
}

PistonPurge::Step PistonPurge::step() const
{
    if (machine().state() == DE1::State::PistonPurge) return Step::Running;
    if (m_awaiting == Awaiting::Start) return Step::Starting;
    return m_awaiting == Awaiting::Result && m_outcome.isEmpty() ? Step::Checking : Step::Idle;
}

QVariantMap PistonPurge::snapshot() const
{
    static const QStringList steps{QStringLiteral("idle"), QStringLiteral("starting"),
                                   QStringLiteral("running"), QStringLiteral("checking")};
    QVariantMap map{
        {QStringLiteral("step"), steps.at(static_cast<int>(step()))},
        // Whether the next answers still matter: the page then asks.
        {QStringLiteral("awaiting"), m_awaiting != Awaiting::Nothing},
        {QStringLiteral("cause"), causeName(state().status ? state().status->cause : Cause::None)},
        {QStringLiteral("outcome"), m_outcome},
        {QStringLiteral("resultNumber"), state().status ? state().status->resultNumber : 0},
        {QStringLiteral("blocked"), blockedBy()},
    };
    // Absent while the machine has not said.
    if (state().status) map.insert(QStringLiteral("required"), state().status->required);
    if (step() == Step::Running) {
        map.insert(QStringLiteral("stage"), machine().subStateString());
        map.insert(QStringLiteral("stageNumber"), machine().subStateInt());
    }
    return map;
}

QString PistonPurge::execute(const QString& operation, const QVariantMap&)
{
    if (!offered()) return QStringLiteral("unavailable");

    if (operation == QLatin1String("stop")) {
        if (step() != Step::Starting && step() != Step::Running) return {};
        logInfo(QStringLiteral("Stopping"));
        if (m_awaiting == Awaiting::Start) m_awaiting = Awaiting::Nothing;
        machine().stopOperation();
        emit changed();
        return {};
    }
    if (operation != QLatin1String("start")) return QStringLiteral("unsupportedOperation");
    if (step() != Step::Idle) return QStringLiteral("busy");
    if (!blockedBy().isEmpty()) return QStringLiteral("notReady");

    logInfo(QStringLiteral("Starting"));
    m_before = state().status;
    // In this order: the simulated machine starts within the request.
    await(Awaiting::Start);
    machine().requestState(DE1::State::PistonPurge);
    return {};
}

void PistonPurge::await(Awaiting what)
{
    m_awaiting = what;
    m_answers = 0;
    m_outcome.clear();
    refreshAfterCommand();
    emit changed();
}

void PistonPurge::onMachineMoved()
{
    const DE1::State was = std::exchange(m_machineState, machine().state());
    const DE1::SubState subStateWas = std::exchange(m_machineSubState, machine().subState());
    if (!offered() || (was == m_machineState && subStateWas == m_machineSubState)) return;

    if (m_machineState == DE1::State::PistonPurge) {
        m_awaiting = Awaiting::Nothing;
        m_outcome.clear();
        logStage();
        emit changed();
    } else if (was == DE1::State::PistonPurge) {
        logInfo(QStringLiteral("Ended after %1").arg(DE1::subStateToString(was, subStateWas)));
        await(Awaiting::Result);
    } else if (was == DE1::State::AirPurge
               || (subStateWas == DE1::SubState::PurgeNeeded)
                   != (m_machineSubState == DE1::SubState::PurgeNeeded)) {
        refreshAfterCommand();
    }
}

void PistonPurge::onTaken(uint32_t address)
{
    if (!feature()->liveRegisters().contains(address)) return;
    const std::optional<Status> logged = std::exchange(m_logged, state().status);
    if (m_logged && (!logged || logged->raw != m_logged->raw))
        logInfo(QStringLiteral("The machine: %1").arg(inWords(m_logged)));

    // The first answer after a start or an end can still be from before it.
    if (m_awaiting == Awaiting::Nothing || ++m_answers < 2) return;
    if (m_awaiting == Awaiting::Start) finishStart();
    else finishPurge();
}

void PistonPurge::finishStart()
{
    // A refused start may leave the last purge's result as it was.
    const auto& now = state().status;
    const bool newResult = state().statusAnswered && m_before && now->result != Result::None
        && now->resultNumber != m_before->resultNumber;
    finish(newResult ? resultName(now->result) : QStringLiteral("notStarted"),
           QStringLiteral("The machine did not start. Before: %1. After: %2")
               .arg(inWords(m_before), inWords(now)), true);
}

void PistonPurge::finishPurge()
{
    if (!state().statusAnswered && !m_outcome.isEmpty()) return;  // still parking, as far as is known
    if (!state().statusAnswered || state().status->result == Result::None) {
        finish(QStringLiteral("noReport"), QStringLiteral("The machine did not say how the purge ended"), true);
        return;
    }
    const Status& status = *state().status;
    if (status.result == Result::Done && status.required) {
        if (!m_outcome.isEmpty()) return;
        m_outcome = QStringLiteral("parking");
        logInfo(QStringLiteral("Done, but still required: waiting for the machine"));
        emit changed();
        return;
    }
    const bool failed = status.result != Result::Done && status.result != Result::Stopped;
    finish(resultName(status.result),
           QStringLiteral("%1: %2").arg(failed ? QStringLiteral("Failed") : QStringLiteral("Finished"),
                                        inWords(status)), failed);
}

void PistonPurge::finish(const QString& outcome, const QString& log, bool failed)
{
    m_awaiting = Awaiting::Nothing;
    m_outcome = outcome;
    failed ? logWarning(log) : logInfo(log);
    emit changed();
}

void PistonPurge::logStage() const
{
    logInfo(QStringLiteral("Stage %1: %2").arg(machine().subStateInt())
                .arg(DE1::subStateToString(machine().state(), machine().subState())));
}

void PistonPurge::onAllRead()
{
    if (!offered()) return;
    if (step() == Step::Running) logStage();
    send({feature()->announce()});
    refreshAfterCommand();
}

void PistonPurge::forget()
{
    ReportedMachineFeature::forget();
    m_awaiting = Awaiting::Nothing;
    m_before.reset();
    m_logged.reset();
    m_outcome.clear();
}

QString PistonPurge::describe() const
{
    if (!state().support) return QStringLiteral("nothing about its features");
    return QStringLiteral("features 0x%1, piston purge %2")
        .arg(state().support->raw, 8, 16, QLatin1Char('0'))
        .arg(offered() ? QStringLiteral("supported") : QStringLiteral("not supported"));
}
