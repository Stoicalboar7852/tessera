#include "windowlevel.h"

#include <SDL.h>
#include <SDL_syswm.h>

#import <Cocoa/Cocoa.h>

namespace tessera {

namespace {

// Above the menu bar (kCGMainMenuWindowLevel) and its status items (kCGStatusWindowLevel). SDL puts the focused
// fullscreen window at kCGMainMenuWindowLevel + 1, the status items' level.
const NSWindowLevel kCoverLevel = NSStatusWindowLevel + 1;

const NSApplicationPresentationOptions kHidden = NSApplicationPresentationHideDock |
                                                 NSApplicationPresentationHideMenuBar;
const NSApplicationPresentationOptions kAutoHidden = NSApplicationPresentationAutoHideDock |
                                                     NSApplicationPresentationAutoHideMenuBar;

bool s_Hidden = false;
NSApplicationPresentationOptions s_SavedOptions = NSApplicationPresentationDefault;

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

}

void coverMenuBars(SDL_Window* const* fullscreenWindows, int count, bool active, bool focusMoved)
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

        for (int i = 0; i < count; i++) {
            NSWindow* window = nsWindowOf(fullscreenWindows[i]);
            if (window == nil) {
                continue;
            }

            const NSWindowLevel level = active ? kCoverLevel : NSNormalWindowLevel;
            const bool raised = active && window.level < level;
            if (window.level != level) {
                window.level = level;
            }
            // A new level alone doesn't bring the window in front of a menu bar macOS has just brought forward
            if (active && (raised || focusMoved)) {
                [window orderFrontRegardless];
            }
            if (raised) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Tessera: stream window %u above the menu bar (level %ld)",
                            SDL_GetWindowID(fullscreenWindows[i]), static_cast<long>(window.level));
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
    }
}

}
