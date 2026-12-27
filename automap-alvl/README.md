# vtstech-automap-alvl

D2R 1.4.2 plugin that shows the area level next to the level name on the
Automap's top-right info, e.g. `Cold Plains (3)`, `Pit Level 1 (12)`. Towns
show no number. It reimplements the old `d2rl-area-level-display` plugin,
which was written for D2RLoader 1.3.1 and does not load under D2RLoader 1.4.2.

The old DLL is a .NET assembly, and this project does not build .NET plugins:
the plugin is C++ from the D2RLoader PluginSDK, cross-built with mingw-w64
(x64, fully static).

## Status

Implemented (plugin 0.1.6) with the PluginSDK only; the in-game check is in
progress. Confirmed in game so far (D2R 3.4.0, D2RLoader 1.4.2-beta): the
plugin loads, finds and reads the Automap info text box, tells towns from
other areas and resolves the area name. Rewriting the text box was tried in
0.1.4 and 0.1.5 and cannot work: the game builds and draws that text between
the client update and every later callback. Since 0.1.6 the plugin changes
the game text the name comes from (see below). Open: whether that reaches
the Automap in game. See `docs/AREA-NAME-ALVL-PLAN.md`.

## How it works

The top-right info is built by the game from the level's name in its string
table (`levels.json`, key `Cold Plains`). With the Automap open it shows, for
example:

```
07:45 AM
Cold Plains
Expansion
D2RLoader
```

The plugin registers a **string file** (PluginSDK `LOCALIZATION.md`,
"Replace existing text"): a JSON file with one record per stock level
outside the towns, whose text is the game's own name of the level plus
` (<id>)`, read from the game in the player's language. D2RLoader merges it
into the string tables, so the game itself writes `Cold Plains (3)` into the
info text, in its own font and place.

- The level is the Levels.txt row id (`UnitInfo.levelId`).
- The five stock towns (Rogue Encampment, Lut Gholein, Kurast Docks,
  Pandemonium Fortress, Harrogath) stay plain.
- Levels that share one name key stay plain too: the seven Tombs of Tal Rasha,
  both Tristrams, Sewers Level 1 and 2 of Act 2 and Act 3 (13 levels). The
  other 119 stock levels get a record.
- Levels that a mod added are unknown to the plugin and stay plain.
- The game uses the same name keys elsewhere, for example in the waypoint
  list; those places show the number too.

The plugin reads the Automap info text box once per client update only to
report what the game shows (log, `arealevel status`). It does not write to
any widget, and no game code is patched or hooked.

## Install

Copy `build/vtstech-automap-alvl.dll` to `<game>\d2rloader\plugins\` and start
D2RLoader 1.4.2. The plugin logs to `d2rloader\logs\vtstech-automap-alvl.log`.

## Settings

The config file is `d2rloader\config\vtstech-automap-alvl.toml`. Missing keys
keep their defaults, and changes take effect while the game runs.

| Key | Default | Meaning |
|-----|---------|---------|
| `enabled` | `true` | `false` removes the string file: the level names are the game's again. |
| `debug` | `false` | Log every change of the Automap info text. |
| `poll_ms` | `0` | Minimum time between two reads of the Automap info text, in milliseconds. The reads are for the reports only. |

## Console command

`arealevel` writes its reports to the plugin log file; the console only
confirms that the report was written.

| Command | Report |
|---------|--------|
| `arealevel` | The current area, what the Automap info line last showed, the string file, and the plugin counters. |
| `arealevel status` | The same. |
| `arealevel debug` | A full diagnostic snapshot: services, the string file and its registration state, the area and its name key, the `HUDWarnings` widgets with every text, and how each info line relates to the area. |
| `arealevel watch [ms]` | Log every change of the Automap info text for `ms` milliseconds (default 15000), then the counters. |
| `arealevel on` / `arealevel off` | Register or remove the string file. |

Without a command the plugin already logs: the registration of the string
file, the area of every area change, the resolved area name, the Automap
info text as the game wrote it (when its lines change), and what the area
line shows.

## Build

```sh
cmake -S . -B build -DD2RLOADER_SDK=/home/vtstech/workspace/d2r/PluginSDK -DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake
cmake --build build
```

The output is `build/vtstech-automap-alvl.dll`.
