# Handoff: auction-house plugin source modularization

## Status (2026-12-17)
DONE, CLEAN-BUILD VERIFIED (mingw-w64 cross, fresh build dir). The 159 KB
monolithic `plugin/src/auction_house.cpp` (3576 lines) is gone, replaced by
focused modules. The layout work (List / "Buy selected" button move, the 4
currency dropdowns in 2 rows of 2) was DEFERRED as agreed.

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
- `tests/layout_dump` (g++ -I../src) still builds and emits the same panel
  JSON as before; `plugin/src/ah_layout.h` untouched.

## Notes / leftovers
- The stale `plugin/build/` directory still references the old
  `src/auction_house.cpp.obj`; re-run the configure command there to
  regenerate it.
- Original monolithic source still recoverable from `R0-src.zip` ..
  `R3-src.zip` (the workspace copy was deleted).
- Code-preservation check: every function/struct/global of the original is
  present exactly once (types/globals in the header/ah_globals.cpp,
  function bodies in the module files).
- Deferred (not done, per your instruction): the List / "Buy selected"
  button move to the bottom of the panel art and the 4 currency dropdowns
  in 2 rows of 2 (each currency dropdown needing its own quantity
  dropdown).