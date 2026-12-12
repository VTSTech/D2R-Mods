# Items Toggle (D2RLoader plugin)

A [D2RLoader](https://d2rloader.net) DLL plugin for Diablo II: Resurrected
(patch 1.4.1). It makes the keyboard ground-items behavior — the Alt
show-items toggle/hold, as configured in Options — govern item labels in
controller input mode too.

## The bug

D2R keeps **two parallel show-items panels** and switches between them by
input mode, once per frame:

```
call IsControllerMode            ; latch: any controller input ever seen
test al, al
je  -> keyboard panel update     ; the one that implements Alt + the setting
     -> controller panel update  ; console-style; no working show-items on PC
```

The moment any controller input is detected, the game flips a global latch
and the keyboard panel stops being updated entirely:

- Alt does nothing in controller mode (the toggle key is not read there).
- An items state toggled *before* picking up the controller is ignored after
  the switch.
- The console "Show Items (Unfiltered)" mapping (L1 on console) exists in the
  default controller table but never reaches the panel on PC — L1 does
  nothing.

The controller panel is a console-style implementation (auto label list with
distance fields) that never consults the keyboard toggle state, so the
configured "show items" behavior is simply lost while playing on a
controller.

## The fix

One byte: the mode branch `je` (`74 0F`) at `D2R.exe+0x14FE111` becomes
`jmp` (`EB 0F`), so the **keyboard** show-items subsystem — the one that
implements the configured Alt hold/toggle, label collection, screen-rect
projection, label de-overlap and sorting — runs in both input modes. The
controller-mode latch keeps driving everything else (UI layout, virtual
cursor); only the dead controller items panel stops running.

What to expect with a controller active: your "Show Items On Ground" key
(Alt by default) toggles/holds labels exactly as configured in Options, and a
state toggled before controller input keeps working. In "Hold" mode you hold
the (keyboard) key — that is what that setting means; rebind it to a key you
can reach if needed.

Not covered in v0.1: a dedicated controller-button bind (the vanilla
controller remap UI never offered one). A follow-up could poll a controller
button from the plugin and toggle the items state; the byte patch here is
independent of that and answers the primary bug first.

## Install

1. Copy `libitems-toggle.dll` into your D2RLoader plugin folder
   (`<DR>/d2rloader/plugins/`).
2. On first run the loader creates `d2rloader/config/items-toggle.toml` from
   the embedded default:

```toml
[items-toggle]
enabled = true    # false: plugin loads but changes nothing (retail behavior)
```

3. In-game console: `items-toggle` prints the patch state.

## Build

Requires cmake + Ninja and `x86_64-w64-mingw32-g++`, plus the
[D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK):

```sh
git clone https://github.com/D2RLoader/PluginSDK external/PluginSDK
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake
cmake --build build   # -> build/libitems-toggle.dll
```

To build against an SDK checkout elsewhere, pass `-DD2RLOADER_SDK=<path>` (or
set the `D2RLOADER_SDK` environment variable). On a Windows host with the
toolchain on PATH, drop `-DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake`.

## How it works (D2R 1.4.1)

All RVAs are in the flat dump (file offset == RVA, base 0x140000000):

- Dispatcher (`0x14FE105`): `call 0x77E10` (controller-mode query), then
  `test al,al; je 0x14FE122`; controller branch `call 0x1519B40` (panel
  getter, static object at 0x29F26E8) + `call 0x1519BB0` (update); keyboard
  branch `call 0x15178F0` (getter, static object at 0x29EF670) +
  `call 0x1517960` (update).
- Mode query `0x77E10`: returns true if byte `[0x2A23274]` (the
  "controller input detected" latch; setter `0x77E40`) or byte
  `[manager(0x76010)+0xDC8]` is non-zero. ~170 call sites across the UI use
  the same query — the plugin deliberately does **not** touch the query
  itself, only this one consumer branch, so the rest of controller mode is
  untouched.
- Keyboard panel internals (unchanged, just always selected now): room-item
  collector `0x1516D50` (copies the item-display settings block from
  `[mgr+0x208]`), label de-overlap pass `0x1516A90` (0x144-byte records:
  `{x, y, w, h, ...}`), per-frame update `0x1517960`. The controller panel's
  parallel implementation uses 0x148-byte records (`0x15192B0` builder,
  `0x1519BB0` update, `0x1519E80` controller-only sub-update) — none of it
  runs anymore.
- Patch: validate the 40-byte window at `0x14FE105` (unique in the image —
  full-image scan, 1 occurrence), then `je` → `jmp` at `0x14FE111`
  (`PatchWriteU8`, 0x74 → 0xEB). On any mismatch (for example a future game
  patch) the plugin logs why and stays passive, like the other VTSTech
  plugins.
- Keybind facts recorded along the way: action id 37 = "CfgShowItems" (name
  getter at table `0x14D711C`, 4-byte RVA entries, index 37; keyboard
  display-name dispatcher `0x121B20`; default keybind registration with ids
  at `0x8BB0E3`), "CfgShowItemsUnfiltered" = the console unfiltered variant.

## Verification status

- RVAs and expected bytes verified against the 1.4.1 game image dump;
  patch site unique in the image; DLL builds fully static (imports only
  kernel32 + msvcrt).
- Field-verified in game (2026-12-12): Alt is respected while controller
  mode is active and a toggle made before controller input survives the
  switch.

## Source layout

- `src/items-toggle.cpp` — the plugin (info, config gate `enabled`, status
  console command, the validated one-byte patch)
- `items-toggle.toml` — embedded default config
- `manifest.rc` — D2RLoader plugin manifest resource
- `mingw-x64.cmake` — cross-compile toolchain file
