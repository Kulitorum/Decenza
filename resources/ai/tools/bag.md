# bag

Coffee (and tea) bags. `action` is `list`, `create`, `update` or `select`. A bag holds no grind
or equipment: `grinderSetting`, `rpm` and `equipmentId` accept only a clear (`""`, `0`, or `-1` for
`equipmentId`).

`select` makes a bag active, so new shots record against it. `bagId: 0` clears the selection —
but `bagId` itself is required: omitting it is an error, not a clear.

## kind

`create` takes `kind`: `coffee` (default) or `tea`. It is set once and cannot be changed
afterwards. Several fields are gated on it — `roastLevel` is coffee
only; `teaType`, `garden`, `cultivar`, `flush`, `brewTempC`, `leafGramsPer100Ml` and `steepTime`
are tea only. Sending a gated field for the wrong kind is an error, not a silent drop.

## Dates and freezing

`roastDate`, `frozenDate`, `defrostDate` and `openedDate` are `YYYY-MM-DD`, never in the future;
`''` clears them. Beans are frozen in portions: `frozenDate` says the bag is kept frozen,
`defrostDate` is when the current portion came out, and clearing `frozenDate` clears it.
`openedDate` is when the current portion was first used, and the first shot from it sets it, so
don't write it by hand. `storageHint` (counter / airtight / vacuum-sealed / fridge) is valid in
any freeze state.

## The yield anchor

A bag holds ONE yield anchor. `yieldG` is an absolute gram target; `yieldRatio` is a multiple of
the dose (2.0 = 1:2, clamped 0.5-100) so the gram target follows the dose actually weighed.
Writing either replaces the other — no separate clear is needed — and sending both keys in one
call is rejected. `0` clears the yield entirely.

## Inventory

`inInventory: false` marks the bag finished and `true` restores it; `list` hides finished bags
unless `includeEmpty` is set. To restock a finished bag (a new bag of the same coffee), `create` one
with its roaster, coffee, roast level and details and the new roast date; don't restore the old
bag, whose dates and shots belong to the earlier bag. A `create` whose kind, coffee and roast date
match an existing bag returns that bag with `reused: true` instead of a second bag, and returns it
to inventory. Only the fields you filled are applied; blank or zero ones keep the bag's values, so
clear a field with `update`. A `create` with `inInventory: false` always makes its own bag.
Freezing part of an open bag already in use (`frozenDate` without `defrostDate`) records the
portion in use as thawed on its opened date, moving a later freeze back to that date.

## Fixing a past shot's bean

A shot records its bag's values when it is pulled, and `shots_update` changes its bean only by
`bagId`. To give a past shot a different bean, Bean Base entry or storage dates, `create` a bag
holding them with `inInventory: false` (it stays out of the inventory) and point the shot at it.
`beanBase` takes a `bean_search` result and links the bag to it; `{}` unlinks on `update`.

Parsing a photographed bag label is a different tool: `bag_extract_details`.
