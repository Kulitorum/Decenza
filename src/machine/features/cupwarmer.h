#pragma once

#include "machinefeature.h"

class CupWarmer final
    : public ReportedMachineFeature<CupWarmerFeature, CupWarmerState, &MachineModel::cupWarmer> {
public:
    // de1app's range and proposal.
    static constexpr int kMinC = 20;
    static constexpr int kMaxC = 80;
    static constexpr int kProposedC = 70;
    static constexpr int kMaxLeadMinutes = 120;

    explicit CupWarmer(DE1Device* machine, QObject* parent = nullptr);

    // What the machine holds, else what to propose.
    int targetC() const;
    // Since the machine last answered for the plate's temperature. Empty if it did not.
    std::optional<qint64> plateReadSecondsAgo() const;

    QVariantMap snapshot() const override;
    // "switch" {on}, "target" {celsius}, "warmAhead" {on, minutes}.
    QString execute(const QString& operation, const QVariantMap& arguments) override;

protected:
    QString describe() const override;
    void onTaken(uint32_t address) override;
    void forget() override;

private:
    CupWarmerState::Fault m_loggedFault = CupWarmerState::Fault::None;
};
