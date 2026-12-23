# BetterSort — handoff (2026-12-22, after the v0.3.5 session)

State: v0.3.5 built and byte-verified, field-tested through the trigger
completion. ONE open issue remains before the plugin is done: the sort
core runs and writes layouts, but the visible sort result still looks
like vanilla. This document carries everything needed to continue
without re-deriving the investigation. PLAN.md sections 8-12 hold the
full field-history; this file is the curated version.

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

## 2. RESOLVED: "layout applied but looks vanilla" = base-empty hook-time facts

The v0.3.7 field run settled everything:

- The **plugins folder is clean** (auction-house, items-toggle, legacy169,
  better-sort, palette37, pyre-perf, stepped-zoom — no rival sort plugin).
  v0.3.7 auto-logs this at every load.
- The **KEPT score said `13/13 matched, 12 kept our layout`** — our layout
  LANDS and persists. No overwrite, no server revert.
- The real bug: for the sstab-3 sort, our core's target layout was
  IDENTICAL to the pre-existing arrangement — the pack followed the
  planner's slot order. Cause: **enumerations inside the wrapper's sort
  flow return base-empty ItemInfo copies (code = 0, ilvl = 0)** — a
  known D2R-plugin data-availability pitfall — so every sort key
  collapsed and the "stable tiebreak" preserved vanilla's order. Widths
  and heights still came through, which masked the bug (the packing
  respected 2-wide shapes).
- **Fix (v0.3.8)**: the trigger enumerates BEFORE calling the wrapper —
  outside the sort flow, where full ItemInfos come through (proven: the
  dump command shows real codes/ilvls) — and stashes the facts
  (`g_sortItems`, filled by `SortProbeCallback`/`ProbeSortFacts`). The
  planner hook matches its guids against the stash; no mid-sort
  enumeration. A vanilla controller hold has no fresh stash and passes
  through vanilla (fine — J is the better-sort path).
- Residual oddity to watch: in the v0.3.7 run one item (vbt, sstab 3)
  stayed at its original cell instead of moving to our target — a
  single-item move that did not apply. Watch for stragglers with the
  fixed ordering; if they appear consistently, instrument the move path.

## 3. Per-tab model CONFIRMED

`ContainerView.page` as the focused-tab id held for ALL NINE tabs
(2026-12-23: page 0..8 -> sstab 0..8; per-tab proxy unit ids 2,3,4,5,6,
7,8,9,A; item counts 18/67/34/13/11/17/6/2/1; empty tab 9 refused
correctly). Both binds sort every tab. The old tab->page map idea is
dead: the page byte is constant 4 for all stash grids; the tab follows
the owner unit id.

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

Install: `libbetter-sort.dll` -> `<game>\d2rloader\plugins\` (log line
must say the current version — stale DLLs were a real diagnostic trap).

Console: `better-sort` (status), `better-sort sort`, `better-sort page
0|auto`, `better-sort dump` (all output also lands in the loader log).
