# vtstech-automap-alvl

D2R 1.4.2 plugin that shows the area level next to the level name on the
Automap's top-right info, e.g. `Cold Plains (2)` on Normal,
`Outer Cloister (9)` on Normal, `Cold Plains (36)` on Nightmare. Towns
show no number. It reimplements the old `d2rl-area-level-display` plugin,
which was written for D2RLoader 1.3.1 and does not load under D2RLoader 1.4.2.

The old DLL is a .NET assembly, and this project does not build .NET plugins:
the plugin is C++ from the D2RLoader PluginSDK, cross-built with mingw-w64
(x64, fully static).

## Status

Public release 0.1.1 (2026-12-27), verified in game on D2R 3.4.0 with
D2RLoader 1.4.2-beta (PluginSDK 0.6.0): the Automap shows `Cold Plains (2)`,
and the `waypoint_panel` setting works. The development builds were numbered
0.1.2 to 0.1.7. No game code is patched or hooked. See
`docs/AREA-NAME-ALVL-PLAN.md`.

Needs D2RLoader 1.4.2 (PluginSDK 0.6.0).

## How it works

The top-right info is built by the game from the level's name in its string
table (`levels.json`, key `Cold Plains`). Rewriting the info text box from a
plugin cannot work: the game builds and draws that text between the client
update and every later callback (tried in 0.1.4 and 0.1.5). The plugin
changes the game text instead. It registers a **string file** (PluginSDK
`LOCALIZATION.md`, "Replace existing text") whose records carry a level name
key and the game's own name of the level plus ` (<aLvl>)`, read from the game
in the player's language. D2RLoader merges it into the string tables, so the
game itself writes `Cold Plains (2)` into the info text, in its own font and
place.

- The number is the zone's aLvl for the current difficulty (Normal,
  Nightmare or Hell), from the d2r.org area table data; towns and zones
  without an aLvl show no number.
- The five stock towns (Rogue Encampment, Lut Gholein, Kurast Docks,
  Pandemonium Fortress, Harrogath) stay plain.
- The game shows the same name keys in its waypoint panel. The setting
  `waypoint_panel` selects the reach:
  - `false` (default): only the name of the area the player is in carries its
    level. The string file is registered again on every area change. The
    waypoint panel is plain in town, and shows one number (the current area)
    when it is opened outside town.
  - `true`: every stock level name outside the towns carries its level, and
    the waypoint panel shows them all. Levels that share one name key stay
    plain in this mode: the seven Tombs of Tal Rasha, both Tristrams, Sewers
    Level 1 and 2 of Act 2 and Act 3.
- Levels that a mod added are unknown to the plugin and stay plain.

The plugin reads the Automap info text box once per client update only to
report what the game shows (log, `arealevel status`).

## Install

Copy `build/vtstech-automap-alvl.dll` to `<game>\d2rloader\plugins\` and start
D2RLoader 1.4.2. The plugin logs to `d2rloader\logs\vtstech-automap-alvl.log`.

## Settings

The config file is `d2rloader\config\vtstech-automap-alvl.toml`. Missing keys
keep their defaults, and changes take effect while the game runs.

| Key | Default | Meaning |
|-----|---------|---------|
| `enabled` | `true` | `false` removes the string file: the level names are the game's again. |
| `waypoint_panel` | `false` | `true`: every level name carries its area level, so the waypoint panel shows them all. `false`: only the name of the current area does. |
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

Without a command the plugin already logs: every registration and removal of
the string file with the time it took, the area of every area change, the
resolved area name, the Automap info text as the game wrote it (when its
lines change), and what the area line shows.

## Build

```sh
cmake -S . -B build -DD2RLOADER_SDK=/home/vtstech/workspace/d2r/PluginSDK -DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake
cmake --build build
```

The output is `build/vtstech-automap-alvl.dll`.