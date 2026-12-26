// A range that series map through, unseen. It reserves no plot space
// (axisrenderer.cpp:1117/1144, 6.12.1), but `visible` alone leaves its line drawn beside the
// left axis (axisrenderer.cpp:1229).

import QtQuick
import QtGraphs

ValueAxis {
    visible: false
    lineVisible: false
}
