#pragma once

#include "machinefeature.h"

// The guided piston purge, which only the user starts. The machine's state shows that it runs;
// its status register says whether one is required and how the last one ended.
class PistonPurge final
    : public ReportedMachineFeature<PistonPurgeFeature, PistonPurgeState, &MachineModel::pistonPurge> {
public:
    explicit PistonPurge(DE1Device* machine, QObject* parent = nullptr);

    bool offered() const override { return state().support && state().support->purge; }
    QVariantMap snapshot() const override;
    // "start", "stop".
    QString execute(const QString& operation, const QVariantMap& arguments) override;

protected:
    QString describe() const override;
    void onTaken(uint32_t address) override;
    void onAllRead() override;
    void forget() override;

private:
    using Status = PistonPurgeState::Status;

    enum class Step { Idle, Starting, Running, Checking };
    // What the next answers on the status decide.
    enum class Awaiting { Nothing, Start, Result };

    Step step() const;
    void await(Awaiting what);
    void onMachineMoved();
    void finishStart();
    void finishPurge();
    void finish(const QString& outcome, const QString& log, bool failed);
    void logStage() const;

    DE1::State m_machineState;
    DE1::SubState m_machineSubState;
    Awaiting m_awaiting = Awaiting::Nothing;
    int m_answers = 0;
    std::optional<Status> m_before;  // the start
    std::optional<Status> m_logged;
    QString m_outcome;
};
