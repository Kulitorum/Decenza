#include "iosbrightness.h"

#if defined(Q_OS_IOS) || defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IOS

#import <UIKit/UIKit.h>
#include "core/themelogging.h"
#include "screensaver/screensaverlogging.h"
#include <QDebug>

static NSString * const kSavedBrightnessKey = @"DecenzaSavedBrightness";

static CGFloat s_savedBrightness = -1.0;

void ios_setScreenBrightness(float brightness)
{
    float clamped = fminf(fmaxf(brightness, 0.0f), 1.0f);
    dispatch_async(dispatch_get_main_queue(), ^{
        if (s_savedBrightness < 0) {
            s_savedBrightness = [UIScreen mainScreen].brightness;
            // Persist so we can restore if app crashes while dimmed
            [[NSUserDefaults standardUserDefaults] setObject:@(s_savedBrightness)
                                                      forKey:kSavedBrightnessKey];
            SCREENSAVER_LOG_STDERR("Brightness", QStringLiteral("iOS: saved original brightness: %1")
                                       .arg(s_savedBrightness));
        }
        [UIScreen mainScreen].brightness = clamped;
        SCREENSAVER_LOG_STDERR("Brightness", QStringLiteral("iOS: set brightness to %1").arg(clamped));
    });
}

void ios_restoreScreenBrightness()
{
    dispatch_async(dispatch_get_main_queue(), ^{
        if (s_savedBrightness >= 0) {
            [UIScreen mainScreen].brightness = s_savedBrightness;
            SCREENSAVER_LOG_STDERR("Brightness", QStringLiteral("iOS: restored brightness to %1")
                                           .arg(s_savedBrightness));
            s_savedBrightness = -1.0;
        }
        [[NSUserDefaults standardUserDefaults] removeObjectForKey:kSavedBrightnessKey];
    });
}

void ios_checkAndRestoreBrightness()
{
    NSNumber *saved = [[NSUserDefaults standardUserDefaults] objectForKey:kSavedBrightnessKey];
    if (saved != nil) {
        float brightness = [saved floatValue];
        SCREENSAVER_LOG_STDERR("Brightness",
            QStringLiteral("iOS: recovering brightness after crash: %1").arg(brightness));
        dispatch_async(dispatch_get_main_queue(), ^{
            [UIScreen mainScreen].brightness = brightness;
            // Clear persisted key only after brightness is actually restored
            [[NSUserDefaults standardUserDefaults] removeObjectForKey:kSavedBrightnessKey];
        });
    }
}

void ios_setIdleTimerDisabled(bool disabled)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        [UIApplication sharedApplication].idleTimerDisabled = disabled ? YES : NO;
        SCREENSAVER_LOG_STDERR("IdleTimer", QStringLiteral("iOS: idleTimerDisabled = %1")
                                       .arg(disabled ? 1 : 0));
    });
}

void ios_setStatusBarStyle(bool isDarkTheme)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        UIWindow *window = nil;
        for (UIScene *scene in [UIApplication sharedApplication].connectedScenes) {
            if ([scene isKindOfClass:[UIWindowScene class]]) {
                UIWindowScene *ws = (UIWindowScene *)scene;
                window = ws.windows.firstObject;
                break;
            }
        }
        if (window) {
            window.overrideUserInterfaceStyle = isDarkTheme ? UIUserInterfaceStyleDark : UIUserInterfaceStyleLight;
            THEME_LOG_STDERR("StatusBar", QStringLiteral("iOS: set status bar style, isDark = %1")
                                 .arg(isDarkTheme ? 1 : 0));
        }
    });
}

#else
// macOS has no UIScreen
void ios_setScreenBrightness(float) {}
void ios_restoreScreenBrightness() {}
void ios_checkAndRestoreBrightness() {}
void ios_setIdleTimerDisabled(bool) {}
void ios_setStatusBarStyle(bool) {}
#endif

// --- Font probe (macOS + iOS) ---
#import <Foundation/Foundation.h>
#import <CoreText/CoreText.h>
#include "core/fontlogging.h"
#include <QDebug>
#include <QString>

void macos_probeEmojiFont()
{
    // UI characters; any CoreText routes to Apple Color Emoji is a CopyEmojiImage risk as text.
    struct { UniChar ch; const char* name; } probes[] = {
        { 0x00B0, "DEGREE SIGN" },
        { 0x00B7, "MIDDLE DOT" },
        { 0x2192, "RIGHTWARDS ARROW" },
        { 0x2193, "DOWNWARDS ARROW" },
        { 0x2199, "SW ARROW" },
        { 0x0025, "PERCENT" },
        { 0x0043, "LATIN C" },
        { 0x2022, "BULLET" },
        { 0x2713, "CHECK MARK" },
        { 0x2714, "HEAVY CHECK MARK" },
        { 0x2600, "SUN" },
        { 0x2601, "CLOUD" },
        { 0x26A1, "HIGH VOLTAGE" },
        { 0x2744, "SNOWFLAKE" },
    };

    CTFontRef systemFont = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 16.0, NULL);
    if (!systemFont) {
        FONT_WARN_STDERR("Probe", QStringLiteral("Failed to create system font"));
        return;
    }

    bool anyEmoji = false;
    for (const auto& p : probes) {
        UniChar chars[1] = { p.ch };
        CTFontRef actualFont = CTFontCreateForString(systemFont,
            (__bridge CFStringRef)[NSString stringWithCharacters:chars length:1],
            CFRangeMake(0, 1));

        if (actualFont) {
            CFStringRef fontName = CTFontCopyPostScriptName(actualFont);
            NSString *name = (__bridge NSString *)fontName;

            bool isEmoji = [name containsString:@"Emoji"] || [name containsString:@"emoji"];
            if (isEmoji) {
                FONT_LOG_STDERR("Probe", QStringLiteral("U+%1 %2 would resolve to %3 IF rendered as "
                                                 "text — expected; the app renders it as a "
                                                 "bundled SVG")
                                      .arg(QString::number(p.ch, 16).toUpper(),
                                           QString::fromLatin1(p.name),
                                           QString::fromNSString(name)));
                anyEmoji = true;
            }

            if (fontName) CFRelease(fontName);
            CFRelease(actualFont);
        }
    }

    if (!anyEmoji) {
        FONT_LOG_STDERR("Probe", QStringLiteral("All probed characters use non-emoji fonts (OK)"));
    } else {
        // CurveTextRendering does NOT prevent the CopyEmojiImage crash (2026-07-18): curves
        // cannot represent colour bitmaps, so Qt falls back to the texture-mask path for these
        // glyphs. Users' AIs read this via MCP, so it must not read as an all-clear.
        // DEBUG, not INFO: it is for whoever investigates a render crash, and fires on nearly
        // every Apple startup (Apple Color Emoji covers ⚡ ☀ ☁ ❄). app action=log returns DEBUG
        // by default.
        FONT_LOG_STDERR("Probe",
                 QStringLiteral("Probed characters have Apple Color Emoji coverage. That is "
                                "normal and NOT a crash indicator: the app renders emoji as "
                                "bundled SVG images, so these glyphs never reach the text "
                                "renderer. A crash here would mean some string bypassed "
                                "Theme.replaceEmojiWithImg() — that is the thing to look for, "
                                "not this line."));
    }

    CFRelease(systemFont);
}
#endif
