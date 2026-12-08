#pragma once

#include <QJsonObject>
#include <QString>

#include <optional>

// The machine as GET /api/power/status reports it. Absent fields are unknown, never 0:
// temperature only while the DE1 is connected, averageWarmupSec only with a history.
struct PowerStatusInputs {
    bool hasDevice = false;
    bool connected = false;
    bool awake = false;
    QString state;
    QString substate;
    QString phase;  // MachineState's phase name (machinephase.h); empty without one
    double temperatureC = 0;
    std::optional<int> averageWarmupSec;
};

inline QJsonObject powerStatusJson(const PowerStatusInputs& in)
{
    QJsonObject result;
    if (!in.hasDevice) {
        result["connected"] = false;
        result["state"] = "Unknown";
        result["awake"] = false;
    } else {
        result["connected"] = in.connected;
        result["state"] = in.state;
        result["substate"] = in.substate;
        result["awake"] = in.awake;
        if (in.connected)
            result["temperature"] = in.temperatureC;
    }
    // Ready is MachineState's rule, so clients read it here instead of rebuilding it.
    if (!in.phase.isEmpty())
        result["phase"] = in.phase;
    if (in.averageWarmupSec)
        result["averageWarmupSec"] = *in.averageWarmupSec;
    return result;
}
