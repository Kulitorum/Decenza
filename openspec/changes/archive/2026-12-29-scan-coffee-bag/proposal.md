# Proposal

## Why

Coffee labels carry details unique to a bag, including its roast date. Transcribing them before searching Bean Base duplicates work.

## What Changes

- Offer Scan bag alongside manual coffee and tea entry. Capture or select a front photo and optional second photo on the device in use.
- Extend the existing AI extraction and review flow. Search Bean Base by roaster and coffee, then offer website enrichment.
- Show estimated scan cost and use the cheapest supported image model from the selected provider for this action only.
- For tea, request vendor details in the image call and skip Bean Base. Show Tea details throughout review.
- Decode QR links locally and compare UPC recognition with the selected model.

## Capabilities

### New Capabilities

### Modified Capabilities

- `change-beans-dialog` gains photo-assisted coffee and tea creation and a narrow exception for printed roast dates.

## Impact

Shared QML, native and browser cameras, host image processing, barcode dependency, Bean UI service and OpenAI, Anthropic and Gemini request builders. No new account or external barcode service.
