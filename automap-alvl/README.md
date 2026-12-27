# vtstech-automap-alvl

D2R 1.4.2 plugin that shows the area level next to the level name on the
Automap's top-right info, e.g. `Cold Plains (3)`, `Pit Level 1 (12)`. Towns
show no number. It reimplements the old `d2rl-area-level-display` plugin,
which was written for D2RLoader 1.3.1 and does not load under D2RLoader 1.4.2.

The old DLL is a .NET assembly, and this project does not build .NET plugins:
the plugin is C++ from the D2RLoader PluginSDK, cross-built with mingw-w64
(x64, fully static).

## Status

Implemented (plugin 0.1.4) with the PluginSDK only; the in-game check is in
progress. Confirmed in game so far (D2R 3.4.0, D2RLoader 1.4.2-beta): the
plugin loads, finds and reads the Automap info text box, and tells towns from
other areas. The area name is resolved since 0.1.4 (see below). Open: whether
the written level stays on screen, and which number is wanted. See
`docs/AREA-NAME-ALVL-PLAN.md`.

## How it works

The top-right info is a game layout widget: the `HUDWarnings` panel holds
the multi-line `InfoText` text box (`data/global/ui/layouts/hudwarningshd.json`).
With the Automap open the game writes, for example:

```
07:45 AM
Cold Plains
Expansion
D2RLoader
```

On the client UI thread the plugin:

1. reads the level id and the town status of the local player (Unit service);
2. resolves the area's display name. The plugin embeds the stock level table
   (Levels.txt: level id, the key of the name in the game text, and its
   English text) and asks the game text for the name in the player's
   language. For a level that a mod added, the name comes from the area
   name the game shows on entering (`HUDLevelNames`, "Entering The ..."),
   or from the name column of the Levels row.
3. reads `InfoText` (Widget service), finds the line that is that name, and
   writes the text back with ` (<level>)` after the name.

The plugin repeats this on every game update and writes only when the line
has to change. Towns (the stock town levels 1, 40, 75, 103, 109, or the
unit's in-town flag) keep a plain name.

No game code is patched or hooked.

## Install

Copy `build/vtstech-automap-alvl.dll` to `<game>\d2rloader\plugins\` and start
D2RLoader 1.4.2. The plugin logs to `d2rloader\logs\vtstech-automap-alvl.log`.

## Settings

The config file is `d2rloader\config\vtstech-automap-alvl.toml`. Missing keys
keep their defaults, and changes take effect while the game runs.

| Key | Default | Meaning |
|-----|---------|---------|
| `enabled` | `true` | `false` leaves the Automap unchanged. |
| `debug` | `false` | Log every change of the Automap info text. |
| `poll_ms` | `0` | Minimum time between two reads of the text, in milliseconds. `0` reads it in every game update. |

## Console command

`arealevel` writes its reports to the plugin log file; the console only
confirms that the report was written.

| Command | Report |
|---------|--------|
| `arealevel` | The current area, its level, and the plugin counters. |
| `arealevel status` | The same. |
| `arealevel debug` | A full diagnostic snapshot: services, the area and its name sources, the `HUDWarnings` and `HUDLevelNames` widgets with every text, and how each info line relates to the area. |
| `arealevel watch [ms]` | Log every change of the Automap info text for `ms` milliseconds (default 15000), then the counters. |
| `arealevel on` / `arealevel off` | Turn the area level display on or off. |

Without a command the plugin already logs, per session and per area: the
area of every area change, the resolved area name, the Automap info text as
the game wrote it (when its lines change), and the line it wrote.

## Build

```sh
cmake -S . -B build -DD2RLOADER_SDK=/home/vtstech/workspace/d2r/PluginSDK -DCMAKE_TOOLCHAIN_FILE=mingw-x64.cmake
cmake --build build
```

The output is `build/vtstech-automap-alvl.dll`.
