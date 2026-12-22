// ah_runtime.cpp -- runtime: journal, intents, dispatch and worker thread
#include "ah_plugin.h"

// ---------------------------------------------------------------------------
// Journal: crash recovery for claims whose delivery transaction may have
// committed without the server ack reaching the server.
// ---------------------------------------------------------------------------

std::string JournalPath() {
	// The journal sits next to the plugin DLL.
	char path[MAX_PATH] = {};
	HMODULE self = nullptr;
	GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCSTR>(&JournalPath), &self);
	if (self != nullptr && GetModuleFileNameA(self, path, MAX_PATH)) {
		char* slash = std::strrchr(path, '\\');
		if (slash != nullptr) *(slash + 1) = 0;
		return std::string(path) + "auction-house-journal.json";
	}
	return "auction-house-journal.json";
}

std::vector<JournalEntry> LoadJournal() {
	std::vector<JournalEntry> entries;
	FILE* file = std::fopen(JournalPath().c_str(), "rb");
	if (file == nullptr) return entries;
	std::string text;
	char buffer[4096];
	std::size_t read = 0;
	while ((read = std::fread(buffer, 1, sizeof(buffer), file)) > 0) text.append(buffer, read);
	std::fclose(file);
	ahjson::Value root;
	if (ahjson::Parser::Parse(text.data(), text.size(), root) && root.type == ahjson::Type::Array) {
		for (const ahjson::Value& item : root.items) {
			JournalEntry entry;
			const ahjson::Value* id = item.Find("claim_id");
			const ahjson::Value* token = item.Find("token");
			const ahjson::Value* fingerprint = item.Find("fingerprint");
			if (id != nullptr && token != nullptr && fingerprint != nullptr
				&& id->AsInt(reinterpret_cast<long long&>(entry.claimId))
				&& token->AsText(entry.token) && fingerprint->AsText(entry.fingerprint)) {
				// Optional (newer journals): the claim's canonical snapshot
				// for the gameplay-equality reconcile fallback.
				if (const ahjson::Value* snapshot = item.Find("snapshot")) {
					snapshot->AsText(entry.snapshotCanonical);
				}
				entries.push_back(entry);
			}
		}
	}
	return entries;
}

void SaveJournal(const std::vector<JournalEntry>& entries) {
	FILE* file = std::fopen(JournalPath().c_str(), "wb");
	if (file == nullptr) return;
	std::string out = "[";
	for (std::size_t i = 0; i < entries.size(); ++i) {
		if (i > 0) out += ",";
		out += "{\"claim_id\":" + std::to_string(entries[i].claimId);
		out += ",\"token\":";
		ahjson::AppendEscaped(out, entries[i].token.c_str());
		out += ",\"fingerprint\":";
		ahjson::AppendEscaped(out, entries[i].fingerprint.c_str());
		if (!entries[i].snapshotCanonical.empty()) {
			out += ",\"snapshot\":";
			ahjson::AppendEscaped(out, entries[i].snapshotCanonical.c_str());
		}
		out += "}";
	}
	out += "]";
	std::fwrite(out.data(), 1, out.size(), file);
	std::fclose(file);
}

// Worker-thread server operations, defined below.

// Row widget names, shared by the apply task and the ui-message handler.
std::string AhFirstLine(const char* text) {
	std::string line(text ? text : "");
	const std::size_t nl = line.find('\n');
	if (nl != std::string::npos) line.resize(nl);
	while (!line.empty() && (line.back() == ' ' || line.back() == '\r')) line.pop_back();
	return line;
}

// Split a newline-separated display (e.g. a listing's price_display, one
// line per currency entry) into its lines. An empty text yields no lines.
std::vector<std::string> AhSplitLines(const std::string& text) {
	std::vector<std::string> lines;
	std::string rest = text;
	while (!rest.empty()) {
		const std::size_t nl = rest.find('\n');
		if (nl == std::string::npos) {
			lines.push_back(rest);
			break;
		}
		lines.push_back(rest.substr(0, nl));
		rest.erase(0, nl + 1);
	}
	return lines;
}

auto AhRowTextName(int index) -> const char* {
	static char names[12][16];
	std::snprintf(names[index], sizeof(names[index]), "RowText_%d", index);
	return names[index];
}
auto AhRowCurrencyName(int index) -> const char* {
	static char names[12][16];
	std::snprintf(names[index], sizeof(names[index]), "RowCurrency_%d", index);
	return names[index];
}
auto AhRowButtonName(int index) -> const char* {
	static char names[12][16];
	std::snprintf(names[index], sizeof(names[index]), "RowSel_%d", index);
	return names[index];
}

// ---------------------------------------------------------------------------
// Worker thread: the only place that blocks. Owns the intent queue and the
// sync loop.
// ---------------------------------------------------------------------------

void EnqueueIntent(const IntentRequest& request) {
	EnterCriticalSection(&g_intentLock);
	g_intents.push_back(request);
	LeaveCriticalSection(&g_intentLock);
	SetEvent(g_intentEvent);
}

bool PopIntent(IntentRequest& out) {
	EnterCriticalSection(&g_intentLock);
	bool has = false;
	if (!g_intents.empty()) {
		out = g_intents.front();
		g_intents.pop_front();
		has = true;
	}
	LeaveCriticalSection(&g_intentLock);
	return has;
}

void __cdecl OnGameplayEvent(const D2RL::PluginContext* context, const D2RL::Lifecycle::GameplayEvent* event, void*) noexcept {	if (event == nullptr) return;
	if (event->kind == D2RL::Lifecycle::GameplayEventKind::GameLeft) {
		g_inGame.store(false, std::memory_order_relaxed);
		return;
	}
	if (event->kind == D2RL::Lifecycle::GameplayEventKind::GameJoined) {
		g_inGame.store(true, std::memory_order_relaxed);
		// Fresh session: fresh handles and a fresh reconcile pass.
		IntentRequest request {};
		request.kind = Intent::Sync;
		EnqueueIntent(request);
	}
}

// F8 (or the rebound key): open/refresh the market panel.
auto __cdecl OnPanelKey(const D2RL::PluginContext* context, const D2RL::Input::ActionEvent* event, void*) noexcept -> D2RL::Input::ActionResult {	if (context == nullptr || !D2RL::Input::HasActionEventField(event, D2RL::Input::ActionEventRequiredSize)) {
		return D2RL::Input::ActionResult::Ignored;
	}
	if (event->kind != D2RL::Input::ActionEventKind::Pressed) return D2RL::Input::ActionResult::Handled;
	IntentRequest request {};
	request.kind = Intent::Panel;
	EnqueueIntent(request);
	return D2RL::Input::ActionResult::Handled;
}

// Reads one (currency, quantity) entry from a dropdown pair. Pairs whose
// currency dropdown is "None" (index kCurrencyChoiceCount) are skipped.
static void ReadDropdownPair(const D2RL::PluginContext* context,
	const D2RL::WidgetService* widgets,
	const D2RL::Widgets::WidgetHandle& root,
	const char* currencyName, const char* qtyItemsName, const char* qtyGoldName,
	std::vector<std::pair<std::string, long long>>& out) {
	D2RL::Widgets::WidgetHandle dropdown = D2RL::Widgets::InvalidHandle;
	if (widgets->findWidget(context, root, currencyName, &dropdown) != D2RL::Widgets::Result::Success
		|| dropdown == D2RL::Widgets::InvalidHandle) return;
	std::uint32_t currencyIndex = 0;
	if (widgets->getDropdownSelection(context, dropdown, &currencyIndex) != D2RL::Widgets::Result::Success) return;
	if (currencyIndex >= static_cast<std::uint32_t>(kCurrencyChoiceCount)) return;
	const std::string& unit = kCurrencyChoices[currencyIndex].unit;
	const bool isGold = std::strcmp(unit.c_str(), "gold") == 0;
	const char* qtyName = isGold ? qtyGoldName : qtyItemsName;
	D2RL::Widgets::WidgetHandle qty = D2RL::Widgets::InvalidHandle;
	if (widgets->findWidget(context, root, qtyName, &qty) != D2RL::Widgets::Result::Success
		|| qty == D2RL::Widgets::InvalidHandle) return;
	std::uint32_t quantityIndex = 0;
	if (widgets->getDropdownSelection(context, qty, &quantityIndex) != D2RL::Widgets::Result::Success) return;
	const long long amount = isGold
		? (quantityIndex < static_cast<std::uint32_t>(kGoldQuantityCount) ? kGoldQuantities[quantityIndex] : 1LL)
		: (quantityIndex < static_cast<std::uint32_t>(kQuantityChoiceCount) ? kQuantityChoices[quantityIndex] : 1LL);
	out.push_back({unit, amount});
}

// Panel buttons broadcast "auctionhouse:<Command>" via onClickMessage; this
// listener (registered at load) turns them into intents. Runs on the UI
// thread, so widget reads are legal right here.
auto __cdecl OnUiMessage(const D2RL::PluginContext* context, const D2RL::SharedEvents::UiMessageEvent* event, void*) noexcept -> D2RL::SharedEvents::UiMessageAction {
	if (context == nullptr || event == nullptr || event->target == nullptr
		|| std::strcmp(event->target, "auctionhouse") != 0) {
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}
	// Currency dropdown swap: show the gold quantity ladder or the item one.
	if (event->command != nullptr && std::strcmp(event->command, "CurrencyChanged") == 0) {
		const D2RL::WidgetService* widgets = nullptr;
		D2RL::Widgets::WidgetHandle root = D2RL::Widgets::InvalidHandle;
		if (context->QueryService(&widgets) == D2RL::ServiceQueryResult::Success
			&& D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceSize)
			&& widgets->findPanel(context, "auction-house/MarketPanel", &root) == D2RL::Widgets::Result::Success
			&& root != D2RL::Widgets::InvalidHandle) {
			D2RL::Widgets::WidgetHandle currency = D2RL::Widgets::InvalidHandle;
			std::uint32_t currencyIndex = 0;
			bool isGold = false;
			if (widgets->findWidget(context, root, "CurrencyDropdown", &currency) == D2RL::Widgets::Result::Success
				&& currency != D2RL::Widgets::InvalidHandle
				&& widgets->getDropdownSelection(context, currency, &currencyIndex) == D2RL::Widgets::Result::Success
				&& currencyIndex < static_cast<std::uint32_t>(kCurrencyChoiceCount)) {
				isGold = std::strcmp(kCurrencyChoices[currencyIndex].unit, "gold") == 0;
			}
			D2RL::Widgets::WidgetHandle qty = D2RL::Widgets::InvalidHandle;
			if (widgets->findWidget(context, root, "QtyGoldDropdown", &qty) == D2RL::Widgets::Result::Success
				&& qty != D2RL::Widgets::InvalidHandle) {
				widgets->setWidgetVisible(context, qty, isGold);
				widgets->setDropdownSelection(context, qty, g_selGoldQuantityIndex);
			}
			qty = D2RL::Widgets::InvalidHandle;
			if (widgets->findWidget(context, root, "QtyItemsDropdown", &qty) == D2RL::Widgets::Result::Success
				&& qty != D2RL::Widgets::InvalidHandle) {
				widgets->setWidgetVisible(context, qty, !isGold);
				widgets->setDropdownSelection(context, qty, g_selQuantityIndex);
			}
			// Pair 2 (CurrencyDropdown2 / QtyItemsDropdown2 / QtyGoldDropdown2).
			D2RL::Widgets::WidgetHandle currency2 = D2RL::Widgets::InvalidHandle;
			std::uint32_t currencyIndex2 = 0;
			bool isGold2 = false;
			if (widgets->findWidget(context, root, "CurrencyDropdown2", &currency2) == D2RL::Widgets::Result::Success
				&& currency2 != D2RL::Widgets::InvalidHandle
				&& widgets->getDropdownSelection(context, currency2, &currencyIndex2) == D2RL::Widgets::Result::Success
				&& currencyIndex2 < static_cast<std::uint32_t>(kCurrencyChoiceCount)) {
				isGold2 = std::strcmp(kCurrencyChoices[currencyIndex2].unit, "gold") == 0;
			}
			D2RL::Widgets::WidgetHandle qty2 = D2RL::Widgets::InvalidHandle;
			if (widgets->findWidget(context, root, "QtyGoldDropdown2", &qty2) == D2RL::Widgets::Result::Success
				&& qty2 != D2RL::Widgets::InvalidHandle) {
				widgets->setWidgetVisible(context, qty2, isGold2);
				widgets->setDropdownSelection(context, qty2, g_selGoldQuantityIndex);
			}
			qty2 = D2RL::Widgets::InvalidHandle;
			if (widgets->findWidget(context, root, "QtyItemsDropdown2", &qty2) == D2RL::Widgets::Result::Success
				&& qty2 != D2RL::Widgets::InvalidHandle) {
				widgets->setWidgetVisible(context, qty2, !isGold2);
				widgets->setDropdownSelection(context, qty2, g_selQuantityIndex);
			}
		}
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}

	// Pagination: Next / Prev slide the 12-row window over the row pool.
	if (event->command != nullptr && (std::strcmp(event->command, "Next") == 0 || std::strcmp(event->command, "Prev") == 0)) {
		EnterCriticalSection(&g_stateLock);
		const long long total = static_cast<long long>(g_market.size());
		const long long offsetBefore = g_rowOffset;
		if (total > 12) {
			if (std::strcmp(event->command, "Next") == 0) {
				if (g_rowOffset + 12 < total) g_rowOffset += 12;
			} else {
				if (g_rowOffset > 0) g_rowOffset -= 12;
			}
			g_rowOffset = AhClampRowOffset(g_rowOffset, static_cast<std::size_t>(total));
		}
		const bool offsetChanged = g_rowOffset != offsetBefore;
		LeaveCriticalSection(&g_stateLock);
		if (offsetChanged) {
			// Refresh the window on the worker thread: RefreshMarketWindow
			// blocks on a scheduled OnUiApplyPanel task, so it must not
			// run here (this handler may run on the UI thread).
			IntentRequest request {};
			request.kind = Intent::Window;
			EnqueueIntent(request);
		}
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	// Market row selection and Buy come from the panel's row pool.
	if (event->command != nullptr && std::strncmp(event->command, "Select", 6) == 0) {
		const int row = std::atoi(event->command + 6);
		EnterCriticalSection(&g_stateLock);
		g_selectedListingId = row >= 0 && row < static_cast<int>(g_market.size()) ? g_market[static_cast<std::size_t>(row)].id : 0;
		g_selectedRow = g_selectedListingId != 0 ? row : -1;
		const long long selectedId = g_selectedListingId;
		const int selectedRow = g_selectedRow;
		const std::size_t count = g_market.size();
		const long long offsetCopy = g_rowOffset;
		std::string lines[12];
		std::string currencyLines[12];
		// Slot i shows the row at global index offsetCopy+i; the "» "
		// marker goes on the slot whose global index is the selection.
		for (int i = 0; i < 12; ++i) {
			const long long idx = offsetCopy + i;
			if (idx >= 0 && static_cast<std::size_t>(idx) < count) {
				lines[i] = (idx == static_cast<long long>(row) ? "\xC2\xBB " : "") + g_market[static_cast<std::size_t>(idx)].titleLine;
				currencyLines[i] = g_market[static_cast<std::size_t>(idx)].currencyLine;
			} else {
				lines[i].clear();
				currencyLines[i].clear();
			}
		}
		LeaveCriticalSection(&g_stateLock);
		const D2RL::WidgetService* widgets = nullptr;
		D2RL::Widgets::WidgetHandle root = D2RL::Widgets::InvalidHandle;
		if (context->QueryService(&widgets) == D2RL::ServiceQueryResult::Success
			&& D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceSize)
			&& widgets->findPanel(context, "auction-house/MarketPanel", &root) == D2RL::Widgets::Result::Success
			&& root != D2RL::Widgets::InvalidHandle) {
			for (int i = 0; i < 12; ++i) {
				D2RL::Widgets::WidgetHandle rowText = D2RL::Widgets::InvalidHandle;
				if (widgets->findWidget(context, root, AhRowTextName(i), &rowText) == D2RL::Widgets::Result::Success
					&& rowText != D2RL::Widgets::InvalidHandle) {
					widgets->setText(context, rowText, lines[i].c_str());
				}
				D2RL::Widgets::WidgetHandle rowCurrency = D2RL::Widgets::InvalidHandle;
				if (widgets->findWidget(context, root, AhRowCurrencyName(i), &rowCurrency) == D2RL::Widgets::Result::Success
					&& rowCurrency != D2RL::Widgets::InvalidHandle) {
					widgets->setText(context, rowCurrency, currencyLines[i].c_str());
				}
				// Deterministic checkbox state: the click already toggled the
				// clicked box, so force every box to exactly (offsetCopy + i == selected).
				D2RL::Widgets::WidgetHandle rowSel = D2RL::Widgets::InvalidHandle;
				if (widgets->findWidget(context, root, AhRowButtonName(i), &rowSel) == D2RL::Widgets::Result::Success
					&& rowSel != D2RL::Widgets::InvalidHandle) {
					widgets->setToggleState(context, rowSel, offsetCopy + i == static_cast<long long>(selectedRow));
				}
			}
			{
				char selLog[96] = {};
				std::snprintf(selLog, sizeof(selLog),
					"auction-house: row %d selected (listing %lld)", row, selectedId);
				AhAppendLog(selLog);
			}
		}
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	if (event->command != nullptr && std::strcmp(event->command, "Buy") == 0) {
		EnterCriticalSection(&g_stateLock);
		const long long listingId = g_selectedListingId;
		LeaveCriticalSection(&g_stateLock);
		{
			char buyLog[96] = {};
			std::snprintf(buyLog, sizeof(buyLog),
				"auction-house: Buy clicked (selected listing %lld, in game %d)", listingId,
				g_inGame.load(std::memory_order_relaxed) ? 1 : 0);
			AhAppendLog(buyLog);
		}
		if (listingId == 0) {
			PostConsole(context, "auction-house: click a listing row first");
			return D2RL::SharedEvents::UiMessageAction::Consume;
		}
		if (!g_inGame.load(std::memory_order_relaxed)) {
			PostConsole(context, "auction-house: join a game first (single player, or a TCP/IP game you host)");
			return D2RL::SharedEvents::UiMessageAction::Consume;
		}
		IntentRequest request {};
		request.kind = Intent::Buy;
		request.numeric = listingId;
		EnqueueIntent(request);
		PostConsole(context, "auction-house: buying listing " + std::to_string(listingId) + "...");
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}

	const bool isSync = event->command != nullptr && std::strcmp(event->command, "Sync") == 0;
	const bool isList = event->command != nullptr && std::strcmp(event->command, "List") == 0;
	if (!isSync && !isList) {
		return D2RL::SharedEvents::UiMessageAction::Continue;
	}

	IntentRequest request {};
	if (isSync) {
		request.kind = Intent::Sync;
		EnqueueIntent(request);
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}

	// List: read every populated dropdown pair (flat layout, direct children
	// of the panel root). Pairs whose currency dropdown is "None" are skipped.
	std::vector<std::pair<std::string, long long>> entries;
	{
		const D2RL::WidgetService* widgets = nullptr;
		if (context->QueryService(&widgets) == D2RL::ServiceQueryResult::Success
			&& D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceSetWidgetEventMessageFieldEnd)) {
			D2RL::Widgets::WidgetHandle root = D2RL::Widgets::InvalidHandle;
			if (widgets->findPanel(context, "auction-house/MarketPanel", &root) == D2RL::Widgets::Result::Success
				&& root != D2RL::Widgets::InvalidHandle) {
				ReadDropdownPair(context, widgets, root, "CurrencyDropdown", "QtyItemsDropdown", "QtyGoldDropdown", entries);
				ReadDropdownPair(context, widgets, root, "CurrencyDropdown2", "QtyItemsDropdown2", "QtyGoldDropdown2", entries);
				ReadDropdownPair(context, widgets, root, "CurrencyDropdown3", "QtyItemsDropdown3", "QtyGoldDropdown3", entries);
				ReadDropdownPair(context, widgets, root, "CurrencyDropdown4", "QtyItemsDropdown4", "QtyGoldDropdown4", entries);
				ReadDropdownPair(context, widgets, root, "CurrencyDropdown5", "QtyItemsDropdown5", "QtyGoldDropdown5", entries);
				ReadDropdownPair(context, widgets, root, "CurrencyDropdown6", "QtyItemsDropdown6", "QtyGoldDropdown6", entries);
			}
		}
	}
	if (entries.empty()) {
		PostConsole(context, "auction-house: no populated currency/quantity dropdown pairs -- pick at least one");
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	request.kind = Intent::ListGrid;
	request.entries = entries;
	if (!g_inGame.load(std::memory_order_relaxed)) {
		PostConsole(context, "auction-house: join a game first (single player, or a TCP/IP game you host)");
		return D2RL::SharedEvents::UiMessageAction::Consume;
	}
	EnqueueIntent(request);
	// Restore the persisted selections from the first entry.
	std::uint32_t currencyIndex0 = 0;
	for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(kCurrencyChoiceCount); ++i) {
		if (kCurrencyChoices[i].unit == entries[0].first) { currencyIndex0 = i; break; }
	}
	g_selCurrencyIndex = currencyIndex0;
	g_selGoldQty = std::strcmp(entries[0].first.c_str(), "gold") == 0;
	if (g_selGoldQty) {
		for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(kGoldQuantityCount); ++i) {
			if (kGoldQuantities[i] == entries[0].second) { g_selGoldQuantityIndex = i; break; }
		}
	} else {
		for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(kQuantityChoiceCount); ++i) {
			if (kQuantityChoices[i] == entries[0].second) { g_selQuantityIndex = i; break; }
		}
	}
	std::string payText;
	for (std::size_t ei = 0; ei < entries.size(); ++ei) {
		if (ei > 0) payText += ", ";
		payText += std::to_string(entries[ei].second) + " " + entries[ei].first;
	}
	PostConsole(context, "auction-house: listing the escrow grid contents for " + payText);
	return D2RL::SharedEvents::UiMessageAction::Consume;
}

DWORD __stdcall WorkerProc(void* argument) {
	const D2RL::PluginContext* context = static_cast<const D2RL::PluginContext*>(argument);
	unsigned long lastSyncTick = GetTickCount();
	while (!g_shutdown.load(std::memory_order_relaxed)) {
		// The market window status override (set by RefreshMarketWindow
		// after a Next/Prev click) lasts 10 seconds. Once it expires,
		// clear it and re-apply the default market panel so the Status
		// widget reverts to the default status text.
		bool statusOverrideExpired = false;
		EnterCriticalSection(&g_stateLock);
		if (!g_statusOverride.empty() && GetTickCount() >= g_statusOverrideUntil) {
			g_statusOverride.clear();
			g_statusOverrideUntil = 0;
			statusOverrideExpired = true;
		}
		LeaveCriticalSection(&g_stateLock);
		if (statusOverrideExpired) {
			IntentRequest revertRequest {};
			revertRequest.kind = Intent::Panel;
			EnqueueIntent(revertRequest);
		}
		const DWORD waited = WaitForSingleObject(g_intentEvent, 1000);
		(void)waited;
		if (g_shutdown.load(std::memory_order_relaxed)) break;

		IntentRequest request;
		bool hasIntent = PopIntent(request);
		const bool due = !hasIntent && !g_config.token.empty() && !g_config.serverUrl.empty()
			&& GetTickCount() - lastSyncTick >= static_cast<unsigned long>(g_config.pollSeconds) * 1000UL;
		if (!g_inGame.load(std::memory_order_relaxed)) {
			// Nothing to sync outside a game; registering an account does
			// not need one either.
			if (hasIntent && (request.kind == Intent::Sync || request.kind == Intent::Register)) continue;
			if (hasIntent) {
				PostConsole(context, "auction-house: join a game first (SP or a TCP/IP game you host)");
			}
			continue;
		}
		if (due) {
			DoSync(context, false);
			lastSyncTick = GetTickCount();
		}
		if (!hasIntent) continue;

		switch (request.kind) {
			case Intent::Sync:
				DoSync(context, true);
				lastSyncTick = GetTickCount();
				break;
			case Intent::Claim:
				DoClaim(context, request.numeric);
				break;
			case Intent::Defer:
				DoDefer(context, request.numeric);
				break;
			case Intent::Payout:
				DoPayout(context, request.numeric);
				break;
			case Intent::CancelListing:
				DoCancelListing(context, request.numeric);
				break;
			case Intent::CancelClaim:
				DoCancelClaim(context, request.numeric);
				break;
			case Intent::Register:
				DoRegister(context, request.registerName);
				break;
			case Intent::Panel:
				DoPanelBrowse(context);
				break;
			case Intent::Window:
				RefreshMarketWindow(context);
				break;
			case Intent::Buy:
				DoBuy(context, request.numeric);
				break;
			case Intent::ListGrid:
				DoListGrid(context, request.entries);
				break;
		}
		// Creating an auction (list grid), buying an auction (buy),
		// completing a claim (claim), cancelling a claim or a listing, and
		// collecting a payout all change server state, so follow each
		// user-initiated one with an automatic sync (the same effect as the
		// manual '/ah sync'). Cancelling a listing creates the return
		// payout server-side: without the sync the item would only show up
		// on the next poll. Chained (internal) intents -- e.g. the claim a
		// buy chains -- are skipped: the sync that follows the user action
		// covers them.
		if (!request.chained
			&& (request.kind == Intent::ListGrid
				|| request.kind == Intent::Buy || request.kind == Intent::Claim
				|| request.kind == Intent::CancelListing || request.kind == Intent::CancelClaim
				|| request.kind == Intent::Payout)) {
			IntentRequest syncRequest {};
			syncRequest.kind = Intent::Sync;
			EnqueueIntent(syncRequest);
		}
	}
	return 0;
}

// ---------------------------------------------------------------------------
// Server operations (worker thread).
// ---------------------------------------------------------------------------

bool ParseJsonBody(const std::string& body, ahjson::Value& out) {
	return ahjson::Parser::Parse(body.data(), body.size(), out);
}

// ---------------------------------------------------------------------------
// Update check: the sync payload carries the server's configured
// plugin_version (the current released DLL). When it is NEWER than this
// build, tell the user once per server version. A plugin ahead of the
// server (dev builds) stays quiet.
// ---------------------------------------------------------------------------

// Dot-separated numeric compare: true when a < b ("0.10.0" > "0.2.0";
// missing parts read as 0; non-numeric suffixes are ignored by atoi).
bool AhVersionLess(const char* a, const char* b) noexcept {
	unsigned pa[3] = { 0, 0, 0 };
	unsigned pb[3] = { 0, 0, 0 };
	for (int i = 0; i < 3; ++i) {
		pa[i] = static_cast<unsigned>(std::atoi(a));
		pb[i] = static_cast<unsigned>(std::atoi(b));
		a = std::strchr(a, '.');
		b = std::strchr(b, '.');
		if (a != nullptr) ++a;
		if (b != nullptr) ++b;
		if (a == nullptr || b == nullptr) break;
	}
	for (int i = 0; i < 3; ++i) {
		if (pa[i] != pb[i]) return pa[i] < pb[i];
	}
	return false;
}

// Last server plugin_version this install already announced (worker thread
// only); a changed server version re-triggers the notice.
static std::string s_updateNotifiedFor;

void AhCheckPluginUpdate(const D2RL::PluginContext* context, const ahjson::Value& syncPayload) {
	const ahjson::Value* version = syncPayload.Find("plugin_version");
	if (version == nullptr || version->type != ahjson::Type::String || version->text.empty()) return;
	const char* mine = AhPluginVersion();
	if (AhVersionLess(mine, version->text.c_str()) && s_updateNotifiedFor != version->text) {
		s_updateNotifiedFor = version->text;
		PostConsole(context, "auction-house: UPDATE AVAILABLE -- the server expects plugin "
			+ version->text + ", you run " + mine
			+ ". Replace auction-house.dll in d2rloader\\plugins\\ with the new release and restart D2R.");
	}
}

void DoSync(const D2RL::PluginContext* context, bool explicitSync) {
	const HttpResult response = BlockingHttp(D2RL::Http::Method::Post, "/v1/sync", "{}");
	if (!response.ok) {
		static bool s_reported = false;
		if (!s_reported) {
			s_reported = true;
			PostConsole(context, "auction-house: server unreachable (" + response.error
				+ ") -- check the Pi is running ah_server.py and server_url matches (e.g. http://d2r-ah.vts-tech.org:8787)");
		}
		return;
	}
	ahjson::Value root;
	if (!ParseJsonBody(response.body, root)) {
		PostConsole(context, "auction-house: bad sync payload from the server");
		return;
	}
	AhCheckPluginUpdate(context, root);

	std::vector<Currency> currencies;
	if (const ahjson::Value* rates = root.Find("rate_table"); rates != nullptr && rates->type == ahjson::Type::Object) {
		for (const auto& pair : rates->members) {
			Currency currency;
			currency.unit = pair.first;
			if (const ahjson::Value* code = pair.second.Find("code")) currency.code = code->text;
			if (const ahjson::Value* value = pair.second.Find("value")) value->AsInt(currency.value);
			currency.isGold = pair.second.Find("is_gold") != nullptr && pair.second.Find("is_gold")->boolean;
			// Gold is not a supported payment currency (no game API can
			// complete a gold transaction), so drop it here too.
			if (currency.isGold) continue;
			if (!currency.code.empty()) currencies.push_back(currency);
		}
	}

	std::vector<Claim> claims;
	if (const ahjson::Value* array = root.Find("claims"); array != nullptr && array->type == ahjson::Type::Array) {
		for (const ahjson::Value& entry : array->items) {
			Claim claim;
			if (const ahjson::Value* id = entry.Find("id")) id->AsInt(claim.id);
			if (const ahjson::Value* state = entry.Find("state")) claim.state = state->text;
			if (const ahjson::Value* token = entry.Find("delivery_token")) claim.token = token->text;
			if (const ahjson::Value* snapshot = entry.Find("snapshot")) claim.snapshotCanonical = snapshot->text;
			if (const ahjson::Value* fingerprint = entry.Find("fingerprint")) claim.fingerprint = fingerprint->text;
			if (const ahjson::Value* name = entry.Find("item_name")) claim.itemName = name->text;
			if (const ahjson::Value* price = entry.Find("price_display")) claim.priceDisplay = price->text;
			if (const ahjson::Value* scalar = entry.Find("price_scalar")) scalar->AsInt(claim.scalar);
			claims.push_back(claim);
		}
	}

	std::vector<Payout> payouts;
	if (const ahjson::Value* array = root.Find("payouts"); array != nullptr && array->type == ahjson::Type::Array) {
		for (const ahjson::Value& entry : array->items) {
			Payout payout;
			if (const ahjson::Value* id = entry.Find("id")) id->AsInt(payout.id);
			if (const ahjson::Value* kind = entry.Find("kind")) payout.kind = kind->text;
			if (const ahjson::Value* code = entry.Find("code")) payout.code = code->text;
			if (const ahjson::Value* quantity = entry.Find("quantity")) quantity->AsInt(payout.quantity);
			if (const ahjson::Value* token = entry.Find("delivery_token")) payout.token = token->text;
			if (const ahjson::Value* name = entry.Find("item_name")) payout.itemName = name->text;
			if (const ahjson::Value* snapshot = entry.Find("snapshot")) payout.snapshot = snapshot->text;
			payouts.push_back(payout);
		}
	}

	std::vector<PendingListing> pending;
	if (const ahjson::Value* array = root.Find("listings_pending_extraction"); array != nullptr && array->type == ahjson::Type::Array) {
		for (const ahjson::Value& entry : array->items) {
			PendingListing listing;
			if (const ahjson::Value* id = entry.Find("id")) id->AsInt(listing.id);
			if (const ahjson::Value* fingerprint = entry.Find("fingerprint")) listing.fingerprint = fingerprint->text;
			pending.push_back(listing);
		}
	}

	EnterCriticalSection(&g_stateLock);
	if (const ahjson::Value* rev = root.Find("server_rev")) g_serverRev = rev->text;
	g_currencies = currencies;
	g_claims = claims;
	g_payouts = payouts;
	g_pendingListings = pending;
	LeaveCriticalSection(&g_stateLock);

	// 1. Pending extractions: pull the listed item out of the inventory.
	for (const PendingListing& listing : pending) {
		std::string error;
		const D2RL::PlayerHandle player = CapturePlayer(context, error);
		if (player == D2RL::InvalidPlayerHandle) {
			PostConsole(context, "auction-house: " + error);
			return;
		}
		ExtractTask task;
		task.player = player;
		std::snprintf(task.fingerprint, sizeof(task.fingerprint), "%s", listing.fingerprint.c_str());
		if (!ScheduleAndWait(context, true, +OnGameExtract, task)) {
			PostConsole(context, std::string("auction-house: extraction deferred (") + task.error + ")");
			continue;
		}
		const std::string body = "{\"fingerprint\":" + quoted(listing.fingerprint) + "}";
		const HttpResult ack = BlockingHttp(D2RL::Http::Method::Post,
			"/v1/listings/" + std::to_string(listing.id) + "/extracted", body);
		if (ack.ok) {
			PostConsole(context, "auction-house: listing " + std::to_string(listing.id) + " is live");
		} else {
			PostConsole(context, "auction-house: extraction ack failed (" + ack.error + "); will retry");
		}
	}

	// 2. Journal replay: a delivery that may have committed without its ack.
	ReplayJournal(context);

	// 3. Claims: notify, and reconcile ones the save already contains.
	for (const Claim& claim : claims) {
		if (claim.state != "pending" && claim.state != "authorized") continue;
		if (!WasNotified(g_notifiedClaims, claim.id)) {
			MarkNotified(g_notifiedClaims, claim.id);
			PostConsole(context, "auction-house: claim #" + std::to_string(claim.id) + " "
				+ (claim.itemName.empty() ? claim.fingerprint.substr(0, 12) : claim.itemName)
				+ " for " + claim.priceDisplay + " -- run: ah claim " + std::to_string(claim.id));
		}
		// Crash recovery: the save already contains the delivered item.
		// Gameplay-equality fallback via the claim's snapshot: a
		// drift-delivered item (seeds/durability differ) must reconcile,
		// never re-offer the claim.
		ahjson::Value looseValue;
		ItemSnapshot loose;
		const ItemSnapshot* loosePtr = nullptr;
		if (!claim.snapshotCanonical.empty()
			&& ParseJsonBody(claim.snapshotCanonical, looseValue)
			&& SnapshotFromJson(looseValue, loose)) {
			loosePtr = &loose;
		}
		if (HaveItemByFingerprint(context, claim.fingerprint, loosePtr)) {
			CompleteClaim(context, claim);
		}
	}

	// 4. Payouts: materialize (auto) or notify.
	for (const Payout& payout : payouts) {
		if (g_config.autoClaimPayouts) {
			MaterializePayout(context, payout);
		} else if (!WasNotified(g_notifiedPayouts, payout.id)) {
			MarkNotified(g_notifiedPayouts, payout.id);
			PostConsole(context, "auction-house: payout #" + std::to_string(payout.id)
				+ " (" + std::to_string(payout.quantity) + "x " + payout.code + ") -- run: /ah payout " + std::to_string(payout.id));
		}
	}

	// A manual '/ah sync' always acks, so silence can never be mistaken for
	// failure; the background poll stays quiet when there is no news.
	if (explicitSync) {
		EnterCriticalSection(&g_stateLock);
		char summary[192] {};
		std::snprintf(summary, sizeof(summary),
			"auction-house: sync ok (server %s) -- %d claim(s), %d payout(s), %d listing(s) pending extraction",
			g_serverRev.empty() ? "?" : g_serverRev.c_str(),
			static_cast<int>(g_claims.size()), static_cast<int>(g_payouts.size()), static_cast<int>(g_pendingListings.size()));
		LeaveCriticalSection(&g_stateLock);
		PostConsole(context, summary);
	}
}
