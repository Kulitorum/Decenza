# recipe

`create` needs only `name`. `profileTitle` is required unless the recipe
carries a hot-water block with `hasWater` true — that is a profile-less hot-water tea.

Bag link, equipment and every parameter are optional: a recipe works with whatever the user
actually tracks.

## Linking a bag

A recipe's bean is its bag. Pass `bagId` from the `bag` tool's `list` action, or create the bag
with `action=create` first.

## Grind lives on the recipe

Set `grinderSetting` to the grind for this recipe. Omitting it or supplying an empty string
stores no grind; the linked bag does not provide one.

## Steam

`steam` takes the values of a `steam_pitcher` preset (`preset` tool, `action=list`) under the same names, with
the pitcher's name as `pitcherName`.

## Added water

For fixed water, use `hotWater.volumeMl` and `mode` (`weight` for grams,
`volume` for ml). For recipe-only ratio water, set `amountMode: "ratio"` and
`waterToEspressoRatio`, for example 2.5 for 100 g added water at a 40 g espresso
target. Omit `volumeMl` in ratio mode. The ratio is editable and follows target
yield changes, never measured shot output; standalone vessel presets stay fixed.

## Updating

`update` changes only the fields you send. A `steam` or `hotWater` object replaces that whole
block. A new `profileTitle` works the drink type out again unless you send one.

## Archive, restore, delete

An archived recipe leaves the home screen and pickers, and its shots keep their link to it. Only a
recipe with no shots can be deleted.

## Auto-load

The app returns to one recipe or one profile on start, on wake and after `autoLoadRevertMinutes` (a
setting) of inactivity. Choosing either replaces the other. An archived recipe cannot be chosen, and a
profile must be a favorite. `list` shows the current choice.
