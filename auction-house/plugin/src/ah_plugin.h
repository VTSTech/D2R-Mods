// auction-house: D2RLoader plugin, the in-game client half of the Pi-hosted
// D2R auction house (VTSTech, 2026-12-15).
//
// Architecture (see ../README.md and ../PROTOCOL.md):
//
//   Pi server (ah_server.py)     this plugin (one per player)
//   -------------------------    ------------------------------------------
//   escrow: listings, claims,    materializer: snapshots items via the
//   payouts, events; never       SDK ItemService/InventoryService, posts
//   touches game state           to the server, recreates items on the
//                                authoritative game thread
//
// Everything the plugin does with items goes through D2RLoader services
// (SDK 0.5.0, ABI 5) -- no game RVAs are patched. Item fidelity works by
// *deterministic recreation*: D2 item generation is seeded, so an item
// snapshot (code, quality, record, item level, affix ids, sockets, ethereal,
// durability, both seeds) recreates bit-identically via ItemService
// createItem with SeedMode::Deterministic. The plugin fingerprints the
// canonical snapshot (SHA-256) and the server stores it as the escrowed
// identity. Items with socketed contents (runewords, jewelled gear) cannot
// be recreated from a snapshot and are refused at listing time.
//
// Threading model (all SDK-documented contracts):
//   - one worker thread owns all blocking HTTP (loader HttpService, wrapped
//     in an event) and all orchestration; UI/game threads are never blocked;
//   - reads run on the UI thread (getLocalPlayer, getCursorItem, getItemInfo);
//   - item mutation runs on the authoritative game thread via
//     ThreadService::runOnGameThread -- local games and TCP/IP hosts only
//     (runOnGameThread returns Unavailable for remote clients, which keeps
//     claims strictly buyer-hosted-or-SP in v1);
//   - console feedback is posted back through a UI task (WriteConsoleMessage
//     is a UI-side call; the worker never calls it directly).
//
// Crash recovery (the exactly-once problem): the journal file next to the
// DLL records a claim's {id, token, fingerprint} *before* its delivery
// transaction is scheduled. On the next session: fingerprint present in the
// inventory -> the item survived the crash, replay the idempotent execute;
// absent -> the game rolled back, drop the journal entry and the claim
// re-offers normally. The server's execute is replay-safe by token.

#include <D2RLPlugin/api.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <string>
#include <utility>
#include <vector>
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>
#include <winhttp.h>

#include "ah_json.h"
#include "ah_layout.h"
#include "ah_sha256.h"


struct Config {
	bool         enabled = true;
	std::string  serverUrl;
	std::string  token;
	std::string  name;      // registered account name (set by /ah register)
	int          pollSeconds = 45;
	bool         autoClaimPayouts = false;
	bool         debug = false;
};
struct ItemSnapshot {
	std::string code;
	int  quality = 2;
	int  qualityRecordId = -1;
	int  itemLevel = 1;
	int  prefixes[3] = { 0, 0, 0 };
	int  suffixes[3] = { 0, 0, 0 };
	int  quantity = 1;
	int  durability = 0;
	int  maximumDurability = 0;
	int  socketCount = 0;
	bool ethereal = false;
	bool identified = false;
	unsigned generationSeed = 0;
	unsigned itemSeed = 0;
	// Item-owned magic stat entries from getItemDetails: the affix VALUES
	// (+2 vs +3 strength) that the ID lists alone cannot pin. Empty for
	// snapshots taken before v0.11.3.
	std::vector<std::array<int, 3>> stats;
};
struct Currency {
	std::string unit;
	std::string code;
	long long   value = 1;
	bool        isGold = false;
};
struct Claim {
	long long   id = 0;
	std::string state;
	std::string token;
	std::string snapshotCanonical;
	std::string fingerprint;
	std::string itemName;
	std::string priceDisplay;
	long long   scalar = 0;
};
struct Payout {
	long long   id = 0;
	std::string kind;
	std::string code;
	long long   quantity = 0;
	std::string token;
	std::string itemName;
	std::string snapshot;   // set for listing-return payouts
};
struct PendingListing {
	long long   id = 0;
	std::string fingerprint;
};
struct MarketRow {
	long long   id = 0;
	std::string titleLine;
	std::string currencyLine;
	std::string tooltip;
};
struct HttpResult {
	bool        ok = false;     // transport success AND HTTP 2xx
	long        status = 0;
	std::string body;
	std::string error;
};
struct TaskBase {
	HANDLE done = nullptr;
	bool   ok = false;
	char   error[192] = {};
};
struct CapturePlayerTask : TaskBase {
	D2RL::PlayerHandle player = D2RL::InvalidPlayerHandle;
};
struct CursorSnapshotTask : TaskBase {
	ItemSnapshot snapshot;
	bool         listable = false;
};
struct FingerprintScanTask : TaskBase {
	D2RL::PlayerHandle player = D2RL::InvalidPlayerHandle;
	char               fingerprint[65] = {};
	bool               found = false;
};
struct ExtractTask : TaskBase {
	D2RL::PlayerHandle player = D2RL::InvalidPlayerHandle;
	char               fingerprint[65] = {};
	D2RL::ItemHandle   match = D2RL::InvalidItemHandle;
};
struct ExecuteClaimTask : TaskBase {
	D2RL::PlayerHandle player = D2RL::InvalidPlayerHandle;
	ItemSnapshot       snapshot;
	char               fingerprint[65] = {};
	long long          scalar = 0;
	std::vector<Currency> currencies;
	std::string        paymentJson;   // payment_mix array, ready for the POST body
	bool               mismatch = false; // recreated item differs from the snapshot
};
struct PayoutTask : TaskBase {
	D2RL::PlayerHandle player = D2RL::InvalidPlayerHandle;
	char               code[8] = {};
	long long          quantity = 0;
	bool               gold = false;
	char               snapshot[1024] = {};  // non-empty: recreate the exact item
};
struct JournalEntry {
	long long   claimId = 0;
	std::string token;
	std::string fingerprint;
};
// Worker-thread intent kinds (the request the worker acts on).
enum class Intent { Sync, ListCursor, Claim, Defer, Payout, CancelListing, Panel, Buy, ListGrid, CancelClaim, Register, Window };

struct IntentRequest {
	Intent      kind;
	long long   numeric = 0;
	std::string text;   // unit for list
	long long   amount = 0;
	std::vector<std::pair<std::string, long long>> entries;   // For Intent::ListGrid: one (unit, amount) entry per populated dropdown pair.
	bool        chained = false;   // internal intents (e.g. the claim a buy chains); excluded from the auto-sync rule
	std::string registerName;   // For Intent::Register: the account name
};
struct PanelApplyTask : TaskBase {
	char status[192];
	char rowLines[12][192];
	char rowCurrencies[12][256];
	char rowTooltips[12][512];
	long long rowIds[12];

};
struct CollectEscrowTask : TaskBase {
	D2RL::PlayerHandle player = D2RL::InvalidPlayerHandle;
	ItemSnapshot       snapshots[12];
	D2RL::ItemHandle   handles[12];
	char               tooltips[12][2048];
	std::uint32_t      count = 0;
	std::uint32_t      socketedCount = 0;  // escrow items with socketed contents (runewords / jewelled gear)
	const D2RL::ItemService* items = nullptr;   // for in-callback tooltip capture
	bool itemsReady = false;
};
struct TooltipPassTask : TaskBase {
	D2RL::ItemHandle handles[12];
	std::uint32_t    count = 0;
	char             tooltips[12][2048];
	std::uint32_t    failedResult = 0; // first Items::Result code that failed
};
struct DestroyHandleTask : TaskBase {
	D2RL::PlayerHandle player = D2RL::InvalidPlayerHandle;
	D2RL::ItemHandle   item = D2RL::InvalidItemHandle;
};


// ---------------------------------------------------------------------------
// Globals (defined in ah_globals.cpp).
// ---------------------------------------------------------------------------
extern Config g_config;
extern CRITICAL_SECTION g_stateLock;
extern std::string g_serverRev;
extern std::vector<Currency> g_currencies;
extern std::vector<Claim> g_claims;
extern std::vector<Payout> g_payouts;
extern std::vector<PendingListing> g_pendingListings;
extern std::vector<long long> g_notifiedClaims;
extern std::vector<long long> g_notifiedPayouts;
extern std::deque<std::string> g_chatLog;
extern long long g_lastAmount;
extern std::string g_lastUnit;
extern std::uint32_t g_selCurrencyIndex;
extern std::uint32_t g_selQuantityIndex;
extern bool g_selGoldQty;
extern std::uint32_t g_selGoldQuantityIndex;
extern std::vector<MarketRow> g_market;
extern long long g_rowOffset;
extern std::string g_defaultStatus;
extern std::string g_statusOverride;
extern DWORD g_statusOverrideUntil;
extern long long g_selectedListingId;
extern int g_selectedRow;
extern CRITICAL_SECTION g_logLock;
extern std::vector<JournalEntry> g_journal;
extern HANDLE g_intentEvent;
extern std::deque<IntentRequest> g_intents;
extern CRITICAL_SECTION g_intentLock;
extern std::atomic<bool> g_shutdown;
extern std::atomic<bool> g_inGame;
extern bool g_runtimeInitialized;
extern D2RL::Panels::RegistrationHandle g_panelHandle;
extern D2RL::Inventory::PageRegistrationHandle g_pageHandle;
extern bool g_gridBound;
extern DWORD g_workerThreadId;
extern HANDLE g_workerThread;
extern const D2RL::PluginContext* g_context;

// ---------------------------------------------------------------------------
// Function declarations (definitions live in the module .cpp files).
// ---------------------------------------------------------------------------
std::string TomlValue(const char* text, const char* key);
void LoadConfig(const char* text);
bool SnapshotFromItemInfo(const D2RL::Items::ItemInfo& info, ItemSnapshot& out);
std::uint32_t QualityRecordForCreate(const ItemSnapshot& snap) noexcept;
void CaptureItemStats(const D2RL::PluginContext* context, const D2RL::ItemService* items,
	D2RL::ItemHandle handle, ItemSnapshot& snap) noexcept;
void AppendSnapshotJson(std::string& out, const ItemSnapshot& snap);
std::string SnapshotFingerprint(const ItemSnapshot& snap);
bool SnapshotFromJson(const ahjson::Value& value, ItemSnapshot& out);
D2RL::Items::ItemCreateSpec MakeItemSpecFromSnapshot(const ItemSnapshot& snap, bool deterministic, bool minimal) noexcept;
void AugmentSnapshotAffixes(const D2RL::PluginContext* context, const D2RL::ItemService* items,
	D2RL::PlayerHandle player, D2RL::ItemHandle item, const ItemSnapshot& snap) noexcept;
D2RL::Items::ItemCreateSpec MakePlainRestoreSpec(const ItemSnapshot& snap) noexcept;
bool WasNotified(const std::vector<long long>& list, long long id);
void MarkNotified(std::vector<long long>& list, long long id);
std::wstring Widen(const std::string& text);
bool ParseServerUrl(bool& secure, std::wstring& host, INTERNET_PORT& port, std::wstring& basePath);
HttpResult BlockingHttp(D2RL::Http::Method method, const std::string& pathAndQuery, const std::string& body);
void AhAppendLog(const char* message) noexcept;
void OnUiDeliverMessage(const D2RL::PluginContext* context, void* userData) noexcept;
void PostConsole(const D2RL::PluginContext* context, const std::string& message);
void OnUiCapturePlayer(const D2RL::PluginContext* context, void* userData) noexcept;
D2RL::PlayerHandle CapturePlayer(const D2RL::PluginContext* context, std::string& error);
void OnUiCursorSnapshot(const D2RL::PluginContext* context, void* userData) noexcept;
void OnGameScanFingerprint(const D2RL::PluginContext* context, void* userData) noexcept;
void OnGameExtract(const D2RL::PluginContext* context, void* userData) noexcept;
void OnGameExecuteClaim(const D2RL::PluginContext* context, void* userData) noexcept;
void OnGameMaterializePayout(const D2RL::PluginContext* context, void* userData) noexcept;
std::string JournalPath();
std::vector<JournalEntry> LoadJournal();
void SaveJournal(const std::vector<JournalEntry>& entries);
std::string AhFirstLine(const char* text);
std::vector<std::string> AhSplitLines(const std::string& text);
const char* AhRowTextName(int index);
const char* AhRowCurrencyName(int index);
const char* AhRowButtonName(int index);
long long AhClampRowOffset(long long offset, std::size_t totalRows);
void AhTaskFillWindow(PanelApplyTask& task, const std::vector<MarketRow>& rows, long long offset);
void RefreshMarketWindow(const D2RL::PluginContext* context);
void EnqueueIntent(const IntentRequest& request);
bool PopIntent(IntentRequest& out);
void OnGameplayEvent(const D2RL::PluginContext* context, const D2RL::Lifecycle::GameplayEvent* event, void*) noexcept;
D2RL::Input::ActionResult OnPanelKey(const D2RL::PluginContext* context, const D2RL::Input::ActionEvent* event, void*) noexcept;
D2RL::SharedEvents::UiMessageAction OnUiMessage(const D2RL::PluginContext* context, const D2RL::SharedEvents::UiMessageEvent* event, void*) noexcept;
DWORD __stdcall WorkerProc(void* argument);
bool ParseJsonBody(const std::string& body, ahjson::Value& out);
std::string TomlSetString(const std::string& text, const char* key, const std::string& value);
void DoSync(const D2RL::PluginContext* context, bool explicitSync);
std::string quoted(const std::string& text);
bool HaveItemByFingerprint(const D2RL::PluginContext* context, const std::string& fingerprint);
void ReplayJournal(const D2RL::PluginContext* context);
void CompleteClaim(const D2RL::PluginContext* context, const Claim& claim);
void DoListCursor(const D2RL::PluginContext* context, long long amount, const std::string& unit);
Claim* FindClaim(long long id);
void DoClaim(const D2RL::PluginContext* context, long long claimId);
void DoDefer(const D2RL::PluginContext* context, long long claimId);
void DoPayout(const D2RL::PluginContext* context, long long payoutId);
void MaterializePayout(const D2RL::PluginContext* context, const Payout& payout);
void DoCancelListing(const D2RL::PluginContext* context, long long listingId);
void DoCancelClaim(const D2RL::PluginContext* context, long long claimId);
void OnUiApplyPanel(const D2RL::PluginContext* context, void* userData) noexcept;
void DoPanelBrowse(const D2RL::PluginContext* context);
void DoBuy(const D2RL::PluginContext* context, long long listingId);
void OnGameCollectEscrow(const D2RL::PluginContext* context, void* userData) noexcept;
void OnUiCaptureTooltips(const D2RL::PluginContext* context, void* userData) noexcept;
void OnGameDestroyHandle(const D2RL::PluginContext* context, void* userData) noexcept;
void DoListGrid(const D2RL::PluginContext* context, const std::vector<std::pair<std::string, long long>>& entries);
void DoRegister(const D2RL::PluginContext* context, const std::string& name);
void OnAhChat(const D2RL::PluginContext* context, const char* arguments, void*) noexcept;

// ---------------------------------------------------------------------------
// Scheduled task plumbing (template so every module that waits on a task
// can instantiate it).
// ---------------------------------------------------------------------------
template <typename Task>
bool ScheduleAndWait(const D2RL::PluginContext* context, bool gameThread,
                            D2RL::Threads::Callback callback, Task& task) {
	const D2RL::ThreadService* threads = nullptr;
	if (context->QueryService(&threads) != D2RL::ServiceQueryResult::Success || !D2RL::HasThreadServiceField(threads, D2RL::ThreadServiceSize)) {
		std::snprintf(task.error, sizeof(task.error), "no thread service");
		return false;
	}
	task.done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if (task.done == nullptr) {
		std::snprintf(task.error, sizeof(task.error), "event creation failed");
		return false;
	}
	const D2RL::Threads::Result queued = gameThread
		? threads->runOnGameThread(context, callback, &task)
		: threads->runOnUiThread(context, callback, &task);
	if (queued != D2RL::Threads::Result::Success) {
		CloseHandle(task.done);
		std::snprintf(task.error, sizeof(task.error), gameThread
			? "not authoritative here (SP or hosting TCP/IP required)"
			: "ui queue refused the task");
		return false;
	}
	WaitForSingleObject(task.done, 10000);
	CloseHandle(task.done);
	return task.ok;
}
