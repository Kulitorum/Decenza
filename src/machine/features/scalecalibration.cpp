#include "scalecalibration.h"

#include <tuple>
#include <utility>

namespace {

using Step = ScaleCalibrationState::Step;
using Problem = ScaleCalibrationState::Problem;

QString stepName(Step step)
{
    switch (step) {
    case Step::Idle: return QStringLiteral("idle");
    case Step::Zeroing: return QStringLiteral("zeroing");
    case Step::Measuring: return QStringLiteral("measuring");
    case Step::Taring: return QStringLiteral("taring");
    case Step::Done: return QStringLiteral("done");
    case Step::Failed: return QStringLiteral("failed");
    case Step::Unknown: break;
    }
    return QStringLiteral("unknown");
}

// Also the page's key for the text that says what to do.
QString problemName(Problem problem)
{
    switch (problem) {
    case Problem::None: return QStringLiteral("none");
    case Problem::Incomplete: return QStringLiteral("incomplete");
    case Problem::NoZero: return QStringLiteral("noZero");
    case Problem::NotSettled: return QStringLiteral("notSettled");
    case Problem::BadWeight: return QStringLiteral("badWeight");
    case Problem::BadDelta: return QStringLiteral("badDelta");
    case Problem::IllConditioned: return QStringLiteral("illConditioned");
    case Problem::OutOfRange: return QStringLiteral("outOfRange");
    case Problem::NotIsolated: return QStringLiteral("notIsolated");
    case Problem::Unknown: break;
    }
    return QStringLiteral("unknown");
}

QString inWords(const std::optional<ScaleCalibrationState::Report>& report)
{
    if (!report) return QStringLiteral("no report");
    QString progress;
    if (report->step == Step::Zeroing || report->step == Step::Measuring)
        progress = QStringLiteral(", %1, %2 s left")
                       .arg(report->settling ? QStringLiteral("settling") : QStringLiteral("averaging"))
                       .arg(report->secondsLeft);
    return QStringLiteral("%1, sensor %2%3, problem %4 (0x%5)")
        .arg(stepName(report->step),
             report->sensor == 0 ? QStringLiteral("none") : QString::number(report->sensor),
             progress, problemName(report->problem))
        .arg(report->raw, 8, 16, QLatin1Char('0'));
}

} // namespace

ScaleCalibration::ScaleCalibration(DE1Device* machine, QObject* parent)
    : ReportedMachineFeature(machine, QStringLiteral("scaleCalibration"), parent)
{
    connect(this, &MachineFeature::settled, this, [this](bool taken) {
        if (m_awaiting != Awaiting::Weight) return;
        if (taken) askForReport(Awaiting::Before);
        else fail(QStringLiteral("weightNotTaken"),
                  QStringLiteral("Not measuring: the machine does not hold the weight that was sent"));
    });
}

QVariantMap ScaleCalibration::snapshot() const
{
    static const QStringList tasks{QStringLiteral("zero"), QStringLiteral("firstSensor"),
                                   QStringLiteral("otherSensor"), QStringLiteral("saved")};
    QVariantMap map{
        {QStringLiteral("task"), tasks.at(static_cast<int>(m_task))},
        {QStringLiteral("running"), running()},
        {QStringLiteral("problem"), m_problem},
        {QStringLiteral("blocked"), blockedBy()},
        {QStringLiteral("minG"), kMinG},
        {QStringLiteral("maxG"), kMaxG},
        {QStringLiteral("proposedG"), kProposedG},
    };
    // Before its first report on the new step, the last one is of the step before.
    if (state().report && m_awaiting != Awaiting::Weight && m_awaiting != Awaiting::Before
        && m_awaiting != Awaiting::After) {
        map.insert(QStringLiteral("step"), stepName(state().report->step));
        map.insert(QStringLiteral("stepNumber"), state().report->stepNumber);
        map.insert(QStringLiteral("sensor"), state().report->sensor);
        map.insert(QStringLiteral("settling"), state().report->settling);
        map.insert(QStringLiteral("secondsLeft"), state().report->secondsLeft);
        map.insert(QStringLiteral("problemNumber"), state().report->problemNumber);
    }
    return map;
}

QString ScaleCalibration::execute(const QString& operation, const QVariantMap& arguments)
{
    if (!offered()) return QStringLiteral("unavailable");

    if (operation == QLatin1String("cancel")) {
        const bool begun = running() || m_task == Task::FirstSensor || m_task == Task::OtherSensor;
        m_task = Task::Zero;
        m_problem.clear();
        if (!begun) {
            emit changed();
            return {};
        }
        logInfo(QStringLiteral("Cancelling"));
        send({feature()->cancel()});
        askForReport(Awaiting::Cancelled);
        return {};
    }
    if (operation != QLatin1String("start")) return QStringLiteral("unsupportedOperation");
    if (running()) return QStringLiteral("busy");
    if (!blockedBy().isEmpty() || m_task == Task::Saved) return QStringLiteral("notReady");

    m_problem.clear();
    m_sensor = 0;
    if (m_task == Task::Zero) {
        logInfo(QStringLiteral("Zeroing"));
        askForReport(Awaiting::Before);
        return {};
    }
    const double grams = qBound(kMinG, arguments.value(QStringLiteral("grams")).toDouble(), kMaxG);
    logInfo(QStringLiteral("Measuring the %1 sensor with %2 g")
                .arg(m_task == Task::FirstSensor ? QStringLiteral("first") : QStringLiteral("other"))
                .arg(grams, 0, 'f', 1));
    m_awaiting = Awaiting::Weight;
    send({feature()->weight(grams)});
    return {};
}

void ScaleCalibration::askForReport(Awaiting then)
{
    m_awaiting = then;
    refreshAfterCommand();
    emit changed();
}

void ScaleCalibration::onTaken(uint32_t address)
{
    if (!feature()->liveRegisters().contains(address)) return;
    logProgress();
    if (m_awaiting == Awaiting::Nothing || m_awaiting == Awaiting::Weight) return;
    if (!state().report) {
        fail(QStringLiteral("noAnswer"), QStringLiteral("The machine does not report on the calibration"));
        return;
    }
    follow(*state().report);
}

void ScaleCalibration::follow(const Report& report)
{
    switch (m_awaiting) {
    case Awaiting::Before:
        m_before = report;
        send({m_task == Task::Zero ? feature()->zero() : feature()->measure()});
        askForReport(Awaiting::After);
        return;
    case Awaiting::After:
        if (report.step == m_before->step) {
            fail(QStringLiteral("refused"), QStringLiteral("The machine refused the command. Before: %1. After: %2")
                                                .arg(inWords(m_before), inWords(report)));
            return;
        }
        m_awaiting = Awaiting::End;
        finishStep(report);
        return;
    case Awaiting::End: finishStep(report); return;
    case Awaiting::Cancelled:
        m_awaiting = Awaiting::Nothing;
        if (report.step == Step::Idle) logInfo(QStringLiteral("Cancelled"));
        else logWarning(QStringLiteral("The machine did not cancel: %1").arg(inWords(report)));
        return;
    case Awaiting::Nothing:
    case Awaiting::Weight: return;
    }
}

void ScaleCalibration::finishStep(const Report& report)
{
    if (report.sensor != 0) m_sensor = report.sensor;
    if (report.step == Step::Idle) {
        fail(QStringLiteral("stopped"), QStringLiteral("The machine ended the step by itself"));
        return;
    }
    if (report.step != Step::Done && report.step != Step::Failed) return;

    // Incomplete says that one sensor is still to come, so it is no failure of this one. Which
    // step the machine reports it with is not documented.
    const bool measured = report.problem == Problem::Incomplete
        || (report.step == Step::Done && report.problem == Problem::None);
    if (!measured) {
        // A failure without a reason has no name either.
        const Problem problem = report.problem == Problem::None ? Problem::Unknown : report.problem;
        fail(problemName(problem), QStringLiteral("The step failed: %1").arg(inWords(report)));
        return;
    }
    m_awaiting = Awaiting::Nothing;
    switch (m_task) {
    case Task::Zero:
        m_task = Task::FirstSensor;
        logInfo(QStringLiteral("Zeroed"));
        return;
    case Task::FirstSensor:
        m_firstSensor = m_sensor;
        m_task = Task::OtherSensor;
        logInfo(QStringLiteral("Sensor %1 measured").arg(m_sensor));
        return;
    case Task::OtherSensor:
        if (m_sensor != 0 && m_sensor == m_firstSensor) {
            fail(QStringLiteral("sameSensor"), QStringLiteral("Sensor %1 was measured twice").arg(m_sensor));
        } else if (report.problem == Problem::Incomplete) {
            fail(problemName(report.problem),
                 QStringLiteral("Both sensors measured, but not saved: %1").arg(inWords(report)));
        } else {
            m_task = Task::Saved;
            logInfo(QStringLiteral("Sensor %1 measured, calibration saved").arg(m_sensor));
        }
        return;
    case Task::Saved: return;
    }
}

void ScaleCalibration::fail(const QString& problem, const QString& log)
{
    m_awaiting = Awaiting::Nothing;
    m_problem = problem;
    logWarning(log);
    emit changed();
}

void ScaleCalibration::logProgress()
{
    const auto stage = [](const Report& report) {
        return std::tie(report.step, report.sensor, report.settling, report.problem);
    };
    const std::optional<Report> last = std::exchange(m_logged, state().report);
    // The connection's own line has the first one.
    if (!last || !state().report || stage(*last) == stage(*state().report)) return;
    logInfo(QStringLiteral("The machine: %1").arg(inWords(state().report)));
}

void ScaleCalibration::onAllRead()
{
    m_offered = state().report && state().weightG;
    if (m_offered) emit changed();
}

void ScaleCalibration::forget()
{
    ReportedMachineFeature::forget();
    m_task = Task::Zero;
    m_awaiting = Awaiting::Nothing;
    m_before.reset();
    m_logged.reset();
    m_firstSensor = 0;
    m_problem.clear();
    m_offered = false;
}

QString ScaleCalibration::describe() const
{
    return QStringLiteral("%1, weight %2")
        .arg(inWords(state().report),
             state().weightG ? QStringLiteral("%1 g").arg(*state().weightG, 0, 'f', 1)
                             : QStringLiteral("unknown"));
}
