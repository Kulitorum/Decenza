import QtQuick
import Decenza

// An operation that Extraction announcements report on, through LiveAnnouncer.
QtObject {
    id: op

    property bool active: false
    property string summary: ""  // spoken every interval; empty skips that tick
    property real weight: 0       // grams, announced every 10 g

    onActiveChanged: LiveAnnouncer.operationActiveChanged(op)
    Component.onCompleted: LiveAnnouncer.operationActiveChanged(op)
}
