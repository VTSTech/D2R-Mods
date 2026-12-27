# AutoMap Area Name aLvl addition - plan

Status: **implemented, in-game check in progress (2026-12-27)**. Target:
`vtstech-automap-alvl` 0.1.5 (D2R 3.4.0 / D2RLoader 1.4.2-beta / PluginSDK
0.6.0). The plugin reimplements the behavior of the old
`d2rl-area-level-display` (written for D2RLoader 1.3.1): the AutoMap
top-right info's area name value also shows the current area's level id
(`aLvl`), as `Pit Level 1 (12)`. Towns show no number. It uses the PluginSDK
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
  level (`with the area level 0`). The info text is built anew after the
  client update.
- **0.1.5**: a second pass per frame in the overlay frame listener (UI
  thread, after the game UI code). Open: whether the level is on screen
  (section 3), and which number is wanted.

## 1. Requirements

- The AutoMap top-right info text has no labels: just values, one per
  line (the clock, the current area name, the game type, and the lines
  D2RLoader adds). The area name value is the one the old mod modified.
- For areas outside towns the value is `<area name> (<aLvl>)`, using the
  old mod's format `"%s (%d)"`. Towns show no number.
- The `arealevel` console command reports the current area's level id.
- Reports go to the plugin **log file** (the developer console cannot be
  copied from); console commands only trigger them.
- The plugin works under D2RLoader 1.4.2 using only the PluginSDK.

## 2. Verified facts

### 2.1 The top-right info is a layout widget

The game layout data (not the binary) names it. `d2r_data/data/global/ui/
layouts/hudwarningshd.json`:

- `HUDWarningsPanel` named **`HUDWarnings`**, anchored to the top right.
  Its fields are the line switches of the info: `showAutomapGameName`,
  `showAutomapGamePassword`, `showAutomapAreaName`, `showAutomatDesecratedLevel`,
  `showAutomapGameVersion`, `showAutomapGameDifficulty`,
  `showAutomapGameIPAddress`, `showAutomapGameTypeExpansion`.
- Children: `BatteryInfoTextWrapper` > `BatteryInfoText`, `InfoTextWrapper`
  > **`InfoText`** (a `TextBoxWidget`, `newlineHandling: standard`: the
  multi-line block), `TerrorZoneInfoTextWrapper` > `TerrorZoneInfoText`,
  two `QuantityWarningWrapper`s, `DurabilityWarning`.

In game: `findPanel("HUDWarnings")` and `findWidget(.., "InfoText")`
resolve, and `getText` works. With the Automap closed `InfoText` holds the
clock only (`07:45 AM`); with the Automap open (in game, D2R 3.4.0):

```
07:45 AM
Cold Plains
Expansion
D2RLoader
```

Line 1 is the plain area name (no color codes), line 2 the game type, and
the last line is D2RLoader's own. The game rewrites the text box when the
area changes, and also after the plugin's client update pass (0.1.4): the
plugin wrote `Cold Plains (3)` in 255 of 256 client updates outside town,
and the next update, 14 ms later, always read `Cold Plains` again.

One limit of the Widget service on this panel: the visit of the children
with `forEachChildWidget` returns `Unsupported` (the panel has two children
named `QuantityWarningWrapper`, and a visit needs a path that identifies one
child). `findWidget` by name is not affected, so the reports look the
widgets up by their layout names.

`HUDLevelNames` (`LevelNamePanel`, children `NameText` and `DesecratedText`)
is the large centered name shown for 2.5 s when entering an area. Its text
stays after the panel hides (for example `Entering The Cold Plains`), about
2 s after the area change.

### 2.2 aLvl semantics (data)

- `d2r_data/data/global/excel/levels.txt` columns: `Name`, `*StringName`,
  `Id`. 137 rows with ids 1 to 137. The plugin shows the **Levels row id**
  (`aLvl = UnitInfo.levelId`).
- Open point: the old mod's comment pairs `Underground Passage Level 1`
  with `(12)`, which is the id of Pit Level 1. With the row id, Underground
  Passage Level 1 shows `(10)`. Confirm that the row id is the wanted
  number (it is not the monster "area level" of Hell, e.g. 85 for the Pit).

### 2.3 The area name (from the in-game logs)

- The compiled Levels row has no name that the PluginSDK can read: in game
  `getColumnInfo(Levels, "*StringName")` and `"StringName"` are `NotFound`;
  the row (396 bytes) describes only `Name` (a link, offset 0) and `Id`
  (offset 4). The native table linker (`findRowByName`) does not resolve a
  display name either.
- Level names are game text: `data/local/lng/strings/levels.json` holds one
  record per level (`Key`, `enUS`, ...), and the key is the `*StringName`
  column of `levels.txt` for 118 levels. For 19 renamed levels the column
  holds the display text while the key is the legacy name (id 108
  `The Chaos Sanctuary` -> key `Chaos Sanctum`; id 84 `Arachnid Lair` ->
  `Spider Cave`; id 39 -> key `Moo Moo Farm`). `getStringByKey("d2r:" +
  key)` returns the name (confirmed in game for `d2r:Cold Plains`).
- So the plugin embeds the stock table (level id, key, English text) and
  resolves the name through the game text. That is exact for the stock
  levels in every language. The key differs from the text in general
  (`Moo Moo Farm` -> `The Secret Cow Level`), so the plugin never matches
  info lines on the key.
- The HUD level name is a separate game string per level
  (`EnteringTheColdPlains` -> `Entering The Cold Plains`), not a composed
  text. For a level of a mod the plugin takes the longest info line that
  the HUD text contains (a leading `The ` of the name may be missing:
  `Entering Chaos Sanctuary` for The Chaos Sanctuary).

### 2.4 The town rule (corrected)

`UnitInfo.levelId` is `0` only when the unit **has no room**, not in towns.
The stock towns are Levels rows **1, 40, 75, 103, 109** (confirmed in game:
Rogue Encampment reports `level 1 (town)`), and `UnitInfo::flags` has
`UnitInTown`. The plugin treats an area as a town when `UnitInTown` is set
or the level is a stock town level.

### 2.5 SDK facilities used (PluginSDK 0.6.0)

- `WidgetService`: `findPanel`, `findWidget`, `forEachChildWidget` (not on
  this panel), `getWidgetInfo`, `getWidgetState`, `getWidgetLayoutRect`,
  `getText`, `setText`, `releaseHandle` (`@thread ui`). In game the service
  has size 384, version 1.
- `ThreadService::registerClientUpdateCallback`: runs on the UI thread in
  every root update of the game UI (about 29 per second in game), also in
  the menus.
- `OverlayService::registerFrameListener` (0.6.0): the frame listener runs on
  the UI thread too (`@thread ui`), "once per frame after the game prepares
  it", and D2RLoader documents that a listener "must not depend on a call
  before the game UI code". It may use the widgets. The legacy
  `registerFrameCallback` runs on the render thread and may not.
- `UnitService`: `getLocalPlayer` + `getUnitInfo` (`levelId`, `flags`,
  `bank`).
- `LocalizationService::getStringByKey` with `d2r:<key>` (size 56,
  version 2).
- `DataTableService`: reports only (`@thread owner`: the UI thread may call
  it).
- `PluginApi::readConfigValue` and `registerConfigChangedListener` for the
  settings. Console commands run on the UI thread, so they may use the
  widgets.

### 2.6 What the old plan assumed about the image (superseded)

- The "level-name function" to hook inline does not need to be found: the
  text is a widget.
- The RTTI/debug name strings from the recon log are layout names:
  `TopRightCorner`, `TopLeftCorner`, `BottomLeftCorner`, `BottomRightCorner`
  are the four `ImageWidget`s of `screenspacecalibrationpanelhd.json` (a
  dead end); `AutoMapPanel`/`AutoMap` and `LevelNamePanel`/`HUDLevelNames`
  are layout types and names.

## 3. Open items (in-game check)

The plugin logs what is needed for these without a command.

1. **Done.** `findPanel("HUDWarnings")` + `findWidget("InfoText")` resolve,
   and `getText` succeeds.
2. **Done.** The town rule.
3. **Done.** The content of `InfoText` (2.1).
4. **Done (0.1.4).** The area name: `the area name is 'Cold Plains' (level
   3, from the stock level table and the game text)`, then the write
   `Automap info line 1 now shows 'Cold Plains (3)'`.
5. **Open (0.1.5).** Is the level on screen? In 0.1.4 the client update pass
   wrote the level in every update and always read the bare name back, so
   the info text is built anew after that pass. 0.1.5 adds the frame pass
   and logs what tells the cases apart:
   - `the frame pass reads the area line as 'Cold Plains': the game built the
     info text anew after the client update pass` and a write in (nearly)
     every frame pass: the text is rebuilt between the two passes. The level
     is on screen when the game draws the info text after the frame pass.
     Counters: `frame pass ... writes` close to its `reads`.
   - `the frame pass reads the area line as 'Cold Plains (3)': the level the
     client update pass wrote is still there` and no write in the frame
     pass: nothing rebuilt the text between the two passes, so the rebuild
     happens before the client update pass. Then 0.1.4 already showed the
     level.
   - `wrote 'Cold Plains (3)', but reading the text box at once gave ...`:
     the text box did not take the text (`setText` is not effective on this
     widget); then another way of showing the level is needed (drawing it
     with the overlay).
   Whether the level is on screen is what the screen shows; the log cannot
   tell it.
6. **Open.** Is the row id the wanted number (2.2)?

## 4. Implementation

`src/automap_alvl.cpp` (plugin 0.1.5):

- **Two passes per frame** (UI thread) over the Automap info text box: read
  the area of the local player; read `InfoText`; find the line that is the
  area's name; write the text back with ` (<level>)` after the name. A line
  is the area line when its text without D2R color codes is the name, or
  the name plus `(digits)`. Towns get the suffix removed; a plain town name
  is left alone. A pass writes only when the line has to change, and reads
  the text back at once after a write.
- The **client update pass** runs in the client update callback; the
  **frame pass** in the overlay frame listener (`Phase::AfterGameUi`,
  `minIntervalMs` 0; it draws nothing), after the game UI code. The Overlay
  service is optional: without it only the client update pass runs.
- **Area name**, in this order:
  1. the embedded stock level table: level id -> key -> game text
     (`d2r:<key>`); the English text of the table when the game text is not
     available;
  2. for a level that is not in the table: the HUD level name
     (`HUDLevelNames/NameText`). The plugin takes the longest info line that
     the HUD text contains;
  3. the name column of the Levels row (`*StringName`, `StringName`), for a
     loader that has a descriptor for it.
  Towns need no name.
- **Widget lookup**: `findPanel("HUDWarnings")` then `findWidget(..,
  "InfoText")`; fallback: breadth-first search through the widget tree with
  `forEachChildWidget` (level by level: the visits must not nest). Stale
  handles are dropped and looked up again (at most once a second). The HUD
  level name is looked up the same way.
- **Reports go to the log**. Automatic: settings, services and log path at
  load; the area on every area change; the resolved name and its source;
  the info text as the game wrote it (per area, when its lines change,
  without the clock line); the applied line, with its pass; once per area
  and pass, whether the text box still shows what the other pass wrote. On
  request: `arealevel` (status and the counters of both passes),
  `arealevel debug` (full snapshot), `arealevel watch [ms]` (the changes of
  the info text, with the pass that saw each), `arealevel on|off`.
- **Settings**: `vtstech-automap-alvl.enabled`, `.debug`, `.poll_ms`
  (missing keys keep the defaults; a config change applies at once;
  `poll_ms` limits the client update pass only).
- **Services**: Widget, Thread and Unit are required; Localization,
  DataTable and Overlay are optional (English names, shorter reports, no
  frame pass without them).

The pure text logic (color codes, the clock line, line search, the HUD
match, add, replace and remove of the level, the stock table) is extracted
from the source and tested natively.

Phases of the earlier draft: Phase 1 (the `arealevel` command) and Phase 2
(the Automap line) are implemented through the Widget service instead of an
inline hook; Phase 3 (config, version, docs) is done. The release waits for
the in-game check.

## 5. Verification

- Build: `cmake -S . -B build -DD2RLOADER_SDK=/home/vtstech/workspace/d2r/PluginSDK -DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake && cmake --build build`.
  Done: the DLL imports only KERNEL32.dll and msvcrt.dll, exports the three
  entry points, and builds without warnings under `-Wall -Wextra -Wpedantic
  -Wshadow -Wconversion`.
- Logic tests (native, also under the address and UB sanitizers; the
  harness counts its checks): 405 checks, among them the pass of the plugin
  on the info text of the in-game log (`07:45 AM\nCold Plains\nExpansion\nD2RLoader`
  -> `Cold Plains (3)`).
- In-game: see section 3.

## 6. Recon log (2026-12-27, image analysis - historical, superseded by 2.1)

Kept for reference. The image work did not find a function to hook, and it
is not needed: the info is a layout widget.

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
