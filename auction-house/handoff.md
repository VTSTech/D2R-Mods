# Handoff: auction-house plugin source modularization

## Status (2026-12-17)
DONE, CLEAN-BUILD VERIFIED (mingw-w64 cross, fresh build dir). The 159 KB
monolithic `plugin/src/auction_house.cpp` (3576 lines) is gone, replaced by
focused modules. The layout work is DONE: List / "Buy selected" buttons at
the bottom-left inner corner of the art, and the 4 currency dropdowns in
2 rows of 2 (each currency dropdown with its own quantity dropdown, "None"
as the last currency option). Multiple-currency listing support (plugin
IntentRequest.entries, DoListGrid sending "entries", server r14 entries
storage, and the one-entry-per-line price_display with human-readable unit
names) is also done; payout items without snapshots are created
identified (stateFlags fix).

## What changed
- `plugin/src/auction_house.cpp` deleted.
- New modules in `plugin/src/`:
  - `ah_plugin.h` — shared declarations: the include block, all data types
    (Config, ItemSnapshot, Currency, Claim, Payout, PendingListing, MarketRow,
    HttpResult, TaskBase + task structs, JournalEntry, IntentRequest, the
    `enum class Intent`), extern globals, every function prototype, and the
    `ScheduleAndWait` task template (moved here because it is a template and
    must be visible to every module that instantiates it).
  - `ah_globals.cpp` — global state (config, sync caches, locks, intent
    queue, panel/page handles, worker thread, context).
  - `ah_core.cpp` — config load, item snapshots + canonical JSON/fingerprint,
    create specs (MakeItemSpecFromSnapshot, AugmentSnapshotAffixes,
    MakePlainRestoreSpec), HTTP helpers (Widen, ParseServerUrl, BlockingHttp,
    AhAppendLog).
  - `ah_tasks.cpp` — task plumbing and the UI/game task callbacks
    (OnUiDeliverMessage, PostConsole, OnUiCapturePlayer/CapturePlayer,
    OnUiCursorSnapshot, OnGameScanFingerprint, OnGameExtract,
    OnGameExecuteClaim, OnGameMaterializePayout, OnUiApplyPanel,
    OnGameCollectEscrow, OnUiCaptureTooltips, OnGameDestroyHandle).
  - `ah_runtime.cpp` — journal (JournalPath/LoadJournal/SaveJournal,
    AhFirstLine, AhRowTextName/AhRowButtonName), intents
    (EnqueueIntent/PopIntent), dispatch (OnGameplayEvent, OnPanelKey,
    OnUiMessage), WorkerProc, ParseJsonBody, DoSync.
  - `ah_commands.cpp` — quoted, HaveItemByFingerprint, ReplayJournal,
    CompleteClaim, DoListCursor, FindClaim, DoClaim, DoDefer, DoPayout,
    MaterializePayout, DoCancelListing, DoCancelClaim, OnUiApplyPanel,
    DoPanelBrowse, DoBuy, DoListGrid.
  - `ah_entry.cpp` — OnAhChat, AuctionHouseInfo, D2RLoaderGetPluginInfo,
    D2RLoaderLoadPlugin, D2RLoaderUnloadPlugin.
- Redundant forward declarations dropped (the `MakeItemSpecFromSnapshot`
  decl near the top and the `Do*`/`quoted` decl block before DoSync); the
  `ScheduleAndWait` template definition moved from ah_tasks.cpp into
  ah_plugin.h; `AuctionHouseInfo` moved into ah_entry.cpp.
- `plugin/CMakeLists.txt` source list updated accordingly.
- `plugin/README.md` gained a "Plugin source layout" table.

## Verification
- Clean configure + build (mingw-w64, `-G Ninja`, D2RLOADER_SDK=
  /home/vtstech/workspace/d2r/PluginSDK) in a fresh dir: 51/51 steps, 0 errors.
- `libauction-house.dll` produced (1,930,390 bytes); imports KERNEL32,
  msvcrt, WINHTTP; loader exports present.
- Only warning: pre-existing `EnsureConfig` nodiscard (-Wunused-result) in
  ah_entry.cpp:191.
- `tests/layout_dump` (g++ -I../src) rebuilt; panel JSON valid. The
  layout JSON changed: heading rect 5px taller, List/Buy button y=1150/1250,
  quantity dropdown states 1..40, second dropdown pair at x=584, and the
  currency dropdown "None" option moved to the end (index kCurrencyChoiceCount).

## Notes / leftovers
- The stale `plugin/build/` directory still references the old
  `src/auction_house.cpp.obj`; re-run the configure command there to
  regenerate it.
- Original monolithic source still recoverable from `R0-src.zip` ..
  `R3-src.zip` (the workspace copy was deleted).
- Code-preservation check: every function/struct/global of the original is
  present exactly once (types/globals in the header/ah_globals.cpp,
  function bodies in the module files).
- Done since the original handoff: the List / "Buy selected" button move
  (List y=1150, Buy y=1250, bottom-left inner corner of the art), the 4
  currency dropdowns in 2 rows of 2 (pair 2 at x=584; quantity lists are
  1..40), the "None" currency option placed last (index kCurrencyChoiceCount)
  to match the selection-index convention, multiple-currency listings
  (plugin IntentRequest.entries; DoListGrid sends "entries" when more than
  one; server r14 stores entries_json), price_display rendered one entry
  per line with human-readable unit names, and identified:true for
  no-snapshot payout item creation. Deferred: Tasks 3/4 (extra dropdown
  pairs below).

## Design fundamentals (bootstrap for future sessions)

Layouts, forms and websites in this project are built from explicit pixel
rects in the layout JSON (dump with `plugin/tests/layout_dump`); never
center or overlap by guess. Rules of thumb:

- Every widget position comes from its rect in the layout JSON; verify
  overlap/spacing with `tests/layout_dump` output before shipping.
- Consistent spacing (e.g. ~40px between stacked buttons); anchor to panel
  edges/corners; keep a clear margin from widget bounds.
- A payload that can hold several entries (listing prices) renders one
  entry per line, each as `amount Display Name` (unit code stripped from
  display names); the HTML view renders newlines as `<br>` *after* HTML
  escaping.
- Deterministic recreation: when a payout has no snapshot, create basic
  items with `stateFlags = ItemStateIdentified` (no-snapshot fallback
  branches in `OnGameMaterializePayout`).
- Docs stay in sync: PROTOCOL.md (endpoints + display format), README.md
  (usage), handoff.md (status, layout facts, and these fundamentals).
