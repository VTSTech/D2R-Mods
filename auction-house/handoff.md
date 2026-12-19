# Handoff: auction-house plugin source modularization

## Status (2026-12-17)
DONE, CLEAN-BUILD VERIFIED (mingw-w64 cross; fresh-dir and in-place builds). The 159 KB
monolithic `plugin/src/auction_house.cpp` (3576 lines) is gone, replaced by
focused modules. The layout work is DONE: List / "Buy selected" buttons at
the bottom-left inner corner of the art, and the 4 currency dropdowns in
2 rows of 2 (each currency dropdown with its own quantity dropdown, "None"
as the last currency option). Multiple-currency listing support (plugin
IntentRequest.entries, DoListGrid sending "entries", server r14 entries
storage, and the one-entry-per-line price_display with human-readable unit
names) is also done; payout items without snapshots are created
identified (stateFlags fix). Auto-sync after create/buy/claim: creating an
auction (list cursor / list grid), buying an auction (buy) and completing
a claim (claim) each follow with an automatic sync (the worker enqueues an
Intent::Sync right after processing such an intent). Chained (internal)
intents are excluded via the new IntentRequest.chained flag; DoBuy
enqueues its sync before the chained claim intent, so the bought claim is
in the local cache when DoClaim runs (it looks claims up there). Version
bumped to 0.1.2.
Auto-register: the server's /v1/register no longer requires an invite
code (a supplied one must still match), the website form dropped the
invite field, and the plugin gained /ah register <name> (registers,
saves token + name into the config TOML via TomlSetString +
WriteConfig), /ah help, and a registration status/name in /ah status.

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
- Auto-sync after create/buy/claim: `IntentRequest` gained a `chained`
  flag (internal intents, e.g. the claim a buy chains); `DoBuy` enqueues
  the Sync intent before the chained claim intent; `WorkerProc` enqueues
  a Sync intent after ListCursor/ListGrid/Buy/Claim intents (chained
  ones skipped). Version bumped to 0.1.2.
- Registration without invite code: `Intent` gained `Register`;
  `IntentRequest` gained `registerName`; `DoRegister` (ah_commands.cpp)
  calls `POST /v1/register` with `{name}`, then saves the returned
  token + name into the config TOML (`TomlSetString` + `WriteConfig`).
  `OnAhChat` gained `/ah help` and `/ah register <name>` (registration
  needs no game; status/help/register are allowed without a token, the
  other commands require one). Version bumped to 0.1.3.

## Verification
- Clean configure + build (fresh dir, mingw-w64, `-G Ninja`, D2RLOADER_SDK=
  /home/vtstech/workspace/d2r/PluginSDK): 51/51 steps, 0 errors.
- Reconfigure + build in the existing `plugin/build` (stale obj references
  gone): 7/7 steps, 0 errors.
- `libauction-house.dll` produced (2,025,813 bytes); imports KERNEL32,
  msvcrt, WINHTTP; loader exports present.
- Only warning: pre-existing `EnsureConfig` nodiscard (-Wunused-result) in
  ah_entry.cpp:192.
- `tests/layout_dump` (g++ -I../src) rebuilt; panel JSON valid. The
  layout JSON changed: heading rect 5px taller, List/Buy button y=1150/1250,
  quantity dropdown states 1..40, second dropdown pair at x=584, and the
  currency dropdown "None" option moved to the end (index kCurrencyChoiceCount).

## Notes / leftovers
- Original monolithic source still recoverable from `R0-src.zip` ..
  `R3-src.zip` (the workspace copy was deleted).
- Source snapshots: `R8-src.zip` (auto-sync change, intermediate),
  `R9-src.zip` (auto-sync change, final), `R10-src.zip` (registration
  without invite code, intermediate) and `R11-src.zip` (current plugin
  sources, v0.1.3).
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
- Panel background vs tiling: the panel backdrop is now ImageWidgets
  (filename `PANEL/chat/chatdropdownframe`) -- scaled (rect scale 1.25)
  instead of tiled: `Backdrop` covers the panel rect (0,25,1500x1500)
  and `BackdropFill` (0,786,1500x739) covers the rest. The escrow slot
  cells (Cell_0_0.., ImageWidget, filename
  `PANEL\loot_filter\slot_select`) are single slot sprites displayed
  at 106x106 (rect scale 1.61 over the 68x68 natural size).
- Socketed contents (runewrows / jewelled gear) cannot be expressed in a
  snapshot; the plugin refuses such items at listing time in both the
  cursor path and the escrow (drag-and-drop grid) path (DoListGrid aborts
  if any collected escrow item has socketedItemCount > 0).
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

## Panel row display for multi-currency listings (2026-12-18)

The F8 market panel expands each listing with N price entries into N
row lines: the first row is the listing line (first entry in the price
slot, then `  --  ` + seller), the remaining entries become their own
rows. Only the first row of a listing keeps its
checkbox (row.id); the extra rows have id 0, so exactly one checkbox
per listing. No space padding at all: each row's text is split
into two widgets (ah_layout.h segment 3, per row i):
RowText_i (x=340, y=160+i*50, width 220) carries the row's
titleLine ("#id  title  --"), and RowCurrency_i (x=870,
y=160+i*50, width 550) carries the row's currencyLine (the
first price + "  --  " + seller for main rows; bare price
lines for the extra rows). Every RowCurrency_i starts at x=870,
so all currency text aligns at the same pixel regardless of
title length or font metrics (the game font is proportional;
space-count padding cannot align pixel columns). The task row
pool copies titleLine into task.rowLines[i] and
currencyLine into task.rowCurrencies[i]; OnUiApplyPanel sets
the RowText_i text from rowLines[i] and the RowCurrency_i
text from rowCurrencies[i]. `AhSplitLines`
(ah_runtime.cpp, declared in ah_plugin.h) splits the
server's newline-separated price_display.

Row pool: all rows are now built (the old 12-cap on row collection
was removed). The task row pool shows a 12-row *window* of the full
row list: rows [g_rowOffset, g_rowOffset+12). g_rowOffset is global
row index 0 by default; `AhClampRowOffset` (ah_commands.cpp) keeps
the window inside the list (offset in [0, max(0, total-12)]). The
task rows are filled by `AhTaskFillWindow` (ah_commands.cpp) from
the window; slots past the window stay empty (id 0, no checkbox).
A row slot i displays global row g_rowOffset+i, so the Select
command bound to slot i is "Select<g_rowOffset+i>" and the
selection toggle compares the global row index.

Pagination (no scrollbar, per request): the layout has a "+" button
(NextButton) and a "−" button (PrevButton), both ButtonWidgets.
The ModalButton sprite is too large for the gap between the row
area and the create section, so the buttons now use small
game-data arrow sprites (in
`/home/vtstech/workspace/d2r/d2r_data/data/hd/global/ui/panel/stash/`):
NextButton -> `stash_rightarrow`, PrevButton -> `stash_leftarrow`
(filename "PANEL/stash/stash_rightarrow" /
"PANEL/stash/stash_leftarrow"). Their rects are
NextButton x=340, y=745; PrevButton x=390, y=745 (distinct so the
two do not overlap). OnUiApplyPanel binds NextButton -> "Next",
PrevButton -> "Prev", and sets NextButton visible iff
g_rowOffset+12 < total rows, PrevButton visible iff g_rowOffset > 0.
The Next/Prev commands adjust g_rowOffset by ±12 (clamped) and
enqueue an Intent::Window (new intent kind; ah_plugin.h enum + worker
switch case) so the window refresh runs on the worker thread
(RefreshMarketWindow in ah_commands.cpp rebuilds the task from
g_market and schedules OnUiApplyPanel). The refresh is enqueued only
when the offset actually changed (Prev at the top is a no-op).
RefreshMarketWindow's task status reads "market (rows S..E of T)". That
status (the window info) is shown on the Status widget only for 10
seconds: g_statusOverride/g_statusOverrideUntil are set by RefreshMarketWindow
(valid until GetTickCount()+10000), and OnUiApplyPanel shows g_statusOverride
while it is valid, otherwise the default status (g_defaultStatus, stored from
the last DoPanelBrowse statusText). The worker loop (WorkerProc) clears
g_statusOverride/g_statusOverrideUntil once GetTickCount() passes
g_statusOverrideUntil and enqueues an Intent::Panel (DoPanelBrowse) so the
Status widget reverts to the default status without any user action.
Select clicks and the Select redraw are window-aware (slot i shows
global row g_rowOffset+i).

Layout: CreateLabel y=750 -> 800; dropdown pairs 810/910/1010/1110
-> 840/940/1040/1140. List/Buy buttons stay at y=1400. Row widgets
RowSel_0..11 / RowText_0..11 / RowCurrency_0..11 at y=160..710
(pitch 50); RowText_i x=340 (width 220), RowCurrency_i x=870
(width 550).

## Split-widget row display (2026-12-19)

The F8 market panel row text is split into two widgets per row
(ah_layout.h segment 3): RowText_i (x=340, y=160+i*50, width
220) carries the row's titleLine ("#id  title  --") and
RowCurrency_i (x=870, y=160+i*50, width 550) carries the row's
currencyLine (the first price + "  --  " + seller for main
rows; bare price lines for the extra rows). All currency text
therefore starts at x=870 on every row, regardless of title
length or font metrics (the game font is proportional; space
padding cannot align pixel columns). MarketRow is
{id, titleLine, currencyLine, tooltip}; PanelApplyTask gained
rowCurrencies[12][256]; AhTaskFillWindow copies
titleLine -> rowLines[i] and currencyLine -> rowCurrencies[i];
OnUiApplyPanel sets the RowText_i text from rowLines[i] and
the RowCurrency_i text from rowCurrencies[i] (the Select
redraw in ah_runtime.cpp syncs both as well). Version reset
to 0.1.0 for the first public release.

## Cursor-hold listing flow (staged for removal)

The cursor-hold listing flow is staged for removal, not removed: `Intent::ListCursor`,
`CursorSnapshotTask`, `OnUiCursorSnapshot` (ah_tasks.cpp), `DoListCursor`
(ah_commands.cpp) and the `/ah list <amount> <unit>` command path in ah_entry.cpp
are kept for now, each marked with a `// STAGING FOR REMOVAL:` comment. The intended
listing flows are the escrow grid (drag-and-drop) and the direct from/to inventory
destroy/create flows. The server's empty-market help no longer mentions holding an
item on the cursor.
