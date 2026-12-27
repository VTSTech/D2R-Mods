# AutoMap Area Name aLvl addition - plan

Status: **released as 0.1.1 (2026-12-27)**. Target: `vtstech-automap-alvl`
(D2R 3.4.0 / D2RLoader 1.4.2-beta / PluginSDK 0.6.0). The versions in the
history below are the development builds (0.1.2 to 0.1.7); the public
release 0.1.1 is the last of them. The plugin reimplements the behavior of
the old `d2rl-area-level-display` (written for D2RLoader 1.3.1): the AutoMap
top-right info's area name value also shows the current area's aLvl
for its difficulty, as `Pit Level 1 (7)` on Normal. Towns show no
number. It uses the PluginSDK
only: no game code is patched or hooked.

In-game so far:

- **0.1.2**: the plugin loads, finds `HUDWarnings/InfoText`, reads it (982
  reads, 0 failures), and reports the town. The area name was not resolved
  (no write); the tree dump got `Unsupported`.
- **0.1.3**: showed what the game writes into `InfoText` and why the name
  lookup failed: the Levels row has no readable name column, and the table
  linker does not resolve display names. The HUD level name showed
  `Entering The Cold Plains`.
- **0.1.4**: resolves the name (`the area name is 'Cold Plains' (level 3,
  from the stock level table and the game text)`) and writes
  (`Automap info line 1 now shows 'Cold Plains (3)'`). But the write does
  not stay: 255 writes for 256 reads outside town, and no read ever saw the
  level. The info text is built anew after the client update.
- **0.1.5**: a second pass in the overlay frame listener (UI thread, after
  the game UI code). The text box takes every write (351 of 351 read-backs),
  and still every frame pass reads the bare name: the game builds and draws
  the info text between the client update pass and the frame pass. Nothing
  on screen. Rewriting the text box is closed.
- **0.1.6**: the plugin registers a string file that replaces the game text
  of the level name keys. `the Automap info line 1 shows 'Cold Plains (3)':
  the game takes the name from the string file`, and the user sees it on the
  Automap. The waypoint panel shows the numbers too (the same name keys).
- **0.1.7**: the `waypoint_panel` setting. Off (default): the file carries
  the name of the current area only and is registered again on every area
  change. On: every stock level name (0.1.6). VTSTech confirmed the default
  mode in game ("works").
- **0.1.0**: the public release, the development build 0.1.7 with the
  version reset.

## 1. Requirements

- The AutoMap top-right info text has no labels: just values, one per line
  (the clock, the current area name, the game type, and the lines
  D2RLoader adds). The area name value is the one the old mod modified.
- For areas outside towns the value is `<area name> (<aLvl>)`, using the
  old mod's format `"%s (%d)"`. The number is the zone's aLvl for the
  current difficulty (Normal, Nightmare or Hell). Towns and zones
  without an aLvl show no number.
- The `arealevel` console command reports the current area's aLvl
  (for the current difficulty).
- Reports go to the plugin **log file** (the developer console cannot be
  copied from); console commands only trigger them.
- The plugin works under D2RLoader 1.4.2 using only the PluginSDK.
- (development build 0.1.7, VTSTech) the waypoint panel should not show the
  numbers by default; a toml setting turns that on.

## 2. Verified facts

### 2.1 The top-right info is a layout widget that the game builds and draws

The game layout data (not the binary) names it.
`d2r_data/data/global/ui/layouts/hudwarningshd.json`:

- `HUDWarningsPanel` named **`HUDWarnings`**, anchored to the top right.
  Its fields are the line switches of the info: `showAutomapGameName`,
  `showAutomapGamePassword`, `showAutomapAreaName`, `showAutomatDesecratedLevel`,
  `showAutomapGameVersion`, `showAutomapGameDifficulty`,
  `showAutomapGameIPAddress`, `showAutomapGameTypeExpansion`.
- Children: `BatteryInfoTextWrapper` > `BatteryInfoText`, `InfoTextWrapper`
  > **`InfoText`** (a `TextBoxWidget`, `newlineHandling: standard`: the
  multi-line block, `$MediumFontSize`, `$FontColorGoldYellow`, right
  aligned), `TerrorZoneInfoTextWrapper` > `TerrorZoneInfoText`, two
  `QuantityWarningWrapper`s, `DurabilityWarning`.

In game: `findPanel("HUDWarnings")` and `findWidget(.., "InfoText")`
resolve, and `getText` works. With the Automap closed `InfoText` holds the
clock only (`07:45 AM`); with the Automap open:

```
07:45 AM
Cold Plains
Expansion
D2RLoader
```

Line 1 is the plain area name (no color codes), line 2 the game type, and
the last line is D2RLoader's own.

**The order in a frame (0.1.4 and 0.1.5 in game):** the client update
callback runs first; a `setText` there takes (the read-back and the next
client update return the new text), but the frame listener, which D2RLoader
calls after the game UI code, always reads the bare name again. So the game
builds the info text anew and draws it between the two. A plugin cannot get
a changed text into that text box.

One limit of the Widget service on this panel: the visit of the children
with `forEachChildWidget` returns `Unsupported` (two children are named
`QuantityWarningWrapper`). `findWidget` by name is not affected, so the
reports look the widgets up by their layout names.

### 2.2 aLvl semantics (data)

- `d2r_data/data/global/excel/levels.txt` columns: `Name`, `*StringName`,
  `Id`. 137 stock rows with ids 1 to 137 (139 rows in the file).
- The wanted number is the zone's aLvl, not the Levels row id: the d2r.org
  area table (https://d2r.org/data/areas?view=table) gives each zone three
  aLvls, one per difficulty (for example `Outer Cloister`: 9 on Normal,
  40 on Nightmare, 70 on Hell). The plugin maps every stock row id to its
  zone's aLvls (0 where a zone has none, for example the Forgotten Tower
  and Harem Level 1) and shows the aLvl of the current difficulty, read
  from the Unit service's session info (0 (Normal), 1 (Nightmare),
  2 (Hell)).

### 2.3 The area name is game text, and the plugin can replace it

- The compiled Levels row has no name that the PluginSDK can read: in game
  `getColumnInfo(Levels, "*StringName")` and `"StringName"` are `NotFound`;
  the row (396 bytes) describes only `Name` (a link, offset 0) and `Id`
  (offset 4). The native table linker (`findRowByName`) does not resolve a
  display name either.
- Level names are game text: `data/local/lng/strings/levels.json` holds one
  record per key (`Key`, `enUS`, `deDE`, ... 13 languages; 422 records), and
  the key is the `*StringName` column of `levels.txt` for 118 levels. For 19
  renamed levels the column holds the display text while the key is the
  legacy name (id 108 `The Chaos Sanctuary` -> key `Chaos Sanctum`; id 84
  `Arachnid Lair` -> `Spider Cave`; id 39 -> key `Moo Moo Farm`).
  `getStringByKey("d2r:" + key)` returns the name.
- **Name keys that several levels share** (from `levels.txt`): `Tal Rasha's
  Tomb` (7 levels, ids 66 to 72), `Tristram` (38, 136), `Sewers Level 1`
  (47, 92), `Sewers Level 2` (48, 93). One key has one text, so these levels
  cannot each show their own level unless the file of the moment carries
  that one key.
- **PluginSDK `LOCALIZATION.md`, "Replace existing text"**: a plugin can
  put the full target key in its own string file, for example
  `{ "Key": "d2r:strCancel", "enUS": "Go back" }`; the target must exist and
  only the supplied languages change. The file is registered with
  `ResourceService::registerResource` under
  `data/local/lng/strings/d2rloader/<plugin-id>/<file>.json`. D2RLoader
  refreshes the string tables when the file is registered or removed.
  `registerJsonEntries` cannot do this (existing values stay in place).
- **In game (0.1.6):** the Automap shows `Cold Plains (3)`, and so does the
  waypoint panel: the game uses the same name keys there. The waypoint
  entries are buttons cloned from layout templates
  (`waypointspanelexpansionhd.json`), not text boxes a plugin could rewrite.

### 2.4 The town rule

`UnitInfo.levelId` is `0` only when the unit **has no room**, not in towns.
The stock towns are Levels rows **1, 40, 75, 103, 109** (`PreventTownPortal`
= 1; confirmed in game: Rogue Encampment reports `level 1 (town)`), and
`UnitInfo::flags` has `UnitInTown`. The plugin treats an area as a town when
`UnitInTown` is set or the level is a stock town level.

### 2.5 SDK facilities used (PluginSDK 0.6.0)

- `ResourceService`: `registerResource` (the string file; Staged when
  registered during the load, Active at once later),
  `unregisterResource` (refreshes the string tables),
  `getRegistrationInfo` (`@thread any`, `@when any`). In game the service
  exists (0.1.6: `Resource service Success`).
- `LocalizationService`: `getStringByKey` with `d2r:<key>` (size 56,
  version 2), `getLanguage` (the language code, `enUS`;
  `Unavailable` while no catalog is published),
  `registerLanguageListener` (`@thread ui` or the client startup thread: at
  the plugin load it returns `WrongThread`, so the plugin registers it from
  the client updates).
- `ThreadService::registerClientUpdateCallback`: runs on the UI thread in
  every root update of the game UI (about 29 per second in game), also in the
  menus. At the load the string catalog was not published yet; the first
  client updates registered the file (0.1.6: 9 s after the load).
- `WidgetService`: `findPanel`, `findWidget`, `forEachChildWidget` (not on
  this panel), `getWidgetInfo`, `getWidgetState`, `getWidgetLayoutRect`,
  `getText`, `releaseHandle` (`@thread ui`): for the reports.
- `UnitService`: `getLocalPlayer` + `getUnitInfo` (`levelId`, `flags`,
  `bank`).
- `OverlayService::registerFrameListener` (0.1.5): UI thread, once per
  frame after the game prepares it; too late for the game UI (2.1). Not
  used since 0.1.6. The legacy `registerFrameCallback` runs on the render
  thread and may not touch widgets.
- `PluginApi::readConfigValue` and `registerConfigChangedListener` for the
  settings. Console commands run on the UI thread.

### 2.6 What the old plan assumed about the image (superseded)

- The "level-name function" to hook inline does not need to be found: the
  text is a layout widget, and its content is game text.
- The RTTI/debug name strings from the recon log are layout names:
  `TopRightCorner`, `TopLeftCorner`, `BottomLeftCorner`, `BottomRightCorner`
  are the four `ImageWidget`s of `screenspacecalibrationpanelhd.json` (a
  dead end); `AutoMapPanel`/`AutoMap` and `LevelNamePanel`/`HUDLevelNames`
  are layout types and names.

## 3. Open items (in-game check)

1. **Done.** `findPanel("HUDWarnings")` + `findWidget("InfoText")` resolve,
   and `getText` succeeds.
2. **Done.** The town rule.
3. **Done.** The content of `InfoText` (2.1).
4. **Done.** The Automap shows the level (0.1.6).
5. **Done (development build 0.1.7).** The default mode, the name of the
   current area only: the string file is registered again on every area
   change (one or two string table refreshes per change), and VTSTech
   confirmed it in game ("works"). The log gives the time of each
   registration and removal; no log of this mode was collected, so the
   refresh times are not on record. If a refresh during play misbehaves,
   `waypoint_panel = true` is the mode of 0.1.6 with one registration.
6. **Done.** The wanted number is the zone's aLvl for the current difficulty (2.2).
7. **Not possible with the SDK:** the numbers on the Automap and never
   anywhere else, because the waypoint panel reads the same game text. The
   default mode leaves one number in the waypoint panel, the current area,
   and only when the panel is opened outside town.

## 4. Implementation

`src/automap_alvl.cpp` (release 0.1.0, the development build 0.1.7):

- **The string file** (`data/local/lng/strings/d2rloader/vtstech-automap-alvl/automap-levels.json`):
  a JSON array of records `{ "Key": "d2r:<key>", "<language>": "<game text> (<aLvl>)" }`.
  The game text of each key is read with `getStringByKey` before the plugin
  changes it, so the names are the game's, in the player's language; a level
  already carrying the plugin's suffix (a new registration) is stripped
  first. Without the Localization service the names are English (`enUS`).
- **Two modes** (`vtstech-automap-alvl.waypoint_panel`):
  - off (default): the file carries the record of the current area only,
    for every stock level outside the towns (shared names included). It is
    registered again on every area change: the client update callback
    tracks the area (also while the display is off) and re-registers before
    the game builds the info text of that frame. In a town, in a level of a
    mod, and outside a game the file is removed.
  - on: the file carries every stock level outside the towns whose key is
    used by one level (119 records), registered once (at the load, or from
    the client updates once the string catalog is published).
- **Registration:** `registerResource` after `unregisterResource` of the
  previous file (the same path cannot be registered twice). The time of
  each call goes to the log.
- **Text language:** a change re-registers the file in the new language
  (`registerLanguageListener`, registered from the client updates because
  the load runs on another thread).
- **Reports:** the client update callback reads `InfoText` and reports
  whether the area line shows the level (counters: with the area level,
  bare name, another number, without an area line, unresolved, in town).
  No write to any widget.
- **Settings:** `vtstech-automap-alvl.enabled`, `.waypoint_panel`, `.debug`,
  `.poll_ms` (missing keys keep the defaults; a config change applies at
  once and re-registers the file). `arealevel on|off` registers or removes
  the file.
- **Services:** Widget, Thread and Unit are required; Resource,
  Localization and DataTable are optional (without Resource the level names
  are the game's; without Localization the names are English; DataTable is
  for the reports).

The pure text logic (color codes, the clock line, line search, the suffix
and its removal, JSON strings, the string file, the stock table) is
extracted from the source and tested natively.

## 5. Verification

- Build: `cmake -S . -B build -DD2RLOADER_SDK=/home/vtstech/workspace/d2r/PluginSDK -DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake && cmake --build build`.
  Done: the DLL imports only KERNEL32.dll and msvcrt.dll, exports the three
  entry points, and builds without warnings under `-Wall -Wextra -Wpedantic
  -Wshadow -Wconversion`.
- Logic tests (native, also under the address and UB sanitizers; the harness
  counts its checks): 530 checks, among them the reading of the info texts
  of the in-game logs, the 119 overridable levels of the all-names mode, and
  the string file format. The English string file of the all-names mode was
  parsed with Python and compared with `levels.json` and `levels.txt` of the
  workspace: every key exists in the game, every text is the game's name
  plus ` (<aLvl>)`.
- In-game: 0.1.6 works and the 0.1.7 default mode works (section "In-game
  so far"); released as 0.1.0.

## 6. Recon log (2026-12-27, image analysis - historical, superseded by 2.1)

Kept for reference. The image work did not find a function to hook, and it
is not needed: the info is a layout widget, and its content is game text.

Commands run (dump: `/home/vtstech/workspace/d2r/extract-1.4.2/D2R_game_1.4.2_image.bin`;
RVA == file offset):

- `findcalls.py <dump> 0x2efc10` (`DUNGEON_GetLevelIdFromRoom`): 280 direct call/jmp sites; several are thunks (0x2efc1c jmp, 0x2f070a/0x2f0764 calls).
- `findcalls.py <dump> 0x360fc0` (`DRLG_GetLevelId`): 7 sites (0x89206 call, 0x2efc1c jmp, 0x2f070a/0x2f0764 calls, 0x69ef90, 0x6a9044, 0x6a9682 calls).
- `findcalls.py <dump> 0x32c4a0` (`DATATBLS_GetLevelsTxtRecord`): 43 direct call/jmp sites.
- `scanrip.py <dump> 0x1fd7f58` (RTTI name string "TopRightCorner"): 2 rip-relative ref sites (0x14bff4a, 0x1fd7e13).
- String scans: "TopRightCorner", "TopLeftCorner", "BottomLeftCorner", "BottomRightCorner", "AutoMapPanel", "LevelNamePanel", "HUDLevelNames" each occur once; source path strings `D2Client\src\UI\automap.cpp`, `D2Client\src\UI\Widgets\AutoMapPanel.cpp`, `D2Client\src\UI\Widgets\LevelNamePanel.cpp` are present.
- Area-name strings (area-group names such as `Act 1 - Rogue Encampment`, the `Name` column of Levels.txt) are in the image string table; level names are not: they are game text.

No function was identified as the top-right info renderer or a
"level-name function".

Validation (`validate_rvas.py <dump>`): of the known RVAs, 1164 look like
real code and 90 are data/padding/witness addresses. `attribute_call_sites.py`
attributed only a few of the `DATATBLS_GetLevelsTxtRecord` call sites to
known functions.
