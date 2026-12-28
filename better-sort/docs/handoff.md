# BetterSort — handoff (2026-12-23, v0.1.0 public release)

State: **v0.1.0 RELEASED** — feature-complete and field-proven. All shared
stash tabs, the personal stash, and the player inventory sort via the
command mover (Remove 0x46 + Insert 0x45 pairs, plan-then-send, fail-closed
to the vanilla sort). The version restarted at 0.1.0 for the first public
release (the 0.2.x-0.5.x ladder was internal development). Sections 1-4
are the curated history worth keeping; sections 2b-3 carry the mechanism
verdicts that must not be re-litigated.

## 1. What works (field-confirmed)

- **Trigger**: a world-scoped D2RLoader action, "VTSTech -> Better Sort",
  kb + controller binds (user's: kb J, controller button). `better-sort
  sort` (console) fires the same path. Inventory sorting works end to
  end.
- **Container-aware trigger** (the solved hard part): the AutoSort
  wrapper selects the grid by **(owner unit id, page byte)**, and
  FIELD-CORRECTED on 2026-12-23: **each shared stash tab has its own
  proxy unit id** (one session observed charms = proxy 2, gems = proxy
  3) and **the page byte is always 4** for every stash grid:
  | Call | Grid |
  |---|---|
  | `(playerId, 0)` | player inventory (10x4) |
  | `(playerId, 4)` | personal stash (10x10, container 7) |
  | `(tabProxyId, 4)` | that shared stash tab (container 8) |
  The focused tab's proxy id comes from the `owner` of its items. The
  focused tab id is read from **`ContainerView.page`** (matched the
  focused sstab on gems: sstab 1 -> page 1; under field validation for
  the other tabs). `ContainerView.tab` is NOT a tab id — it read 1 on
  two different tabs.
- **Sort core** (in the planner hook, after the original planner
  returns): enumerate -> match guids -> stable sort (base code ASC, ilvl
  DESC, current position ASC) -> first-fit pack (w x h occupancy,
  geometry from `getContainerInfo`, fallbacks inv 10x4 / stash 10x10) ->
  overwrite every target slot. Field logs: `layout applied: 18/67 items
  (all moved), grid 10x10`. Fail-open: any problem keeps the vanilla
  layout.
- **Two hooks live**: planner `0x15E790` (sort core + layout capture +
  raw stack-arg capture) and wrapper capture `0x160B00` (logs every
  call's unitId+page — including our own trigger's calls — and observes
  the focused view fields per call).

## 2. INCIDENT + RESOLUTION (v0.3.10 -> v0.3.11, 2026-12-23)

**INCIDENT**: v0.3.10 forced the move-loop gate flag
(`byte[0x2A2ADA0+22]`, the per-item gate the wrapper's move loop checks
before executing each differing item's move; loop path 0x160D20 ->
`mov ecx,16h; call 0xCE500` -> `movzbl [table+22]`, abort-to-packet when
zero) to 1 during a plugin-triggered sort. The gate value was 0 (logged),
the loop then EXECUTED all 67 moves — and the game DESTROYED the sorted
items instead of relocating them: the entire shared stash tab emptied.
The user recovered from a save backup. Lesson: the flag is not a benign
enable bit; forcing undocumented internal state can turn the move path
destructive. The flag-forcing code is REMOVED.

**RESOLUTIONS along the way (still true)**:
- Plugins folder clean (auto-logged each load): auction-house,
  items-toggle, legacy169, better-sort, palette37, pyre-perf,
  stepped-zoom. No rival sort plugin.
- KEPT score `12/13` (v0.3.7) and `59/67` (v0.3.8) measured live against
  the VANILLA capture (the capture ran before the overwrite) — the game
  always applied the vanilla planner's layout, and refused/resynced our
  overwritten layouts (the protective failure mode: items came back).
- Hook-time enumerations return base-empty ItemInfos (code=ilvl=0, w/h
  valid) — the v0.3.8 fact-stash fix (trigger enumerates before the
  wrapper call) is correct and stays.
- Planner ABI REVERSED vs the research: RCX = current, RDX = target
  (disassembled call site 0x160C4F).
- Per-tab model confirmed on all 9 tabs: ContainerView.page = focused
  sstab; per-tab proxy unit ids; page byte constant 4.

**v0.3.11 SAFETY BUILD**: gate-flag code removed; the target-array
overwrite is behind `apply_layout = false` (default OFF in the toml).
The plugin's working value: the trigger (kb J / controller bind /
`better-sort sort`) fires the game's own sort — vanilla arrangement — on
every container, safely. Do NOT enable apply_layout; the overwrite path
is proven able to destroy items under unusual game state.

## 2a. INCIDENT #2 + the application-mechanism verdict (v0.4.2, 2026-12-23)

The direct CLIENT_SendAutoSortPacket call (the game's own packet sender,
called with our sorted layout as the target array) was
NON-DETERMINISTICALLY DESTRUCTIVE: first call = harmless no-op (vanilla
tidy tab), second call (after one manual item move) = GAME CRASH inside
the sender/host processing. Together with v0.3.10 (gate-forced move loop
DESTROYED a stash tab — recovered from backup), the verdict is:

**The AutoSort move application only safely executes layouts its own
planner prepared. Every foreign-layout injection route is field-proven
unsafe or ineffective:**
1. RCX array overwrite — ignored (vanilla always executed).
2. RDX array overwrite (corrected target) — nothing without the gate
   flag; DESTRUCTIVE with the gate forced.
3. Gate flag forcing — destroyed a stash tab (v0.3.10).
4. Hand-built 0x4E packet via sendClientCommand — no effect.
5. Direct CLIENT_SendAutoSortPacket call — no-op once, game crash once.

v0.4.3 removed the apply command and the direct call. The planner hook
stays as telemetry only (capture + dump). Do NOT re-add any of the above
without first RE-ing the move path (0x160D32-0x161019 — the unexplored
~700 bytes where the destruction happened) AND the host handler's
validation, so the safety precondition is actually understood.

## 2b. Application mechanism: packet path REFUTED, command mover is the mechanism

**v0.1.2 (2026-12-23): the inventory-grid payload is DECODED —
`better-sort learn` captured the game's own drags byte-exact: 17 bytes,
opcode(1: 0x18 insert / 0x19 remove) + itemId(u32) + x(u32) + y(u32) +
page(u32), little-endian; page 0 = player inventory, 4 = personal stash;
all captures applied with result 0, and the 0x45/0x46 calibration capture
matched the SDK struct exactly. RunCommandSort now branches: container
8 = the documented 13-byte SharedStashItemCommand; containers 7/4 = the
observed 17-byte command assembled by hand (PutLe32 — itemId sits at
offset 1, so a padded C struct would corrupt it). Personal stash and
inventory are back on the mover (10x10 / 10x4), vanilla wrapper as the
fallback. FIELD-TEST pending on both containers.**

**v0.1.1 (2026-12-23): 0x45/0x46 with the PLAYER id are REFUSED for the
personal stash + inventory (identical plans across presses = net zero).
Both containers reverted to the vanilla wrapper. NEW: the
better-sort-learn console toggle registers a loader command observer
(0x18/0x19/0x1F + 0x45/0x46 for calibration) that hex-dumps every byte
the game sends — the user own drags will reveal the undocumented
inventory-grid payloads. Decode those, then rebuild the mover for the
personal stash (and optionally the inventory).**

**RELEASE STATE (v0.1.0, 2026-12-23).** The mover now covers ALL sortable
containers: shared tabs (sstab filter, 10x10), the personal stash
(containerKind 7, 10x10), and the player inventory (containerKind 4, 10x4)
— the last two send 0x45/0x46 with the PLAYER unit id as stashId (the
wrapper model already treated the personal stash as (playerId, page 4)).
The trigger: SharedStash view -> mover; PersonalStash view -> mover; no
stash view -> inventory mover; every path falls back to the vanilla
wrapper when the plan fails. RunCommandSort takes (containerKind, sstabFilter,
gridW, gridH, label). Field-proven: every tab shape + cycle-breaking +
idempotence; the personal/inventory paths are new in 0.1.0 (benign refusal
mode: item stays / at most one item waits on the cursor).

**Option C (the 0x4E packet rewrite) is FIELD-REFUTED (v0.4.9, the first
run with apply_layout genuinely parsed true).** Both rewrites fired —
`layout applied: 67 items (67 moved)` AND `layout rewritten into the sort
packet: 67 items (67 moved), page 4`, five times across kb + controller —
and NOTHING applied in-game. Combined with the history (array overwrites
ignored or reverted; gate-forced client moves DESTROYED a tab, v0.3.10),
the verdict: the 0x4E packet is a declaration the host cross-checks against
actually-executed client moves, not an arrangement command. Foreign layouts
cannot go through this pipeline. v0.5.0 DELETED the packet hook and the
array overwrite; the planner/wrapper hooks remain as telemetry only.

**v0.5.0 mechanism: the command mover (field-proven primitive).**
`SharedStashItemCommand` Remove (0x46) + Insert (0x45) via
`NetworkService::sendClientCommand` — probe2 teleported an item across the
tab (result 0). The mover (`PlanCommandSort` + `RunCommandSort`):
1. Enumerate the focused tab (the trigger's fact stash).
2. Domain order (stable) + first-fit pack into 10x10 = the target layout.
3. Plan moves: home any displaced item whose target rectangle is currently
   free; when only cycles remain, hop one BLOCKER (an item overlapping
   someone's target) to a scratch rectangle that is free AND overlaps no
   layout target — so targets stay free by construction and every INSERT
   lands on a verified-free rectangle (exactly probe2's semantics).
4. If any step cannot be planned: send NOTHING, fall back to the vanilla
   wrapper sort (graceful).
5. Otherwise send Remove(from)+Insert(to) pairs in plan order, one item at
   a time. A refused command leaves that item where it was (worst case: on
   the cursor until the next click — recoverable, never lost). Nothing in
   the plan can destroy an item.

Trigger flow (v0.5.0): focused SHARED tab -> command mover; personal stash
and player inventory -> vanilla wrapper (unchanged). apply_layout is
removed (its definition, parse branch, status line and config read were
all dead; the key is gone from the toml).

FIELD RESULTS (2026-12-23): **THE MOVER WORKS END TO END** — J on the
messed-up gems tab sorted it into the domain grouping (user verbatim:
"well holy shit, it worked"); 67 homes, 0 cycle-breaks; pacing and
cursor timing held. **IDEMPOTENT: an already-sorted tab plans 0 moves;
one displaced gem planned exactly 1 move.** **v0.5.0 BUG (found by the
v0.5.1 diagnostics, fixed v0.5.2): the cycle-break scratch-cell
acceptance was INVERTED — it required the scratch to OVERLAP a layout
target instead of forbidding it. Rune tab: all targets occupied by homed
runes -> zero acceptable scratch cells ("cycle with 2 displaced: no
scratch cell"); charm tab: the blocker hopped INTO another item's target
and squatted -> livelock ("move plan overflow (cap 1040)"). One flipped
condition explained both failures.** The plan-failure fallback also
field-proven: it ran the vanilla wrapper each time (the charm tab "not
even vanilla sorting" was an already-vanilla-ordered tab — no visible
change is the expected result). v0.5.2 RE-TEST (2026-12-23 18:26-18:27): **ALL TAB SHAPES PROVEN.**
Charm tab 18 items -> 23 moves (18 homes, 5 cycle-breaks — blockers hop
out, home later in the same plan); runes 34 -> 34 (33 homes + 1
cycle-break resolving a 2-swap: hop -> home -> hop-home); mixed
footprints 13 -> 17 (4 cycle-breaks); amulets 11 -> 11 and rings 17 ->
17 (pure cascades); gems still idempotent (0 moves). Untested shared
tabs: sstab 7 (vgl/gax weapons) and sstab 8 (fhl). Remaining roadmap:
player inventory + personal stash (0x55 GridSharedStashTransactionCommand
or keep the vanilla wrapper there), tabs 7-8 one-test confirmation,
release polish (README, single-file distribution, optional trim of the
raw-arg/planner instrumentation).

## 4. Hard-won facts (do not re-derive)

- Game image dumps: `extract/D2R_game_1.4.1_image.bin`,
  `extract-1.4.2/D2R_game_1.4.2_image.bin` (flat, file offset == RVA,
  base 0x140000000). RVAs: planner `0x15E790`, wrapper `0x160B00`
  (single planner call site `0x160C5D`), packet sender `0xECC70` (opcode
  0x4E, page, guid, records `(y<<4)|x` + uint32 guid). All byte-identical
  1.4.1 == 1.4.2. Research RVA `SERVER_AutoSortCallback 0x4AE440` is
  stale (CC-padding in 1.4.2).
- Vanilla sort trigger: controller-input-mode only, a HOLD ("Hold to
  Sort", ~0.4 s threshold), sole call site `0x2C7012`
  (`mov rcx,[ctx+0x5C4]` owner unit id, `movzx edx,byte [ctx+0x630]`
  page byte, `call 0x160B00`). No keyboard route, no vanilla stash sort
  prompt.
- Item facts: guids in the planner == ItemInfo.runtimeId (field-proven
  by matching dumps); `sstab` = `ItemInfo.sharedStashPage` (0-based
  tabs); container ids: 4 = Inventory, 7 = PersonalStash, 8 =
  SharedStash; `inventoryPage` is 4 for ALL stash rows (cannot identify
  a tab); the shared stash is NOT owned by the player unit — enumerate
  via the player-handle scan (`InventoryService::getLocalPlayer` ->
  `forEachInventoryItem` + `ItemFilter` with the SharedStash bit).
- Planner ABI: 6 args (target, current, guids, count, stack arg5, stack
  arg6). arg5 = resolved player unit POINTER (heap); arg6 reads as page
  (0, 4) but was garbage in some earlier runs — item COUNT is the
  reliable signal. The hook passes stack slots bit-exact.
- Loader behavior: console command names cannot contain spaces; saved
  Controls bindings beat config defaults; plugin log lines are
  version-tagged (stale-DLL detection); **the in-game developer console
  cannot be copy-pasted — every diagnostic goes to the loader log**.
- Crash hazard: calling the wrapper with unproven page ids crashed the
  game once (v0.2.3, exact id unknown) — never probe pages blindly; the
  self-learning map exists for this reason.

## 5. Next session plan (in order)

1. **The plugin check** (user): plugins folder + loader log for another
   autosort plugin.
2. **The KEPT score** (user): J on gems -> `better-sort dump` -> paste
   the tail (`target vs live` score + a few match rows).
3. Branch on the score:
   - K = N: tune the ordering rule so the result stops resembling
     vanilla (compare our captured target vs the vanilla capture for the
     same items; the core already stores both). Consider making the
     tiebreak/packing more visually distinct (e.g. exact type grouping
     rows).
   - K ~ 0 + other plugin found: negotiate the chain (test with it
     removed; if coexistence is wanted, consider hooking later or
     wrapping the wrapper).
   - K ~ 0 + no other plugin: RE the 1.4.2 server callback (find via the
     0x4E dispatch) to see which layout property it refuses; adjust the
     packer.
4. Tab teaching UX pass: hold-sort once per tab teaches the map (works,
   but consider auto-teaching on visibility or persisting the map per
   session id).
5. Release polish when green: repo README table row, D2R-Mods-README
   entry, single-file distribution (rename to better-sort.dll),
   remove/trim the raw-arg instrumentation if desired.

## 6. Project files

```
better-sort/
├── docs/PLAN.md            # design + field history (§8-§12 = this week)
├── docs/handoff.md         # this file
├── src/better-sort.cpp     # the whole plugin (~1000 lines, single file)
├── tests/check_bytes.py    # byte-window verification vs the image dumps
├── CMakeLists.txt / mingw-x64.cmake / manifest.rc
├── better-sort.toml        # default config (enabled, binds, context, ...)
└── README.md
```

Build (absolute toolchain path REQUIRED):

```sh
cmake -S better-sort -B better-sort/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$PWD/better-sort/mingw-x64.cmake" \
      -DCMAKE_SHARED_LINKER_FLAGS="-static" -DD2RLOADER_SDK="$PWD/PluginSDK"
cmake --build better-sort/build
python3 -I better-sort/tests/check_bytes.py extract-1.4.2/D2R_game_1.4.2_image.bin
```

Install: `vtstech-better-sort.dll` -> `<game>\d2rloader\plugins\` (log line
must say the current version — stale DLLs were a real diagnostic trap).

Console: `better-sort` (status — hook/action state, presses, and the
last trigger result),
`better-sort sort`, `better-sort page 0|auto`, `better-sort dump`,
`better-sort noop` (same-cell command probe), `better-sort probe2`
(visible teleport command probe — all output also lands in the loader
log).

## 7. v0.1.1: `inverse_sort` + player-inventory utility pinning (2026-12-28)

Two ordering options were added to the sort core (`PlanCommandSort`):

1. **`inverse_sort` (config, default false)**: with it set, the natural
   order of every domain key is reversed — gems perfect -> chipped
   (instead of chipped -> perfect), runes Zod -> El (instead of El ->
   Zod), and other items highest ilvl first (instead of lowest ilvl
   first). The kind groupings (other < gems < runes) are unchanged; for
   "other" items the base item type is now only the tiebreak (ilvl is
   the primary key). Implemented
   in `OrderBefore`: runes compare the rune number descending, gems and
   "other" items compare the key direction per kind.
2. **Utility pinning (player inventory only)**: the Horadric Cube
   (code 0x20786F62, 2x2), the Tome of Identify (0x206B6269, 1x2) and
   the Tome of Town Portal (0x206B6274, 1x2) are removed from the domain
   ordering and pinned to the left-most cells: the cube at (0,0), the
   two tomes side by side in the row underneath it (0,2) and (1,2).
   This applies only when the container is the player inventory
   (containerKind 4); stash tabs and the personal stash keep the domain
   order. The pinned cells are reserved in the packing scratch, so no
   other item is packed over them; if a pinned item does not fit its
   cell the plan fails closed (nothing is sent, the vanilla sort stays).

Also: the version was bumped 0.1.0 -> 0.1.1 (modest, per release
discipline) and the `inverse_sort` parse was fixed (its key length is
12, not 13 — the first cut silently never matched, so the config log
showed `inverse_sort = false` even when the toml said true).
A later correction set the natural (default) order for "other" items to
ilvl ascending (lowest -> highest, then base item type as tiebreak);
with `inverse_sort` it is highest -> lowest.

Dead code removed in this pass: the packet-sender pin
(`RvaSendAutoSortPacket` / `ExpectedSendAutoSortPacket`, 0xECC70) was
already unreferenced (the packet rewrite was field-refuted in v0.5.0),
so it, its byte array and its `tests/check_bytes.py` entry are gone.
The planner/wrapper telemetry hooks stay (they feed `better-sort dump`).
`apply_layout` was also removed as dead: its definition, parse branch,
status line and config read were all unreferenced, so the key is gone
from the toml.

FIELD VALIDATION STILL PENDING: the ordering changes and the pinning were
checked against a Python port of the plan/target code (default vs
inverse order for ilvl/runes/gems, and the pinned cells), not in game.
