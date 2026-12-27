import QtQml

// Collections keep ShotDataModel's QVariantList shapes: QPointF values and
// marker-role records, never service objects.
QtObject {
    property real rawTime: 0
    property var phaseMarkers: []
    property var pressureGoalPoints: []
    property var flowGoalPoints: []
    property var temperatureGoalPoints: []
    property var temperatureMixGoalPoints: []
    property real profileTargetWeight: 0
    property real machineTargetWeight: 0
    property real weightAtStop: 0
    property real finalWeight: 0
    property real priorShotEnd: 0
}
