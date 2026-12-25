#pragma once

#include "machinefeature.h"

// The guided calibration of a scale built into the machine. The machine's own report decides
// what happened: a command it refuses gets no answer.
class ScaleCalibration final
    : public ReportedMachineFeature<ScaleCalibrationFeature, ScaleCalibrationState, &MachineModel::scaleCalibration> {
public:
    // Decaid's range and proposal.
    static constexpr double kMinG = 1.0;
    static constexpr double kMaxG = 10000.0;
    static constexpr double kProposedG = 200.0;

    explicit ScaleCalibration(DE1Device* machine, QObject* parent = nullptr);

    bool offered() const override { return m_offered; }
    QVariantMap snapshot() const override;
    // "start" {grams}: the next measurement, or again the one that failed. "cancel".
    QString execute(const QString& operation, const QVariantMap& arguments) override;

protected:
    QString describe() const override;
    void onTaken(uint32_t address) override;
    void onAllRead() override;
    void forget() override;

private:
    using Report = ScaleCalibrationState::Report;

    enum class Task { Zero, FirstSensor, OtherSensor, Saved };
    // Which answer comes next: that the machine holds the weight, its report before the command,
    // right after it, until the step ends, or after a cancel.
    enum class Awaiting { Nothing, Weight, Before, After, End, Cancelled };

    bool running() const { return m_awaiting != Awaiting::Nothing && m_awaiting != Awaiting::Cancelled; }
    void askForReport(Awaiting then);
    void follow(const Report& report);
    void finishStep(const Report& report);
    void fail(const QString& problem, const QString& log);
    void logProgress();

    Task m_task = Task::Zero;
    Awaiting m_awaiting = Awaiting::Nothing;
    std::optional<Report> m_before;
    std::optional<Report> m_logged;
    // The last one recognised in this step: whether a finished step still names it is not
    // documented.
    int m_sensor = 0;
    int m_firstSensor = 0;
    QString m_problem;
    bool m_offered = false;
};
