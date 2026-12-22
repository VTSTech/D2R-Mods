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
  wrapper selects the grid by **(owner unit id, page byte)**:
  | Call | Grid |
  |---|---|
  | `(playerId, 0)` | player inventory (10x4) |
  | `(playerId, 4)` | personal stash (10x10, container 7) |
  | `(proxyId, 4)` | shared stash tab with page id 4 — FIELD-PROVEN to be sstab 1 (gems) |
  The proxy id is the `owner` of the focused tab's items (resolved via a
  filtered `forEachInventoryItem` probe, `sstab == ContainerView.tab`).
- **Sort core** (in the planner hook, after the original planner
  returns): enumerate -> match guids -> stable sort (base code ASC, ilvl
  DESC, current position ASC) -> first-fit pack (w x h occupancy,
  geometry from `getContainerInfo`, fallbacks inv 10x4 / stash 10x10) ->
  overwrite every target slot. Field log: `layout applied: 67 items (67
  moved), grid 10x10`. Fail-open: any problem keeps the vanilla layout.
- **Two hooks live**: planner `0x15E790` (sort core + layout capture +
  raw stack-arg capture) and wrapper capture `0x160B00` (logs every
  call's unitId+page — including our own trigger's calls).

## 2. The ONE open issue: "layout applied" but the result looks vanilla

Field evidence: the core runs and writes 67 new positions; the user
moved 1-2 items out of place, pressed J, and the tab ended up looking
like a vanilla sort. Two suspects:

1. **Hook-chain overwrite (prime suspect)**: ANOTHER plugin (ruffdood's
   AutoSort — the source of all this research) hooking the same planner
   after us. Its documented design: call the original (through our hook)
   then overwrite the complete target array with its own layout. Last
   writer wins. **ASK THE USER / CHECK**: is there an AutoSort plugin in
   `<game>\d2rloader\plugins\` besides better-sort, or autosort lines in
   the loader log at startup?
2. **Applied-then-reverted server-side**: the client applies optimistically;
   the host refuses our layout and resyncs (items snap back to pre-sort).

**Discriminator (v0.3.4+, already shipped)**: press J on the gems tab,
then run `better-sort dump`. The log ends with
`target vs live: M/N matched, K kept our layout` plus per-item
`live (x,y) tgt (x,y) KEPT/moved-on` rows.
- `K = 67` -> our layout applied and kept; the "looks vanilla" impression
  is an ordering-rule tuning matter (compare our target vs the vanilla
  capture for the same items and adjust the ordering/packing rule).
- `K ~ 0` -> our layout never survived: if another autosort plugin is
  installed, that's the cause (remove it or negotiate the chain — e.g.
  register our hook later, or hook at a different level). If none is
  installed, it's the server revert: next step is finding the 1.4.2
  server callback (research RVA `0x4AE440` is stale — CC-padding in the
  1.4.2 image; locate via the opcode 0x4E dispatch table) and reading
  what it validates about the layout.

## 3. The tab -> page map (self-learning, v0.3.5)

The wrapper's page byte encodes WHICH shared stash tab. Known:
`sstab 1 (gems) -> page 4`. Unknown: the other tabs (runes = sstab 2,
charms = sstab 0, ...).

v0.3.5 makes this self-learning: the wrapper capture hook reads
`ContainerView` at call time and records `(focused tab -> page)`; the
trigger refuses unmapped tabs with "hold the controller sort once on
this tab" (the refusal returns Ignored so vanilla fires and teaches the
map), then J works on that tab for the session. The map is runtime-only
(unit ids change per session). `better-sort dump` prints the learned
map.

CAUTION learned the hard way: while a tab is unmapped, pressing J sorts
NOTHING on that tab (refusal) — but in v0.3.2-v0.3.4 the hardcoded page
4 sorted the GEMS tab from any tab's focus (the user's "rune tab did not
sort" was us sorting gems behind their back).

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
