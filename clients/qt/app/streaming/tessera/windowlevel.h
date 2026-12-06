// Tessera multi-display: macOS menu bar and Dock over the stream windows (docs/phase-3-design.md, addendum).
#pragma once

struct SDL_Window;

namespace tessera {

// macOS: keeps the menu bar and the Dock off the session's fullscreen stream windows. SDL only lifts the focused
// window to the menu bar's level, and macOS brings a monitor's menu bar back to the front when that monitor becomes
// the active one, so with several fullscreen windows the menu bar covered the others.
//
// While one of the session's windows has the keyboard focus (active):
// - the app's presentation options hide the menu bar and the Dock;
// - every fullscreen stream window is above the menu bar and its status items, and is ordered to the front again when
//   it is raised or the focus moves (focusMoved).
// Otherwise the windows are at the normal level and the presentation options as before, so other apps show.
// Implemented in windowlevel_mac.mm.
void coverMenuBars(SDL_Window* const* fullscreenWindows, int count, bool active, bool focusMoved);

// The presentation options as before the session, at its end
void uncoverMenuBars();

}
