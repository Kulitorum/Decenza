pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia
import Decenza

DecenzaDialog {
    id: scanner
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(Theme.scaled(600), parent.width * 0.96)
    height: Math.min(showSetup ? implicitHeight : Theme.scaled(580), parent.height * 0.94)
    padding: Theme.scaled(16)
    topPadding: padding
    background: Rectangle {
        color: Qt.rgba(Theme.surfaceColor.r, Theme.surfaceColor.g, Theme.surfaceColor.b, 1)
        radius: Theme.cardRadius
        border.width: 1
        border.color: Theme.borderColor
    }
    closePolicy: Popup.CloseOnEscape
    inhibitScreensaver: true

    required property string bagKind
    property url front
    property url back
    property bool second: false
    property bool cameraOpen: false
    property string problem: ""
    property string requestId: ""
    property string provider: ""
    property string model: ""
    property string revision: ""
    property bool capturing: false
    property bool includeBack: false
    readonly property bool busy: capturing || upload.busy || requestId !== ""
    readonly property bool ready: BeanUiService.canScan && ImportService.ready
    readonly property bool showSetup: !BeanUiService.canScan
    readonly property bool waitForBack: includeBack && !second && !hasBack
    readonly property bool hasFront: front.toString() !== ""
    readonly property bool hasBack: back.toString() !== ""

    signal scanned(var fields, url frontPhoto, string revision)
    signal settingsRequested()
    signal manualEntryRequested()

    function showCamera() {
        if (showSetup) return
        problem = ""
        if (Qt.platform.os === "wasm" || permission.status === Qt.PermissionStatus.Granted)
            cameraOpen = true
        else if (permission.status === Qt.PermissionStatus.Denied)
            cameraDenied()
        else
            permission.request()
    }
    function choosePhoto() {
        if (!ready) return
        rememberModel()
        cameraOpen = false
        picker.open()
    }
    function cameraDenied() {
        capturing = false
        cameraOpen = false
        problem = TranslationManager.translate("scan.noCamera", "Camera unavailable. Choose a photo or allow camera access.")
    }
    function usePhoto(photo: url): void {
        problem = ""
        if (second) {
            BeanUiService.releaseCapture(back)
            back = photo
        } else {
            BeanUiService.releaseCapture(front)
            front = photo
        }
    }
    function rememberModel() {
        provider = BeanUiService.selectedProvider
        model = BeanUiService.scanQuote.model
        revision = BeanUiService.scanQuote.revision
    }
    function readLabel() {
        problem = ""
        if (!ready || !hasFront || revision !== BeanUiService.scanQuote.revision
                || provider !== BeanUiService.selectedProvider || model !== BeanUiService.scanQuote.model) {
            failed("configurationChanged")
            return
        }
        if (!upload.start(hasBack ? [front, back] : [front], "bagLabels", ({})))
            failed("uploadUnavailable")
    }
    function captured(photo: url): void {
        if (!visible || !capturing) {
            BeanUiService.releaseCapture(photo)
            return
        }
        capturing = false
        finishPhoto(photo)
    }
    function finishPhoto(photo: url): void {
        usePhoto(photo)
        if (waitForBack) {
            second = true
            return
        }
        cameraOpen = false
        readLabel()
    }
    function failed(reason: string): void {
        requestId = ""
        problem = TranslationManager.translate("scan.failure", "Could not read label (%1). Try again or enter manually.").arg(reason)
        AccessibilityManager.announce(problem)
    }
    onOpened: {
        if (showSetup) AccessibilityManager.announce(scanInfo.text)
        else showCamera()
    }
    onShowSetupChanged: {
        if (visible && showSetup) {
            // Unloading the camera can remove the capture callback before it runs.
            capturing = false
            cameraOpen = false
            picker.close()
        }
    }
    onAboutToHide: {
        if (requestId) BeanUiService.abandonPageOperation(requestId)
        requestId = ""
        if (upload.busy) upload.abort("cancelled")
        capturing = false
    }
    onClosed: {
        capturing = false
        includeBack = false
        cameraOpen = false
        picker.close()
        BeanUiService.releaseCapture(front)
        BeanUiService.releaseCapture(back)
        front = ""
        back = ""
        second = false
        problem = ""
    }

    CameraPermission {
        id: permission
        onStatusChanged: {
            if (!scanner.visible || scanner.showSetup) return
            if (status === Qt.PermissionStatus.Granted) scanner.cameraOpen = true
            else if (status === Qt.PermissionStatus.Denied) scanner.cameraDenied()
        }
    }
    DecenzaFileDialog {
        id: picker
        title: TranslationManager.translate("changebeans.form.addPhoto.pick", "Choose a bag photo")
        nameFilters: ["Photos (*.jpg *.jpeg *.png *.webp)"]
        onAccepted: {
            if (scanner.visible && scanner.ready && !scanner.busy)
                scanner.finishPhoto(selectedFile)
        }
    }
    LocalFileTransfer {
        id: upload
        onFinished: function(success, result, reason) {
            if (!scanner.visible) return
            if (!success) { scanner.failed(reason); return }
            scanner.requestId = BeanUiService.scanBag(result.transferId, scanner.bagKind, scanner.provider, scanner.model, scanner.revision)
        }
    }
    Connections {
        target: BeanUiService
        function onBagDetailsExtracted(id, token, fields) {
            if (!scanner.visible || !id || id !== scanner.requestId) return
            scanner.requestId = ""
            const photo = scanner.front
            scanner.front = ""
            scanner.scanned(fields, photo, scanner.revision)
            scanner.close()
        }
        function onBagDetailsExtractionFailed(id, token, reason) {
            if (id && id === scanner.requestId) scanner.failed(reason)
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.scaled(10)
        Text {
            visible: !scanner.showSetup
            Layout.fillWidth: true
            font: Theme.bodyFont
            color: Theme.textColor
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: upload.busy ? TranslationManager.translate("scan.uploading", "Preparing photos…")
                : scanner.requestId ? (scanner.bagKind === "tea"
                    ? TranslationManager.translate("scan.readingTea", "Reading tea label and checking vendor details…")
                    : TranslationManager.translate("scan.readingLabel", "Reading label…"))
                : scanner.problem || (scanner.second
                ? TranslationManager.translate("scan.back", "Back of bag (optional)")
                : TranslationManager.translate("scan.front", "Front of bag"))
        }
        Text {
            id: scanInfo
            Accessible.role: Accessible.StaticText
            Accessible.name: text
            Layout.fillWidth: true
            color: Theme.textSecondaryColor
            font: Theme.bodyFont
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            readonly property var quote: BeanUiService.scanQuote
            readonly property bool twoPhotos: scanner.hasBack || scanner.includeBack || scanner.second
            readonly property real cost: Number((twoPhotos ? quote.twoPhotos : quote.onePhoto) || 0)
            readonly property real upperCost: cost + Number(quote.searchUsd ?? 0)
            text: BeanUiService.canScan
                ? TranslationManager.translate("scan.priceRange", "%1 · %2 · Est. US$%3–$%4")
                    .arg(BeanUiService.selectedProvider).arg(quote.name)
                    .arg(cost.toFixed(4)).arg(upperCost.toFixed(3))
                : !BeanUiService.ready
                    ? TranslationManager.translate("scan.unavailable", "Scanning is temporarily unavailable. Try again or enter the details manually.")
                : !BeanUiService.isConfigured
                    ? TranslationManager.translate("scan.noProvider", "No AI provider is configured. Set up OpenAI, Claude or Gemini to scan a label.")
                    : TranslationManager.translate("scan.unsupported", "Configure OpenAI, Claude or Gemini in AI settings to scan.")
        }
        AccessibleButton {
            Layout.fillWidth: true
            visible: scanner.showSetup && BeanUiService.ready
            primary: true
            text: TranslationManager.translate("scan.openSettings", "Open AI Settings")
            accessibleName: text
            onClicked: {
                scanner.close()
                scanner.settingsRequested()
            }
        }
        AccessibleButton {
            Layout.fillWidth: true
            visible: scanner.showSetup
            text: TranslationManager.translate("changebeans.enterManually", "Enter manually")
            accessibleName: text
            onClicked: {
                scanner.close()
                scanner.manualEntryRequested()
            }
        }
        Item {
            visible: !scanner.showSetup
            Layout.fillWidth: true
            Layout.fillHeight: true
            Text {
                anchors.centerIn: parent
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WrapAnywhere
                textFormat: Text.PlainText
                color: Theme.textSecondaryColor
                font: Theme.bodyFont
                visible: !cameraView.active && fileName.length > 0
                         && (browserFile || selectedImage.status === Image.Error)
                readonly property url photo: scanner.second ? scanner.back : scanner.front
                readonly property string fileName: photo.toString().split("/").pop() || ""
                // Qt's weblocalfile requires asynchronous browser reads via LocalFileTransfer.
                readonly property bool browserFile: photo.toString().startsWith("weblocalfile:")
                id: selection
                text: TranslationManager.translate("scan.selected", "Selected photo: %1").arg(fileName)
            }
            Image {
                id: selectedImage
                anchors.fill: parent
                visible: !cameraView.active
                source: selection.browserFile ? "" : selection.photo
                fillMode: Image.PreserveAspectFit
                autoTransform: true
                asynchronous: true
                sourceSize: Qt.size(1024, 1024)
                cache: false
            }
            Loader {
                id: cameraView
                anchors.fill: parent
                active: scanner.cameraOpen && scanner.visible && !scanner.showSetup
                sourceComponent: Component {
                    VideoOutput {
                        id: preview
                        Component.onCompleted: camera.start()
                        Text {
                            anchors.centerIn: parent
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            font: Theme.bodyFont
                            color: Theme.textSecondaryColor
                            visible: preview.sourceRect.width <= 0
                            text: TranslationManager.translate("scan.waitForCamera", "Allow camera access or choose a photo.")
                        }
                        Component.onDestruction: camera.stop()
                        MediaDevices { id: devices }
                        CaptureSession {
                            videoOutput: preview
                            camera: Camera {
                                id: camera
                                cameraDevice: devices.videoInputs.find(d => d.position === CameraDevice.BackFace)
                                              || devices.defaultVideoInput
                                onErrorOccurred: scanner.cameraDenied()
                            }
                            imageCapture: ImageCapture {
                                id: capture
                                onImageSaved: function(id, path) {
                                    scanner.captured(BeanUiService.captureUrl(path))
                                }
                                onErrorOccurred: scanner.cameraDenied()
                            }
                        }
                        AccessibleButton {
                            anchors.left: parent.left
                            anchors.bottom: parent.bottom
                            visible: devices.videoInputs.length > 1
                            text: TranslationManager.translate("scan.switch", "Switch camera")
                            accessibleName: text
                            onClicked: {
                                const inputs = devices.videoInputs
                                // Compare device values. The byte IDs become distinct ArrayBuffers
                                // (Qt 6.12.1 qqmlvaluetypewrapper.cpp:360, qcameradevice.cpp:279).
                                const i = inputs.findIndex(d => d === camera.cameraDevice)
                                camera.cameraDevice = inputs[(i + 1) % inputs.length]
                            }
                        }
                        AccessibleButton {
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            text: scanner.waitForBack ? TranslationManager.translate("scan.takeFront", "Take front")
                                : TranslationManager.translate("scan.take", "Take photo")
                            accessibleName: text
                            enabled: scanner.ready && !scanner.busy && capture.readyForCapture && preview.sourceRect.width > 0
                            onClicked: {
                                scanner.rememberModel()
                                scanner.capturing = true
                                const path = BeanUiService.newCapturePath()
                                if (!path || capture.captureToFile(path) < 0) scanner.cameraDenied()
                            }
                        }
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: !scanner.busy && !scanner.showSetup
            AccessibleButton {
                Layout.fillWidth: true
                enabled: scanner.ready
                text: scanner.waitForBack ? TranslationManager.translate("scan.chooseFront", "Choose front")
                    : TranslationManager.translate("scan.chooseRead", "Choose and scan")
                accessibleName: text
                onClicked: scanner.choosePhoto()
            }
            AccessibleButton {
                Layout.fillWidth: true
                visible: !scanner.hasFront
                text: scanner.includeBack ? TranslationManager.translate("scan.oneSide", "Use front only")
                                          : TranslationManager.translate("scan.twoSides", "Include back")
                accessibleName: text
                onClicked: scanner.includeBack = !scanner.includeBack
            }
            AccessibleButton {
                Layout.fillWidth: true
                visible: !scanner.cameraOpen
                text: TranslationManager.translate("scan.camera", "Camera")
                accessibleName: text
                onClicked: scanner.showCamera()
            }
            AccessibleButton {
                Layout.fillWidth: true
                visible: scanner.hasFront && !scanner.busy
                text: scanner.second ? TranslationManager.translate("scan.showFront", "Front")
                    : scanner.hasBack ? TranslationManager.translate("scan.showBack", "Back")
                                      : TranslationManager.translate("scan.addBack", "Add back")
                accessibleName: text
                onClicked: {
                    scanner.cameraOpen = false
                    scanner.second = !scanner.second
                    if (scanner.second && !scanner.hasBack) scanner.showCamera()
                }
            }
        }
        RowLayout {
            AccessibleButton {
                Layout.fillWidth: true
                text: TranslationManager.translate("common.cancel", "Cancel")
                accessibleName: text
                onClicked: scanner.close()
            }
            AccessibleButton {
                Layout.fillWidth: true
                visible: !scanner.showSetup && !scanner.cameraOpen && !scanner.busy && scanner.hasFront
                text: scanner.second && !scanner.hasBack
                    ? TranslationManager.translate("scan.readFront", "Scan front only")
                    : TranslationManager.translate("scan.read", "Read label")
                accessibleName: text
                enabled: !scanner.busy && scanner.hasFront && !scanner.cameraOpen
                    && BeanUiService.canScan && ImportService.ready
                onClicked: {
                    scanner.rememberModel()
                    if (!scanner.hasBack) {
                        scanner.second = false
                        scanner.includeBack = false
                    }
                    scanner.readLabel()
                }
            }
        }
    }
}
