import QtQuick
import Decenza

// Surfaces host translation refusals. Self-subscribing, so a new refusal path is
// covered without wiring each call site; mount once per page that can trigger one.
StatusToast {
    id: root

    error: true
    durationMs: 6000

    property string lastShownError: ""

    Connections {
        target: LanguageService
        enabled: root.enabled
        function onStateChanged() {
            const code = LanguageService.errorMessage
            const messages = {
                invalidRequest: TranslationManager.translate("language.error.invalidRequest", "This language request was invalid."),
                invalidLanguage: TranslationManager.translate("language.error.invalidLanguage", "This language is unavailable or cannot be changed."),
                invalidLanguageOrBusy: TranslationManager.translate("language.error.invalidLanguageOrBusy", "This language cannot be downloaded right now."),
                invalidArguments: TranslationManager.translate("language.error.invalidRequest", "This language request was invalid."),
                invalidRange: TranslationManager.translate("language.error.invalidRequest", "This language request was invalid."),
                unsupportedOperation: TranslationManager.translate("language.error.unsupported", "This language action is unavailable."),
                unavailable: TranslationManager.translate("language.error.unavailable", "The host language service is unavailable."),
                disconnected: TranslationManager.translate("language.error.unavailable", "The host language service is unavailable."),
                staleContext: TranslationManager.translate("language.error.staleContext", "The host language or translations changed. Reload before changing them."),
                writeFailed: TranslationManager.translate("language.error.writeFailed", "The language change could not be saved."),
                writeFailedOrUnavailable: TranslationManager.translate("language.error.writeFailed", "The language change could not be saved."),
                downloadFailed: TranslationManager.translate("language.error.download", "The community language download failed."),
                submissionFailed: TranslationManager.translate("language.error.submit", "The translation could not be submitted."),
                translationFailed: TranslationManager.translate("language.error.autoTranslate", "AI translation failed. Check the selected provider settings."),
                unavailableOrBusy: TranslationManager.translate("language.error.autoTranslateUnavailable", "AI translation is unavailable or already running."),
                notRunning: TranslationManager.translate("language.error.autoTranslateNotRunning", "AI translation is not running."),
                pageTooLarge: TranslationManager.translate("language.error.pageTooLarge", "This page of strings is too large to transfer."),
                busy: TranslationManager.translate("language.error.busy", "Another language operation is still running.")
            }
            const message = messages[code] || (code ? TranslationManager.translate("language.error.generic", "The language operation failed.") : "")
            if (!message || message.length === 0) {
                root.lastShownError = ""
                return
            }
            if (code === root.lastShownError)
                return
            root.lastShownError = code
            AccessibilityManager.announce(message, true)
            root.show(message)
        }
    }
}
