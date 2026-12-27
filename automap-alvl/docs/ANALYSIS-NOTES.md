# Automap area level display - analysis notes

Status: **resolved through the game layout data (2026-12-27)**. The plugin
project lives in the parent directory
(`/home/vtstech/workspace/d2r/automap-alvl`); the plan and the open in-game
checks are in `AREA-NAME-ALVL-PLAN.md`. This note records what is known
from the old `d2rl-area-level-display.dll` (strings only - the IL was not
decompiled) and how the Automap top-right text was found.

## Old plugin (from its strings)

- It is a .NET assembly (CLR header present), version 0.1.0,
  vendor "D2R Reimagined". It does not load under D2RLoader 1.4.2.
- Strings: "enabled", "disabled in config",
  "area-level-display: inactive (%s)",
  "area-level-display: active, difficulty %u, %llu Automap line(s) with an
  area level", "Area Level Display status", "arealevel",
  "area-level-display: could not register the arealevel console command",
  "area-level-display: requires D2R 3.3; the Automap is left unchanged",
  "area-level-display: native check at 0x%llX failed; the Automap is left
  unchanged", "area-level-display: could not hook the level-name function;
  the Automap is left unchanged", "area-level-display: Automap level names
  show the area level".
- Comment string: "Shows the area level next to the level name on the
  Automap. e.g. 'Underground Passage Level 1 (12)'. Towns show no number."
- Format string present: "%s (%d)".

So the mod hooks "the level-name function" in the game, and the Automap
level names then show the area level next to the level name. The console
command `arealevel` is registered. There is a config key `enabled`.

## Game data (found in the workspace)

- `d2r_data/data/global/excel/levels.txt` (Levels.txt rows). Example rows:

  `Act 1 - Cave 3<TAB>Underground Passage Level 1<TAB>10<TAB...`
  `Act 1 - Town<TAB>Rogue Encampment<TAB>1<TAB...`
  `Act 1 - Wilderness 1<TAB>Blood Moor<TAB>2<TAB...`

  Towns have no "Level N" suffix; dungeon levels have it.

## How the Automap top-right text was found

It is a layout widget; no image analysis is needed. The game's layout data
in the workspace, `d2r_data/data/global/ui/layouts/hudwarningshd.json`:

- `HUDWarningsPanel` named `HUDWarnings`, anchored to the top right, with
  the line switches `showAutomapGameName`, `showAutomapGamePassword`,
  `showAutomapAreaName`, `showAutomatDesecratedLevel`,
  `showAutomapGameVersion`, `showAutomapGameDifficulty`,
  `showAutomapGameIPAddress`, `showAutomapGameTypeExpansion`.
- The multi-line text is the `TextBoxWidget` **`InfoText`** below
  `InfoTextWrapper`. Its siblings are `BatteryInfoText` and
  `TerrorZoneInfoText`.

That matches the field observation (one value per line, more lines when the
Automap is open) and D2RLoader's own `show_game_*` settings. Rewriting this
text box from a plugin does not reach the screen: in game (0.1.4, 0.1.5) a
`setText` takes, but the game builds and draws the info text between the
client update callback and the overlay frame listener. Since 0.1.6 the
plugin changes the game text instead: it registers a string file
(PluginSDK `LOCALIZATION.md`, "Replace existing text") whose records give
the level name keys (`levels.json`, `d2r:Cold Plains`) the game's name plus
the area level, and the game builds `Cold Plains (3)` itself.

`HUDLevelNames` (`LevelNamePanel`, children `NameText`, `DesecratedText`) is
the large centered area name shown when entering an area, not this info.

The RTTI/debug name strings of the 1.4.2 image that looked relevant are
layout names: `TopRightCorner`, `TopLeftCorner`, `BottomLeftCorner` and
`BottomRightCorner` are `ImageWidget`s of `screenspacecalibrationpanelhd.json`.

## How the current area's level is obtained (SDK path)

The PluginSDK gives the level without any image work:

- `Units::getLocalPlayer` (`include/D2RLPlugin/units.h`) gives the local
  player unit handle; `getUnitInfo` turns it into a `UnitInfo`.
- `UnitInfo.levelId` is the Levels.txt row of the player's room, or 0 when
  the unit has no room. Towns are **not** 0: the stock towns are rows
  1, 40, 75, 103, 109, and `UnitInfo.flags` has `UnitInTown`.
- The area's display name: the compiled Levels row has no name column that
  the PluginSDK can read (in game `getColumnInfo` is `NotFound` for
  `*StringName` and `StringName`, and `findRowByName` does not resolve a
  display name). The name is game text: `levels.json` holds one record per
  level, and its key is the `*StringName` column of `levels.txt` (for 19
  renamed levels the column holds the text and the key is the legacy
  name). The plugin embeds that stock table (level id, key, English text)
  and asks `Localization::getStringByKey` for `d2r:<key>`. For a level of
  a mod, the name comes from the HUD level name (`HUDLevelNames/NameText`,
  "Entering The ..."), or from the Levels row when a loader has a
  descriptor for its name column.
- Game-side level id helpers in the knowledge base
  (`ref/ruffdood/research/d2r/known-rvas.json`), not used by the plugin:
  `DRLGROOM_GetLevelId` @ 0x360FC0, `DUNGEON_GetLevelIdFromRoom` @ 0x2EFC10,
  `DATATBLS_GetLevelsTxtRecord` @ 0x32C4A0.

## Project skeleton

- `CMakeLists.txt`, `manifest.rc`, `mingw-x64.cmake`, `vtstech-automap-alvl.toml`,
  `src/automap_alvl.cpp`, `README.md`.
- Builds with mingw-w64 (x64, fully static: -static-libgcc -static-libstdc++ -static).
- Output: `build/vtstech-automap-alvl.dll`.

## Config clarification

The keys `show_game_type_expansion`, `show_game_id`, and
`show_current_mod` are D2RLoader's own settings (in `d2rloader.toml`),
not this plugin's. They control additional text D2RLoader writes to the
same AutoMap top-right text. This plugin only adds the area level next
to the level name (the old d2rl-area-level-display behavior).

## Field observation (top-right automap text)

In-game the AutoMap top-right text currently shows a set of lines. There is
no label: just the value is displayed (per the correction: "there is no
label! just the value is displayed"). The lines include, at least, the
system time value, the current area name value, the game type value, and
the current mod name value (D2RLoader). D2RLoader's own config
(`show_game_id`, `show_game_type_expansion`, `show_current_mod`) controls
which of these values are written; the "Area Name" value is the one the
old mod modified to also show the area level (its comment mentions
"Underground Passage Level 1 (12)").

The layout matches this observation: the game lines are the `showAutomap*`
switches of `HUDWarnings`. Which of the lines D2RLoader writes itself is
not known from the data; the first in-game log shows the text box as it is.
