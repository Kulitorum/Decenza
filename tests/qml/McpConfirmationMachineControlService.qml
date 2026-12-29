pragma Singleton
import QtQuick

// AppShell registers dialogs even when there is no machine in the test.
QtObject {
    readonly property bool drinkSequenceActive: false
}
