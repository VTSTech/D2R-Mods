# Stepped Zoom (D2RLoader plugin)

A [D2RLoader](https://d2rloader.net) DLL plugin for Diablo II: Resurrected.
The camera zoom key — vanilla default **F** — becomes a stepped zoom:

```
100% -> 125% (intermediate) -> 225% (vanilla zoom-in) -> 75% (zoom_out, only when
enabled) -> 100% -> ...
```

The intermediate level is `step` (default `1.25` = 125%); values at or below 100%
or at or above `zoom_in` are skipped, leaving a plain `100% <-> zoom_in` toggle.
The zoomed-out level is `zoom_out` (default `0.75` = 75%); set it to `0` to have
no zoomed-out level. Transitions use the game's own 0.5 s easing curve.

Mouse wheel zoom is on by default: while a game session is active and the game
window is in the foreground, each wheel notch multiplies the zoom by
`wheel_factor` (a down notch divides), clamped to `[wheel_min, zoom_in]`, and
the wheel event is consumed so the game never sees it. Set `wheel_factor = 0`
to disable it.

Built and verified against game patch **1.4.2**; the plugin validates the bytes
it hooks, so a future patch makes it log and stay passive instead of patching
blind. The DLL is fully static — its only imports are system DLLs (kernel32,
msvcrt).

## Install

1. Copy `vtstech-stepped-zoom.dll` into your D2RLoader plugin folder
   (`<D2R>/d2rloader/plugins/`).
2. On first run the loader creates `d2rloader/config/stepped-zoom.toml` from the
   embedded defaults; edit that file to change settings (they apply next game
   start):

```toml
[stepped-zoom]
enabled  = true    # false: plugin loads but changes nothing
step     = 1.25    # the intermediate level (1.25 = 125%)
zoom_in  = 2.25    # the zoomed-in level (vanilla 225%)
zoom_out = 0.75    # the fully zoomed-out level (75%); 0 disables it
duration = 0.5     # transition seconds
wheel_factor = 1.25  # zoom multiplier per wheel notch; 0 disables wheel zoom
wheel_min  = 0.75    # how far out the wheel can zoom
```

3. In game, **Options -> Controls** shows a **VTSTech -> Stepped Zoom** action,
   defaulting to **F**. Its press is consumed, so the vanilla zoom binding on the
   same key no longer double-fires. Rebind either side from the Controls menu if
   you prefer different keys.

In-game console: `steppedzoom` prints current state and the next step.

## Behavior notes

- Zoom resets to 100% when a new game session starts (like vanilla).
- The wheel hook only acts between D2RLoader GameJoined/GameLeft session state
  and only while a window of this process is foreground; menus and other
  applications are untouched.
- The hook only overrides the gameplay per-frame zoom call (matched by return
  address and by the D2RLoader GameJoined/GameLeft session state); menu cameras
  (character select and friends) are untouched.
- The plugin validates the D2R.exe bytes it hooks; on any mismatch it logs and
  leaves the game untouched rather than patching blind.
- If the plugin loads but can't register its key or the session listeners, it
  stays passive and vanilla zoom keeps working (check the D2RLoader log).
- The debug Ctrl+MouseWheel zoom (engine cheat) bypasses the hook path; leave it
  alone while using stepped zoom.

## How it works (D2R 1.4.2)

- `D2R.exe+0xED6FE0` is the choke point that writes the applied camera zoom
  (`camera+0x13c` + dirty flag `+0x170`). Every per-frame and setup path funnels
  through it.
- `D2R.exe+0xED6220` converts a zoom multiplier to the camera parameter:
  `2*atan(24/(2*value))*k1/k2`, always called with `400.0f * zoom`.
- Vanilla zoom states are exactly `1.0` and `2.25` (the engine clamp `[1.0, 2.25]`).
- The plugin installs one inline hook on `0xED6FE0`. It overrides only the
  gameplay per-frame call site — matched by its return address (`0x7BD491`,
  validated against the `call` bytes at `0x7BD48C`) and by the D2RLoader
  GameJoined/GameLeft session state — feeding `0xED6220(400 * ownZoom)` with its
  own stepped value and easing (`4t^3`, then `1 + 0.5*(2t-2)^3` over `duration`).
  Everywhere else the hook only forwards, leaving vanilla behavior intact.

## Build

Requires cmake + Ninja and `x86_64-w64-mingw32-g++` (GCC 13+, the
mingw-w64 cross toolchain), plus the
[D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK):

```sh
git clone https://github.com/D2RLoader/PluginSDK external/PluginSDK
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake
cmake --build build   # -> build/vtstech-stepped-zoom.dll
```

To build against an SDK checkout elsewhere, pass `-DD2RLOADER_SDK=<path>` (or
set the `D2RLOADER_SDK` environment variable). On a Windows host with the
toolchain on PATH, drop `-DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake`.

## Source layout

- `src/stepped_zoom.cpp` — the plugin (hook, input action, config, console command)
- `stepped-zoom.toml` — embedded default config
- `manifest.rc` — D2RLoader plugin manifest resource
- `mingw-x64.cmake` — cross-compile toolchain file
