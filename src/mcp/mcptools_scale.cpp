#include "mcpserver.h"
#include "mcptoolregistry.h"
#include "../machine/machinestate.h"
#include "../ble/scaledevice.h"

#include <QJsonObject>
#include <QMetaObject>

namespace {

bool scaleUnavailable(MachineState* machineState, QJsonObject& result)
{
    ScaleDevice* scale = machineState ? machineState->scale() : nullptr;

    // `!scale` is defensive only: MachineState::m_scale is the FlowScale at
    // startup and is swapped BACK to it on disconnect, never cleared, so a null
    // check is not a connectivity test.
    if (!scale) {
        result["error"] = "No scale is available";
        return true;
    }
    if (scale->isFlowScale()) {
        result["error"] = "No physical scale is connected — weight is being estimated "
                          "from DE1 flow, and there is no scale timer to drive.";
        return true;
    }
    if (!scale->isConnected()) {
        result["error"] = "The scale (" + scale->name() + ") is not connected";
        return true;
    }
    return false;
}

// The timer slots are virtual with empty default bodies, so an unsupporting
// scale accepts every command and does nothing.
bool timerUnavailable(MachineState* machineState, QJsonObject& result)
{
    if (scaleUnavailable(machineState, result))
        return true;
    if (!machineState->scale()->supportsTimer()) {
        result["error"] = "This scale (" + machineState->scale()->name()
                          + ") does not support remote timer control";
        return true;
    }
    return false;
}

}  // namespace

void registerScaleTools(McpToolRegistry* registry, MachineState* machineState)
{
    registry->registerTool(
        "scale_tare",
        "Tare (zero) the connected scale",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [machineState](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (scaleUnavailable(machineState, result))
                return result;
            // Through MachineState like every other tare, so weight capture follows it.
            QMetaObject::invokeMethod(machineState, [machineState] { machineState->tareScale(); },
                                      Qt::QueuedConnection);
            result["success"] = true;
            result["message"] = "Tare command sent to the scale";
            return result;
        },
        "control", McpTierCore);

    // scale_timer
    const QVector<McpToolAction> timerActions{
        McpRegistryHelpers::syncAction("start", "control",
        [machineState](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (timerUnavailable(machineState, result))
                return result;
            QMetaObject::invokeMethod(machineState->scale(), "startTimer", Qt::QueuedConnection);
            result["success"] = true;
            result["message"] = "Timer start command sent to the scale";
            return result;
        }),
        McpRegistryHelpers::syncAction("stop", "control",
        [machineState](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (timerUnavailable(machineState, result))
                return result;
            QMetaObject::invokeMethod(machineState->scale(), "stopTimer", Qt::QueuedConnection);
            result["success"] = true;
            result["message"] = "Timer stop command sent to the scale";
            return result;
        }),
        McpRegistryHelpers::syncAction("reset", "control",
        [machineState](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (timerUnavailable(machineState, result))
                return result;
            // A scale can support the timer and still have no independent RESET:
            // DiFluid's resetTimer() sends the same bytes as startTimer().
            if (!machineState->scale()->hasIndependentTimerReset()) {
                result["error"] = "This scale (" + machineState->scale()->name()
                                  + ") cannot reset its timer independently — the reset "
                                    "command also starts it. Use action=stop first, "
                                    "or start a fresh timer with action=start.";
                return result;
            }
            QMetaObject::invokeMethod(machineState->scale(), "resetTimer", Qt::QueuedConnection);
            result["success"] = true;
            result["message"] = "Timer reset command sent to the scale";
            return result;
        }),
    };

    registry->registerActionTool(
        "scale_timer",
        "Control the connected scale's built-in timer: start, stop or reset. Not every scale "
        "supports remote timer control, and some cannot reset independently — their reset also "
        "starts the timer, which action=reset refuses rather than pretending.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        timerActions,
        McpTierCore);

    registry->registerTool(
        "scale_get_weight",
        "Get the current weight reading and flow rate from the connected scale",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [machineState](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!machineState || !machineState->scale()) {
                result["error"] = "No scale connected";
                return result;
            }
            result["weightG"] = machineState->scaleWeight();
            result["flowRateMlPerSec"] = machineState->scaleFlowRate();
            result["smoothedFlowRateMlPerSec"] = machineState->smoothedScaleFlowRate();
            // name()/type(), not objectName(): no scale driver calls
            // setObjectName().
            result["scaleName"] = machineState->scale()->name();
            result["scaleType"] = machineState->scale()->type();
            result["connected"] = machineState->scale()->isConnected();
            return result;
        },
        "read", McpTierCore);
}
