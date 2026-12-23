## Context

The Custom widget's settings are properties of its item in the layout JSON, which the host publishes
to every client. The layout is capped at 256 KB.

## Decisions

**The image is a `data:` URL in the item's `image` property.** The alternative was the screensaver's
personal media. That would put a logo in the screensaver rotation, let deleting media break the
widget, and lose the picture when a layout is exported or a widget saved. Qt decodes `data:` URLs
itself on native and Wasm, so no web route is needed.

**The host makes the image small.** It fits 960×240 pixels and 48 KB, and is made smaller until it
does. That is sharp for a 70-unit bar and leaves room for a few images. An SVG is drawn at that size
and stored as PNG. PNG is used when it fits, because JPEG smears a logo's edges; an opaque picture
too large for PNG becomes JPEG.

**Upload reuses the bag photo path**: `LocalFileTransfer` with a new `widgetImage` kind, then the
layout service takes the completed upload and answers with the prepared image. The editor holds it as
part of its draft, so **Cancel** leaves the widget unchanged.

**Width follows the picture's shape.** The bar height fixes the picture's height; it is not cropped
or stretched.

## Risks

- Several images can fill the layout's 256 KB. The save is refused with a message that says so.
