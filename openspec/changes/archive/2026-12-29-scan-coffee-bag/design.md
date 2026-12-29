# Design

## Context
The shared dialog already uploads photos for saved bags and applies AI page results via BeanUiService. A new bag has no image key until save.

## Goals / Non-Goals
Reuse that flow on native and paired clients. No barcode database, automatic purchase, or provider fallback.

## Decisions
- Acquire photos on the client and stage them through the existing bounded upload path. Use the front as a fallback after successful creation. A usable product photo takes precedence and a manually chosen photo still wins. Release camera resources on exit.
- Normalize orientation and size and decode QR and UPC locally on the host off the UI thread. Use a pinned ZXing-C++ reader. Treat URLs as untrusted suggestions.
- Taking or choosing a photo triggers extraction immediately. Include back defers extraction until the second image or an explicit front-only scan. Capture the displayed quote before opening the picker. Send both images together to the selected provider. Share coffee vocabulary, parser and field application with page extraction. Limit label-only fields to scans. Compare decoded UPC against independently transcribed digits.
- Search Bean Base once both names exist. Rank matches locally using both names, label attributes and known link availability. Fill missing details from a unique best match without a canonical ID. Show status above the scroll area and open the review dialog once when candidates exist without a clear match. Keep the button available after dismissal. Require confirmation to link. Preserve edits and label values over page details, then catalog defaults. Never enrich roast dates from the web.

## Scan pricing
Rank the selected provider's supported models by estimated standard-tier cost. Break ties in catalog order. Estimate 300 prompt tokens, 1,500 input tokens per image and 400 output tokens including reasoning. For Flash, use 1,063 per image and 50 output based on two local single-photo scans. For Haiku, allow 3,339 prompt tokens at the five-minute cache write rate, 3,224 per image and 100 output based on the Kona scans. Show a single estimated range beside the model before capture. The low end covers the photos. The high end adds one paid search with a token allowance and is not a spending cap. Fee references are [OpenAI](https://developers.openai.com/api/docs/pricing), [Claude](https://platform.claude.com/docs/en/agents-and-tools/tool-use/web-search-tool) and [Gemini](https://ai.google.dev/gemini-api/docs/pricing#gemini-3.8-flash). Use request-local model selection and keep the provider and endpoint fixed. Custom endpoints, retries, free tiers, caching and actual token usage may change the charge.

## Product search and cost
In the image request, ask for one text-based web search whenever either or both names are unclear. The provider decides whether to invoke the tool. There is no reverse-image lookup or paid retry. Treat matched names as editable suggestions even if a retailer is the only source. Request only official product links. A URL still needs user review because HTTPS validation cannot establish vendor ownership. Do not automatically buy another search when the scan supplies a name without a URL. When both names are printed, check Bean Base first. Search by the available name when the other remains unknown and let the user confirm a catalog match. Ask for all vendor attributes and the product URL in each search. Cap Claude coffee searches at one search per request. Keep the advisor and manual tea lookup models unchanged. Search billing and provider tool overhead are additional to the image estimate.

Use a bounded GET for editor suggestions. Negotiate HTTP/1.1 for product pages only. On macOS Qt 6.12.1 the shop returned 429 on HTTP/2 even with default QHttp2Configuration windows. Qt HTTP/1.1 succeeded, as did curl over HTTP/2. Recheck on Android during beta. Defer card validation to selection. Skip ranking probes without competing URLs in the same tier. Share a pending product download among validation, image and text consumers. Keep parsed text and image metadata for up to two minutes across eight pages, with per-URL Retry-After handling. A blocked shop can still yield an archived page. Do not cache photos in the page response cache.

Use a known roast date as a preference among product versions in the existing request. A stable, undated listing can still match. Bind each scan and automatic follow-up to the configuration revision quoted before capture. Cancel pending work when dismissed. Keep the label, accepted website details and user edits separate from replaceable catalog defaults. Save the fallback using the identity returned by storage.

## Dated label check on macOS

The December 3, 2024 Paradise Kona Classic Medium label had no barcode. All three providers read the date, roast, roaster, coffee and printed notes. Both distinct suggested links returned HTTP 200 with the coffee name and an image link. The current notes differed from the bag, so an exact 2024 match remains unconfirmed. Timings in seconds are individual observations.

| Model | First scan | Dated search | Weight |
|---|---:|---:|---|
| GPT-6 Luna | 6.03 | 3.07 | 340 g |
| Claude Haiku 5.5 | 1.23 | 3.37 | Omitted initially, 340 g after requesting printed ounces (1.18 s) |
| Gemini 3.8 Flash | 6.74 | 3.33 | Omitted initially, 340 g after requesting printed ounces (2.05 s) |

The local reader also processed the original wide-color JPEG after switching barcode input to RGBA. The provider comparison used the supplied PNG.

## Candy Crush box check on macOS

The same front photo included faint DAK lettering along the top. All three models identified Candy Crush. Times are individual scan requests in seconds. The second prompt separated identification from finding an official URL.

| Model | First run | Revised prompt | Reported searches per run |
|---|---|---|---|
| GPT-6 Luna | 5.53, no roaster | 6.41, suggested DAK Coffee Roasters | 1 |
| Claude Haiku 5.5 | 3.53, suggested DAK Coffee Roasters and a reseller link | 3.02, DAK, details grouped under web | 1 |
| Gemini 3.8 Flash | 10.60, Dak Coffee Roasters | 5.78, DAK Coffee Roasters, all four notes | 0 |

Gemini also supplied unverified web fields without reporting search use. The scan handler now drops web suggestions without provider evidence of search and suppresses a second automatic search when the provider reports one. This check cannot independently verify fields a model reports as printed. No official URL was established by this comparison.

A subsequent Haiku scan returned DAK and Candy Crush. Bean Base returned one result, Dak Coffee Roasters / Candy Crush - Colombia. Replaying those responses through the form matched the catalog origin, filled the DAK product URL and preserved the printed tasting notes without opening review or buying another search.

## Risks / Trade-offs
Camera permissions and browser support vary. Offer files and manual entry. Discard stale results. Test unreadable labels, rotated photos, conflicting matches and code errors before relying on scans. A failed photo save must leave the bag intact.

## Tea scans

The inventory entry point supplies the bag kind. A tea scan uses the same photo transport, price range and model as coffee. Since there is no tea catalog, request one vendor search within the image call even when both names are legible. Map brand and tea into the existing inventory identity fields. Accept web details only with reported search use and a valid HTTPS product URL. Fill gaps in the printed tea data and let the user review the link before saving.

### Blue Willow Tea comparison

One direct provider replay per model used the revised scan prompt and the same front photo encoded as JPEG at quality 85. All three returned Black Honey Bug Bite Oolong, 2021 and 2 oz (57 g). Cost estimates use the app rates and reported usage.

| Model | Seconds | Estimated USD | Observations |
|---|---:|---:|---|
| GPT-6 Luna | 6.38 | 0.0117 | Kept Taitung and found a vendor collection URL pointing to the correct canonical product. Western dose was 1.59 instead of 1.69 g per 100 ml. |
| Claude Haiku 5.5 | 4.61 | 0.0122 | Found the canonical page and short steep instructions. Put printed names under web and replaced Taitung with the vendor’s Luye. |
| Gemini 3.8 Flash | 8.18 | 0.0037 | Kept Taitung. No reported search, so the app discards the suggested URL and brewing data. |

The [vendor page](https://www.bluewillowtea.com/products/black-honey-oolong) lists both gaiwan and Western methods. The test covered provider responses only. It did not save inventory.

### Tea prompt follow-up

The tea image request now asks for a brief live source statement before the JSON. Direct search instructions alone yielded no reported Gemini search in three trials. Keep the provider evidence check even when the model supplies a plausible link. Coffee retains its conditional search instruction.

The final replay produced one reported search per provider. All three preserved Blue Willow Tea, Black Honey Bug Bite Oolong, Taitung, Taiwan, 2021 and 2 oz. The vendor lists a different year and region. The editor preserves printed fields over web suggestions.

| Model | Seconds | Estimated USD | Vendor details |
|---|---:|---:|---|
| GPT-6 Luna | 6.44 | 0.0114 | Verified collection URL, 100 °C, 1.69 g per 100 ml, 3–4 minutes |
| Claude Haiku 5.5 | 5.28 | 0.0124 | Canonical URL, 2.5 g per 100 ml, no time or temperature. Conflicting web harvest and region stay subordinate to the label. |
| Gemini 3.8 Flash | 9.45 | 0.0183 | Canonical URL, 100 °C, 1.69 g per 100 ml, 3–4 minutes |

This is one successful comparison on one photo. It does not establish that a model will always use search.
