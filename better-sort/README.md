# Better Sort (`better-sort`)

A D2RLoader plugin that replaces the layout the game's sort applies to the
inventory item list. The native sort (AutoSort) fills items into whatever
order its planner decides — controller mode only, "Hold to Sort"; this
plugin hooks that planner to substitute a better one (**grouped by base
item type, then item level descending, then a stable tiebreak**) and adds
the missing keyboard/mouse/controller trigger. The game's own move path and
server-side validation still run, so a layout is applied all-or-nothing
like vanilla.

Status: **v0.2.2** — the trigger exists (bindable action + console), every
step reports to the console AND the loader log, and `better-sort dump`
captures the game's own last sort layout (guids, current -> target
positions) plus the live item list (id, code, ilvl, position, page) — the
field data the sort core needs. The layout replacement is still a
pass-through: **a fired sort reorders exactly like vanilla and shows no
visible change** — the console/log lines are the only observable until the
sort core lands ([docs/PLAN.md](docs/PLAN.md)).

- Scope: the player inventory grid (the vanilla sort's scope — it has no
  stash sort, and ground items are out of scope).
- One inline hook on the AutoSort planner (`D2R.exe+0x15E790`), validated
  against a 36-byte prologue window unique in the game image; the AutoSort
  wrapper (`0x160B00`, also the function the trigger calls) and the packet
  sender (`0xECC70`) windows are pinned too — any mismatch logs which
  pipeline entry moved and leaves the game untouched (vanilla behavior).
- Bindable action **VTSTech -> Better Sort** (D2RLoader action, active
  while the inventory panel is open and focused): primary and secondary
  keyboard/mouse bindings plus a controller binding, configurable in the
  toml and rebindable in Options -> Controls (saved bindings survive
  updates). The press is consumed, so a game binding on the same key does
  not double-fire.
- Config in `d2rloader/config/better-sort.toml`: `enabled`, `bind` +
  `bind_modifier`, `bind2` + `bind2_modifier`, `controller_bind`
  (`"LB+Y"` style), `context` (`"panel"` default, `"world"` fallback while
  the panel-scope match is under field test), `sort_page` (default 0),
  `verbose`. Defaults unbound — key names in the file's comments (`mouse4`,
  `wheelup`, `num+`, `0x26`, ...).
- In-game console (one command, arguments choose the action), and every
  event also lands in the loader log with the plugin version tagged:
  `better-sort` prints hook/action state, scope, page, presses seen,
  planner calls (last page + item count) and the last trigger result;
  `better-sort sort` sorts now (keyboard mode, no bind needed);
  `better-sort page <n>` sets the page for the session; `better-sort dump`
  prints the last captured sort layout and the player's items (id, code,
  ilvl, position, page).
- Fully static DLL (imports only system DLLs: kernel32, msvcrt).

## Building

Same as the other mods in this repo (see the repo README): CMake + Ninja and
the mingw-w64 x86_64 toolchain, with the PluginSDK at `external/PluginSDK`
or `-DD2RLOADER_SDK=`.

```sh
cmake -S better-sort -B better-sort/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$PWD/better-sort/mingw-x64.cmake" \
      -DCMAKE_SHARED_LINKER_FLAGS="-static" \
      -DD2RLOADER_SDK="$PWD/PluginSDK"
cmake --build better-sort/build
```

The toolchain file path must be absolute — a relative
`-DCMAKE_TOOLCHAIN_FILE=` is not resolved and configure fails with
"Could not find toolchain file".

`tests/check_bytes.py` re-verifies the plugin's expected-byte windows
against the game image dumps (it parses the byte arrays out of
`src/better-sort.cpp`, so the test and the code cannot drift apart):

```sh
python3 -I better-sort/tests/check_bytes.py extract/D2R_game_1.4.1_image.bin extract-1.4.2/D2R_game_1.4.2_image.bin
```

## Install

Copy `better-sort.dll` (or `libbetter-sort.dll`) into
`<game>\d2rloader\plugins\` and start the game through D2RLoader.

## License

MIT, like the rest of this repo.
