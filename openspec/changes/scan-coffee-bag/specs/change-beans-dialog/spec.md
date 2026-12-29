## ADDED Requirements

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

## MODIFIED Requirements

### Requirement: Roast date is always user-entered, never inferred, and optional
The system SHALL start a new bag with a blank optional roast date. Only an explicit roast date read from this bag's label MAY be suggested for user review. It SHALL never infer a date from history, best-before dates, ambiguous dates or product pages.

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
