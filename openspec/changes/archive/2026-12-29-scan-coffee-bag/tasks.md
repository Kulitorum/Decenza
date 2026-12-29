## 1. Implementation

- [x] 1.1 Extend bag extraction for label photos across OpenAI, Claude and Gemini with shared parsing and no provider fallback.
- [x] 1.2 Add bounded host image processing, local QR and UPC decoding and request-scoped transfer through BeanUiService.
- [x] 1.3 Add shared capture and photo selection on native and Wasm, review, Bean Base lookup, protected website enrichment and front photo fallback when no usable product image exists.
- [x] 1.4 Add regression coverage for provider payloads, label data and barcode handling and document usage.

- [x] 1.5 Quote one or two photos beside the scan model, select the lowest estimated cost within the configured provider and verify the advisor model stays unchanged.

- [x] 1.6 Use the scan model for coffee web search and extraction, request details with the URL, handle missing roasters and reuse the product GET.
- [x] 1.7 Verify Metropolis French Roast Blend with the live page reader and Haiku search. The archive recovered a Qt HTTP/2 429. A single Qt HTTP/1.1 GET then supplied live text and an image URL. Haiku returned the official URL, dark roast and tasting notes.

- [x] 1.8 Skip passive validation and noncompetitive ranking probes. Verify the optional Qt test with ten consecutive uncached Metropolis page reads on macOS. All ten returned HTTP 200 with the product name and image link.

- [x] 1.9 Resolve scan audit findings covering dispatch, cancellation, editor provenance, archive recovery, parsing, retry lifetime and regression tests. Use a known roast date as an optional product search clue.
- [x] 1.10 Compare the dated Kona photo and date-aware search across the three scan models.
- [x] 1.11 Start file scans on selection, rank matches locally, prefill unambiguous details and keep progress and review actions visible.

- [x] 1.12 Open ambiguous scan results automatically and request a packaging-based search for either or both missing names.

- [x] 1.13 Extend scanning to tea, request vendor details with the label, skip Bean Base and use tea terminology.
- [x] 1.14 Require explicit photo retries, reject conflicting product suggestions and protect label details and user edits when applying results.

## 2. Verification

- [x] 2.1 Build and run automated tests via Qt Creator, including UPC.
- [ ] 2.2 Verify camera, files, cancellation, save and enrichment on tablet and Wasm.
  - Safari on macOS uploaded the original Kona JPEG after camera denial. Haiku read 340 g and 2024-12-03. Bean Base returned three candidates. Saved the bag and verified photo, label notes, URL, cancellation and a saved note edit from another browser.
  - The initial save dropped the selected link when the catalog name added “Roast”. Regression coverage checks confirmed identity and redundant search suppression. Recheck on the rebuilt client, then verify live camera and tablet flows.
- [ ] 2.3 Compare the same labeled photos and UPC ground truth on the displayed OpenAI, Claude and Gemini scan models with paid-call permission. Record accuracy, errors and latency.
- [x] 2.4 Recheck the revised tea prompt with the Blue Willow package across all three scan models. See design.md for remaining differences.
