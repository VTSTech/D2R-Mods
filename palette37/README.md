# Palette 37 (D2RLoader plugin)

A [D2RLoader](https://d2rloader.net) DLL plugin for Diablo II: Resurrected.
It ports the D2VP-QoL R168 "30 vs 37 palettes" fix to D2R 1.4.1 (patch 1.4.1).

## The bug

The retail game rolls a random pal-shift index with
`qwRandState.nSeedLow % 0x1e + 9`, which spans 9..38, but the global
RandTransforms table only serves rows 8..37 (30 rows, indices 8..37).
The retail create-time clamp
(`if ((int)nPalShiftIdx >= 0x1e) nPalShiftIdx = 2;`, threshold 0x1e/30)
also threw away the live rows 30..37. Net effect: rows 30..37 were never
used, and the roll's top value (38) pointed one row past the table.

## The fix (as applied in D2VP-QoL, gated by `palette_37`)

- Roll: `nSeedLow % 0x1e + 8` — domain 8..37 (the same 30 values, one row
  lower).
- Create-time clamp: `>= 0x26` (38) -> index 2 (a pure safety net).
- The draw-time guard (`idx - 8 > 0x1d`, else halt 0x160 + exit(-1)) is
  unchanged (retail-faithful).
- The TransLvl path (`TransLvl < 8 -> idx = TransLvl + 2`) is untouched.
- Explicit tints (byUtrans / superuniques Utrans) with idx >= 38 clamp to 2.
- Write-site audit: the only other pal-shift index writers (death-palette
  path in Monster.cpp, RosterPets ownership recolors) are provably in-window.

## Install

1. Copy `libpalette37.dll` into your D2RLoader plugin folder
   (`<DR>/d2rloader/plugins/`).
2. On first run the loader creates `d2rloader/config/palette37.toml` from the
   embedded defaults; edit that file to change settings (they apply next game
   start):

```toml
[palette37]
enabled = true    # false: plugin loads but changes nothing (retail behavior)
```

3. In-game console: `palette37` prints the current state.

## Build

Requires cmake + Ninja and `x86_64-w64-mingw32-g++`, plus the
[D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK):

```sh
git clone https://github.com/D2RLoader/PluginSDK external/PluginSDK
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake
cmake --build build   # -> build/libpalette37.dll
```

To build against an SDK checkout elsewhere, pass `-DD2RLOADER_SDK=<path>` (or
set the `D2RLOADER_SDK` environment variable). On a Windows host with the
toolchain on PATH, drop `-DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake`.

## How it works (D2R 1.4.1)

All RVAs are in the flat dump (file offset == RVA):

- Roll site: `0xF9217` — `41 8d 40 09` = `lea eax,[r8+0x9]`, right after the
  mod-by-0x1e (`... imul ...,0x1e; sub r8d,eax`). The fix changes the last
  byte (immediate) from 9 to 8, so the roll spans 8..37 instead of 9..38.
- Create-time clamp: `0x99445` — `83 fb 1e` = `cmp ebx,0x1e`, followed by
  `cmovge ebx,r14d` (r14d = 2). The fix changes the immediate byte from
  0x1e (30) to 0x26 (38), so only idx >= 38 maps to index 2.
- Draw-time guard (not hooked, stays retail): `0x10682BE` — `41 8d 40 f8`
  (lea eax,[r8-0x8]), `83 f8 1d` (cmp eax,0x1d), `ja` -> halt 0x160 +
  exit(-1).

The plugin validates the expected instruction bytes first
(`CheckExpectedBytes`) and stays passive on any mismatch, like the other
VTSTech plugins. It then rewrites the two immediates with `PatchWriteU8`:
the roll's `lea eax,[r8+0x9]` immediate 9 -> 8, and the clamp's
`cmp ebx,0x1e` immediate 0x1e -> 0x26.

## Source layout

- `src/palette37.cpp` — the plugin (info, config gate `enabled`, status
  console command, and the two byte patches applied when enabled)
- `palette37.toml` — embedded default config
- `manifest.rc` — D2RLoader plugin manifest resource
- `mingw-x64.cmake` — cross-compile toolchain file
