## 1. Host

- [x] 1.1 Shrink an image file to a small `data:` URL (`photoscaling.h`)
- [x] 1.2 Add the `widgetImage` upload kind and the layout service's image request
- [x] 1.3 Raise the layout service's single-edit limit to the layout limit
- [x] 1.4 Refuse a library entry that would overfill the layout

## 2. UI

- [x] 2.1 Show the image in `CustomItem`, in bars and center zones
- [x] 2.2 Add Choose image / Clear and both previews to `CustomEditorPopup`

## 3. Verification

- [x] 3.1 Tests for image preparation, the upload kind, the request and the edit limit
- [x] 3.2 Build and full suite in Qt Creator
- [x] 3.3 Check in the desktop app and the web client: transparent PNG in the status bar, SVG, image alone, center zone
- [x] 3.4 Update the manual's Custom Text widget section

## 4. Dragging between zones

- [x] 4.1 Move a widget dropped on another zone, with the position marked
- [x] 4.2 Test it with mouse drags on the shipping zone editor
- [x] 4.3 Build, full suite and a check in the app
- [x] 4.4 Update the manual's Editing Layouts step
