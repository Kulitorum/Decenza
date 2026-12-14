// Bound: the FlipDigitCard inline component reads `root` for its style inputs.
pragma ComponentBehavior: Bound

import QtQuick
import Decenza

Item {
    id: root

    property bool running: true
    property bool use24Hour: !Settings.app.use12HourTime
    property bool use3D: ScreensaverService.state.flipClockUse3D

    readonly property int flipDuration: 800

    readonly property real cardWidth: Math.min(width * 0.13, height * 0.30)
    readonly property real cardHeight: cardWidth * 1.4
    readonly property real cardGap: cardHeight * 0.02  // between top and bottom halves
    readonly property real digitGap: cardWidth * 0.12
    readonly property real pairGap: cardWidth * 0.5  // between hour and minute pairs

    readonly property color cardColor: "#2a2a2a"
    readonly property color digitColor: "#f0f0f0"
    readonly property color outlineColor: "#404040"
    readonly property real outlineWidth: 2
    readonly property real cornerRadius: cardWidth * 0.08

    property int currentHour: 0
    property int currentMinute: 0

    property int prevHour: 0
    property int prevMinute: 0

    property bool hourTensFlipping: false
    property bool hourOnesFlipping: false
    property bool minuteTensFlipping: false
    property bool minuteOnesFlipping: false

    Component.onCompleted: {
        WebDebugLogger.debug("Screensaver", "FlipClockScreensaver", ["Component loaded, use24Hour:", use24Hour, "use3D:", use3D].map(String).join(" "))
        updateTime()
    }

    Timer {
        id: timeTimer
        interval: 1000
        running: root.running && root.visible
        repeat: true
        onTriggered: root.updateTime()
    }

    function updateTime() {
        var now = new Date()
        var hour = now.getHours()
        var minute = now.getMinutes()

        if (!use24Hour) {
            hour = hour % 12
            if (hour === 0) hour = 12
        }

        var newHourTens = Math.floor(hour / 10)
        var newHourOnes = hour % 10
        var newMinuteTens = Math.floor(minute / 10)
        var newMinuteOnes = minute % 10

        var oldHourTens = Math.floor(currentHour / 10)
        var oldHourOnes = currentHour % 10
        var oldMinuteTens = Math.floor(currentMinute / 10)
        var oldMinuteOnes = currentMinute % 10

        if (newHourTens !== oldHourTens) {
            hourTensFlipping = true
        }
        if (newHourOnes !== oldHourOnes) {
            hourOnesFlipping = true
        }
        if (newMinuteTens !== oldMinuteTens) {
            minuteTensFlipping = true
        }
        if (newMinuteOnes !== oldMinuteOnes) {
            minuteOnesFlipping = true
        }

        prevHour = currentHour
        prevMinute = currentMinute
        currentHour = hour
        currentMinute = minute
    }

    function getDigit(value, position) {
        if (position === 0) {
            return Math.floor(value / 10)
        } else {
            return value % 10
        }
    }

    Item {
        id: clockContainer
        anchors.centerIn: parent
        width: 4 * root.cardWidth + 2 * root.digitGap + root.pairGap + colonWidth
        height: root.cardHeight

        property real colonWidth: root.cardWidth * 0.3

        transform: root.use3D ? perspective : null

        Rotation {
            id: perspective
            origin.x: clockContainer.width / 2
            origin.y: clockContainer.height / 2
            axis { x: 1; y: 0; z: 0 }
            angle: 5
        }

        FlipDigitCard {
            id: hourTensCard
            x: 0
            width: root.cardWidth
            height: root.cardHeight
            digit: root.getDigit(root.currentHour, 0)
            prevDigit: root.getDigit(root.prevHour, 0)
            flipping: root.hourTensFlipping
            onFlipComplete: root.hourTensFlipping = false
        }

        FlipDigitCard {
            id: hourOnesCard
            x: root.cardWidth + root.digitGap
            width: root.cardWidth
            height: root.cardHeight
            digit: root.getDigit(root.currentHour, 1)
            prevDigit: root.getDigit(root.prevHour, 1)
            flipping: root.hourOnesFlipping
            onFlipComplete: root.hourOnesFlipping = false
        }

        // Colon
        Item {
            x: 2 * root.cardWidth + root.digitGap + (root.pairGap - clockContainer.colonWidth) / 2
            width: clockContainer.colonWidth
            height: root.cardHeight

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: parent.height * 0.3 - height / 2
                width: root.cardWidth * 0.12
                height: width
                radius: width / 2
                color: root.digitColor
            }

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: parent.height * 0.7 - height / 2
                width: root.cardWidth * 0.12
                height: width
                radius: width / 2
                color: root.digitColor
            }
        }

        FlipDigitCard {
            id: minuteTensCard
            x: 2 * root.cardWidth + root.digitGap + root.pairGap
            width: root.cardWidth
            height: root.cardHeight
            digit: root.getDigit(root.currentMinute, 0)
            prevDigit: root.getDigit(root.prevMinute, 0)
            flipping: root.minuteTensFlipping
            onFlipComplete: root.minuteTensFlipping = false
        }

        FlipDigitCard {
            id: minuteOnesCard
            x: 3 * root.cardWidth + 2 * root.digitGap + root.pairGap
            width: root.cardWidth
            height: root.cardHeight
            digit: root.getDigit(root.currentMinute, 1)
            prevDigit: root.getDigit(root.prevMinute, 1)
            flipping: root.minuteOnesFlipping
            onFlipComplete: root.minuteOnesFlipping = false
        }
    }

    component FlipDigitCard: Item {
        id: flipCard

        property int digit: 0
        property int prevDigit: 0
        property bool flipping: false
        property real flipAngle: 0

        signal flipComplete()

        onFlippingChanged: {
            if (flipping) {
                flipAngle = 0
                flipAnimation.start()
            }
        }

        NumberAnimation {
            id: flipAnimation
            target: flipCard
            property: "flipAngle"
            from: 0
            to: -180  // negative flips toward the viewer
            duration: root.flipDuration
            easing.type: Easing.InOutQuad
            onFinished: {
                flipCard.flipAngle = 0
                flipCard.flipComplete()
            }
        }

        // Layer 1: static bottom card
        Rectangle {
            id: bottomCard
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: parent.height / 2 - root.cardGap / 2
            radius: root.cornerRadius
            color: root.cardColor
            border.color: root.outlineColor
            border.width: root.outlineWidth
            clip: true

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.verticalCenter: parent.top  // shows the bottom half
                // OLD digit for the whole flip, NEW only once it completes
                text: flipCard.flipping ? flipCard.prevDigit.toString() : flipCard.digit.toString()
                color: root.digitColor
                font.pixelSize: root.cardHeight * 0.75
                font.bold: true
                // No font.family: a host font (e.g. Arial, absent on Linux/Android) would
                // change metrics, and the two halves have to line up exactly.
            }
        }

        // Layer 2: static top card, NEW digit's top half, revealed as the flipper rotates
        Rectangle {
            id: topCard
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: parent.height / 2 - root.cardGap / 2
            radius: root.cornerRadius
            color: root.cardColor
            border.color: root.outlineColor
            border.width: root.outlineWidth
            clip: true
            z: 0

            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.verticalCenter: parent.bottom  // shows the top half
                text: flipCard.digit.toString()
                color: root.digitColor
                font.pixelSize: root.cardHeight * 0.75
                font.bold: true
            }
        }

        // Layer 3: flipper front, OLD digit's top half (0° to 90°)
        Item {
            id: flipperFront
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: parent.height / 2 - root.cardGap / 2
            visible: flipCard.flipping && flipCard.flipAngle > -90
            z: 10

            transform: Rotation {
                origin.x: flipperFront.width / 2
                origin.y: flipperFront.height + root.cardGap / 2
                axis { x: 1; y: 0; z: 0 }
                angle: flipCard.flipAngle
            }

            Rectangle {
                anchors.fill: parent
                radius: root.cornerRadius
                color: root.cardColor
                border.color: root.outlineColor
                border.width: root.outlineWidth
                clip: true

                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.bottom
                    text: flipCard.prevDigit.toString()
                    color: root.digitColor
                    font.pixelSize: root.cardHeight * 0.75
                    font.bold: true
                }
            }
        }

        // Layer 4: flipper back, NEW digit's bottom half (90° to 180°). Laid out as a TOP
        // half; the rotation carries it into the bottom position.
        Item {
            id: flipperBack
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: parent.height / 2 - root.cardGap / 2
            visible: flipCard.flipping && flipCard.flipAngle <= -90
            z: 10

            transform: Rotation {
                origin.x: flipperBack.width / 2
                origin.y: flipperBack.height + root.cardGap / 2
                axis { x: 1; y: 0; z: 0 }
                angle: flipCard.flipAngle
            }

            Rectangle {
                anchors.fill: parent
                radius: root.cornerRadius
                color: Qt.darker(root.cardColor, 1.1)
                border.color: root.outlineColor
                border.width: root.outlineWidth
                clip: true

                // Counter-rotated so the text reads right-side-up once the card has flipped
                Item {
                    id: flippedFace
                    anchors.fill: parent
                    transform: Rotation {
                        origin.x: flippedFace.width / 2
                        origin.y: flippedFace.height / 2
                        axis { x: 1; y: 0; z: 0 }
                        angle: 180
                    }

                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.verticalCenter: parent.bottom
                        anchors.verticalCenterOffset: root.cardGap
                        text: flipCard.digit.toString()
                        color: root.digitColor
                        font.pixelSize: root.cardHeight * 0.75
                        font.bold: true
                    }
                }
            }
        }

        // Divider line
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            height: root.cardGap
            color: "transparent"
            z: 15
        }
    }

    property color backgroundColor: "#000000"
    Rectangle {
        anchors.fill: parent
        color: root.backgroundColor
        z: -10
    }

    function reset() {
        updateTime()
    }
}
