# BetterSort — implementation plan

Status: **v0.1.0 PUBLIC RELEASE (2026-12-23)** — feature-complete and
field-proven on every container: all nine shared stash tabs, the personal
stash, and the player inventory. Target: D2R 1.4.2 / D2RLoader 1.4.2 /
PluginSDK 0.6.0. The release sections 1-12 below record the development
history (including the field-refuted AutoSort pipeline routes — keep them
as the reason the command mover exists); section 13 is the release record.

This plan covers BetterSort, a D2RLoader plugin that overrides the game's
current sort for the inventory and stash item lists. The current sort is the
native AutoSort pipeline; the plugin replaces its target layout with one
ordered by base item type, then item level (ilvl) ascending, then a stable
tiebreak. Ground items are out of scope.

## 1. Requirements

From the request:

- Scope: the inventory and stash item lists (ground items are out of scope).
- Ordering: group by base item type, then item level (ilvl) ascending, then
  a stable tiebreak.
- Trigger: override the current sort (the AutoSort path), not add a new
  command or keybind.

## 2. Verified facts

### 2.1 The current sort is the AutoSort pipeline (game image, 1.4.2)

Facts from `/home/vtstech/workspace/d2r/ref/ruffdood/research/d2r/known-rvas.json`
(entries `INVENTORY_AutoSortPlanner`, `INVENTORY_AutoSort`,
`INVENTORY_AutoSort_PlannerCall`, `CLIENT_SendAutoSortPacket`,
`SERVER_AutoSortCallback`, source `plugin-dev/autosort/mission.md`).
The dump maps RVA to file offset 1:1. The RVAs 0x15E790, 0x160B00,
0x160C5D and 0xECC70 are byte-identical between the 1.4.1 and the 1.4.2
image dumps.

- `INVENTORY_AutoSortPlanner` @ 0x15E790 — native client planner, Windows x64
  ABI `(targetPositions, currentPositions, itemGuids, itemCount, player,
  inventoryPage) -> bool`. "It validates the complete source layout before
  returning a target layout." "AutoSort owns this entry through one
  fail-closed inline hook, calls the original first, and overwrites only the
  complete target array after its pure planner succeeds."
- `INVENTORY_AutoSort` @ 0x160B00 — native client AutoSort wrapper, ABI
  `(playerUnitId, inventoryPage) -> void`. "It resolves the local player,
  enumerates at most 256 items from exactly the requested inventory page,
  calls `INVENTORY_AutoSortPlanner` at 0x15E790, compares current and target
  coordinates, executes the native client-side update path, then sends the
  authoritative packet through 0xECC70."
- `INVENTORY_AutoSort_PlannerCall` (call site) @ 0x160C5D — unique direct
  CALL from `INVENTORY_AutoSort` to the planner; argument setup: RCX target
  positions, RDX current positions, R8 item guids, R9 item count, stack
  argument 5 = player, stack argument 6 = inventory page.
- `CLIENT_SendAutoSortPacket` @ 0xECC70 — emits opcode 0x4E, page, player
  GUID, itemCount-1 and one 5-byte record per item: packed nibble coordinate
  `(y << 4) | x` followed by uint32 item guid. Packet length 7 + 5*N.
- `SERVER_AutoSortCallback` @ 0x4AE440 — authoritative server callback for
  opcode 0x4E; validates packet bounds, player identity, exact item count for
  the target inventory page, dimensions, coordinates, occupancy and every
  conflict. Proves AutoSort is an all-or-nothing same-container transaction
  rather than a sequence of client coordinate writes.
- `INVENTORY_BuildGridContext` @ 0x3C6D80 — builds the 24-byte Inventory.txt
  grid descriptor consumed by `INVENTORY_ResolveOccupancyGrid`; its width and
  height are the bytes at +0 and +1 (the +0x10/+0x11 bytes belong to the
  separately resolved occupancy-grid layout and must not be read from this
  descriptor). The planner's call sequence proves it uses this descriptor;
  the better sort needs the same grid dimensions to compute a valid target
  layout.
- Both position arrays of the planner contain one uint32 per item with uint16
  x at +0 and uint16 y at +2.
- The sort is triggered by a Controls action; the controller prompt
  "Hold to Sort" (`/home/vtstech/workspace/d2r/d2r_data/data/local/lng/strings/ui-controller.json:701-702`,
  key `ControllerPromptHoldToSortInventory`) is tied to the inventory grid
  focus.

### 2.2 Item data available to a plugin (SDK 0.6.0)

- `ItemInfo` (`item.h:435-521`) carries what the better sort needs:
  `code` (the game's base item code), `classId`, `itemLevel` (the item's
  current item level, not the level required to use it), and `typeId` (the
  base item's primary row in ItemTypes). `inventoryPage` identifies the
  inventory page an item belongs to.
- `InventoryService::forEachInventoryItem` (`inventory.h:1160`) and
  `forEachItemOfUnit` (`inventory.h:1239`) enumerate items; an `ItemFilter`
  (`inventory.h:533`) selects containers via its `containerMask`. The
  `ItemInfo` copies passed to the callback include `inventoryPage`, so the
  plugin can select the target page.
- Ground items are excluded by scope (the filter must not include the Ground
  container bit).

### 2.3 Hook and patch facilities (SDK 0.6.0)

- `context->CheckExpectedBytes(rva, expected, expectedSize)` (`context.h:729`)
  validates the expected game bytes.
- `context->InstallInlineHook(rva, expected, expectedSize, target, &original)`
  (`context.h:773`) installs an inline hook; the plugin must declare
  `PluginFlags::NativeHooks`.
- `MutationService::stageFunctionWrap` + `commit` wraps a whole function
  (`FunctionWrapRequest`: `functionRva`, `wrapper`, `priority`,
  `expectedRevision`); `stageSiteHook` hooks one instruction inside a
  function; `stageBytePatch` patches bytes.

## 3. Design options

The plugin must change the layout the AutoSort pipeline applies. Three
options:

### 3.1 Option A — inline hook at the planner entry (0x15E790)

Install an inline hook at the planner entry, with the expected bytes taken
from the game image (prologue window). The hook's trampoline sees the
planner's arguments, so it can compute the better target layout from the
item data (base type, ilvl ascending) and write the better coordinates
into the target layout before the game applies it.

Note: the game already owns this entry through a fail-closed inline hook
that calls the original first and then overwrites only the complete target
array, so the plugin must supply the better layout at the seam where the
target array is actually consumed; the exact seam needs to be pinned
down (see open question 6).

### 3.2 Option B — function wrap on the planner (stageFunctionWrap)

Wrap the planner function. The wrapper receives the planner's arguments
and can compute the better target layout, write it into the target
positions, and then either call the original's continuation (via
`getFunctionWrapNext`) or not call it (which replaces the function
entirely). Because the game overwrites the target array after the
original, the wrapper's layout is only effective if it replaces the
function's output.

### 3.3 Option C — hook CLIENT_SendAutoSortPacket (0xECC70) and rewrite the packet records

Rewrite the 5-byte records with the better coordinates. The server callback
validates coordinates, occupancy and conflicts, so the rewritten layout
must be a valid layout; this is the most invasive option.

Recommendation: Option A or B (the target layout level), because the packet
path validates coordinates; Option C is the last resort.

## 4. The better sort ordering

Proposed (to be confirmed):

1. Group by base item type (base item code).
2. Within a base type: item level (`itemLevel`) ascending.
3. Tiebreak: stable (to be defined; likely current position, then base item
   code).

## 5. Open questions

1. The planner's current ordering rule (what the "blind" sort does) — needed
   to know what is being replaced. (The `strSort`/`strAlphabetically` strings
   — `ui.json` ids 5294/5295 — sit among the realm-list strings, e.g.
   `strRealmList`, `strCapacity`, `strConnectionSpeed`, so they likely label
   the realm-list sort and must not be used as evidence for the inventory
   ordering rule.)
2. Which lists the current sort covers: the planner is per inventory page
   ("exactly the requested inventory page"). The vanilla trigger sorts the
   player inventory grid only (controller prompt, no stash prompt);
   whether the better sort should also cover stash pages stays open until
   the page numbering below is known.
   2b. The `inventoryPage` values: for the player inventory the wrapper
   expects `0` (FIELD-VERIFIED 2026-12-22 — sorts 14 items, planner
   accepted). For stash tabs the wrapper's page id is UNMAPPED; the
   vanilla caller reads a UI context byte (`[ctx+0x630]`), and the SDK's
   `ContainerView` (kind/tab/page) is the cursor-follow signal. Map it
   with `better-sort dump` + `better-sort page <n>` probes (the server
   callback refuses a wrong-page layout whole, so a wrong guess fails
   safe).
3. Mapping the planner's `itemGuids` to items (base code, ilvl).
4. The exact encoding of the target position array (one uint32 per item,
   with uint16 x at +0 and uint16 y at +2).
5. The tiebreak rule for equal base type + ilvl.
6. ~~The seam where the game's overwrite of the target array happens~~ —
   RESOLVED BY DESIGN (2026-12-22): the plugin hook calls the original
   planner first and overwrites the complete target array before
   returning; the caller consumes `targetPositions` only after the planner
   returns, so that write is exactly what AutoSort applies and what the
   packet carries. Still to field-verify once the sort core lands.
7. Version stability: the RVAs 0x15E790, 0x160B00, 0x160C5D and 0xECC70
   are byte-identical in the 1.4.1 and the 1.4.2 image dumps; confirmed on
   the current image by `tests/check_bytes.py`; the plugin byte-verifies
   at load and stays passive on mismatch.

## 6. Project layout (to be created)

```
better-sort/
└── docs/PLAN.md
```

The folder will follow the repo conventions (see `D2R-Mods-README.md`): each
mod folder is self-contained with source, default config, build files,
toolchain file, docs and tests; builds with CMake + Ninja and the mingw-w64
x86_64 toolchain, fully static.

## 8. Field findings and the trigger step (v0.2, 2026-12-22)

Findings from the v0.2.2 field run (console trigger proven):

- **The console trigger works end to end**: `better-sort sort` fired the
  wrapper and the planner accepted (`planner call #N ... accepted`), 14
  items, with the inventory open AND closed — the wrapper ignores container
  state and sorts the player inventory page.
- **The planner's 6th argument is not the wrapper's page**: the planner
  logged page values 0x7F8BE0 / 0x408D0000 / 0x7FB000 while the plugin
  passed 0 — the wrapper translates the page into its own grid selection
  before calling the planner. `sort_page = 0` is correct for the player
  inventory.
- **Panel scope delivered zero presses** (no press log lines with kb J and
  controller R3 bound in Controls): the `d2r:PlayerInventoryPanel` Panel
  scope never matched. v0.2.3 defaults `context = "world"` (the
  auction-house F8 is World-scoped and field-proven); "panel" stays
  available in the config. v0.2.3 FIELD RESULT: the world-scoped KB bind
  fired (`press 0x4A dev 1` = keyboard J) and sorted the inventory.
- The load line "default bind unbound" is the CONFIG default, not the
  effective binding — saved Controls bindings win at runtime. Reworded to
  say so.

**FIELD WARNING (v0.2.3 crash)**: calling the wrapper with an unproven
page id (the `better-sort page <n>` probe) CRASHED THE GAME client-side —
the wrapper only tolerates pages it knows; nothing reaches the server-side
validation that would refuse a bad layout. v0.2.4 refuses every page
override except 0 and logs a line just before the `getContainerView` query
so any remaining crash in the detection path localizes in the log. Stash
page ids must come from `better-sort dump` (safe, enumeration only).

## 9. Dump decode (v0.2.5 field data, 2026-12-22)

First `better-sort dump` log paste decoded (15 items):

- Container ids (SDK `ItemContainer`): **4 = Inventory** (14 items, all
  `page 0`), **7 = PersonalStash** (the single wand, `page 4`). No
  container-8 (SharedStash) rows — the shared tab was empty, so its page
  id is still unknown. NEXT DUMP: put an item in the shared stash.
- **Personal-stash page id = 4** (from the wand's `inventoryPage`). The
  wrapper accepts only PROVEN pages though (see the field warning): wiring
  page 4 awaits either a static read of the wrapper's page validation or
  an explicit user opt-in test.
- The planner-layout capture was empty (`page -1, 0 items`) because no
  sort ran before the dump. NEXT DUMP: run `better-sort sort` first.
- **v0.2.5 bug found and fixed (v0.2.6)**: the "stash panel open; querying
  the selected stash view" lines were followed by NO outcome line because
  `TriggerOutcome` indexed `state - 1` into a 4-entry array while
  StashUnmapped is state 5 — an out-of-bounds read the loader swallowed as
  CallbackFault. All three sites (action callback, sort command, status)
  now use a switch helper; array indexing of states is gone.
- The dump item positions confirm the inventory grid coordinates
  (`at (x,y)` with x 0..9, y 0..3 — the 10x4 player grid).

## 10. Second dump decode + the shared-stash enumeration problem

Second dump paste (v0.2.6, same day):

- The v0.2.6 outcome fix works: `stash is focused ... stash open: kind 2
  tab 1 page 1` — the loader's `ContainerView` reports the selected shared
  stash view (kind 2 = SharedStash, with the tab/page numbers).
- The layout capture captured its first real layout (page 0, 14 items) —
  but near-identity (13 of 14 items unmoved; one hp2 (0,3) -> (1,3)),
  because the inventory was already almost vanilla-ordered. A meaningful
  ordering-rule sample needs a deliberately messy inventory.
- **The shared stash is not enumerable through `forEachItemOfUnit`**: the
  user's cursor was on a shared stash tab (and they report vanilla never
  opens the stash without the inventory), yet the unit scan listed no
  container-8 rows. The shared stash is not owned by the player unit.
  v0.2.7 adds a second dump section — the player-handle scan
  (`InventoryService::getLocalPlayer` -> PlayerHandle, then
  `forEachInventoryItem` with an `ItemFilter` over
  Inventory|PersonalStash|SharedStash), the auction-house's enumeration
  path. Its `player-scan` rows should carry the container-8 page ids.

## 11. The stash route: the wrapper DOES sort the stash (2026-12-22)

REVERSAL of the client-command plan, on field proof from VTSTech:

- **The vanilla controller sort sorts the shared stash.** Field log
  (v0.2.8, 15:14:28): the plugin refused the press (StashUnmapped), the
  press continued to the game's own sort bind, and 0.4 s later the planner
  was called with **page 4, 67 items, accepted** — the shared stash sort
  completing through the normal pipeline.
- **Page id 4 is the stash page id**, matching the dump (every stash item
  reports `inventoryPage 4`, personal AND shared). The vanilla trigger
  passes the UI context byte, which holds 4 while a stash view is focused.
- **Consequence for the hook**: the planner hook intercepts stash sorts
  too — one seam covers the inventory (page 0) and every stash tab
  (page 4). The layout replacement in the hook automatically gives BOTH
  containers the better sort. The client-command mover (0x45/0x46/0x55)
  is unnecessary; kept here as the documented fallback for a future
  per-item flow:
  `SharedStashItemCommand` (0x45/0x46: itemId, stashId = the proxy unit
  id = container-8 items' `ItemInfo.owner`, cell x-low16/y-high16),
  `SwapItemSharedStashCommand` (0x14), `GridSharedStashTransactionCommand`
  (0x55) — sent via `NetworkService::sendClientCommand`.
- **v0.2.9 wiring**: the cursor-follow branch maps a focused stash view to
  page 4 (mirroring vanilla) instead of refusing; the override stays
  limited to page 0/auto. Open point: whether the wrapper's grid selection
  follows the page argument, the focused view, or both — irrelevant in
  practice, because v0.2.9 reproduces the exact vanilla combination
  (stash focused + page 4) that is field-proven.
- Also static-noted: the wrapper's early grid call and its page handling
  do not fully explain the field behavior; the planner's 6th argument
  (my hook's `inventoryPage`) read garbage-like values in earlier field
  runs and clean ids (0, 4) in others — the ABI slot mapping is not fully
  pinned. The item count is the reliable signal.

## 12. Grid selection solved; the sort core (v0.3.2 / v0.3.3, 2026-12-22)

The wrapper-hook capture (v0.3.1) closed the grid-selection question:

- **The wrapper selects the grid by (owner unit id, page).** Vanilla's
  hold-sort with the shared stash focused called it as `(unitId 3, page 4)`
  — unitId 3 is the **shared stash proxy unit** — and the planner ran 67
  items that all matched container 8, sstab 1 (the focused gems tab).
- Combined with the earlier field facts: `(playerId, 0)` = player
  inventory, `(playerId, 4)` = personal stash, `(proxyId, 4)` = the
  focused shared tab. Our trigger had been passing the player id for
  every container.
- **v0.3.2 trigger wiring (field-confirmed same day)**: a focused stash
  view sorts page 4 — a shared tab's unit id is the `owner` of its items
  (resolved by a filtered `forEachInventoryItem` probe), the personal
  stash uses the player id. Field log: shared tab sorted on the kb bind
  (`wrapper call #1: unitId 00000003 page 4` -> planner 67 items), the
  personal stash sorted too (`unitId 00000001 page 4`, 1 item).
- **v0.3.3 sort core** (in the planner hook, after the original returns):
  1. Enumerate the player's containers (inventory/personal/shared) into a
     runtimeId -> {code, ilvl, w, h, curX, curY, container} table.
  2. Match every planner guid (guids are runtime ids); any miss passes
     the vanilla layout through.
  3. Order: item level ascending (other items; base item code is the
     tiebreak), gems base item code then quality ascending, runes rune
     number ascending, current position ascending (stable insertion
     sort).
  4. Pack first-fit into the grid (y-major scan, w x h occupancy checks)
     using exact geometry from `getContainerInfo` (fallbacks: inventory
     10x4, stashes 10x10 — both field-observed).
  5. Overwrite every target slot with the packed position; the pipeline
     applies and the server validates all-or-nothing as before. Any
     failure keeps the vanilla layout (fail-open).

Findings from the v0.1 scaffold run:

- The vanilla sort trigger exists **only in controller input mode** ("Hold to
  Sort" is a controller prompt); keyboard mode has no route at all. The game
  strings have no stash sort prompt (`ui-controller.json` has only
  `ControllerPromptHoldToSortInventory`) — vanilla sorts the player
  inventory grid only.
- The vanilla trigger call site is **`0x2C7012`**: `mov rcx,[r14+0x5C4]`
  (playerUnitId from a UI context field), `movzx edx,byte [r14+0x630]`
  (inventory page from a UI context byte), `call 0x160B00`. The page value
  itself is still unverified (open question 2b below).

Findings from the v0.2 field test (same day) and the v0.2.1 fixes:

- **Console command names cannot contain spaces**: registering
  `"better-sort sort"` produced the loader WARN "Some plugin console
  commands could not be registered", so `better-sort sort` never existed
  and typing it only ran the status handler. Fix: one `better-sort`
  command that parses `command->args` (`sort`, `page <n>`, else status).
- **A pass-through sort has no visible effect** (the vanilla layout applied
  to an already-vanilla-sorted page moves nothing), so "did the bind fire"
  cannot be judged by eye. v0.2.1 adds telemetry: the action callback
  records every press (key, modifier, device) and its trigger outcome; the
  planner hook records every invocation (call count, page, item count) —
  `better-sort` shows all of it, proving or refuting the whole chain
  bind -> action -> wrapper -> planner.
- **The KB bind did not visibly fire** with Panel scope
  (`d2r:PlayerInventoryPanel`); the auction-house's field-proven F8 action
  is World-scoped. v0.2.1 makes the scope configurable
  (`context = "panel"` default, `"world"` fallback) so the next field test
  can A/B the scope match. Open question 8: does the stock-panel Panel
  scope ever deliver with this panel name, and in controller input mode?

Design for the trigger and binds (all SDK-facility facts verified in
`input.h` / `units.h`, SDK 0.6.0):

- **Cursor-follow (v0.2.3)**: at press time the plugin queries the Panels
  service — `getUiState` (@thread any) gives `openStockPanels` (Stash bit),
  `getContainerView` (@thread ui) gives the selected view (kind, tab,
  page). With a stash view focused the trigger REFUSES for now and reports
  `StashUnmapped`: sorting the stash needs the wrapper's page id for stash
  tabs, which is unmapped (open question 2b). The mapping comes from field
  data: `better-sort dump` (prints each item's container + `inventoryPage`)
  and probing `better-sort page <n>` (which sets an override that bypasses
  the cursor-follow detection; `better-sort page auto` clears it).

- **A D2RLoader action**, not a keybind-table patch:
  `InputService::registerAction` (`input-action` SDK example) registers a
  Controls-menu action with a primary and a secondary keyboard/mouse
  binding, a controller binding, and saved player bindings that survive
  updates. Panel-scope actions (`ActionContext::Panel` +
  `panelName = "d2r:PlayerInventoryPanel"`, widget name verified in the
  1.4.2 image) fire only while that panel is open and focused, and take
  priority over a game binding on the same key. This delivers both asks:
  a configurable mouse/keyboard bind **and** a configurable controller bind
  ("rebind the default bind"), rebindable in Options -> Controls without
  touching the game's own table.
- **The action callback calls the native wrapper** `INVENTORY_AutoSort`
  (`0x160B00`, ABI `(playerUnitId, inventoryPage) -> void`) on the ui
  thread — the same thread the game's input handler calls it on. The
  playerUnitId comes from the Units service: `getLocalPlayer` (@thread
  ui-or-game) then `getUnitInfo` -> `UnitInfo.identity.id` (the native unit
  ID, `lifecycle_events.h` `UnitIdentity`). The page comes from the
  `sort_page` config (default 0) until field-verified.
- **Restrictions**: a default controller binding cannot use Start (Menu) or
  Select (View); the Key enum names no arrow keys (numeric 0x25..0x28 pass
  through; if the loader refuses a binding at registration, the plugin
  retries once with all-unbound defaults so the action still exists in
  Controls).
- **Console**: `better-sort` prints hook + action state, binds and the last
  trigger result (file logging is not relied on — the user's d2rloader log
  came up empty); `better-sort sort` fires the same trigger path directly,
  for testing without a bind.
- **Config** (`[better-sort]`): `bind` / `bind_modifier`,
  `bind2` / `bind_modifier` (`bind2`), `controller_bind` (`"Y"`, `"LB+Y"`,
  LB held + Y), `sort_page`, `verbose`, `enabled`. Defaults unbound.


## 13. Release v0.1.0 (2026-12-23)

**The mechanism.** The AutoSort pipeline is field-refuted for foreign
layouts (sections 8-12 + the incident): overwritten arrays are ignored or
reverted, a rewritten 0x4E declaration is ignored by the host without
client-executed moves (v0.4.9: five rewrites, zero applied), and driving
the client-side move path on foreign prepared state DESTROYED a shared
stash tab (v0.3.10, recovered from a save backup). The release mechanism
is the game's own drag commands — SharedStashItemCommand Remove (0x46) /
Insert (0x45) — sent one item at a time from a fully pre-validated plan:
domain order + first-fit pack, greedy homing, cycle-breaking through
scratch cells that overlap no destination. Fail-closed: an unplannable
container sends nothing and the vanilla sort runs.

**Proven in the field (2026-12-23):** gems tab 67 items end to end; runes
34 (cycle-break resolving a 2-swap); charms 18 multi-cell (5 cycle-breaks,
blockers hop then home); mixed-footprint tab 13 (4 cycle-breaks);
amulets 11, rings 17, jewels 6, weapons tab 2 items (1 cycle-break on a
multi-cell swap), single-item tab; idempotent re-presses (sorted tab = 0
moves; one displaced gem = 1 move); the plan-failure fallback ran the
vanilla sort harmlessly throughout.

**v0.1.0 additions (last feature step):** the personal stash and the
player inventory go through the same mover (0x45/0x46 with the PLAYER unit
id as stashId; inventory grid 10x4). New command semantics for those
containers — a refusal leaves the item where it was, at most one item can
wait on the cursor. The version jumps to 0.1.0 for the first public
release (the 0.x ladder was internal development).

**Final mechanism (the 0.1.0 release build).** The personal stash and
player inventory go through the same mover using the game's
inventory-grid command — 17 bytes, opcode (0x18 insert / 0x19 remove) +
item id + x + y + page (0 = inventory, 4 = personal stash), little-endian
— observed byte-exact from the game's own drag traffic via the loader's
command observer (`better-sort learn`) after the shared-stash command was
field-refused for the player unit. Shared tabs keep the documented
13-byte SharedStashItemCommand. Field-confirmed on every container class:
all nine shared tabs, the personal stash (page 4), and the inventory
(page 0), with idempotent re-presses.

**Ship:** single-file DLL to `<game>\d2rloader\plugins\`, config toml
materialized on first run, README documents the ordering, the safety
model, the console commands, and the retired `apply_layout` key. The
version restarts at 0.1.0 for the first public release (the 0.2.x-0.5.x
ladder was internal development).

## 7. Out of scope

- Ground items.
- Changing the AutoSort trigger (Controls action / "Hold to Sort" prompt).
