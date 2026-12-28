# VTSTech D2R-Mods

A collection of Diablo II: Resurrected mods I've written for
[D2RLoader](https://d2rloader.net). Each mod lives in its own folder with full
source, build files and tests. Most are offline / single-player; these are DLL
plugins that patch the game in memory, and each validates the bytes it touches —
on any mismatch (for example a future game patch) it loads, logs why, and leaves
the game untouched. The Auction House is the exception: it is a 'Global
Singleplayer' auction house and requires the Internet (it talks to a
Pi-hosted AH server).

Built and verified in game against **D2RLoader 1.4.2**
(game image stamp `0x69a774a9`; the byte windows are verified against the
1.4.2 image).

| Mod | Folder | In game |
| --- | --- | --- |
| **Legacy 16:9** (`legacy169`) | [`legacy169/`](legacy169/) | Classic (legacy) graphics fill a widescreen window: 800x600 shows as 1066x600, 640x480 as 853x480 |
| **Stepped Zoom** (`stepped-zoom`) | [`stepped-zoom/`](stepped-zoom/) | The camera zoom key (**F**) cycles 100% → 125% → 225% → 75% (when `zoom_out` is set) → 100%, with mouse wheel zoom |
| **Palette 37** (`palette37`) | [`palette37/`](palette37/) | The "30 vs 37 palettes" fix: rolled champion/unique tints span the full window (retail discards ~27% of rolls), and the 8 never-rendered HD tints are filled in memory |
| **Items Toggle** (`items-toggle`) | [`items-toggle/`](items-toggle/) | The keyboard ground-items toggle (Alt) works in controller input mode too — vanilla ignores it the moment any controller input is detected |
| **Better Sort** (`better-sort`) | [`better-sort/`](better-sort/) | Sorts gems by type then quality, runes by rune number, everything else by type and level — on every shared stash tab, the personal stash and the inventory, with a rebindable keyboard/mouse/controller trigger (vanilla sort is controller-hold-only) |
| **Auction House** (`auction-house`) | [`auction-house/`](auction-house/) | The F8 market panel (live market, 12-row window, split multi-currency rows, drag-and-drop escrow grid) plus chat commands; needs the Pi-hosted AH server (HTTP) |
| **Automap Alvl** (`automap-alvl`) | [`automap-alvl/`](automap-alvl/) | Shows the zone's aLvl for the current difficulty next to the Automap's top-right info (e.g. `Cold Plains (2)` on Normal, `Cold Plains (36)` on Nightmare; zones without an aLvl show no number); registers a string file (no game code patched) |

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
- 36 memory patches + 2 hooks, all byte-verified against the game image by the
  included test harness (`tests/`, also runs the layout sweep). The tile cull
  rect of `SetViewRectangleSize` is kept at its extended form (x0 - 45,
  y0 - 30, x1 + 30) in every state: the getter value at 0x253f5f8 is set to
  1, and the `je` at 0xf3c4f is nop-ed, so a zoom below the vanilla floor
  (another plugin's zoom_out / wheel zoom) does not leave black wedges along
  the edges of the widened picture.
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

## Palette 37 (`palette37`)

A port of the D2VP-QoL R168 fix for the original retail "30 vs 37 palettes"
bug. Retail rolls a random monster tint with `nSeedLow % 30 + 9` (spanning
9..38) while the global RandTransforms table serves rows 8..37, and the
create-time clamp `>= 30 -> 2` also discarded rows 30..37 — 8 of 30 roll
outcomes (~27%) collapsed into "untinted", and the roll's top value pointed
one row past the table.

- The fix shifts the roll down one (`+ 8`, domain 8..37) and widens the
  clamp to `>= 38 -> 2` as a pure safety net — every roll now lands on a
  live table row. Explicit `Utrans` tints 30..37 become usable too (the
  community-documented retail behavior "Utrans >= 30 defaults to 2" is
  deliberately overridden).
- Two byte patches (`D2R.exe+0xF921A` roll immediate 9→8,
  `D2R.exe+0x99447` clamp immediate 0x1e→0x26), byte-validated and passive
  on mismatch. The draw-time window guard and the TransLvl path are
  untouched, and the same stored index feeds both draw paths — classic
  sprites and HD (the Prism translation layer maps it with the same
  `(idx-8)` row math) — so one patch set covers both.
- **HD tint fill** (`hd_fill`, on by default): the shipped HD
  `randtransforms.json` rows 22..29 are identity — Blizzard never filled
  them because the retail clamp made those indices unreachable, while the
  classic `RandTransforms.dat` rows are fully loaded. The plugin writes
  fitted tint rows into the renderer's table at runtime: a poll thread
  watches the renderer context, fills while row 22 still reads as the
  vanilla identity sentinel, self-heals after a renderer reinit, and never
  touches a modded `randtransforms.json`. The 8 values are fitted from the
  game's own classic data (the 30 classic tints form one continuous hue
  cycle; rows 30..37 continue it through blue-violet, purple and soft
  rose/magenta) — approximations by design, worst case is cosmetic; the
  constants sit at the top of `src/palette37.cpp` for tuning.
- Config in `d2rloader/config/palette37.toml`: `enabled`, `hd_fill`.
- In-game console: `palette37` reports the patch state and the fill state
  (renderer context seen, fill count).
- Fully static DLL (imports only system DLLs: kernel32, msvcrt).

## Items Toggle (`items-toggle`)

Vanilla D2R runs two parallel ground-items panels and hard-switches to a
console-style one the moment any controller input is detected. That panel has
no working show-items binding on PC (the console L1 mapping never reaches it)
and never consults the keyboard state — so Alt stops working and a
toggle made before touching the controller is silently ignored.

- The plugin makes the keyboard show-items subsystem (the one that implements
  your Alt hold/toggle setting, label collection, de-overlap and sorting) run
  in both input modes. The controller-mode latch still drives everything else
  (UI layout, virtual cursor) — only the dead items panel branch is bypassed.
- One byte patch (`D2R.exe+0x14FE111`, branch `je`→`jmp`), validated against
  a 40-byte window unique in the game image; passive on mismatch.
- Config in `d2rloader/config/items-toggle.toml`: `enabled`.
- In-game console: `items-toggle` prints the patch state.

## Better Sort (`better-sort`)

Sorts your containers the way the vanilla sort never does: **gems grouped
by gem type, quality ascending within each type (chipped → flawless →
perfect); runes by rune number (El → Zod); everything else by item level
(ascending), then base item type, then a stable tiebreak** — on all nine shared
stash tabs, the personal stash and the player inventory. Set
`inverse_sort = true` in `d2rloader/config/better-sort.toml` to reverse
the natural order of every domain key (gems perfect → chipped, runes
Zod → El, other items highest ilvl first). In the player inventory the
utility items are pinned to the left-most cells: the Horadric Cube
(2x2) at (0,0), the Tome of Identify and the Tome of Town Portal (1x2
each) side by side in the row underneath it.

- It does **not** patch the game's AutoSort pipeline: that pipeline was
  field-proven unsafe or ineffective for any foreign layout. Instead each
  item moves individually with the game's own validated drag commands
  (the shared-stash move command, and the game's inventory-grid command
  for the personal stash and inventory). A complete move plan is built
  first — every destination verified free, swap cycles broken through
  reserved scratch cells — and if any step cannot be planned, **nothing
  is sent** and the game's own sort runs instead. A refused move leaves
  that item where it was; nothing in the design can destroy an item.
- Pressing the trigger on an already-sorted container sends **zero** moves
  (idempotent). Field-verified in game on every container class, 1.4.2.
- The action appears in **Options -> Controls** as *VTSTech -> Better
  Sort*: primary/secondary keyboard+mouse bindings plus a controller
  binding (vanilla sort is controller-hold-only); saved bindings survive
  plugin updates.
- Config in `d2rloader/config/better-sort.toml`: `enabled`, binds,
  `context`, `verbose` (one log line per applied move), `inverse_sort`.
- In-game console: `better-sort` status; `better-sort sort` sorts the
  focused container now; `better-sort dump` captures the last vanilla
  sort layout plus the live item list; `better-sort probe2` and
  `better-sort learn` are the development probes (move-command semantics
  and a raw-traffic observer, off by default).
- Telemetry hooks on the AutoSort planner and wrapper (`D2R.exe+0x15E790`
  / `0x160B00`) observe the game's own sort; the byte windows are
  validated at load, and on a mismatch the plugin leaves the game
  untouched. Fully static DLL (imports only system DLLs: kernel32,
  msvcrt).

## Auction House (`auction-house`)

A 'Global Singleplayer' auction house: an in-game F8 market panel plus chat
commands, backed by a Pi-hosted server (Python 3 stdlib only, SQLite) and a
D2RLoader plugin (version 0.1.0 for the first public release).

- Item fidelity: listings store snapshots (base code, quality, affix IDs,
  sockets, seeds, ...); the server recreates items deterministically and
  claim/payout delivery commits as one atomic `executeTransaction`.
  Socketed contents (runewords, jewels in gear) cannot be expressed in a
  snapshot and are refused at listing time (v1 limitation).
- The F8 panel shows the live market (12-row window, Next/Prev pagination),
  one row per price entry (multi-currency prices never collapse to a single
  line), and a drag-and-drop escrow grid to place items for a listing. The
  escrow slot and direct from/to inventory destroy/create flows are the
  intended ways to use the plugin; the cursor-hold listing path is staged
  for removal.
- Chat commands: `/ah` status, `/ah sync`, `/ah help`,
  `/ah register <name>`, `/ah list <amount> <unit>` (cursor-hold path,
  staged for removal), `/ah claim [id]`, `/ah defer [id]`,
  `/ah payout [id]`, `/ah cancel <id>`, `/ah panel`, `/ah buy <id>`,
  `/ah log`.
- Full details: [auction-house/README.md](auction-house/README.md),
  [PROTOCOL.md](auction-house/PROTOCOL.md).

## Automap Alvl (`automap-alvl`)

Shows the zone's aLvl for the current difficulty next to the level name
in the Automap's top-right info, e.g. `Cold Plains (2)` on Normal,
`Cold Plains (36)` on Nightmare; zones without an aLvl (towns,
Forgotten Tower, Harem Level 1) show no number. The difficulty is read
from the Unit service's session info (Normal/Nightmare/Hell). It
reimplements the old `d2rl-area-level-display` plugin, which was written
for D2RLoader 1.3.1 and does not load under 1.4.2.

- The info text is built by the game from the level's name in its string
  table (`levels.json`), so the plugin changes the game text instead: it
  registers a string file (PluginSDK `LOCALIZATION.md`, "Replace
  existing text") whose records carry a level name key and the game's own
  name plus ` (<aLvl>)` (the aLvl of the zone for the current
  difficulty; the Levels.txt row id is not the aLvl). The game
  itself then writes the line in its own font and place.
- The five stock towns stay plain; the `waypoint_panel` setting selects
  whether every level name outside the towns carries its level.
- No game code is patched or hooked. Config in
  `d2rloader/config/vtstech-automap-alvl.toml`: `enabled`,
  `waypoint_panel`, `debug`, `poll_ms`.
- In-game console: `arealevel` writes its reports to the plugin log file.
- Needs D2RLoader 1.4.2 (PluginSDK 0.6.0).

## Install (all mods)

1. Install [D2RLoader](https://d2rloader.net) 1.4.2 and start the game
   through it once.
2. Copy the mod DLL into `<game>\d2rloader\plugins\` (all mods, and plain D2R)
   or `<game>\mods\<mod>\d2rloader\plugins\` (one mod):
   - `legacy169/` builds `vtstech-legacy169.dll`
   - `stepped-zoom/` builds `vtstech-stepped-zoom.dll`
   - `palette37/` builds `vtstech-palette37.dll`
   - `items-toggle/` builds `vtstech-items-toggle.dll`
   - `better-sort/` builds `vtstech-better-sort.dll`
   - `auction-house/` builds `vtstech-auction-house.dll`
   - `automap-alvl/` builds `vtstech-automap-alvl.dll`
3. Start the game. The first run creates each mod's config under
   `<game>\d2rloader\config\` from embedded defaults; edits apply at the next
   game start.

No VC++ runtime or mingw runtime files are needed next to the DLLs — all are
linked fully static (imports: kernel32, msvcrt, user32 where needed;
winhttp for the auction-house).

## Building

Requires CMake + Ninja and the mingw-w64 x86_64 toolchain (GCC 13+), plus the
[D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK). All mods resolve
the SDK the same way: clone it to `external/PluginSDK` inside the mod folder, or
point at an existing checkout (`-DD2RLOADER_SDK=` for stepped-zoom,
palette37, items-toggle, automap-alvl and auction-house, `-DLEGACY169_PLUGINSDK_DIR=`
for legacy169).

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
├── stepped-zoom/   # Stepped Zoom — original plugin (VTSTech)
├── palette37/      # Palette 37 — D2VP-QoL R168 port + HD tint fill (VTSTech)
├── items-toggle/   # Items Toggle — keyboard ground-items in controller mode (VTSTech)
├── better-sort/    # Better Sort — domain-aware inventory/stash sort (VTSTech)
├── auction-house/  # Auction House — 'Global Singleplayer' auction house (VTSTech)
└── automap-alvl/   # Automap Alvl — zone aLvl (current difficulty) next to the Automap info (VTSTech)
```

Each mod folder is self-contained: source, default config, build files,
toolchain file, docs and tests.

## Credits & license

- **Legacy 16:9** is Nugwa628's mod (MIT, license preserved in
  [`legacy169/LICENSE`](legacy169/LICENSE)); the 1.4.x port is documented in its
  README.
- **Stepped Zoom**, **Palette 37**, **Items Toggle**, **Better Sort**,
  **Automap Alvl** and **Auction House** are original work (MIT, like the
  rest of this repo). Palette 37 ports the
  D2VP-QoL R168 fix; its HD tint values are fitted from the game's own classic
  `RandTransforms.dat`. The Auction House also ships the Pi-hosted AH server
  (see [auction-house/README.md](auction-house/README.md)).
- Reverse-engineering references: the [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK)
  and SDK wiki, [D2R-3D](https://github.com/emmericp/D2R-3D) for camera-struct
  notes, and the [D2R Data Guide](https://locbones.github.io/D2R_DataGuide) for
  the community-documented clamp behavior (`Utrans >= 30` defaults to 2).