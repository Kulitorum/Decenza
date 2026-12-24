#pragma once

#include <optional>

#include <QBluetoothUuid>
#include <QByteArray>
#include <QList>
#include <QString>

#include "ble/protocol/de1characteristics.h"
#include "machine/models/profilewire.h"
#include "machine/shotsample.h"

struct RegisterWrite {
    uint32_t address;
    uint32_t value;
};

// Optional features. A model returns null for one its machine does not have.
class IntegratedScaleFeature {
public:
    virtual RegisterWrite tare() const = 0;
    // Where the machine ends the shot by itself. 0 turns that off.
    virtual RegisterWrite stopWeight(double grams) const = 0;

protected:
    ~IntegratedScaleFeature() = default;
};

class MilkTemperatureStopFeature {
public:
    // Where the machine ends the steam by itself. 0 turns that off.
    virtual RegisterWrite milkTarget(double celsius) const = 0;

protected:
    ~MilkTemperatureStopFeature() = default;
};

struct DescaleStep {
    DE1::SubState subState;
    int seconds;
};

// What differs between Decent's machines: a translation between app values and
// this machine's bytes, plus its firmware's rules. No I/O, no signals, no state,
// so every answer is testable without a transport; DE1Device does the sending.
// How to add a machine or a feature: docs/CLAUDE_MD/MACHINE_MODELS.md.
class MachineModel {
public:
    virtual ~MachineModel() = default;

    // The kind of machine, not its variant: MachineModels::name() has those.
    virtual QString name() const = 0;

    QByteArray profileHeader(const Profile& profile) const {
        return ProfileWire::header(profile, profileFormat());
    }
    // Frames, then extension frames, then the tail.
    QList<QByteArray> profileFrames(const Profile& profile) const {
        return ProfileWire::frames(profile, profileFormat());
    }

    virtual QBluetoothUuid shotSampleCharacteristic() const = 0;
    // Empty for a packet too short to be a sample. The timestamp is the caller's.
    virtual std::optional<ShotSample> decodeShotSample(const QByteArray& data) const = 0;

    // As the bundled firmware's manifest names it.
    virtual QString firmwareFamily() const = 0;

    // Firmware rules. Build 0 means the machine has not reported one.
    virtual bool dropsColdMaintenanceRequests(int build) const = 0;
    virtual bool reportsStandbySwitch(int build) const = 0;
    virtual double maxAutoFlowCalibration(int build) const = 0;

    // In the order the machine runs them within one cycle.
    virtual const QList<DescaleStep>& descaleSteps() const = 0;

    virtual const IntegratedScaleFeature* integratedScale() const { return nullptr; }
    virtual const MilkTemperatureStopFeature* milkTemperatureStop() const { return nullptr; }

    // A register for a log line, by name and in its own unit.
    QString describeAddress(uint32_t address) const {
        return DE1::MMR::describeAddress(address, registerInfo(address));
    }
    QString describeRegister(uint32_t address, uint32_t value) const {
        return DE1::MMR::describeRegister(address, value, registerInfo(address));
    }

protected:
    virtual ProfileWire::Format profileFormat() const = 0;

    // Null for an unknown address. A model with registers of its own adds them.
    virtual const DE1::MMR::RegisterInfo* registerInfo(uint32_t address) const {
        return DE1::MMR::registerInfo(address);
    }
};
