## Why

A user asked to show their roastery's logo in the status bar
([issue 2472](https://github.com/Kulitorum/Decenza/issues/2472)). The Custom widget shows only text
and a bundled icon or emoji, so there is no way to put a picture of one's own on the home screen.

## What Changes

- The Custom widget gains an image, chosen in its editor with the normal file picker, on the device
  or in the web client. PNG, JPEG, WebP and SVG are accepted; transparency is kept.
- A widget has an icon or an image, not both. Text becomes optional when there is an image.
- The host shrinks the image and stores it inside the layout, so it travels with settings backups
  and saved widgets, and is not part of the screensaver's pictures.
- The layout service accepts one edit as large as the layout itself (256 KB, was 64 KB), since an
  image, or a saved zone holding several, exceeds the old limit.
- Dragging a widget over another zone in the layout editor shuffled that zone and moved nothing. A
  widget dropped on another zone now moves there; dropped elsewhere, it goes back.

## Capabilities

### New Capabilities

- `custom-widget-image`: choosing, storing and showing an image on a Custom widget.

### Modified Capabilities

- `layout-editor-reordering`: a widget can be dropped on another zone to move it there.

## Impact

- `src/core/photoscaling.h`, `src/remote/layoutservice*`, `src/remote/filebundlepolicy.h`,
  `src/remote/importservicesource.cpp`, `src/main.cpp`
- `CustomItem.qml`, `CustomEditorPopup.qml`, one new QML file for the picture
- Manual: the Custom Text widget section
