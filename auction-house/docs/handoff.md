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
    OnGameScanFingerprint, OnGameExtract,
    OnGameExecuteClaim, OnGameMaterializePayout, OnUiApplyPanel,
    OnGameCollectEscrow, OnUiCaptureTooltips, OnGameDestroyHandle).
  - `ah_runtime.cpp` — journal (JournalPath/LoadJournal/SaveJournal,
    AhFirstLine, AhRowTextName/AhRowButtonName), intents
    (EnqueueIntent/PopIntent), dispatch (OnGameplayEvent, OnPanelKey,
    OnUiMessage), WorkerProc, ParseJsonBody, DoSync.
  - `ah_commands.cpp` — quoted, HaveItemByFingerprint, ReplayJournal,
    CompleteClaim, FindClaim, DoClaim, DoDefer, DoPayout,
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
  a Sync intent after ListGrid/Buy/Claim intents (chained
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
- Socketed contents (runewords / jewelled gear) ARE expressed in snapshots
  since v0.2.0 (see the 2026-12-22 section below). The plugin refuses to
  list an item only when its socketed contents could NOT be captured
  (services too old / read failure) -- DoListGrid aborts with a count of
  such items (CollectEscrowTask.uncapturedCount).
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

## Cursor-hold listing flow (removed in v0.1.1)

The cursor-hold listing flow is removed: `Intent::ListCursor`,
`CursorSnapshotTask`, `OnUiCursorSnapshot` (ah_tasks.cpp), `DoListCursor`
(ah_commands.cpp) and the `/ah list <amount> <unit>` command path in ah_entry.cpp
are gone, along with the remembered-price globals (`g_lastAmount`, `g_lastUnit`).
The intended
listing flows are the escrow grid (drag-and-drop) and the direct from/to inventory
destroy/create flows. The server's empty-market help no longer mentions holding an
item on the cursor.

## Socketed items and runewords (2026-12-22, v0.2.0)

Full plan + implementation notes in SOCKETED-ITEMS-RUNEWORDS-PLAN.md
(section 8); wire format in PROTOCOL.md. Short form:

- Snapshot format gains optional `sockets` (array of
  {"item": childSnapshot, "socket_index": 0..5}, stored sorted by index on
  both sides) and `runeword` ({"name_id", "record_id"}; the runeword's
  stats ride in the normal `stats` field). Absent keys = old snapshots,
  byte-identical canonical form and fingerprint.
- The SDK-free snapshot core lives in `plugin/src/ah_snapshot.h` (struct,
  AppendSnapshotJson, SnapshotFingerprint, SnapshotFromJson,
  SnapshotEqual); `plugin/tests/snapshot_dump.cpp` + `snapshot_check.py`
  cross-validate the plugin's real canonical bytes against the server's
  real validate/canonical/fingerprint (g++ -I../src, no SDK/Windows
  needed).
- Capture: `CaptureSnapshotContents` (ah_core.cpp) = base + one
  getItemDetails (stats AND runeword identity) + forEachSocketedItem per
  child (child stats via UnitService::toItemHandle). Returns false only
  when contents could not be captured; all sites refuse then (listing,
  scan/extract matching, claim flags mismatch).
- Recreation: `InsertSocketChildren` (ah_core.cpp) creates each child
  (deterministic seeds) and inserts via executeExistingItemTransaction,
  kind Place, Exact, one op per transaction, ascending socket order,
  owner = parent's ItemInfo.unit. Runeword snapshots zero the affix slots
  (prefixIds[0] is a name string ID there). Fidelity = full-snapshot
  fingerprint/deep equality. Destroy policies: escrow remove + extraction
  use DestroyContents; payment inputs keep RejectIfNotEmpty.
- Server: validate_snapshot accepts/validates the new keys (bounds, unique
  indices < socket_count, sorted storage, depth-1 children); 11 tests
  pass, including socketed listing/roundtrip/validation suites.
- Field-test checklist (live 1.4.2): create-with-sockets commits; Exact
  inserts with socket gaps; runeword re-formation on the last insert;
  transaction outputs with socketCount > 0 (fallback ladder covers
  refusal); getItemDetails on socket children.

## Plugin update check + release rule (2026-12-22)

- The server carries the current released plugin version in
  `DEFAULT_CONFIG["plugin_version"]` (ah_server.py; override via
  server_config.json) and returns it in every `/v1/sync` response as
  `plugin_version`. Field-test finding that motivated it: two DLLs in the
  plugins folder (`libauction-house.dll` AND a renamed
  `auction-house.dll`) meant an old build silently kept answering /ah,
  with socketed listings misreporting "drag an item into the escrow grid
  first" and nothing in any log.
- Plugin side: DoSync parses `plugin_version` and compares it against the
  plugin's own version (`AhPluginVersion()`, ah_entry.cpp; numeric
  dot-compare in `AhVersionLess`, ah_runtime.cpp). When the server is
  newer, the plugin posts ONE console/chat line per server version
  ("UPDATE AVAILABLE -- the server expects plugin X, you run Y"); a plugin
  ahead of the server (dev) stays quiet. `/ah status` now shows
  `plugin v0.2.0`.
- Release rule (README, Install): keep exactly ONE dll in
  `<game>\d2rloader\plugins\`; rename the build output to
  `auction-house.dll` and delete older copies. The plugin logs
  `auction-house X.Y.Z loaded` as the FIRST line of auction-house.log at
  load -- that line tells you which build is actually running.
- Deployment note: plugin and server ship this together; an old server
  (no `plugin_version` in sync) just means no update check, and an old
  plugin ignores the new sync field.

## Item display names (2026-12-22)

Field finding: a listed socketed item displayed its raw code. Root cause
was server-side (server/ah_names.py + the listing-create resolution):

- `resolve()` returned the raw code as a last resort (truthy), and it ran
  FIRST -- so the plugin's real tooltip name (`item_name`, the game's own
  name captured at listing time) was never consulted. Now the resolver
  returns None when it cannot beat the code (its docstring's claim), and
  the priority is tooltip > resolver > code.
- `_affix_name` looked up column "Name" in a LOWERCASED header dict --
  magic affix names never resolved. Fixed (column key "name"); magic names
  now compose in the game's order: "[prefix] base [suffix]" (suffix-only
  items no longer render "of Health Cap").
- `_row_name` used naive positional indexing, but uniqueitems.txt embeds
  section header rows ("Elite Uniques") and its *ID column does not agree
  with either raw or filtered row positions (Harlequin Crest: *ID 248, raw
  data row 249, filtered position 246). Now: exact *ID match first,
  filtered positional second, junk rows never returned. FIELD CHECK
  (open): list one real unique/set item and compare the stored item_name
  with the game tooltip; if it mismatches, swap the two rules' order.
- `load_config()` (ah_server.py) now writes the MERGED config back to
  server_config.json when the file lacks keys that DEFAULT_CONFIG has
  (same pattern as rates.json): new keys like `plugin_version` materialize
  on the next restart instead of applying silently. Note this also
  surfaces `allow_self_buy` in the file -- set it false before release.
- The local repo's server/excel/ lacks gems.txt (armor/weapons/misc +
  affix/quality tables present). Runes resolve from misc.txt ("Mal Rune");
  gem BASE codes need gems.txt copied from the game dump.
- Existing listings keep the name stored at create time; void + relist an
  item to get the improved name.

## Fidelity ladder + reconcile standards (2026-12-22 field findings)

Field finding: a voided socketed listing's return payout re-rolled 1000
times, "could not match", and delivered an item that in fact matched. Root
cause: the ladder verifications had been switched to SnapshotEqual (the
STRICT escrow-fingerprint equality, including seeds and durability) --
fields the recreation ladder CANNOT control. maximumDurability is a seed
roll (the create spec can only force the CURRENT durability), and the
re-roll tier creates with random seeds BY DESIGN. Byte identity is the
escrow standard, not the ladder standard:

- `SnapshotEqualGameplay` (ah_snapshot.h): identity, quality row, affix
  ids, stat VALUES, sockets (recursive), runeword identity -- ignoring
  generationSeed/itemSeed/durability/maximumDurability (and itemLevel,
  like the pre-socket ladder). Used by the payout ladder
  (verifyAgainstSnapshot) and the claim fallback ladder (snapshotMatches).
  `SnapshotEqual` stays the escrow/fingerprint standard. The harness
  (snapshot_dump.cpp) asserts the distinction natively.
- Related exactly-once hole closed: a drift-delivered item (random-seed
  fallback tier) has a different strict fingerprint, so the crash
  reconcile (HaveItemByFingerprint) would miss it, drop the journal entry
  and RE-OFFER the claim (double payment). The fingerprint scan now also
  accepts a gameplay-equal match against the expected snapshot:
  JournalEntry + journal file gained an optional "snapshot" field, and
  all HaveItemByFingerprint call sites (ReplayJournal, DoClaim, DoSync
  claim loop) pass the parsed claim snapshot.
- `ah cancel` / `ah claim cancel` / `ah payout` now enqueue an automatic
  sync right after (like list/buy/claim) -- a cancelled listing's return
  payout previously only appeared on the next poll.

## Display-name + rate-display fixes (2026-12-22, v0.2.1)

Field finding from listing #35 on the live site ("3Socketed (2)..." as the
item cell, "1 r02" as the price):

- GAME TOOLTIPS FOR GRID ITEMS can start with a COLOR-CODE-ONLY line
  (D2R's U+E07E glyph + digit), so the raw tooltip first line was "3" --
  stored as item_name and rendered before the tooltip block. The plugin now
  strips D2 color codes (U+E07E+digit and classic \xFFc+digit) and picks
  the first tooltip line that still carries a letter (AhCleanItemName,
  ah_core.cpp); with no usable line it omits item_name and the server
  resolves from the excel tables. The server applies the same sanitation
  (clean_item_name in ah_server.py) to every incoming item_name.
- THE LIVE rates.json PREDATES DISPLAY NAMES: stored entries win the merge,
  so "display": "r02" persisted and both the website and the plugin market
  rows showed "1 r02" instead of "1 Eld (r02)". load_rates now regenerates
  display strings that are missing or equal the bare code (VALUES remain
  user-tunable); gems worked because their entries were added after the
  display column existed.
- The fidelity ladders skip the re-roll tier when the snapshot has NO
  affix slots (white socketed bases, runewords): 1000 re-rolls of an affix-
  less base are 1000 identical creates. Reroll (and bare) also skip for
  runeword snapshots. Drift logs now carry a CAUSE ("fidelity drift on ...
  cause: stat values (got N want M entries) / contents differ ... / base
  fields ...") so the next field test names the failing check directly.
- Plugin version bumped to 0.2.1 (the load line in auction-house.log now
  distinguishes this build from the 0.2.0 DLLs floating around).

## Socketed contents in the listing tooltip (2026-12-22)

Field confirmation: after the name/display fixes, listings rendered
correctly and rates translated ("Eld"), but the stored listing tooltip --
shown by the website AND the plugin market-row hover -- did not show WHAT
was socketed: the game's getItemTooltip for grid items stops at
"Socketed (2)" + base stats and omits the contents' lines entirely.

Fix is server-side (plugin/server ship together): listing create appends a
synthesized section from the escrowed child snapshots:

  Socket contents (2):
  socket 0: Eld Rune
  socket 1: Mal Rune

(socket_contents_tooltip in ah_server.py; child names resolve through
NameResolver.resolve -- magic jewels keep their affix names, runes resolve
from misc.txt). It also covers listings whose real tooltip capture failed.
Existing listings keep their stored tooltip: void + relist to get the
section. test_socket_contents_in_tooltip covers it (16/16).

## Tooltip priority flip + REV rule (2026-12-22, v0.2.2 / R20)

- VTSTECH RULE (also in memory): EVERY ah_server.py change bumps
  `REV = "Rxx"` at the top of the file. R19 -> R20 with the tooltip/
  synthesis changes; the sync payload (`server_rev`), website and
  `/ah status` carry it.
- The stored listing tooltip (website + plugin market-row hover) must show
  the game's real tooltip WITH the socketed contents' effects. The
  game-thread getItemTooltip build for grid items omits them, so the UI
  thread is now the PRIMARY capture (OnUiCaptureTooltips overwrites the
  game-thread text on success; that text only survives as fallback when
  the UI read fails). FIELD CHECK: hover the escrow item in game and
  compare with the listing's stored tooltip -- if the UI-thread build
  ALSO lacks the socket-effect lines, the next escalation is synthesizing
  effect lines from the child snapshots server-side (stat formatting via
  ItemStatCost).
- The payout/claim ladders delivered on attempt 1 after the tier fixes,
  but the drift log showed "contents differ (captured 2 socket(s),
  runeword 0 vs 0)" with no hint. AhSocketDiffHint (ah_tasks.cpp) now
  names the FIRST gameplay difference per child: socket INDEX the child
  landed in, child code, quality, stat VALUES (entry count), affix ids,
  or state flags. Next field test names the exact mismatch.
- Plugin v0.2.2; server R20.

## Name-line selection + socket-count suffix (2026-12-22, v0.2.3 / R21)

Field finding (listing #39): the UI-thread grid tooltip has the NAME LINE
AT THE BOTTOM (after the "Socketed (2)" header and stat lines), so the
plugin's front-to-back name scan picked "Socketed (2)" as the item_name.
The scan now runs BACK to front (last color-clean letter-bearing line).
The server appends the socket count to the stored name for socketed items:
"Superior Quilted Armor (12) (2)" -- (ilvl) comes from the game's own name
line, (N) = snapshot socket_count (total, matching the game's header).
Resolver-fallback names get the suffix too; plain items stay untouched.
test_socket_count_in_name covers it (17/17). Plugin v0.2.3; server R21.

## Row layout + leading-space fix (2026-12-22, v0.2.4 / R22)

Field finding: "Superior Quilted Armor (12) (2)" is the longest name yet;
VTSTech moved RowCurrency x 870 -> 975 but the title still collided, and
that listing's name showed an EXTRA LEADING SPACE.

- RowText (title) width 220 -> 630 (x=340..970, 5px clear of the currency
  at x=975): the title column now spans the full available width instead
  of relying on the overflow draw.
- Row separator shortened "  --  " -> " - " (titleLine and currencyLine).
- The leading "space" was an UNRECOGNIZED PUA COLOR GLYPH riding in the
  game's name line: AhCleanItemName only stripped the known U+E07E lead,
  and its hasLetter check treated any >=0x80 byte as text. It now drops
  EVERY PUA glyph (UTF-8 lead 0xEE = U+E000..U+F8FF) plus a following
  ASCII color digit; clean_item_name (server) strips the PUA range too,
  and the row builder trims a leading space defensively. Names from any
  glyph variant are clean on both sides.
- Plugin v0.2.4; server R22 (REV rule respected).

## /ah status lists pending work (2026-12-22, v0.2.5)

Field finding (buy flow test): when a claim stays pending, the user had no
way back to its number -- the sync notice fires once per session and is
SUPPRESSED for panel buys (DoBuy chains the claim itself and marks it
notified up front), so after a failed/deferred chained claim the claim #
was invisible. /ah status now lists the pending work with ids:

  auction-house: in game, server R22, plugin v0.2.5, registration: X,
  0 pending extraction(s) -- claims: #5 Harlequin Crest (2 Ber) --
  payouts: #3 r30 x2

(claims: id + name/fingerprint-prefix + price, capped at 4 entries with
"+N more"; payouts: id + code x qty; plain "no pending claims/payouts"
when empty). Plugin v0.2.5; server unchanged.

## Superior quality-record row (2026-12-22, v0.2.6)

Field finding (claim #7 log): the claim fallback ladder destroyed both
attempts with "contents differ: content difference not localized" -- every
CHILD field matched; the failing compare was the PARENT qualityRecordId.
The armor is SUPERIOR (quality 3): its record row pins the ED/durability
rolls, and the create spec uses RandomQualityRecord for Superior
(QualityRecordForCreate only forces rows for Inferior/Set/Unique), so a
recreation could NEVER equal the snapshot row. That refused every claim of
a Superior item outright (and the loose crash-reconcile missed returned
items).

- SnapshotEqualGameplay: quality_record_id is strict ONLY for Inferior(1),
  Set(5), Unique(7) -- the qualities whose create spec forces the row. For
  all other qualities the row is game-assigned and unpinnable, so a row
  mismatch no longer blocks the ladder (harness asserts both directions).
- NEW TIER (both ladders, first attempt): "forced-superior-row" -- the
  create spec carries the recorded row for Superior quality. If the loader
  accepts rows outside the documented Inferior/Set/Unique set, Superior
  items recreate EXACTLY; if it refuses, the tier fails and the ladder
  continues as before. FIELD CHECK: the log shows whether the tier commits.
- AhSocketDiffHint now checks PARENT-level fields when all children match:
  quality record row, identified, parent stats, runeword identity -- "not
  localized" only for seed/durability-only drift.
- The contents branch of both ladder verifiers now also runs for
  record-quality items WITHOUT sockets (a Unique row drift was previously
  invisible in the non-socketed path).
- Plugin v0.2.6; server unchanged.

## Claim #7, round two: stat-list ORDER (2026-12-22, v0.2.7)

Field finding: still refused, but the improved hint showed
"parent quality record -1 vs 7" -- which 0.2.6 had ALREADY relaxed for
Superior. The real blocker was one field deeper: SnapshotEqualGameplay
compared the parent stat list UNSORTED, and the game's item-owned list
order is not canonical (the ladder's own sorted stat check PASSED, then
the contents branch failed on order alone). Also answered by this log:
the forced-superior-row tier FAILED (createItem code 1, InvalidArgument) --
the loader refuses rows for Superior in the create spec, so exact Superior
recreation is not possible through the documented API and the row + its
stat rolls stay accepted drift (delivered items carry the drift warning).

- StatListsEqual (ah_snapshot.h): stat lists compare as multisets in
  SnapshotEqualGameplay (recursively). SnapshotEqual keeps exact order
  (the escrow canonical bytes bake the captured order in).
- AhSocketDiffHint: the row check now respects the record-quality rule and
  the parent stats check is order-insensitive.
- Harness asserts: reordered stats pass, reordered VALUE fails.
- Plugin v0.2.7; server unchanged.

## Identify repair after recreation (2026-12-22, v0.2.8)

Field finding (claim #7, third run): the drift hint moved to "parent
identified 0 vs 1" -- the create spec requests ItemStateIdentified, but
AFTER the socket inserts (one of which runs the game's socket command,
which re-initializes the item) the game reports identified=0.

- EnsureIdentified (ah_core.cpp): when the snapshot wants identified and
  the recreation reports unidentified, repair via editItem
  (EditField::Identified); logs the result code. No-op when already
  identified. Wired into: claim fallback tier loop, claim main path
  (before the delivered-fingerprint capture), payout ladder tier loop,
  and the payout carrier snapshot outputs (which previously delivered a
  base-only item -- they now restore socketed contents too).
- Plugin v0.2.8; server unchanged.

## THE ladder-compare bug: base-empty captures (2026-12-22, v0.2.9)

Field finding (claim #7, fourth run, 0.2.8): STILL "parent identified 0
vs 1" and NO identify-repair log line. Root cause of the entire
"contents differ" chain since 0.2.5: the two ladder verifiers built the
captured snapshot with CaptureSnapshotContents ONLY (stats/runeword/
sockets) -- the BASE fields (code, quality, qualityRecordId, quantity,
identified, ethereal, seeds...) were never filled, so the compare failed
on DEFAULTS every time, and the diff hint reported its checklist in order
(row "unpinnable", then "identified 0 vs 1") instead of real drift. The
scan/collect/claim-main sites always paired SnapshotFromItemInfo +
CaptureSnapshotContents correctly; only the two in-ladder sites were
wrong. (EnsureIdentified may also have been silently no-op'ing on a
correct item; it stays as the genuine repair for post-insert
unidentification and logs its result.)

- Both ladder sites now call SnapshotFromItemInfo(info, captured) before
  CaptureSnapshotContents.
- /ah status claim labels cap 24 -> 32 chars ("Superior Quilted Armor ("
  mid-paren cut).
- Plugin v0.2.9; server unchanged. Expect claim #7's verify to finally
  PASS: forced-superior-row fails (refused), exact-forced matches, payment
  destroyed, claim acked.

## Runeword names (2026-12-22, server R23)

Field finding (listing #42, Steel = Short Sword + Tir + El): the game's
grid tooltip for a RUNEWORD item is polluted with NPC gossip text ("Maybe
it's nothing, but evil seems to have trailed in his wake...", "Greetings,
stranger...") and MISSES the runeword name line entirely -- the plugin's
last-letter-line name scan picked gossip, and the listing title was
garbage. The snapshot itself was perfect (runeword identity + socket
contents captured correctly; the tooltip DID carry all the real stat
lines: Tir's, El's and Steel's).

- Server-side fix (R23): runeword snapshots resolve their name
  deterministically from Runes.txt and OVERRIDE the tooltip name:
  "Steel Short Sword (2)". resolver.runeword_name(record_id) = positional
  row of runes.txt, display name from the *Rune Name column ('name' holds
  the internal RunewordN key); resolve_runeword = "<Runeword> <Base>".
  excel/runes.txt copied from the game dump into server/excel/ -- THE PI
  NEEDS IT TOO. Unknown record -> falls back to the sanitized tooltip
  name. test_runeword_name covers it (18/18).
- The stored TOOLTIP still carries the gossip around the real stat lines
  (website shows it). FIELD CHECK: is the gossip constant or situational
  (captured while a vendor panel was open / NPCs nearby)? If constant, the
  next step is stripping non-stat prose lines server-side.
- Runeword CLAIM path (untested in field yet): recreation = base + insert
  runes; the runeword re-forms only if the loader's socket command selects
  the recipe on the last insert. The verifier checks
  isRuneword/runewordRecordId/NameId (base-filled since 0.2.9) and the
  drift log prints prefixes -- the field test shows whether 'Steel'
  re-forms.

## Richer-of-two tooltip capture (2026-12-22, plugin v0.2.10)

Field finding (listing #43 vs #42, same plugin build): the game's TWO
tooltip builders omit DIFFERENT things. The game-thread build carries the
full stat lines of a runeword item (#42: Tir's, El's and Steel's stats,
plus gossip) while the UI-thread build drops them (#43: base lines and
'TirEl' only) -- and for the GEMMED ARMOR it was the exact reverse (the
UI build had the socket effects the game-thread build lacked). No single
thread is authoritative.

- The escrow collect keeps its game-thread text (now backed up in
  TooltipPassTask.gameThreadText), and OnUiCaptureTooltips stores the
  RICHER capture (AhTooltipLineCount: more lines wins, ties go to the UI
  thread). Both field-proven cases resolve correctly.
- The gossip pollution comes with the richer game-thread text (accepted;
  the listing name is deterministic from Runes.txt since R23).
- Plugin v0.2.10; server unchanged (R23).

## Three-way tooltip capture + capture diagnostics (2026-12-22, v0.2.11)

Field finding: 0.2.10's richer-of-two did NOT restore the runeword stats
on the re-listed (recreated) sword -- meaning BOTH the game-thread and
UI-thread handle builds returned base-only text for that item. The
variable is the ITEM (original sword captured full stats; the recreated
one did not, on either build), not the thread.

- Third capture added: getItemTooltipForUnit (a separate builder used for
  arbitrary units; guarded by a local field-end constant at offset 160,
  since the SDK names none). The UI pass stores the RICHEST of
  game-thread / ui / unit by line count (ties: ui > unit > game) and
  LOGS the decision per item:
    tooltip: picked ui (8 lines) for escrow item 0
- Escrow collect now stores info->unit per item (CollectEscrowTask.units;
  the UnitService pointer renamed to unitsService).
- NEXT STEP if the unit build is also base-only: server-side stat-line
  synthesis from snapshot.stats needs a statId->text mapping (ItemStatCost
  desc strings) -- decide with VTSTech whether a compact hand-written map
  for runeword/jewel/gem stats is acceptable, or capture game string
  tables.
- Plugin v0.2.11; server unchanged (R23).

## Field-verified: runeword capture + payout (2026-12-22, v0.2.12)

FIELD CONFIRMED (log 11:15): the UNIT builder was the missing one --
"tooltip: picked unit (16 lines)" captured the full Steel tooltip (both
handle builds returned base-only for the recreated sword). The void ->
payout -> materialize cycle ran clean: "payout #39 (1x ssd)" collected
with NO drift lines -- the ladder recreated the runeword item and the
verification passed on real data. Runeword capture, name (R23), tooltip,
and payout recreation are all field-green. STILL OPEN: the runeword CLAIM
(buyer side) -- the recreation inserts the runes and must re-form the
runeword via the loader's socket command; verify checks
isRuneword/record/nameId honestly and the drift log names failures.

- DoCancelListing now surfaces the server's error body ("listing is
  sold") instead of a bare "http 409" (field log: voiding listing 43).
- Plugin v0.2.12; server unchanged (R23).

## Release 0.1.2 (2026-12-22)

FIELD-VERIFIED COMPLETE: the runeword CLAIM works (Steel sold + claimed +
delivered + runeword re-formed). Socketed items, runewords, runeword
names (Runes.txt), three-way tooltip capture, update check, the whole
escrow/buy/claim/payout cycle are field-green.

Release versioning (VTSTech rule): the released line increments MODESTLY
-- the first public release was 0.1.1, this one is **0.1.2** (the entire
0.2.x line was pre-release field testing and never shipped). The server's
`plugin_version` moved to "0.1.2" in the same release (REV R24) so the
update check matches the released DLL. Memory saved for the scheme.

Release contents vs 0.1.1: socketed items + runewords end to end
(capture via forEachSocketedItem/getItemDetails, recreation via
createItem + executeExistingItemTransaction Place, runeword re-formation
on the last insert), deterministic runeword naming, three-way tooltip
capture (game/ui/unit builders, richest wins), display-name sanitation
(D2 color codes/PUA glyphs), rate display refresh, fidelity ladder with
gameplay-equality standard, crash-reconcile gameplay fallback, update
check, /ah status with claim/payout ids, cancel/payout auto-sync,
socket-count name suffix.
