#include "core/screenreaderprobe.h"

#include <TargetConditionals.h>

#if TARGET_OS_IOS
#import <UIKit/UIAccessibility.h>
#else
// isVoiceOverEnabled is declared on NSWorkspace by AppKit/NSAccessibility.h, not by
// NSWorkspace.h — importing only the latter compiles to an unknown-selector error.
#import <AppKit/NSWorkspace.h>
#import <AppKit/NSAccessibility.h>
#endif

// Apple gives a direct answer to "is VoiceOver running", so use it rather than
// inferring one from whether accessibility is active.
//
// macOS: -[NSWorkspace isVoiceOverEnabled] (10.13+). It tracks VoiceOver
// specifically, not the AX bridge that QAccessible::isActive() reports.
//
// iOS: UIAccessibilityIsVoiceOverRunning(). UNVERIFIED on device — compiled
// only by the iOS workflow. If an iOS accessibility report contradicts it,
// suspect this first.
//
// Neither call appeared to need the app trusted for accessibility control (no
// prompt in testing); Apple documents neither way.
std::optional<bool> decenzaPlatformScreenReaderActive()
{
#if TARGET_OS_IOS
    return UIAccessibilityIsVoiceOverRunning() ? true : false;
#else
    if (@available(macOS 10.13, *))
        return [[NSWorkspace sharedWorkspace] isVoiceOverEnabled] ? true : false;
    return std::nullopt;
#endif
}
