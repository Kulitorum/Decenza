# change-beans-dialog Specification

## Purpose
Specifies the Change Beans dialog reachable from every shot context: it searches Bean Base and local shot history simultaneously and merges results into a single quality-ranked, source-labelled list, walks the user through a bag-details form (with roast date always user-entered, never inferred) after a pick, adds the resulting bag to inventory, and applies context-dependent selection semantics (active-bag vs. historical-shot re-link).

## Requirements

### Requirement: Unified search across Bean Base and shot history
The Change Beans dialog SHALL search both the Visualizer canonical Bean Base autocomplete and the local shot history simultaneously as the user types. Results SHALL appear in a single ranked list.

#### Scenario: Search returns both sources
- **WHEN** the user types a query that matches entries in both Bean Base and shot history
- **THEN** results from both sources SHALL appear in one list, each labelled with its source

#### Scenario: Search returns history only
- **WHEN** the query matches shot history but not Bean Base
- **THEN** history results SHALL appear without a "no Bean Base results" message

#### Scenario: Empty query
- **WHEN** the dialog opens with no query typed
- **THEN** inventory bags (Tier 0) SHALL be shown first, followed by the user's shot history (most recent coffees) as default suggestions

### Requirement: Inventory bag selection depends on context
Selecting a Tier 0 bag SHALL depend on where the dialog was opened. From the Add New Bag entry point it SHALL open the creation form pre-filled from that bag, with roast date blank and identity editable. From every other context it SHALL select the existing bag directly, with no details form and no new bag.

#### Scenario: Add New Bag pre-fills from an inventory bag

- **WHEN** the user picks an inventory bag from the Add New Bag entry point
- **THEN** the creation form opens pre-filled from that bag, with roast date blank

### Requirement: Link state orders within a tier
Within a tier, results SHALL be ordered by link state, then most recent use. Link state SHALL be `live`, `archived` (dead URL with an Internet Archive snapshot) or `none` (no URL, or dead with no snapshot), best to worst. An unknown state SHALL order as live and re-sort in place as it resolves, without blocking on probes. Link state SHALL be cached per URL for the session. A tier SHALL NOT change because of link state.

#### Scenario: Unknown link state is ordered as live

- **WHEN** a result's link state has not resolved yet
- **THEN** it is ordered as live until the state arrives

### Requirement: Inventory absorbs matching history
A history or canonical result matching an inventory bag (on `beanBaseId` or case-insensitive roaster, name and roastDate) SHALL be absorbed into that bag's Tier 0 entry, so the dialog never offers to re-create a coffee already in inventory. The same coffee appearing both linked and unlinked in history SHALL merge into one entry.

#### Scenario: Unlinked and linked history of one coffee merge

- **WHEN** shots before and after canonical linking refer to the same coffee
- **THEN** they appear as one history entry

### Requirement: Source labels on each result
Each result row SHALL display a label indicating its source(s): "Bean Base", "History", or both.

#### Scenario: Source label visibility
- **WHEN** a result row is displayed
- **THEN** its source label SHALL be visible without requiring any interaction

### Requirement: Bag details form after picking a result
After selecting any result, the dialog SHALL show a Bag Details form pre-filled with available data. The form SHALL only show fields for which the system does not already have a value, except the Bean details section, which SHALL always be present (collapsed) with canonical-supplied values prefilled as editable fields — canonical attributes are no longer rendered as read-only confirmation.

#### Scenario: Picking a canonical + history result
- **WHEN** the user picks a Tier 1 result (both sources)
- **THEN** the form SHALL show: roast date (blank — optional), and collapse all fields already known (canonical attributes, dose from history)
- **AND** notes and the freeze toggle SHALL be visible inline (no expander — it only added a click)

#### Scenario: Picking a canonical-only result
- **WHEN** the user picks a Tier 4 Bean Base result with no history
- **THEN** the form SHALL show: roast date (blank — optional)
- **AND** canonical attributes SHALL prefill the collapsed Bean details section as editable fields (per `bag-detail-editing`), not read-only confirmation

#### Scenario: Manual entry
- **WHEN** the user selects "Enter manually"
- **THEN** all fields SHALL be shown as editable: roaster, coffee name, roast date, roast level, dose
- **AND** the text typed into the search before choosing it SHALL prefill the coffee name, not be discarded
- **AND** the collapsed Bean details section SHALL be available for optional detail entry

#### Scenario: Canonical linking available in create mode
- **WHEN** the bag form opens in create mode (history pick, inventory re-buy, or manual entry) without a canonical link
- **THEN** the Bean Base search bar SHALL be present (prefilled with the known roaster/coffee text when any) so the bag can be linked before saving — no save-then-"Find in Bean Base" round-trip

### Requirement: Roast date is always user-entered, never inferred, and optional
New bags SHALL start with a blank optional roast date. Only a roast date printed on this bag MAY be suggested for review. Never infer it from history, best-before dates, lot codes or web pages. The scanner SHALL check vertical stamps and use the printed format first, then roasting location and label language. If both day and month orders are valid and the bag gives no format clues, it SHALL use the device's regional order.

#### Scenario: Vertical date on imported coffee
- **WHEN** a bag roasted in Florence shows a vertical "Tostato il 07/12/26" and the device uses month-first dates
- **THEN** the scanner is instructed to prefer 7 December 2026

#### Scenario: No format clues
- **WHEN** the only clue is "Roasted on 07/12/26" and the device uses month-first dates
- **THEN** the scanner is instructed to prefer July 12, 2026

#### Scenario: Printed date
- **WHEN** the label explicitly states an unambiguous roast date
- **THEN** the date is editable and can be cleared before saving

#### Scenario: Roast date not pre-filled from history
- **WHEN** a history result is picked (even with a previously known roast date)
- **THEN** the roast date field SHALL be blank

#### Scenario: Creating a bag without a roast date
- **WHEN** the user confirms the bag details form with the roast date left blank
- **THEN** the bag SHALL be created with a null `roastDate`
- **AND** no roast-age display SHALL appear for it anywhere

### Requirement: Created bag added to inventory; activation follows context semantics
When the user confirms a bag in the details form (Tier 1–5 paths), the bag SHALL be created and added to inventory, except when the dialog was opened from a historical shot: then the confirmed bean is placed by "Finding a bag for a bean" (`bean-values`), so a bag it creates is finished and stays out of the live inventory. Whether it becomes the active bag, or is applied to a shot, follows the context-dependent selection semantics below — creation never unconditionally changes `activeBagId`.

#### Scenario: Bag creation from brew settings
- **WHEN** the user confirms a bag details form having opened the dialog from brew settings
- **THEN** the new bag SHALL appear in the inventory view
- **AND** `activeBagId` SHALL be set to the new bag
- **AND** the Change Beans dialog SHALL close

#### Scenario: Bag creation from a historical shot
- **WHEN** the user confirms a bag details form having opened the dialog from a historical shot's detail page
- **THEN** the bean SHALL be placed by "Finding a bag for a bean", creating a finished bag only when none matches, and that shot SHALL record its values
- **AND** `activeBagId` SHALL remain unchanged

### Requirement: Change Beans dialog accessible from all shot contexts
The Change Beans dialog SHALL be openable from the bean summary in brew settings, post-shot review, shot detail page, the Beans window, and the idle-page bean widget.

#### Scenario: Opening from shot context
- **WHEN** the user taps "Change Beans" in any shot context
- **THEN** the Change Beans dialog SHALL open

### Requirement: Selection semantics depend on opening context
What happens when a bag is selected SHALL depend on where the dialog was opened:
- **Brew settings / Beans window / idle page**: set `activeBagId` (affects the next shot)
- **Post-shot review and historical shot detail**: point only that shot at the selected bag's current bean values (`bean-values`); the shot then shows that bag's bean and storage dates. A latest-shot correction can be offered for the next shot separately under `shot-review-carry-forward`.

#### Scenario: Fixing the wrong bag after a shot
- **WHEN** the user opens Change Beans from the post-shot review page and selects a different bag
- **THEN** the just-saved shot SHALL record the selected bag's current values
- **AND** the active bag and next-shot settings SHALL remain unchanged until a carry-forward offer is accepted

#### Scenario: Re-linking a historical shot
- **WHEN** the user opens Change Beans from a historical shot's detail page and selects a bag
- **THEN** that shot SHALL record the selected bag's current values
- **AND** `activeBagId` SHALL remain unchanged

### Requirement: Tea creation mode
The Change Beans dialog SHALL support a tea mode, used by the "Bag of Tea" entry point, as subtraction over the existing form: one mode property, not a parallel form. In tea mode the Visualizer canonical lane SHALL be suppressed, since that database is coffee-only, and the past-bags lane SHALL search only tea bags.

#### Scenario: No Visualizer results for tea
- **WHEN** the user types "earl grey" in tea mode
- **THEN** only past tea bags are searched and no canonical coffee results appear

#### Scenario: First tea goes straight to the form
- **WHEN** the user taps "Bag of Tea" with no tea bags in history
- **THEN** the form opens directly with tea labels and without roast-level or grind fields

#### Scenario: Re-buying a tea
- **WHEN** the user picks a past tea bag from the tea-mode search
- **THEN** the form prefills from it exactly as the coffee re-buy flow does

### Requirement: Tea mode form changes
The tea form SHALL relabel roaster as "Brand" and coffee as "Tea", and SHALL hide roast level, grinder setting and rpm, and all canonical-link affordances. It SHALL keep the URL field, "Get info from page", photo resolution, weight and remaining, and show-on-idle.

#### Scenario: Tea form hides coffee-only fields

- **WHEN** the tea form is shown
- **THEN** roast level, grinder setting, rpm and canonical-link controls are hidden

### Requirement: Tea mode search and empty start
When no tea bags exist, tea mode SHALL open directly on the form. The search field SHALL carry a label that stays visible while typing, naming what is searched: past tea bags in tea mode, and past bags and the Loffee Labs Bean Base otherwise.

#### Scenario: Search label stays visible while typing

- **WHEN** the user types in the search field in tea mode
- **THEN** the label naming past tea bags remains visible

### Requirement: Link state is visible on each result row

Each result row that could carry a product URL SHALL indicate its link state — live, archived, or
none — alongside its existing source label, without requiring interaction. The indication SHALL
distinguish "not yet determined" from "determined to have no usable link", so a row is never
labelled worse than what is known about it.

#### Scenario: Archived-link row is distinguishable
- **WHEN** two result rows show identical roaster, coffee name and attributes, and one link is live
  while the other resolves only from the archive
- **THEN** each row SHALL show its own link state, so the two are distinguishable before selection

#### Scenario: Undetermined state is not shown as a failure
- **WHEN** a row's link state has not yet resolved
- **THEN** the row SHALL NOT claim the entry has no link

### Requirement: Search results ranked by quality, the user's own coffees first
Results SHALL be ranked by data quality and recency in six tiers: 0, bags in inventory (`inInventory = true`), labelled "In inventory"; 1, in both shot history and Bean Base canonical (matched on `beanBaseId` or case-insensitive roaster and name), with both labels; 2, shot history with a `beanBaseId` not in current results; 3, shot history with no canonical link; 4, Bean Base canonical only; 5, manual entry. A coffee the user has brewed SHALL rank above one they have not.

#### Scenario: Switching to a bag already in inventory (non-inventory contexts)
- **WHEN** the dialog is opened from brew settings, the idle page, post-shot review, or a historical shot, and the user picks a Tier 0 inventory bag
- **THEN** that existing bag SHALL be selected per the context's semantics immediately, with no details form and no new bag created

#### Scenario: Another bag of the same coffee (Add New Bag)
- **WHEN** the dialog is opened from the Beans window's Add New Bag action and the user picks a Tier 0 inventory bag
- **THEN** the creation form SHALL open pre-filled from that bag (identity, canonical link, dose, notes) with the roast date blank and identity editable
- **AND** confirming SHALL create a SEPARATE new bag — two bags of the same coffee, each with its own roast date / freeze state, is supported

#### Scenario: Inventory bag absorbs its own history/canonical match
- **WHEN** a search query matches both an inventory bag and that same coffee's history or canonical entry
- **THEN** exactly one Tier 0 result SHALL be shown for it

#### Scenario: Same coffee in both sources
- **WHEN** a coffee matches both a history entry and a Bean Base entry on `beanBaseId` or roaster+name
- **THEN** exactly ONE merged result SHALL appear at Tier 1 with labels for both sources

#### Scenario: Manual entry position
- **WHEN** a query is typed
- **THEN** manual entry SHALL be the last result
- **AND** while the query is empty it SHALL head the list

#### Scenario: The user's own coffee ranks above Bean Base-only results
- **WHEN** search returns a shot-history entry with no canonical link (a coffee the user named themselves) and a Bean Base entry that is in no history
- **THEN** the history entry SHALL rank above the Bean Base entry

#### Scenario: Two near-identical entries separated by link state
- **WHEN** two Bean Base entries for the same coffee are in the same tier, one with a live product
  URL and one whose URL is dead with an archive snapshot
- **THEN** the live-link entry SHALL be ordered above the archived-link entry

#### Scenario: Dead link with no snapshot ranks last within its tier
- **WHEN** an entry's URL is dead and the Internet Archive has no snapshot of it
- **THEN** it SHALL be ordered below every live- and archived-link entry in the same tier

#### Scenario: Results are not delayed by probing
- **WHEN** a search returns results whose link states are not yet known
- **THEN** the results SHALL be displayed immediately in tier-and-recency order
- **AND** SHALL re-order as each link state resolves

### Requirement: Tea label capture
Tea inventory SHALL offer the same one or two photo capture, file selection, price disclosure and front photo fallback as coffee. The editor SHALL display Tea details and skip Bean Base.

#### Scenario: First tea or repeat purchase
- **WHEN** the user adds tea
- **THEN** Scan bag SHALL be available on the first blank form or beside Enter manually in tea history

#### Scenario: Tea vendor enrichment
- **WHEN** a tea package is identifiable
- **THEN** the image request SHALL ask for one vendor search even when both names are printed
- **AND** the form SHALL preserve printed values and use search-backed results with an HTTPS product page to fill missing tea and brewing details
- **AND** the user SHALL be able to review the suggested URL and edit details before saving without a second automatic paid request

#### Scenario: Vendor uses a shorter name or a newer harvest
- **WHEN** the tea package has a distinctive subtitle or a harvest year
- **THEN** request the full printed name including the subtitle and show the printed harvest in the Harvest field
- **AND** allow general brewing instructions for the same tea across harvest years while preserving the original lot details
- **AND** show one product page suggestion with accept and dismiss actions

### Requirement: Coffee label capture
Add Bag for coffee SHALL offer Scan bag beside Enter manually. Users SHALL be able to capture or choose a front and optional second photo on the current native or browser device, with the selected AI and cost notice visible before capture. No provider substitution is permitted.

#### Scenario: Scan pricing
- **WHEN** the user prepares a label scan
- **THEN** the scanner SHALL display the estimated USD cost range for the photo count next to the lowest-cost supported image model of the configured provider
- **AND** the request SHALL use that model without changing other AI settings or falling back to another model on failure

#### Scenario: One-tap capture
- **WHEN** the user takes a photo or accepts a chosen file
- **THEN** the system SHALL read the label and search Bean Base once both names are available without a second confirmation
- **AND** choosing Include back first SHALL delay extraction until the final photo, sending both images together unless the user elects to scan only the front

#### Scenario: Capture unavailable
- **WHEN** access is denied or no camera exists
- **THEN** choosing photos and manual entry remain available

#### Scenario: Scan completed
- **WHEN** the user reads one or two images
- **THEN** printed identity, weight and bean attributes are editable before save and the front photo is used on creation when no usable product photo exists
- **AND** a QR website is offered for review, and local UPC and model readings can be compared without a database lookup

#### Scenario: Scan fails or is abandoned
- **WHEN** a scan fails or is dismissed
- **THEN** no bag is created, failure is explained when applicable and late responses cannot affect another bag

### Requirement: Scanned coffee matching
The form SHALL search Bean Base with the scanned roaster and coffee and offer optional product page enrichment. It SHALL preserve user edits over label data, label data over website data and website data over Bean Base defaults.

#### Scenario: Incomplete coffee identity
- **WHEN** the label does not clearly identify the roaster, the coffee, or both
- **THEN** the image request SHALL instruct the selected provider to search once using only public packaging and product clues, comparing product photos when available
- **AND** a unique packaging match may suggest missing names even without a product URL. Only a valid HTTPS page may be offered for review with additional details
- **AND** web suggestions SHALL require provider evidence of search. A reported search SHALL suppress another automatic paid search for the same scan
- **AND** printed names SHALL be preserved and the remaining known name may be used to review Bean Base candidates

#### Scenario: Minimize paid calls
- **WHEN** a scan identifies the roaster and coffee
- **THEN** the system SHALL check printed links, QR and matching Bean Base links before a separate paid product search
- **AND** any coffee product search SHALL request URL and details together, using the same low-cost model for coffee page interpretation and search as for the label
- **AND** accepting a suggestion with details SHALL apply them without another AI request

#### Scenario: Multiple versions of a coffee
- **WHEN** searching for a coffee with a known roast date
- **THEN** use that date as a preference within the same search and still allow a matching undated listing
- **AND** preserve the label date and printed details over conflicting page results

#### Scenario: Failed photo request
- **WHEN** a provider returns a transient error for a photo request
- **THEN** the app SHALL wait for an explicit user retry before sending the photo again

#### Scenario: Conflicting product suggestions
- **WHEN** a web suggestion explicitly contradicts the printed brand or product name
- **THEN** the app SHALL discard the suggestion including its URL and details
- **AND** a Bean Base candidate with conflicting origin SHALL require manual review even if it has a working link

#### Scenario: Configuration changes during scanning
- **WHEN** the AI account, endpoint, provider or model changes before a scan or its automatic follow-up is sent
- **THEN** stop the pending dispatch and report the change

#### Scenario: Avoid redundant product requests
- **WHEN** opening inventory or ranking results
- **THEN** inactive cards SHALL NOT start a validation request, and a tier with fewer than two distinct product links SHALL use known states without new ranking probes
- **AND** validation, photo resolution and text extraction for the same product URL SHALL share a pending download and reuse recent results

#### Scenario: Shop refuses a link check
- **WHEN** an editor suggestion needs validation
- **THEN** a bounded GET SHALL supply reusable page text and the image link
- **AND** a 429 with Retry-After SHALL suppress repeat requests for that URL during the cooldown and allow archive recovery

#### Scenario: Delisted page and unavailable or unreadable archive
- **WHEN** the shop returns 404 or 410
- **THEN** distinguish an unavailable archive from an archived copy with insufficient readable text
- **AND** the system SHALL NOT spend a provider call fetching the known missing original when replay fails or yields too little text

#### Scenario: Review a scan
- **WHEN** the app checks Bean Base or searches for a page
- **THEN** progress SHALL remain visible above the scrolling fields
- **AND** if candidates exist without a unique best match, the review dialog SHALL open once and remain available after dismissal
- **AND** a clear match or empty result SHALL leave the form unobscured
- **AND** a unique best match on both names SHALL fill missing details without linking the bag
- **AND** a tie SHALL leave the choice to the user without spending a search when a matching product URL exists

#### Scenario: Candidate found
- **WHEN** both names yield a match
- **THEN** the user can confirm a canonical link or continue unlinked
- **AND** confirming a match adopts its displayed roaster and coffee names so the link survives saving, while retaining the bag date, weight and printed attributes
- **AND** a catalog title that only adds “Roast” after Light, Medium or Dark with a usable link and the same roaster does not trigger a paid product search

#### Scenario: One result with a descriptive suffix
- **WHEN** the only result differs by the roaster suffix “Coffee Roasters” or a separated country matching the catalog origin, or both
- **THEN** the form SHALL use the result without opening review if the rest of both names match and the printed origin does not contradict it
- **AND** an unrelated suffix, different roaster or conflicting origin SHALL prevent this relaxed match

#### Scenario: Website confirms or differs from the label
- **WHEN** a website lookup returns data but no fields can be filled
- **THEN** report that existing values were kept, identify differing page values and distinguish a photo link from a saved image

#### Scenario: No candidate
- **WHEN** lookup fails or finds nothing
- **THEN** the user can still review and save scanned details
