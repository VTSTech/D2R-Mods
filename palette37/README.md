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

The clamp is community-documented behavior — the [Dataguide](https://github.com/D2RModding/dataguide)
(superuniques.txt `Utrans` field) notes: *"If this value is greater than or
equal to 30, then the value will default to 2, which is the monster's default
color palette shift."* This fix deliberately overrides that documented
behavior to make tints 30..37 live.

## The fix (as applied in D2VP-QoL, gated by `palette_37`)

- Roll: `nSeedLow % 0x1e + 8` — domain 8..37 (the same 30 values, one row
  lower).
- Create-time clamp: `>= 0x26` (38) -> index 2 (a pure safety net).
- The draw-time window guard (`idx - 8 > 0x1d` -> out-of-window fallback) is
  unchanged (retail-faithful). (The `halt 0x160 + exit(-1)` consequence is the
  1.14d behavior documented in D2VP-QoL's source; in the 1.4.1 dump the
  out-of-window path falls back to default rendering instead.)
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
hd_fill  = true   # false: leave the 8 HD tint rows 30..37 as shipped (identity)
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
  mod-by-0x1e (`mov eax,0x88888889; mul r8d; shr edx,4; imul eax,edx,0x1e;
  sub r8d,eax` — udiv-by-30). The fix changes the last byte (immediate) from
  9 to 8, so the roll spans 8..37 instead of 9..38. The roll function also
  has a null-unit early-out at `0xF91A5` (`lea eax,[rcx+9]` -> returns 9 when
  the unit arg is null); D2VP-QoL's fix leaves that arm at 9 too, so the
  plugin does not patch it.
- Create-time clamp: `0x99445` — `83 fb 1e` = `cmp ebx,0x1e`, followed by
  `cmovge ebx,r14d` (r14d = 2, set at `0x99366`). The fix changes the
  immediate byte from 0x1e (30) to 0x26 (38), so only idx >= 38 maps to
  index 2.
- Draw-time guard (not hooked, stays retail): `0x10682BE` — `41 8d 40 f8`
  (lea eax,[r8-0x8]), `83 f8 1d` (cmp eax,0x1d), `ja 0x10686de` ->
  out-of-window fallback (in this dump the fallback at `0x106ade3` continues
  to default rendering; it is not a halt).

The plugin validates the expected instruction bytes first
(`CheckExpectedBytes`) and stays passive on any mismatch, like the other
VTSTech plugins. It then rewrites the two immediates with `PatchWriteU8`:
the roll's `lea eax,[r8+0x9]` immediate 9 -> 8, and the clamp's
`cmp ebx,0x1e` immediate 0x1e -> 0x26.

HD pipeline (RE'd 2026-12-11 — no HD patch needed): the HD renderer keeps
the palette tables as 96-byte `ColorTransform` rows in its context —
`transforms.json` (128 rows) at ctx+0x93f8, `randtransforms.json` (30 rows)
at ctx+0xc3f8, `itemtransforms.json` at ctx+0xcf38 (loaded by thunks at
0xf2d4d0/0xf2d510/0xf2d4f0). The Prism translation layer
(`D2Prism\src\Translation\unit_translation.cpp`) reads the same stored index
the creation path wrote: thunk 0x9a530 -> raw getters 0x151890/0x1518a0
(`mov eax,[gfx+0x454/0x450]`, no clamp on read), and for idx > 7 resolves
`row = ctx + 0xc3f8 + 96*(idx-8)` (site at 0x750c89-0x750cad), with a jump
table (0x75184c) for idx 0..7 (base/blood entry arms). So both modes consume
the identical stored index with the identical (idx-8) mapping, and the two
creation-time patches cover both.

HD data caveat: the shipped `randtransforms.json` rows 22..29 (shift indices
30..37) are identity/empty — Blizzard never filled them because the retail
clamp made those indices unreachable (rows 0..21 are real). In HD mode
tints 30..37 therefore render untinted by default — the same visual as
retail's clamp-to-2, no crash or regression. The plugin's `hd_fill` feature
(below) fixes that in memory.

## HD tint fill (`hd_fill`, v0.2.0)

The classic `Data\Global\Monsters\RandTransforms.dat` (30 × 256-byte palette
remaps, loaded by the game itself to 0x2a457f0) has rows 30..37 fully loaded,
while the HD `randtransforms.json` ships rows 22..29 as identity. The plugin
closes the gap at runtime:

- A poll thread (1 s) reads the renderer context pointer from the global at
  RVA 0x34F6480 (pinned by validating the ctx getter at 0xE21140 and the
  randtransforms load thunk at 0xF2D510, which also pins table offset 0xC3F8
  and the 30-row count).
- While HD row 22 (idx 30) reads as the vanilla identity row, rows 22..29 are
  overwritten with fitted `ColorTransform` rows (96 bytes each). After a
  renderer reinit the rows revert to identity and the fill self-heals.
- A modded `randtransforms.json` with real rows never matches the identity
  sentinel, so mod data is never overwritten. `hd_fill = false` in
  palette37.toml disables the feature.
- The 8 tint values are approximations fitted from the extracted
  RandTransforms.dat: the 30 classic tints form one continuous hue cycle
  (251° → 14° → wrap → 254°) and the 22 shipped HD rows track it as
  `hue ≈ 238° − classic_hue`; rows 30..37 continue the cycle through
  blue-violet (235°/243°/251°/260°/270°), purple (291°) and soft rose/magenta
  (336°/344°), encoded as multiplicative `colorTint` channel scales in the
  shipped house style. As with the original R168 fix, worst case is
  cosmetic — the constants live at the top of `src/palette37.cpp` if you
  want to tune a row by eye.
- Console: `palette37` reports patch state plus `hd_fill` state (renderer
  context seen, fill count).

## Call flow of the (single) roll

- The roll (mod-by-0x1e + `lea eax,[r8+9]`, RVA 0xF9217) is called exactly
  once in the image: `call 0xF9190` at 0x993bb.
- The result goes through the create clamp at 0x99445 and is then consumed:
  - 0x152360/0x152350 store the index into the owning struct's fields at
    offsets 0x450/0x454.
  - ~0x99461-0x994a4 does an entry lookup keyed on the index (0x9eca0,
    indexing a table at 0x2a23910 with stride 0x400), then reads/copies
    the entry's fields via 0x13ab80/0x13ab40 and 0x1a28a0.
  - That table (base 0x2a23910, stride 0x400) is referenced by code at
    0x9a5d3, 0x9a7f2, 0x9b290, 0x9b617, 0x9ecb9, 0x9d505 (all in
    the 0x9a000-0x9d600 code region).
- Since there is only one roll, the roll immediate fix applies wherever
  that code path runs. Both draw paths (classic sprite and HD Prism)
  consume the same stored index with the same (idx-8) mapping — see the
  HD pipeline notes above.

## Source layout

- `src/palette37.cpp` — the plugin (info, config gate `enabled`, status
  console command, and the two byte patches applied when enabled)
- `palette37.toml` — embedded default config
- `manifest.rc` — D2RLoader plugin manifest resource
- `mingw-x64.cmake` — cross-compile toolchain file
