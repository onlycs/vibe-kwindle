# vibe-kwindle

Hyprland's dwindle tiling for KDE Plasma 6, as native C++ KWin plugins instead
of a KWin script.

- **`dwindle`** (`kwin/plugins`): the tiler. A port of Hyprland's
  `DwindleAlgorithm` with `preserve_split`, `smart_resizing` and
  `use_active_for_splits`. One tree per (monitor, virtual desktop).
- **`dwindleanim`** (`kwin/effects/plugins`): Hyprland-style animations with
  fixed values: popin 60% open/close, `md3_decel` / `md3_accel` beziers, 300 ms.
  Layout changes animate; your own drags and resizes don't.

## Controls

| Input | Action |
| --- | --- |
| Super + left drag | Pick up a window. Tiled windows lift out and drop back into the tree next to the tile under the cursor, on the half the cursor is in. |
| Super + right drag | Resize. Uses the quadrant you grab, but edges sitting on the monitor border flip to the inner edge. |
| `DwindleToggleFloat` (default Meta+W) | Toggle floating. |

Titlebars are hidden on managed windows. Windows on all desktops always float
(Hyprland's `pin`).

## NixOS

The plugin uses KWin's private API, so it has to be built against the exact
`kwin` you run. The NixOS module builds it with your system's `pkgs`:

```nix
inputs.vibe-kwindle.url = "github:onlycs/vibe-kwindle";

# in your nixosSystem modules:
inputs.vibe-kwindle.nixosModules.default
{ programs.vibe-kwindle.enable = true; }
```

Then enable it in `kwinrc` (with plasma-manager, `programs.plasma.configFile.kwinrc`):

```ini
[Plugins]
dwindleEnabled=true
dwindleanimEnabled=true

[MouseBindings]
CommandAll1=Nothing
CommandAll3=Nothing

[Windows]
FocusPolicy=FocusFollowsMouse
NextFocusPrefersMouse=true
```

## Configuration

`[Dwindle]` in `kwinrc`. Reload with
`qdbus6 org.kde.KWin /KWin reconfigure`.

| Key | Default | |
| --- | --- | --- |
| `GapsIn` | `3` | Gap between windows (each side) |
| `GapsOut` | `6` | Gap to the monitor edge |
| `FloatClasses` | none | Regex on the app id / window class |
| `FloatTitles` | none | Regex on the title |
| `FloatWindows` | none | Regex on `"<class> <title>"` |

## Building

```sh
nix build
# or
nix develop
cmake -B build && cmake --build build
```

Tested to compile against KWin 6.7 and 6.8.

## License

MPL-2.0. `src/tiler/tree.{h,cpp}` are ported from Hyprland and stay under
BSD-3-Clause (see `LICENSES/BSD-3-Clause-Hyprland.txt`).
