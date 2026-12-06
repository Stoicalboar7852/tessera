// Tessera multi-display: macOS menu bar, Dock and notch over the stream windows (docs/phase-3-design.md, addenda).
#pragma once

struct SDL_Window;

namespace tessera {

struct FullscreenWindow {
    SDL_Window* window = nullptr;
    // On a MacBook's built-in display with a notch: show the picture below the notch, with black beside the notch.
    // False: the window covers the whole screen and the notch hides part of the picture's top edge.
    bool belowNotch = true;
};

// macOS: keeps the menu bar and the Dock off the session's fullscreen stream windows. SDL only lifts the focused
// window to the menu bar's level, and macOS brings a monitor's menu bar back to the front when that monitor becomes
// the active one, so with several fullscreen windows the menu bar covered the others.
//
// While one of the session's windows has the keyboard focus (active):
// - the app's presentation options hide the menu bar and the Dock;
// - every fullscreen stream window is above the menu bar and its status items, and is ordered to the front again when
//   it is raised or the focus moves (focusMoved).
// Otherwise the windows are at the normal level and the presentation options as before, so other apps show.
//
// A window with belowNotch on a screen with a notch gets the screen below the notch, as macOS gives a fullscreen app
// in its own Space; a black window covers the strip beside the notch. SDL sizes fullscreen windows to the whole
// screen, so this is applied again whenever SDL has done that.
// Implemented in windowlevel_mac.mm.
void coverMenuBars(const FullscreenWindow* fullscreenWindows, int count, bool active, bool focusMoved);

// The presentation options as before the session, and no black strips, at its end
void uncoverMenuBars();

}
