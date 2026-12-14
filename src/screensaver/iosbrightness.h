#pragma once

// Saved brightness is persisted to NSUserDefaults so it can be
// restored on next launch if the app crashes while dimmed.

#ifdef __cplusplus
extern "C" {
#endif

void ios_setScreenBrightness(float brightness);   // 0.0–1.0
void ios_restoreScreenBrightness();
void ios_checkAndRestoreBrightness();              // Call at startup
void ios_setIdleTimerDisabled(bool disabled);      // Equivalent of Android FLAG_KEEP_SCREEN_ON
void ios_setStatusBarStyle(bool isDarkTheme);

#if defined(__APPLE__)
void macos_probeEmojiFont();                        // Log which characters CoreText routes to Apple Color Emoji
#else
static inline void macos_probeEmojiFont() {}
#endif

#ifdef __cplusplus
}
#endif
