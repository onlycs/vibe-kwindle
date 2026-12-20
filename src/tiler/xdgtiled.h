// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace KWin
{
class Window;
}

namespace Kwindle
{

// Sets or clears the xdg_toplevel "tiled" states (all four edges) on a Wayland
// window, the way Hyprland does for tiled windows. Clients use them to stop
// fighting the compositor's size: mpv drops its aspect-ratio lock, GTK drops
// its shadows and rounded corners. KWin only sends these for its own Tile
// objects, so this writes the pending state directly. No-op for X11 windows.
void setXdgTiled(KWin::Window *w, bool tiled);

}
