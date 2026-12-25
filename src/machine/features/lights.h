#pragma once

#include "machinefeature.h"

class Lights final
    : public ReportedMachineFeature<LightsFeature, LightsState, &MachineModel::lights> {
public:
    explicit Lights(DE1Device* machine, QObject* parent = nullptr);

    // Every colour is known. A save sends all four, so it would overwrite an unknown one.
    bool known() const;

    QVariantMap snapshot() const override;
    // light is "frontAwake", "rearAwake", "frontAsleep" or "rearAsleep"; color is "#rrggbb".
    // "preview" {light, color}, "save" {light, color}, "endPreview", "read".
    QString execute(const QString& operation, const QVariantMap& arguments) override;

protected:
    void forget() override;
    void onAllRead() override;
    QString describe() const override;

private:
    struct Pair {
        uint32_t front;
        uint32_t rear;
        bool operator==(const Pair& other) const { return front == other.front && rear == other.rear; }
    };
    bool asleep() const { return machine().state() == DE1::State::Sleep; }
    static Pair pairOf(const LightsState& colours, bool asleep);
    void show(const Pair& pair);

    std::optional<Pair> m_previewed;
    bool m_endingPreview = false;
    bool m_wasAsleep = false;
};
