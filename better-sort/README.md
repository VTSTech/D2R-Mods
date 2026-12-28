# Better Sort (`better-sort`)

A D2RLoader plugin for Diablo II: Resurrected that sorts your inventory
and stash the way the vanilla sort never does — **gems grouped by gem
type, quality ascending within each type (chipped -> flawless -> perfect);
runes by rune number (El -> Zod); everything else by base item type, item
level descending, then a stable tiebreak** — on every container you can
sort: all shared stash tabs, the personal stash, and the player inventory.
Set `inverse_sort = true` in `better-sort.toml` to reverse the natural
order of every domain key instead: gems perfect -> chipped, runes Zod ->
El, other items lowest ilvl first.

It also adds the missing keyboard/mouse trigger: the vanilla sort is
controller-hold-only, while Better Sort ships a rebindable action
(**VTSTech -> Better Sort**) with primary/secondary keyboard+mouse
bindings and a controller binding, rebindable any time in
Options -> Controls.

## Utility items in the player inventory

In the player inventory the utility items are pinned to the left-most
cells instead of the domain order: the Horadric Cube (2x2) sits at
(0,0), and the Tome of Identify and the Tome of Town Portal (1x2 each)
sit side by side in the row underneath it (0,2) and (1,2). This pinning
applies only to the player inventory; stash tabs and the personal stash
keep the domain order.

## How it works (and why it is safe)

The plugin does **not** patch the game's AutoSort pipeline. Field testing
proved that pipeline unsafe or ineffective for any foreign layout: it
ignores overwritten layouts, and driving its internal move path destroyed
a stash tab once (recovered from a backup). Instead, Better Sort uses the
game's own drag commands — the same `Remove`/`Insert` client commands the
game sends when you drag an item within a stash — to move each item
individually:

1. The focused container is enumerated (item id, code, size, position).
2. The target layout is computed (domain order, first-fit packed).
3. A complete move plan is built: items whose destination is already free
   move straight home; swap cycles are broken by hopping one blocking
   item through a scratch cell that overlaps no destination — so **every
   insertion lands on a verified-free cell**.
4. If any step cannot be planned, **nothing is sent** and the game's own
   sort runs instead (fail-closed).
5. Otherwise the moves are sent one item at a time. Each move is validated
   by the game's own host handler; a refused move leaves that item where
   it was (worst case: it sits on the cursor until your next click —
   recoverable, never lost).

Pressing the trigger again on an already-sorted container sends **zero**
moves (stable, idempotent).

Shared stash tabs move with the SDK-documented shared-stash command; the
personal stash and player inventory use the game's inventory-grid command
(17 bytes: item id, x, y, page — page 0 = inventory, 4 = personal stash),
observed byte-exact from the game's own drag traffic rather than guessed.

Field-verified (1.4.2): all nine shared stash tab shapes (1x1-dense gem
tab, rune tab, multi-cell charm and armor tabs, amulet/ring tabs), the
personal stash, the player inventory, idempotent re-presses, and cycle
resolution. Every diagnostic lands in the D2RLoader log (the in-game
console is not copy-pasteable).

## Console commands

- `better-sort` — status: hook/action state, the retired `apply_layout`
  flag, presses, and the last trigger result.
- `better-sort sort` — sorts the focused container now.
- `better-sort page 0|auto` — legacy page override for the vanilla
  fallback path.
- `better-sort dump` — captures the last vanilla sort layout plus the
  live item list (id, code, ilvl, position, tab).
- `better-sort noop` / `better-sort probe2` — the Remove/Insert semantics
  probes used during development (same-cell round trip / visible
  teleport).
- `better-sort learn` — developer diagnostics: toggles an observer that
  hex-dumps every inventory-grid/shared-stash move command the game sends
  (off by default; no log noise in normal play).

## Config

`<game>\d2rloader\config\better-sort.toml` (created on first run):

- `enabled` — master switch (default `true`).
- `bind` / `bind_modifier`, `bind2` / `bind2_modifier` — keyboard/mouse
  defaults; key names in the file's comments. Empty = unbound; your saved
  Controls bindings always win.
- `controller_bind` — one button or `"LB+Y"`-style hold+press.
- `context` — `"world"` (default) or `"panel"` scope for the action.
- `sort_page` — legacy page override for the fallback path (default 0).
- `verbose` — one log line per applied move (debug).
- `inverse_sort` — `true` reverses the natural order of every domain
  key (gems perfect -> chipped, runes Zod -> El, other items lowest
  ilvl first) instead of the default (chipped -> perfect, El -> Zod,
  highest ilvl first).
- `apply_layout` — **retired**: the old packet-rewrite experiment; the key
  parses but does nothing.

## Building

Same as the other mods in this repo: CMake + Ninja and the mingw-w64
x86_64 toolchain, with the PluginSDK at `external/PluginSDK` or
`-DD2RLOADER_SDK=`.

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

Copy `vtstech-better-sort.dll` into
`<game>\d2rloader\plugins\` and start the game through D2RLoader.

## License

MIT, like the rest of this repo.
