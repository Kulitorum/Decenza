import QtQuick

// Horizontal swipe detector with elastic bounce at the edges.
Item {
    id: swipeArea

    // False bounces instead of swiping.
    property bool canSwipeLeft: true
    property bool canSwipeRight: true

    // For the content to follow during a swipe.
    property real swipeOffset: 0

    property real swipeThreshold: 80
    property real maxBounceDistance: 40

    property real startX: 0
    property real startY: 0
    property bool tracking: false
    property bool isHorizontalSwipe: false
    property bool directionDecided: false

    signal swipedLeft()   // next (newer)
    signal swipedRight()  // previous (older)
    signal tapped(real x, real y)  // for the accessibility graph readout
    signal moved(real x, real y)   // non-horizontal drag, for inspect scrub

    NumberAnimation {
        id: resetAnimation
        target: swipeArea
        property: "swipeOffset"
        to: 0
        duration: 200
        easing.type: Easing.OutCubic
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        // Only once the swipe is known to be horizontal.
        preventStealing: swipeArea.isHorizontalSwipe

        onPressed: function(mouse) {
            resetAnimation.stop()
            swipeArea.startX = mouse.x
            swipeArea.startY = mouse.y
            swipeArea.tracking = true
            swipeArea.isHorizontalSwipe = false
            swipeArea.directionDecided = false
            swipeArea.swipeOffset = 0
        }

        onPositionChanged: function(mouse) {
            if (!swipeArea.tracking) return

            var deltaX = mouse.x - swipeArea.startX
            var deltaY = mouse.y - swipeArea.startY

            if (!swipeArea.directionDecided && (Math.abs(deltaX) > 10 || Math.abs(deltaY) > 10)) {
                swipeArea.directionDecided = true
                swipeArea.isHorizontalSwipe = Math.abs(deltaX) > Math.abs(deltaY)
            }

            if (swipeArea.isHorizontalSwipe) {
                if (deltaX > 0 && !swipeArea.canSwipeRight) {
                    swipeArea.swipeOffset = Math.min(deltaX * 0.3, swipeArea.maxBounceDistance)
                } else if (deltaX < 0 && !swipeArea.canSwipeLeft) {
                    swipeArea.swipeOffset = Math.max(deltaX * 0.3, -swipeArea.maxBounceDistance)
                } else {
                    swipeArea.swipeOffset = deltaX
                }
            } else if (swipeArea.directionDecided) {
                // preventStealing is false here, so a parent Flickable can still scroll.
                swipeArea.moved(mouse.x, mouse.y)
            }
        }

        onReleased: function(mouse) {
            if (!swipeArea.tracking) {
                swipeArea.isHorizontalSwipe = false
                return
            }
            swipeArea.tracking = false

            var deltaX = mouse.x - swipeArea.startX

            if (swipeArea.isHorizontalSwipe) {
                if (deltaX < -swipeArea.swipeThreshold && swipeArea.canSwipeLeft) {
                    swipeArea.swipedLeft()
                } else if (deltaX > swipeArea.swipeThreshold && swipeArea.canSwipeRight) {
                    swipeArea.swipedRight()
                }
            }

            swipeArea.isHorizontalSwipe = false
            resetAnimation.start()
        }

        onClicked: function(mouse) {
            swipeArea.tapped(mouse.x, mouse.y)
        }

        onCanceled: {
            swipeArea.tracking = false
            swipeArea.isHorizontalSwipe = false
            resetAnimation.start()
        }
    }
}
