# Coffee bags and Bean Base

## Start with the right identity

| Object | Meaning |
|---|---|
| Local bag | One inventory record, with current roast, freeze and defrost details. A recipe can select this specific bag. |
| Canonical coffee | Visualizer catalog identity shared across bags. Its UUID differs from the Loffee Labs integer and from an account’s inventory ID. |
| Visualizer coffee bag | A personal bag linked for [two-way sync](VISUALIZER.md#bag-edits-reach-visualizer-without-a-shot-upload). |
| Shot bean values | The historical values referenced by `shots.bean_values_id`. Renaming or thawing a bag preserves earlier shots. |

[BagService](../../src/remote/bagservicesource.cpp) handles shared edits.
[CoffeeBagStorage](../../src/history/coffeebagstorage.cpp) owns persistence,
versioning and canonical-link conflict detection. Selecting a bag populates
active bean state. Keep [recipe defaults and write-through](RECIPES.md)
separate from corrections on a saved shot. See [data migration](DATA_MIGRATION.md)
for ID remapping.

## Search and editing

[BeanSearchService](../../src/remote/beansearchservicesource.cpp) combines local
and keyless Visualizer canonical search. Use [UnifiedBeanSearchModel](../../src/history/unifiedbeansearchmodel.cpp)
for ranking and [BeanBaseClient](../../src/network/beanbaseclient.cpp) for
query normalization, request coalescing and response mapping. Ignore results
from a previous query or selection.

[BeanBaseBlob](../../src/network/beanbase_blob.h) owns editable fields, clearing,
link state and original canonical details. A manual bag can carry details
without a canonical ID. Changing identity can drop a conflicting canonical
link. The storage write enforces this across UI and MCP. Preserve historical
shots and queue applicable uploaded records for repair. A list response that
omits bean fields cannot establish that remote values are empty.

[Canonical search](../../openspec/specs/canonical-bean-search/spec.md) and
[the older scenario](../../openspec/specs/bean-base-search/spec.md) disagree on
the search delay. Check the implementation before depending on a duration.
Reconcile via a separate spec change, considering event-driven search.

## Links and images

[BagLinkController](../../src/network/baglinkcontroller.cpp) coordinates checks
for manual and catalog links. Follow redirects. A confirmed missing page can
use an archive snapshot. Preserve an unresolved URL and distinguish a missing
page from a transient network or archive failure. Clear old URL-specific flags
when the link changes. For provider-backed lookup or extraction see
[authorization](../../CLAUDE.md#safety-and-authorization).

Use [BeanImageKey](../../src/core/beanimagekey.h) for photo identity and limits.
Distinguish a kept image from a replaceable cached download. Check the same
bag in native and Wasm after replacing or unlinking a photo.

## Verification

Check [bag persistence](../../tests/tst_coffeebags.cpp),
[search](../../tests/tst_beansearchservice.cpp), [link recovery](../../tests/tst_baglinkcontroller.cpp)
and [page parsing](../../tests/tst_beanbaseclient.cpp). The live roaster check is
opt-in. A normal suite run gives no evidence about today’s external pages.
