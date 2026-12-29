# Emoji System

Keep user emoji as Unicode in settings and layout data. Render standalone
images with `Theme.emojiToImage` and inline emoji with
`Theme.replaceEmojiWithImg` in suitable rich text. The [Theme helpers](../../qml/Theme.qml)
avoid platform color-font crashes, normalize variation selectors and handle
keycaps. Use themed SVG icons for navigation. Keep meaningful labels readable
and [accessible](ACCESSIBILITY.md) when an image is absent.

## Resolution

[EmojiAssets](../../src/core/emojiassets.h) checks availability locally using
the [generated index](../../cmake/image_sets.cmake). Unsupported emoji are
stripped. Native clients read bundled SVGs. Wasm requests supported images
from the host under a content-versioned URL. Hard-coded native resource
paths for emoji fail in the browser. Check both targets for a new sequence.
For ordinary text symbols see [font fallback](QML_GOTCHAS.md#unicode-symbols-in-text--covered-by-a-bundled-fallback-font).

## Switching Emoji Sets

Only Twemoji currently supports full-set imports. A curated download clears the shipped SVGs before fetching a subset and can succeed with missing files. Evaluate other sources in a disposable checkout until the [asset replacement safeguards](../plans/2026-12-28-audit-follow-ups.md#emoji-asset-replacement) are in place. Check artwork attribution and licensing before switching.

For a new picker entry, edit [EmojiData.js](../../qml/components/layout/EmojiData.js).

## Updating to a newer upstream release

[Twemoji.tag](../../scripts/download_emoji.py) pins the upstream release. [The scheduled check](../../.github/workflows/emoji-pin-check.yml) flags newer releases. To refresh the full set, update the pin in a clean checkout and run the full import.

```bash
python scripts/download_emoji.py twemoji --all
```

Inspect changes to existing images as well as additions. Verify the generated resource manifest and image coverage with [the asset checks](../../tests/tst_emojiassets.cpp) before committing.

## Attribution

See [third-party licenses](../../README.md#third-party-licenses) for bundled graphics. The [upstream license](https://github.com/jdecked/twemoji#license) distinguishes graphics from code.
