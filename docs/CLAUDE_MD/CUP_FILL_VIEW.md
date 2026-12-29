# Cup rendering

[CupFillView](../../qml/components/CupFillView.qml) uses two Qt Canvas2D
layers. The [mask shader](../../shaders/cup_mask.frag) confines liquid and
crema to the black interior of the mask. Stream, steam and glow extend
outside it. The [lighten shader](../../shaders/cup_lighten.frag) composites
the front highlights over the cup. Keep weight text legible on top.

- Request `getContext("2d")` after the canvas becomes available. Scene-graph
  invalidation can destroy the old context. Use `ellipseRect` for a bounding
  box and `ellipse` for a center and radii.
- For artwork changes, export aligned 701 × 432 RGBA layers from the
  [source archive](../../resources/CoffeeCup/FullRes.7z). Preserve the
  [resource names](../../resources/resources.qrc) and adjust the shared
  `cupGeometry` if the silhouette changes.
- Check an empty cup on the scale, live extraction, completion and returning
  after the page has been hidden. Recheck both canvases after Qt upgrades.
