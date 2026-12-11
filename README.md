# VTSTech D2R-Mods

A collection of Diablo II: Resurrected mods I've written for
[D2RLoader](https://d2rloader.net). Each mod lives in its own folder with full
source, build files and tests. Everything here is offline / single-player: these
are DLL plugins that patch the game in memory, and both validate the bytes they
touch — on any mismatch (for example a future game patch) they load, log why,
and leave the game untouched.

Built and verified in game against **D2RLoader 1.4.0 / 1.4.1**
(game image stamp `0x69a774a9`; both loader versions carry the same game code).

| Mod | Folder | In game |
| --- | --- | --- |
| **Legacy 16:9** (`legacy169`) | [`legacy169/`](legacy169/) | Classic (legacy) graphics fill a widescreen window: 800x600 shows as 1066x600, 640x480 as 853x480 |
| **Stepped Zoom** (`stepped-zoom`) | [`stepped-zoom/`](stepped-zoom/) | The camera zoom key (**F**) cycles 100% → 125% → 225% → 75% (when `zoom_out` is set) → 100%, with mouse wheel zoom |

## Legacy 16:9 (`legacy169`)

Classic (legacy) graphics are drawn 4:3 with black side bars; this mod widens
the classic picture to the shape of your screen — 16:9: 1066x600 and 853x480,
16:10: 960x600 and 768x480 — while the bottom control panel stays 4:3 and
centred and the side panels move to the window edges. Width follows the monitor
(fullscreen, borderless, maximised window) or a fixed aspect from the config,
clamped to 4:3 .. 16:9 so nothing is cut off.

- Original mod by **Nugwa628**
  ([upstream repo](https://github.com/Nugwa628/D2R-Legacy169)); this folder
  carries the upstream source ported to the 1.4.x image — see the Provenance
  section in [legacy169/README.md](legacy169/README.md) for exactly what the
  port changed (the image stamp, two obsolete 1.3.1 start-up patches dropped,
  a MinGW-safe profile read — nothing else).
- 34 memory patches + 2 hooks, all byte-verified against the game image by the
  included test harness (`tests/`, also runs the layout sweep).
- Config in `d2rloader/config/legacy169.toml`: `enabled`, `reset_screen`,
  `aspect` (`"auto"` or e.g. `"16:10"` / `"1600x1000"`).

Press **G** in game (or pick the legacy graphics in Options) and choose
800x600 or 640x480 to see it.

## Stepped Zoom (`stepped-zoom`)

Vanilla D2R zooms in one step (100% ↔ 225%). This mod turns the zoom key into a
cycle:

```
100% -> 125% (intermediate) -> 225% (vanilla zoom-in) -> 75% (zoom_out, only
when zoom_out is set) -> 100% -> ...
```

with the game's own 0.5 s easing between levels.

- The intermediate level is `step` (default `1.25` = 125%) in
  `d2rloader/config/stepped-zoom.toml`; `zoom_in`, `zoom_out`, `duration`,
  `wheel_factor` and `wheel_min` are also configurable. A `step` outside
  (100%, `zoom_in`) is skipped, leaving a plain toggle; `zoom_out = 0` removes
  the zoomed-out level and `wheel_factor = 0` disables mouse wheel zoom.
- Mouse wheel zoom (on by default): while a game session is active and the
  game window is in the foreground, each wheel notch multiplies the zoom by
  `wheel_factor` (a down notch divides), clamped to `[wheel_min, zoom_in]`,
  and the wheel event is consumed so the game never sees it.
- The action appears in **Options -> Controls** as *VTSTech -> Stepped Zoom*
  (default **F**); its press is consumed, so the vanilla binding on the same
  key does not double-fire. Rebind either side in the Controls menu.
- Zoom resets to 100% on a new game session, like vanilla; the menu cameras
  (character select and friends) are untouched — the hook overrides only the
  gameplay per-frame zoom call, matched by return address and session state.
- In-game console: `steppedzoom` prints the current level and the next step.
- One inline hook on the zoom choke point (`D2R.exe+0xED6FE0`); fully static
  DLL (imports only system DLLs: kernel32, msvcrt, user32).

## Install (both mods)

1. Install [D2RLoader](https://d2rloader.net) 1.4.0 or 1.4.1 and start the game
   through it once.
2. Copy the mod DLL into `<game>\d2rloader\plugins\` (all mods, and plain D2R)
   or `<game>\mods\<mod>\d2rloader\plugins\` (one mod):
   - `legacy169/` builds `legacy169.dll`
   - `stepped-zoom/` builds `libstepped-zoom.dll`
3. Start the game. The first run creates each mod's config under
   `<game>\d2rloader\config\` from embedded defaults; edits apply at the next
   game start.

No VC++ runtime or mingw runtime files are needed next to the DLLs — both are
linked fully static (imports: kernel32, msvcrt, user32).

## Building

Requires CMake + Ninja and the mingw-w64 x86_64 toolchain (GCC 13+), plus the
[D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK). Both mods resolve
the SDK the same way: clone it to `external/PluginSDK` inside the mod folder, or
point at an existing checkout (`-DD2RLOADER_SDK=` for stepped-zoom,
`-DLEGACY169_PLUGINSDK_DIR=` for legacy169).

```sh
git clone https://github.com/D2RLoader/PluginSDK <mod>/external/PluginSDK
cmake -S <mod> -B <mod>/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=<mod>/mingw-x64.cmake \
      -DCMAKE_SHARED_LINKER_FLAGS="-static"
cmake --build <mod>/build
```

`-static` is required — a DLL that imports the mingw runtime DLLs is refused by
Windows with error 126. On a Windows host with the toolchain on PATH, drop the
toolchain file argument; legacy169 also ships `tools/build.ps1` (MSVC).

`legacy169`'s tests additionally byte-verify every patch and hook against a
game image dump (file offset == RVA):

```sh
cmake --build <mod>/build            # builds build/tests/legacy169_tests
LEGACY169_IMAGE=<dump>.bin <mod>/build/tests/legacy169_tests
```

## Repo layout

```
D2R-Mods/
├── legacy169/      # Legacy 16:9 — upstream source + 1.4.x port (Nugwa628, MIT)
└── stepped-zoom/   # Stepped Zoom — original plugin (VTSTech)
```

Each mod folder is self-contained: source, default config, build files,
toolchain file, docs and tests.

## Credits & license

- **Legacy 16:9** is Nugwa628's mod (MIT, license preserved in
  [`legacy169/LICENSE`](legacy169/LICENSE)); the 1.4.x port is documented in its
  README.
- **Stepped Zoom** is original work (MIT, like the rest of this repo).
- Reverse-engineering references: the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK)
  and SDK wiki, and [D2R-3D](https://github.com/emmericp/D2R-3D) for camera-struct notes.