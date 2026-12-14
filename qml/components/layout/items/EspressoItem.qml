import QtQuick
import Decenza

PresetWidgetItem {
    id: root

    presetMode: "espresso"
    needsMachine: true
    iconSource: "qrc:/icons/profile.svg"
    label: TranslationManager.translate("idle.button.profiles", "Profiles")
    hint: TranslationManager.translate("idle.accessible.espresso.hint", "Tap to toggle presets. Double-tap or long-press to select profile.")

    // Favorites are paged by ABSOLUTE index: selection and taps map through pager.pageStart.
    readonly property var visibleProfiles: pager.slice(ProfileService.favoriteProfiles)
    // The selected pill can carry a modified marker ("*" or " (modified)") that widens it,
    // so it is measured with the marker PresetPillRow.pillLayoutName adds.
    pager.pills: {
        var favs = ProfileService.favoriteProfiles
        var sel = HomePresetActions.selectedFavoriteIndex
        return favs.map((f, i) => {
            var name = (f && f.name) || ""
            if (ProfileService.profileModified && i === sel)
                name = ProfileService.isCurrentProfileReadOnly
                    ? name + " " + TranslationManager.translate("presets.modified", "(modified)")
                    : "*" + name
            return { name: name }
        })
    }
    pager.availWidth: profilesPillRow ? profilesPillRow.effectiveMaxWidth - 2 * profilesPillRow.ringOutset : Theme.scaled(600)

    // Keep the current page in range when favorites change.
    Connections {
        target: ProfileService
        function onStateChanged() { root.pager.clamp() }
    }

    onTapped: togglePresets()
    function togglePresets(): void {
        if (root.isCompact) {
            if (root.popup.visible) root.popup.close()
            else if (HomePresetActions.selectPreparationMode("espresso")) root.popup.open()
        } else if (root.idlePage) {
            root.idlePage.togglePresetFunction("espresso")
        }
    }

    popupContent: Column {
        width: implicitWidth
        spacing: Theme.scaled(8)

        PresetPillRow {
            id: profilesPillRow
            maxWidth: Theme.scaled(600)
            presets: root.visibleProfiles
            selectedIndex: {
                var sel = HomePresetActions.selectedFavoriteIndex
                if (sel < 0) return -1
                var rel = sel - root.pager.pageStart
                return (rel >= 0 && rel < root.visibleProfiles.length) ? rel : -1
            }
            supportLongPress: true
            modified: ProfileService.profileModified
            modifiedIsReadOnly: ProfileService.isCurrentProfileReadOnly

            pageCount: root.pager.pageCount
            pageIndex: root.pager.pageIndex
            prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousProfiles", "Previous profiles")
            nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextProfiles", "Next profiles")
            onPageChangeRequested: delta => root.pager.turn(delta)
            onPresetSelected: index => {
                const preset = ProfileService.favoriteProfiles[root.pager.pageStart + index]
                if (preset && preset.filename) HomePresetActions.tapProfile(preset.filename)
                root.popup.close()
            }
        }

        // Non-favorite profile pill
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: HomePresetActions.selectedFavoriteIndex === -1 && MachineControlService.appCanStart
            spacing: Theme.scaled(8)

            Rectangle {
                width: nonFavText.implicitWidth + Theme.scaled(40)
                height: Theme.scaled(50)
                radius: Theme.scaled(10)
                color: Theme.successColor

                Accessible.role: Accessible.Button
                Accessible.name: (ProfileService.currentProfileSummary.name || "") + " " + TranslationManager.translate("espressoitem.accessible.startespresso", "Start espresso")
                Accessible.focusable: true
                Accessible.onPressAction: nonFavMouseArea.clicked(null)

                Text {
                    id: nonFavText
                    anchors.centerIn: parent
                    text: ProfileService.currentProfileSummary.name || ""
                    color: Theme.primaryContrastColor
                    font.pixelSize: Theme.scaled(16)
                    font.bold: true
                    Accessible.ignored: true
                }

                MouseArea {
                    id: nonFavMouseArea
                    anchors.fill: parent
                    onClicked: {
                        HomePresetActions.startEspresso()
                        root.popup.close()
                    }
                }
            }
        }
    }
}
