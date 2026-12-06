#include "windowlevel.h"

#include <SDL.h>
#include <SDL_syswm.h>

#import <Cocoa/Cocoa.h>

#include <cmath>
#include <map>
#include <set>

namespace tessera {

namespace {

// Above the menu bar (kCGMainMenuWindowLevel) and its status items (kCGStatusWindowLevel). SDL puts the focused
// fullscreen window at kCGMainMenuWindowLevel + 1, the status items' level.
const NSWindowLevel kCoverLevel = NSStatusWindowLevel + 1;

const NSApplicationPresentationOptions kHidden = NSApplicationPresentationHideDock |
                                                 NSApplicationPresentationHideMenuBar;
const NSApplicationPresentationOptions kAutoHidden = NSApplicationPresentationAutoHideDock |
                                                     NSApplicationPresentationAutoHideMenuBar;

// SDL putting a window back over the whole screen this often this quickly means it won't stay below the notch
const int kMaxPlacements = 5;
const Uint32 kPlacementPeriodMs = 10000;

bool s_Hidden = false;
NSApplicationPresentationOptions s_SavedOptions = NSApplicationPresentationDefault;

// A stream window kept below a notch
struct NotchStrip {
    NSWindow* window = nil;     // black, over the strip beside the notch (retained)
    Uint32 periodStart = 0;
    int placements = 0;         // in the period from periodStart
    bool gaveUp = false;
};

// By SDL window ID
std::map<Uint32, NotchStrip> s_Strips;

NSWindow* nsWindowOf(SDL_Window* window)
{
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (window == nullptr || !SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_COCOA) {
        return nil;
    }
    return info.info.cocoa.window;
}

void setPresentationOptions(NSApplicationPresentationOptions options, const char* what)
{
    @try {
        NSApp.presentationOptions = options;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Tessera: %s (presentation options 0x%lx)", what,
                    static_cast<unsigned long>(NSApp.presentationOptions));
    }
    @catch (NSException* exception) {
        // AppKit refuses some combinations and some states (a fullscreen Space); the window levels still apply
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Tessera: presentation options 0x%lx refused: %s",
                    static_cast<unsigned long>(options), exception.reason.UTF8String);
    }
}

// The height of the notch's strip at the top of the screen, in points; 0 without a notch
CGFloat notchHeight(NSScreen* screen)
{
    if (screen == nil) {
        return 0;
    }
    if (@available(macOS 12.0, *)) {
        return screen.safeAreaInsets.top;
    }
    return 0;
}

bool sameRect(NSRect a, NSRect b)
{
    return std::fabs(a.origin.x - b.origin.x) < 0.5 && std::fabs(a.origin.y - b.origin.y) < 0.5 &&
           std::fabs(a.size.width - b.size.width) < 0.5 && std::fabs(a.size.height - b.size.height) < 0.5;
}

void closeStrip(NotchStrip& strip)
{
    if (strip.window != nil) {
        [strip.window orderOut:nil];
        [strip.window close];
#if !__has_feature(objc_arc)
        [strip.window release];
#endif
        strip.window = nil;
    }
}

NSWindow* makeStrip(NSRect frame)
{
    NSWindow* strip = [[NSWindow alloc] initWithContentRect:frame
                                                  styleMask:NSWindowStyleMaskBorderless
                                                    backing:NSBackingStoreBuffered
                                                      defer:NO];
    strip.releasedWhenClosed = NO;
    strip.opaque = YES;
    strip.backgroundColor = NSColor.blackColor;
    strip.hasShadow = NO;
    // A click beside the notch stays with Moonlight rather than reaching the desktop behind
    strip.ignoresMouseEvents = NO;
    strip.excludedFromWindowsMenu = YES;
    strip.animationBehavior = NSWindowAnimationBehaviorNone;
    strip.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorStationary |
                               NSWindowCollectionBehaviorIgnoresCycle |
                               NSWindowCollectionBehaviorFullScreenAuxiliary;
    return strip;
}

// Keeps a fullscreen window on a screen with a notch below it, with the strip beside the notch black. Returns the
// strip's window, or nil when the window isn't kept below a notch.
NSWindow* placeBelowNotch(Uint32 windowId, NSWindow* window, std::set<Uint32>& kept)
{
    NSScreen* screen = window.screen;
    const CGFloat inset = notchHeight(screen);
    if (inset <= 0) {
        return nil;
    }

    kept.insert(windowId);
    NotchStrip& record = s_Strips[windowId];
    if (record.gaveUp) {
        return nil;
    }

    const NSRect screenFrame = screen.frame;
    const NSRect below = NSMakeRect(screenFrame.origin.x, screenFrame.origin.y,
                                    screenFrame.size.width, screenFrame.size.height - inset);
    const NSRect strip = NSMakeRect(screenFrame.origin.x, NSMaxY(below), screenFrame.size.width, inset);

    if (!sameRect(window.frame, below)) {
        const Uint32 now = SDL_GetTicks();
        if (record.placements == 0 || SDL_TICKS_PASSED(now, record.periodStart + kPlacementPeriodMs)) {
            record.periodStart = now;
            record.placements = 0;
        }
        if (++record.placements > kMaxPlacements) {
            record.gaveUp = true;
            closeStrip(record);
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "Tessera: stream window %u keeps going back over the whole screen; leaving it there, "
                        "with the notch over the picture", windowId);
            return nil;
        }

        // SDL then reports the new size, and the renderer fits the picture to it
        [window setFrame:below display:YES];
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Tessera: stream window %u below the notch: %.0fx%.0f points, the %.0f points beside it black",
                    windowId, below.size.width, below.size.height, inset);
    }

    if (record.window == nil) {
        record.window = makeStrip(strip);
    }
    else if (!sameRect(record.window.frame, strip)) {
        [record.window setFrame:strip display:NO];
    }
    return record.window;
}

}

void coverMenuBars(const FullscreenWindow* fullscreenWindows, int count, bool active, bool focusMoved)
{
    @autoreleasepool {
        if (active && !s_Hidden) {
            s_SavedOptions = NSApp.presentationOptions;
            s_Hidden = true;
            // Hiding the menu bar needs the Dock hidden too, and neither may be auto-hidden as well
            setPresentationOptions((s_SavedOptions & ~kAutoHidden) | kHidden, "menu bar and Dock hidden");
        }
        else if (!active && s_Hidden) {
            s_Hidden = false;
            setPresentationOptions(s_SavedOptions, "menu bar and Dock back");
        }

        std::set<Uint32> kept;
        for (int i = 0; i < count; i++) {
            SDL_Window* sdlWindow = fullscreenWindows[i].window;
            NSWindow* window = nsWindowOf(sdlWindow);
            if (window == nil) {
                continue;
            }
            const Uint32 windowId = SDL_GetWindowID(sdlWindow);
            NSWindow* strip = fullscreenWindows[i].belowNotch ? placeBelowNotch(windowId, window, kept) : nil;

            const NSWindowLevel level = active ? kCoverLevel : NSNormalWindowLevel;
            const bool raised = active && window.level < level;
            if (window.level != level) {
                window.level = level;
            }
            if (strip != nil && strip.level != level) {
                strip.level = level;
            }
            if (strip != nil && !strip.visible) {
                [strip orderWindow:NSWindowAbove relativeTo:window.windowNumber];
            }
            // A new level alone doesn't bring the window in front of a menu bar macOS has just brought forward
            if (active && (raised || focusMoved)) {
                [window orderFrontRegardless];
                [strip orderFrontRegardless];
            }
            if (raised) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Tessera: stream window %u above the menu bar (level %ld)",
                            windowId, static_cast<long>(window.level));
            }
        }

        // No strip for a window that closed, left fullscreen or isn't below a notch any more
        for (auto it = s_Strips.begin(); it != s_Strips.end();) {
            if (kept.count(it->first) == 0) {
                closeStrip(it->second);
                it = s_Strips.erase(it);
            }
            else {
                ++it;
            }
        }
    }
}

void uncoverMenuBars()
{
    @autoreleasepool {
        if (s_Hidden) {
            s_Hidden = false;
            setPresentationOptions(s_SavedOptions, "menu bar and Dock back");
        }
        for (auto& entry : s_Strips) {
            closeStrip(entry.second);
        }
        s_Strips.clear();
    }
}

}
