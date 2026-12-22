// ah_commands.cpp -- commands: list/buy/claim/payout handlers and panel apply
#include "ah_plugin.h"

std::string quoted(const std::string& text) {
	std::string out;
	ahjson::AppendEscaped(out, text.c_str());
	return out;
}

bool HaveItemByFingerprint(const D2RL::PluginContext* context, const std::string& fingerprint,
	const ItemSnapshot* loose) {
	std::string error;
	const D2RL::PlayerHandle player = CapturePlayer(context, error);
	if (player == D2RL::InvalidPlayerHandle) return false;
	FingerprintScanTask task;
	task.player = player;
	std::snprintf(task.fingerprint, sizeof(task.fingerprint), "%s", fingerprint.c_str());
	if (loose != nullptr) {
		task.looseExpected = *loose;
		task.looseExpectedValid = true;
	}
	if (!ScheduleAndWait(context, true, +OnGameScanFingerprint, task)) return false;
	return task.found;
}

void ReplayJournal(const D2RL::PluginContext* context) {
	for (std::size_t i = 0; i < g_journal.size();) {
		const JournalEntry& entry = g_journal[i];
		// Loose fallback from the journaled snapshot: a drift-delivered item
		// (its gameplay is identical but seeds/durability differ) must
		// reconcile, never re-offer the claim.
		ItemSnapshot loose;
		const ItemSnapshot* loosePtr = nullptr;
		if (!entry.snapshotCanonical.empty()) {
			ahjson::Value snapshotValue;
			if (ParseJsonBody(entry.snapshotCanonical, snapshotValue)
				&& SnapshotFromJson(snapshotValue, loose)) {
				loosePtr = &loose;
			}
		}
		if (!HaveItemByFingerprint(context, entry.fingerprint, loosePtr)) {
			// The game rolled back: nothing delivered, drop the entry. The
			// claim re-offers through the normal sync path.
			g_journal.erase(g_journal.begin() + static_cast<std::ptrdiff_t>(i));
			SaveJournal(g_journal);
			continue;
		}
		const std::string body = "{\"delivery_token\":" + quoted(entry.token)
			+ ",\"spawned_fingerprint\":" + quoted(entry.fingerprint)
			+ ",\"payment_mix\":[],\"replay\":true}";
		// A replay with an empty mix only completes a claim the server
		// already completed (idempotent path); a live claim keeps its mix.
		const HttpResult ack = BlockingHttp(D2RL::Http::Method::Post,
			"/v1/claims/" + std::to_string(entry.claimId) + "/execute", body);
		if (ack.ok) {
			g_journal.erase(g_journal.begin() + static_cast<std::ptrdiff_t>(i));
			SaveJournal(g_journal);
			PostConsole(context, "auction-house: replayed delivery ack for claim " + std::to_string(entry.claimId));
			continue;
		}
		++i; // keep the entry; retry next sync
	}
}

void CompleteClaim(const D2RL::PluginContext* context, const Claim& claim) {
	// Reconcile path: the item is already in the save (crash after commit).
	// This only succeeds as the idempotent replay of a completed claim; a
	// live claim keeps its mix and is handled by the normal flow. v1 keeps
	// this conservative.
	const std::string body = "{\"delivery_token\":" + quoted(claim.token)
		+ ",\"spawned_fingerprint\":" + quoted(claim.fingerprint)
		+ ",\"payment_mix\":[],\"replay\":true}";
	const HttpResult ack = BlockingHttp(D2RL::Http::Method::Post,
		"/v1/claims/" + std::to_string(claim.id) + "/execute", body);
	if (ack.ok) {
		PostConsole(context, "auction-house: claim " + std::to_string(claim.id) + " reconciled");
	}
}

Claim* FindClaim(long long id) {
	for (Claim& claim : g_claims) {
		if (claim.id == id) return &claim;
	}
	return nullptr;
}

void DoClaim(const D2RL::PluginContext* context, long long claimId) {
	EnterCriticalSection(&g_stateLock);
	Claim* claim = FindClaim(claimId);
	if (claim == nullptr && g_claims.size() == 1) claim = &g_claims[0];
	Claim working;
	if (claim != nullptr) working = *claim;
	LeaveCriticalSection(&g_stateLock);
	if (working.id == 0) {
		PostConsole(context, "auction-house: no such claim (ah sync first)");
		return;
	}

	// Authorize (idempotent server-side; a second call returns the token).
	const std::string authBody = "{}";
	const HttpResult authorized = BlockingHttp(D2RL::Http::Method::Post,
		"/v1/claims/" + std::to_string(working.id) + "/authorize", authBody);
	if (!authorized.ok) {
		PostConsole(context, "auction-house: claim " + std::to_string(working.id) + " authorize failed (" + authorized.error + ")");
		return;
	}
	std::string token = working.token;
	ahjson::Value authPayload;
	if (ParseJsonBody(authorized.body, authPayload)) {
		if (const ahjson::Value* found = authPayload.Find("delivery_token")) token = found->text;
	}

	// Parse the escrowed snapshot and verify it against the fingerprint.
	ItemSnapshot snapshot;
	ahjson::Value snapshotValue;
	if (!ParseJsonBody(working.snapshotCanonical, snapshotValue) || !SnapshotFromJson(snapshotValue, snapshot)) {
		PostConsole(context, "auction-house: claim snapshot unreadable; contact the seller");
		return;
	}

	std::string error;
	const D2RL::PlayerHandle player = CapturePlayer(context, error);
	if (player == D2RL::InvalidPlayerHandle) {
		PostConsole(context, "auction-house: " + error);
		return;
	}

	// Crash recovery: the item may already be in the save from a previous
	// session's transaction. Then only the ack is missing. The already
	// parsed escrowed snapshot feeds the gameplay-equality fallback (a
	// drift-delivered item reconciles instead of re-offering).
	if (HaveItemByFingerprint(context, working.fingerprint, &snapshot)) {
		const std::string body = "{\"delivery_token\":" + quoted(token)
			+ ",\"spawned_fingerprint\":" + quoted(working.fingerprint)
			+ ",\"payment_mix\":[],\"replay\":true}";
		const HttpResult ack = BlockingHttp(D2RL::Http::Method::Post,
			"/v1/claims/" + std::to_string(working.id) + "/execute", body);
		PostConsole(context, ack.ok
			? "auction-house: claim " + std::to_string(working.id) + " reconciled from your save"
			: "auction-house: reconcile failed (" + ack.error + ")");
		return;
	}

	// Enter the journal BEFORE the transaction: a crash after commit is then
	// detectable on the next session. The canonical snapshot rides along for
	// the gameplay-equality reconcile fallback.
	JournalEntry entry;
	entry.claimId = working.id;
	entry.token = token;
	entry.fingerprint = working.fingerprint;
	entry.snapshotCanonical = working.snapshotCanonical;
	g_journal.push_back(entry);
	SaveJournal(g_journal);

	EnterCriticalSection(&g_stateLock);
	std::vector<Currency> currencies = g_currencies;
	LeaveCriticalSection(&g_stateLock);

	ExecuteClaimTask task;
	task.player = player;
	task.snapshot = snapshot;
	std::snprintf(task.fingerprint, sizeof(task.fingerprint), "%s", working.fingerprint.c_str());
	task.scalar = working.scalar;
	task.currencies = currencies;
	if (!ScheduleAndWait(context, true, +OnGameExecuteClaim, task)) {
		// Nothing was committed (the transaction is all-or-nothing); drop
		// the journal entry and leave the claim in place.
		g_journal.pop_back();
		SaveJournal(g_journal);
		PostConsole(context, std::string("auction-house: claim refused (") + task.error + ")");
		return;
	}

	const std::string body = "{\"delivery_token\":" + quoted(token)
		+ ",\"spawned_fingerprint\":" + quoted(task.fingerprint)
		+ ",\"mismatch\":" + (task.mismatch ? "true" : "false")
		+ ",\"payment_mix\":" + task.paymentJson + "}";
	const HttpResult ack = BlockingHttp(D2RL::Http::Method::Post,
		"/v1/claims/" + std::to_string(working.id) + "/execute", body);
	if (ack.ok) {
		g_journal.pop_back();
		SaveJournal(g_journal);
		PostConsole(context, "auction-house: claim " + std::to_string(working.id) + " complete -- check your inventory");
	} else {
		PostConsole(context, "auction-house: item delivered; ack failed (" + ack.error
			+ ") -- the journal will replay it");
	}
}

void DoDefer(const D2RL::PluginContext* context, long long claimId) {
	EnterCriticalSection(&g_stateLock);
	Claim* claim = FindClaim(claimId);
	const long long id = claim != nullptr ? claim->id : (g_claims.size() == 1 ? g_claims[0].id : 0);
	LeaveCriticalSection(&g_stateLock);
	if (id == 0) {
		PostConsole(context, "auction-house: no claim to defer");
		return;
	}
	const HttpResult response = BlockingHttp(D2RL::Http::Method::Post,
		"/v1/claims/" + std::to_string(id) + "/defer", "{}");
	PostConsole(context, response.ok
		? "auction-house: claim " + std::to_string(id) + " deferred (grace restarted)"
		: "auction-house: defer failed (" + response.error + ")");
}

void DoPayout(const D2RL::PluginContext* context, long long payoutId) {
	EnterCriticalSection(&g_stateLock);
	Payout* target = nullptr;
	for (Payout& payout : g_payouts) {
		if (payout.id == payoutId) target = &payout;
	}
	Payout working;
	if (target == nullptr && g_payouts.size() == 1) target = &g_payouts[0];
	if (target != nullptr) working = *target;
	LeaveCriticalSection(&g_stateLock);
	if (working.id == 0) {
		PostConsole(context, "auction-house: no payout to collect (ah sync first)");
		return;
	}
	MaterializePayout(context, working);
}

void MaterializePayout(const D2RL::PluginContext* context, const Payout& payout) {
	std::string error;
	const D2RL::PlayerHandle player = CapturePlayer(context, error);
	if (player == D2RL::InvalidPlayerHandle) {
		PostConsole(context, "auction-house: " + error);
		return;
	}
	PayoutTask task;
	task.player = player;
	std::snprintf(task.code, sizeof(task.code), "%s", payout.code.c_str());
	task.quantity = payout.quantity;
	task.gold = payout.kind == "gold";
	std::snprintf(task.snapshot, sizeof(task.snapshot), "%s", payout.snapshot.c_str());
	if (!ScheduleAndWait(context, true, +OnGameMaterializePayout, task)) {
		PostConsole(context, std::string("auction-house: payout ") + std::to_string(payout.id)
			+ " stays pending (" + task.error + ")");
		return;
	}
	const HttpResult ack = BlockingHttp(D2RL::Http::Method::Post,
		"/v1/payouts/" + std::to_string(payout.id) + "/received",
		"{\"delivery_token\":" + quoted(payout.token) + "}");
	PostConsole(context, ack.ok
		? "auction-house: payout " + std::to_string(payout.id) + " collected"
		: "auction-house: payout delivered but the ack failed (" + ack.error + ")");
}

void DoCancelListing(const D2RL::PluginContext* context, long long listingId) {
	const HttpResult response = BlockingHttp(D2RL::Http::Method::Post,
		"/v1/listings/" + std::to_string(listingId) + "/void", "{}");
	if (response.ok) {
		PostConsole(context, "auction-house: listing " + std::to_string(listingId) + " voided");
		return;
	}
	// Surface the server's reason ("listing is sold", ...) instead of a bare
	// "http 409" (field log 2026-12-22: voiding a sold listing).
	std::string serverError = response.error;
	ahjson::Value payload;
	if (ParseJsonBody(response.body, payload)) {
		if (const ahjson::Value* error = payload.Find("error")) serverError = error->text;
	}
	PostConsole(context, "auction-house: void failed (" + serverError + ")");
}

void DoCancelClaim(const D2RL::PluginContext* context, long long claimId) {
	if (claimId <= 0) {
		PostConsole(context, "auction-house: usage: /ah claim cancel <claim_id>");
		return;
	}
	const HttpResult response = BlockingHttp(D2RL::Http::Method::Post,
		"/v1/claims/" + std::to_string(claimId) + "/cancel", "{}");
	PostConsole(context, response.ok
		? "auction-house: claim " + std::to_string(claimId) + " cancelled"
		: "auction-house: claim cancel failed (" + response.error + ")");
}

void DoRegister(const D2RL::PluginContext* context, const std::string& name) {
	if (name.empty() || name.size() > 32) {
		PostConsole(context, "usage: /ah register <name> (1-32 characters)");
		return;
	}
	// Registration needs no token; the server only needs the URL.
	const HttpResult response = BlockingHttp(D2RL::Http::Method::Post, "/v1/register",
		"{\"name\":" + quoted(name) + "}");
	if (!response.ok) {
		std::string serverError = response.error;
		ahjson::Value payload;
		if (ParseJsonBody(response.body, payload)) {
			if (const ahjson::Value* error = payload.Find("error")) serverError = error->text;
		}
		PostConsole(context, "auction-house: registration failed (" + serverError + ")");
		return;
	}
	ahjson::Value payload;
	if (!ParseJsonBody(response.body, payload)) {
		PostConsole(context, "auction-house: bad registration payload from the server");
		return;
	}
	std::string token;
	std::string registeredName = name;
	if (const ahjson::Value* t = payload.Find("token")) token = t->text;
	if (const ahjson::Value* n = payload.Find("name")) registeredName = n->text;
	if (token.empty()) {
		PostConsole(context, "auction-house: registration failed (no token in payload)");
		return;
	}
	// Save token and name into the config TOML.
	char config[4096] {};
	std::uint32_t requiredSize = 0;
	if (!context->ReadConfig(config, sizeof(config), &requiredSize)) {
		PostConsole(context, "auction-house: cannot read the config to save the registration");
		return;
	}
	std::string text(config);
	text = TomlSetString(text, "token", token);
	text = TomlSetString(text, "name", registeredName);
	if (!context->WriteConfig(text.c_str())) {
		PostConsole(context, "auction-house: could not write the config (the token was not saved)");
		return;
	}
	g_config.token = token;
	g_config.name = registeredName;
	PostConsole(context, "auction-house: registered as " + g_config.name
		+ " -- token and name saved to d2rloader/config/auction-house.toml");
}

// ---------------------------------------------------------------------------
// The market panel: F8 or '/ah panel' fetches the market and opens a native
// D2R UI panel (layout JSON registered from memory at load). Buy with
// '/ah buy <id>'. Button click wiring is a planned v2; v1 is a live browser.
// ---------------------------------------------------------------------------

// Geometry: the root carries an explicit LEFT-DOCKED rect (anchor {0, 0.5}
// = the left edge of the screen), so the panel lives entirely on the left
// half and every child is rect-local. The escrow grid is 2 columns x 5
// rows of natural-size (68x68) cells; each cell is an ImageWidget using
// PANEL\loot_filter\slot_select (single slot sprite). Price entry is ZERO-TYPE: a currency dropdown (gold + 33 runes
// + 7 perfect gems, codes verified from items.txt/gems.txt) and a quantity
// dropdown, both DropdownListWidgets per the SDK dropdown example. The layout
// JSON is built at load so the 10 cell tiles and 41 dropdown states are
// generated, not hand-written. 'restart D2R to test JSON changes'.

void __cdecl OnUiApplyPanel(const D2RL::PluginContext* context, void* userData) noexcept {
	auto* task = static_cast<PanelApplyTask*>(userData);
	const D2RL::PanelService* panels = nullptr;
	const D2RL::WidgetService* widgets = nullptr;
	if (context->QueryService(&panels) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasPanelServiceField(panels, D2RL::PanelServiceSize)
		|| context->QueryService(&widgets) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceSize)) {
		std::snprintf(task->error, sizeof(task->error), "panel/widget services unavailable");
		SetEvent(task->done);
		return;
	}
	D2RL::Widgets::WidgetHandle root = D2RL::Widgets::InvalidHandle;
	// Open FIRST: the native widget is only cached after the first open, so
	// a findPanel before the first togglePanel cannot succeed.
	D2RL::Panels::PanelInfo info {};
	info.structSize = D2RL::Panels::PanelInfoSize;
	const bool knownOpen = panels->getPanelInfo(context, g_panelHandle, &info) == D2RL::Panels::Result::Success
		&& info.presentationState == D2RL::Panels::PresentationState::Open;
	if (!knownOpen) {
		if (panels->togglePanel(context, g_panelHandle) != D2RL::Panels::Result::Success) {
			std::snprintf(task->error, sizeof(task->error), "the market panel failed to open (check the loader log for a layout error)");
			SetEvent(task->done);
			return;
		}
	}
	if (widgets->findPanel(context, "auction-house/MarketPanel", &root) != D2RL::Widgets::Result::Success
		|| root == D2RL::Widgets::InvalidHandle) {
		std::snprintf(task->error, sizeof(task->error), "panel opened but the widget path was not found");
		SetEvent(task->done);
		return;
	}
	// All widgets are DIRECT children of the panel root (flat layout since
	// v0.4.3) -- searching under "Frame" finds nothing and the panel would
	// stick at "syncing..." forever.
	const auto setChild = [&](const char* name, const char* text) {
		D2RL::Widgets::WidgetHandle handle = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, name, &handle) == D2RL::Widgets::Result::Success && handle != D2RL::Widgets::InvalidHandle) {
			widgets->setText(context, handle, text);
		}
	};
	const char* statusTextForDisplay = task->status;
	EnterCriticalSection(&g_stateLock);
	if (g_statusOverrideUntil > GetTickCount() && !g_statusOverride.empty()) {
		statusTextForDisplay = g_statusOverride.c_str();
	} else if (!g_defaultStatus.empty()) {
		statusTextForDisplay = g_defaultStatus.c_str();
	}
	LeaveCriticalSection(&g_stateLock);
	setChild("Status", statusTextForDisplay);

	// Restore the last-used dropdown selections (D2R may recreate the widgets
	// between opens, so re-apply per open), then wire the List button's click
	// message -- runtime-bound messages are the documented route to plugin
	// targets (SDK dropdown example pattern).
	if (D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceSetWidgetEventMessageFieldEnd)) {
		D2RL::Widgets::WidgetHandle dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "CurrencyDropdown", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle) {
			widgets->setDropdownSelection(context, dropdown, g_selCurrencyIndex);
		}
		dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "QtyItemsDropdown", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle) {
			widgets->setDropdownSelection(context, dropdown, g_selQuantityIndex);
		}
		dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "QtyGoldDropdown", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle) {
			widgets->setDropdownSelection(context, dropdown, g_selGoldQuantityIndex);
			widgets->setWidgetVisible(context, dropdown, g_selGoldQty);
		}
		dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "QtyItemsDropdown", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle) {
			widgets->setWidgetVisible(context, dropdown, !g_selGoldQty);
		}
		dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "CurrencyDropdown", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle
			&& D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceSetDropdownUpdateMessageFieldEnd)) {
			// Currency swap notification: flips the two quantity dropdowns.
			widgets->setDropdownUpdateMessage(context, dropdown, "auctionhouse", "CurrencyChanged");
		}
		dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "CurrencyDropdown2", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle) {
			widgets->setDropdownSelection(context, dropdown, g_selCurrencyIndex);
		}
		dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "QtyItemsDropdown2", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle) {
			widgets->setDropdownSelection(context, dropdown, g_selQuantityIndex);
		}
		dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "QtyGoldDropdown2", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle) {
			widgets->setDropdownSelection(context, dropdown, g_selGoldQuantityIndex);
			widgets->setWidgetVisible(context, dropdown, g_selGoldQty);
		}
		dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "QtyItemsDropdown2", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle) {
			widgets->setWidgetVisible(context, dropdown, !g_selGoldQty);
		}
		dropdown = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "CurrencyDropdown2", &dropdown) == D2RL::Widgets::Result::Success
			&& dropdown != D2RL::Widgets::InvalidHandle
			&& D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceSetDropdownUpdateMessageFieldEnd)) {
			// Currency swap notification: flips the two quantity dropdowns (pair 2).
			widgets->setDropdownUpdateMessage(context, dropdown, "auctionhouse", "CurrencyChanged");
		}
		// Set all currency dropdowns to "None" (index kCurrencyChoiceCount) as default
		auto SetDropdownToNone = [&](const char* dropdownName) {
			D2RL::Widgets::WidgetHandle dropdown = D2RL::Widgets::InvalidHandle;
			if (widgets->findWidget(context, root, dropdownName, &dropdown) == D2RL::Widgets::Result::Success
				&& dropdown != D2RL::Widgets::InvalidHandle
				&& widgets->setDropdownSelection != nullptr) {
				widgets->setDropdownSelection(context, dropdown, kCurrencyChoiceCount);
			}
		};
		SetDropdownToNone("CurrencyDropdown");
		SetDropdownToNone("CurrencyDropdown2");
		SetDropdownToNone("CurrencyDropdown3");
		SetDropdownToNone("CurrencyDropdown4");
		SetDropdownToNone("CurrencyDropdown5");
		SetDropdownToNone("CurrencyDropdown6");
		D2RL::Widgets::WidgetHandle button = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "ListButton", &button) == D2RL::Widgets::Result::Success
			&& button != D2RL::Widgets::InvalidHandle) {
			if (widgets->setWidgetEventMessage(context, button, D2RL::Widgets::EventKind::Click, "auctionhouse", "List") != D2RL::Widgets::Result::Success) {
				context->LogError("auction-house: the List button click binding failed");
			}
		}
		button = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "BuyButton", &button) == D2RL::Widgets::Result::Success
			&& button != D2RL::Widgets::InvalidHandle) {
			// ALWAYS enabled (field: "buy selected never enables even though
			// auction is selected"); clicking with no selection answers with
			// a chat hint instead.
			widgets->setWidgetEnabled(context, button, true);
			if (widgets->setWidgetEventMessage(context, button, D2RL::Widgets::EventKind::Click, "auctionhouse", "Buy") != D2RL::Widgets::Result::Success) {
				context->LogError("auction-house: the Buy button click binding failed");
			}
		}
		button = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "NextButton", &button) == D2RL::Widgets::Result::Success
			&& button != D2RL::Widgets::InvalidHandle) {
			if (widgets->setWidgetEventMessage(context, button, D2RL::Widgets::EventKind::Click, "auctionhouse", "Next") != D2RL::Widgets::Result::Success) {
				context->LogError("auction-house: the Next button click binding failed");
			}
		}
		button = D2RL::Widgets::InvalidHandle;
		if (widgets->findWidget(context, root, "PrevButton", &button) == D2RL::Widgets::Result::Success
			&& button != D2RL::Widgets::InvalidHandle) {
			if (widgets->setWidgetEventMessage(context, button, D2RL::Widgets::EventKind::Click, "auctionhouse", "Prev") != D2RL::Widgets::Result::Success) {
				context->LogError("auction-house: the Prev button click binding failed");
			}
		}
		// Pagination window: Next exists while rows remain beyond the
		// displayed window; Prev exists while rows precede it.
		{
			EnterCriticalSection(&g_stateLock);
			const long long totalRows = static_cast<long long>(g_market.size());
			const long long offsetRows = g_rowOffset;
			LeaveCriticalSection(&g_stateLock);
			button = D2RL::Widgets::InvalidHandle;
			if (widgets->findWidget(context, root, "NextButton", &button) == D2RL::Widgets::Result::Success
				&& button != D2RL::Widgets::InvalidHandle) {
				widgets->setWidgetVisible(context, button, offsetRows + 12 < totalRows);
			}
			button = D2RL::Widgets::InvalidHandle;
			if (widgets->findWidget(context, root, "PrevButton", &button) == D2RL::Widgets::Result::Success
				&& button != D2RL::Widgets::InvalidHandle) {
				widgets->setWidgetVisible(context, button, offsetRows > 0);
			}
		}
			// The market row pool: text on the TextBox, tooltip + enabled state
			// on the checkbox, checkbox state from the persisted selection.
			// The click message lives in the layout JSON (onClickMessage), so
			// widget recreation between opens cannot lose it.
			int selectedRowCopy = -1;
			long long rowOffsetCopy = 0;
			EnterCriticalSection(&g_stateLock);
			selectedRowCopy = g_selectedRow;
			rowOffsetCopy = g_rowOffset;
			LeaveCriticalSection(&g_stateLock);
			for (int i = 0; i < 12; ++i) {
				D2RL::Widgets::WidgetHandle rowText = D2RL::Widgets::InvalidHandle;
				if (widgets->findWidget(context, root, AhRowTextName(i), &rowText) == D2RL::Widgets::Result::Success
					&& rowText != D2RL::Widgets::InvalidHandle) {
					widgets->setText(context, rowText, task->rowLines[i]);
				}
				D2RL::Widgets::WidgetHandle rowCurrency = D2RL::Widgets::InvalidHandle;
				if (widgets->findWidget(context, root, AhRowCurrencyName(i), &rowCurrency) == D2RL::Widgets::Result::Success
					&& rowCurrency != D2RL::Widgets::InvalidHandle) {
					widgets->setText(context, rowCurrency, task->rowCurrencies[i]);
				}
				D2RL::Widgets::WidgetHandle rowSel = D2RL::Widgets::InvalidHandle;
				if (widgets->findWidget(context, root, AhRowButtonName(i), &rowSel) != D2RL::Widgets::Result::Success
					|| rowSel == D2RL::Widgets::InvalidHandle) {
					continue;
				}
				widgets->setTooltipText(context, rowSel, task->rowTooltips[i]);
				widgets->setWidgetEnabled(context, rowSel, task->rowIds[i] != 0);
				// Runtime click binding as well: the layout JSON's
				// onClickMessage alone did not deliver Select in the field
				// (Buy answered "click a listing row first" with a row
				// selected), and runtime bindings are the proven path.
				char selectCommand[24] = {};
				std::snprintf(selectCommand, sizeof(selectCommand), "Select%lld", rowOffsetCopy + i);
				widgets->setWidgetEventMessage(context, rowSel, D2RL::Widgets::EventKind::Click, "auctionhouse", selectCommand);
				// Rows without a listing vanish entirely -- ten empty checkboxes
				// overtook the panel in the field (v0.9.7 screenshot).
				widgets->setWidgetVisible(context, rowSel, task->rowIds[i] != 0);
				widgets->setToggleState(context, rowSel, rowOffsetCopy + i == selectedRowCopy);
			}
	}
	task->ok = true;
	SetEvent(task->done);
}

// Clamp the pagination offset so the 12-row window stays inside the
// row list: offset in [0, max(0, total-12)] (0 when total <= 12).
long long AhClampRowOffset(long long offset, std::size_t totalRows) {
	const long long total = static_cast<long long>(totalRows);
	if (total <= 12) return 0;
	if (offset < 0) return 0;
	const long long maxOffset = total - 12;
	return offset > maxOffset ? maxOffset : offset;
}

// Fill the task row pool from the window rows[offset .. offset+12).
// Rows past the window are left empty (id 0: no checkbox).
void AhTaskFillWindow(PanelApplyTask& task, const std::vector<MarketRow>& rows, long long offset) {
	for (int i = 0; i < 12; ++i) {
		task.rowLines[i][0] = 0;
		task.rowCurrencies[i][0] = 0;
		task.rowTooltips[i][0] = 0;
		task.rowIds[i] = 0;
	}
	const std::size_t count = rows.size();
	for (int i = 0; i < 12; ++i) {
		const long long idx = offset + i;
		if (idx < 0 || static_cast<std::size_t>(idx) >= count) break;
		const MarketRow& row = rows[static_cast<std::size_t>(idx)];
		std::snprintf(task.rowLines[i], sizeof(task.rowLines[i]), "%s", row.titleLine.c_str());
		std::snprintf(task.rowCurrencies[i], sizeof(task.rowCurrencies[i]), "%s", row.currencyLine.c_str());
		std::snprintf(task.rowTooltips[i], sizeof(task.rowTooltips[i]), "%s", row.tooltip.c_str());
		task.rowIds[i] = row.id;
	}
}

// Rebuild the panel task from the current g_market row pool (showing
// the window g_rowOffset .. g_rowOffset+12) and schedule the apply.
// Used by the Next/Prev pagination commands.
void RefreshMarketWindow(const D2RL::PluginContext* context) {
	PanelApplyTask task {};
	EnterCriticalSection(&g_stateLock);
	const long long offset = AhClampRowOffset(g_rowOffset, g_market.size());
	AhTaskFillWindow(task, g_market, offset);
	std::string windowStatus;
	if (g_market.empty()) {
		windowStatus = "market (no rows)";
	} else {
		const long long totalRows = static_cast<long long>(g_market.size());
		const long long last = offset + 11 < totalRows ? offset + 11 : totalRows - 1;
		char buf[64];
		std::snprintf(buf, sizeof(buf), "market (rows %lld..%lld of %lld)", offset, last, totalRows);
		windowStatus = buf;
	}
	std::snprintf(task.status, sizeof(task.status), "%s", windowStatus.c_str());
	g_statusOverride = windowStatus;
	g_statusOverrideUntil = GetTickCount() + 10000;
	LeaveCriticalSection(&g_stateLock);
	if (!ScheduleAndWait(context, false, +OnUiApplyPanel, task)) {
		PostConsole(context, std::string("auction-house: panel refresh failed (") + task.error + ")");
	}
}

void DoPanelBrowse(const D2RL::PluginContext* context) {
	const HttpResult response = BlockingHttp(D2RL::Http::Method::Get, "/v1/browse", "");
	if (!response.ok) {
		PostConsole(context, "auction-house: market fetch failed (" + response.error + ")");
		return;
	}
	ahjson::Value root;
	if (!ParseJsonBody(response.body, root)) {
		PostConsole(context, "auction-house: bad market payload from the server");
		return;
	}

	PanelApplyTask task {};
	std::string statusText = "market";
	std::string revCopy;
	EnterCriticalSection(&g_stateLock);
	revCopy = g_serverRev;
	LeaveCriticalSection(&g_stateLock);
		if (const ahjson::Value* listings = root.Find("listings"); listings != nullptr && listings->type == ahjson::Type::Array) {
		const int total = static_cast<int>(listings->items.size());
		std::vector<MarketRow> rows;
		for (const ahjson::Value& entry : listings->items) {
			long long id = 0, quality = 0, scalar = 0, itemLevel = 0, sockets = 0;
			std::string name, code, qualityName, priceDisplay, seller;
			bool ethereal = false;
			if (const ahjson::Value* v = entry.Find("id")) v->AsInt(id);
			if (const ahjson::Value* v = entry.Find("quality")) v->AsInt(quality);
			if (const ahjson::Value* v = entry.Find("item_level")) v->AsInt(itemLevel);
			if (const ahjson::Value* v = entry.Find("socket_count")) v->AsInt(sockets);
			if (const ahjson::Value* v = entry.Find("price_scalar")) v->AsInt(scalar);
			if (const ahjson::Value* v = entry.Find("item_name")) v->AsText(name);
			if (const ahjson::Value* v = entry.Find("code")) v->AsText(code);
			if (const ahjson::Value* v = entry.Find("quality_name")) v->AsText(qualityName);
			if (const ahjson::Value* v = entry.Find("price_display")) v->AsText(priceDisplay);
			if (const ahjson::Value* v = entry.Find("seller")) v->AsText(seller);
			if (const ahjson::Value* v = entry.Find("ethereal")) ethereal = v->boolean;
			static const char* kQualityLabels[] = { "?", "Low", "Normal", "Superior", "Magic", "Set", "Rare", "Unique", "Crafted" };
			const char* qualityLabel = quality >= 1 && quality <= 8 ? kQualityLabels[quality] : "?";
			// Prefer the real in-game tooltip captured at listing time; the
			// synthesized summary is the fallback for legacy listings.
			std::string serverTooltip;
			if (const ahjson::Value* v = entry.Find("tooltip")) v->AsText(serverTooltip);
			// The price display is one line per currency entry (server
			// entries_price_display). The main row keeps the first entry in
			// the price slot; the remaining entries become their own rows,
			// so a listing with N currencies spans N rows. Only the first
			// row of a listing keeps its checkbox (row.id); the rest are
			// bare payment lines (alignment is applied per window in
			// AhTaskFillWindow).
			const std::vector<std::string> priceLines = AhSplitLines(priceDisplay);
			const std::string firstPrice = priceLines.empty() ? std::string() : priceLines[0];
			std::string title;
			MarketRow row;
			row.id = id;
			if (!serverTooltip.empty()) {
				row.tooltip = serverTooltip;
				// item_name is the server-resolved real name (excel tables);
				// the tooltip's own first line is not always the name.
				title = name.empty() ? AhFirstLine(serverTooltip.c_str()) : name;
			} else {
				title = name.empty() ? code + " (" + qualityLabel + ")" : name;
				row.tooltip = title + " [" + code + "]\n"
					+ std::string(qualityLabel) + " -- ilvl " + std::to_string(itemLevel)
					+ (sockets > 0 ? " -- " + std::to_string(sockets) + " sockets" : "")
					+ (ethereal ? " -- ethereal" : "") + "\n"
					+ "Price: " + priceDisplay + "  (" + std::to_string(scalar) + " gold-eq)\n"
					+ "Seller: " + seller + "\n"
					+ "Click to select, then press Buy";
			}
			// Trim a leading space defensively (invisible PUA glyphs in the
			// game's name line used to ride through as "extra space").
			while (!title.empty() && title.front() == ' ') title.erase(title.begin());
			const std::string titleLine = "#" + std::to_string(id) + "  " + title + " -";
			row.titleLine = titleLine;
			row.currencyLine = firstPrice + " - " + seller;
			rows.push_back(row);
			for (std::size_t k = 1; k < priceLines.size(); ++k) {
				MarketRow extra;
				extra.id = 0;
				extra.currencyLine = priceLines[k];
				rows.push_back(extra);
			}
		}
		// The task row pool shows a 12-row window of the full row
		// list (g_rowOffset .. g_rowOffset+12).
		const long long offset = AhClampRowOffset(g_rowOffset, rows.size());
		AhTaskFillWindow(task, rows, offset);
		statusText = "server " + (revCopy.empty() ? "?" : revCopy) + "  |  " + std::to_string(total)
			+ " active listing(s)" + (rows.size() > 12 ? "  |  " + std::to_string(rows.size()) + " rows total" : "")
			+ "  |  escrow grid: " + (g_gridBound ? "ready" : "unavailable");
		if (rows.empty()) std::snprintf(task.rowLines[0], sizeof(task.rowLines[0]), "No active listings yet. Create one below: drag an item into the grid.");
		EnterCriticalSection(&g_stateLock);
		g_rowOffset = offset;
		g_market = rows;
		LeaveCriticalSection(&g_stateLock);
	}
	std::snprintf(task.status, sizeof(task.status), "%s", statusText.c_str());
	EnterCriticalSection(&g_stateLock);
	g_defaultStatus = statusText;
	LeaveCriticalSection(&g_stateLock);
	if (!ScheduleAndWait(context, false, +OnUiApplyPanel, task)) {
		PostConsole(context, std::string("auction-house: panel refresh failed (") + task.error + ")");
	}
}

void DoBuy(const D2RL::PluginContext* context, long long listingId) {
	if (listingId <= 0) {
		PostConsole(context, "usage: /ah buy <listing id>  (ids are shown in the market panel, F8)");
		return;
	}
	const HttpResult response = BlockingHttp(D2RL::Http::Method::Post,
		"/v1/listings/" + std::to_string(listingId) + "/buy", "{}");
	if (!response.ok) {
		std::string serverError = response.error;
		ahjson::Value payload;
		if (ParseJsonBody(response.body, payload)) {
			if (const ahjson::Value* error = payload.Find("error")) serverError = error->text;
		}
		PostConsole(context, "auction-house: buy refused (" + serverError + ")");
		return;
	}
	long long claimId = 0;
	ahjson::Value payload;
	if (ParseJsonBody(response.body, payload)) {
		if (const ahjson::Value* id = payload.Find("claim_id")) id->AsInt(claimId);
	}
	PostConsole(context, "auction-house: bought listing " + std::to_string(listingId)
		+ " -- claim #" + std::to_string(claimId) + " reserved: paying now...");
	// The claim is chained and executed by its intent below; suppress the
	// pending-claim notification, which would otherwise tell the user to
	// run 'ah claim' for a claim the plugin chains itself.
	if (claimId > 0) {
		EnterCriticalSection(&g_stateLock);
		MarkNotified(g_notifiedClaims, claimId);
		LeaveCriticalSection(&g_stateLock);
	}
	// Buying from the panel IS the payment confirmation: chain the claim
	// directly (it re-validates affordability and errors into chat).
	// The sync goes first: DoClaim looks claims up in the local cache,
	// which only knows the bought claim after a sync has run.
	IntentRequest syncRequest {};
	syncRequest.kind = Intent::Sync;
	EnqueueIntent(syncRequest);
	IntentRequest claimRequest {};
	claimRequest.kind = Intent::Claim;
	claimRequest.numeric = claimId;
	claimRequest.chained = true;
	EnqueueIntent(claimRequest);
}

// ---------------------------------------------------------------------------
// Drag-and-drop listing: the escrow grid (a bound custom player page) holds
// the item, the game's own UI handles the drag. "List" snapshots every item
// in the page, escrows it server-side, then destroys it game-side --
// upload-first/delete-after.
// ---------------------------------------------------------------------------

void __cdecl OnGameCollectEscrow(const D2RL::PluginContext* context, void* userData) noexcept {
	auto* task = static_cast<CollectEscrowTask*>(userData);
	const D2RL::InventoryService* inventory = nullptr;
	if (context->QueryService(&inventory) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasInventoryServiceField(inventory, D2RL::InventoryServiceRequiredSize)) {
		std::snprintf(task->error, sizeof(task->error), "no inventory service");
		SetEvent(task->done);
		return;
	}
	D2RL::Inventory::ItemFilter filter {};
	filter.structSize = D2RL::Inventory::ItemFilterSize;
	filter.containerMask = D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::CustomPage);
	const auto callback = [](const D2RL::PluginContext* callbackContext, const D2RL::Items::ItemInfo* info, void* userData) noexcept -> D2RL::Inventory::IterationAction {
		auto* self = static_cast<CollectEscrowTask*>(userData);
		if (info == nullptr) return D2RL::Inventory::IterationAction::Continue;
		if (self->count >= 12) return D2RL::Inventory::IterationAction::Stop;
		ItemSnapshot snap;
		// Full-fidelity capture: base fields, stats, socketed contents and
		// the runeword identity. A capture that cannot carry the socketed
		// contents skips the item -- listing it would destroy the contents
		// after the escrow POST with only the base snapshot stored.
		if (SnapshotFromItemInfo(*info, snap)
			&& CaptureSnapshotContents(callbackContext, self->items, self->unitsService, *info, snap)) {
			self->handles[self->count] = info->handle;
			self->units[self->count] = info->unit;
			self->snapshots[self->count] = snap;
			// Fallback tooltip attempt right here on the authoritative
			// thread; the UI-thread pass below is primary (it builds the
			// real hover tooltip, which includes the socketed contents).
			self->tooltips[self->count][0] = 0;
			if (self->itemsReady) {
				std::uint32_t required = 0;
				if (self->items->getItemTooltip(callbackContext, info->handle,
					self->tooltips[self->count], sizeof(self->tooltips[self->count]),
					&required) != D2RL::Items::Result::Success) {
					self->tooltips[self->count][0] = 0;
				}
			}
			++self->count;
		} else if (info->socketedItemCount > 0) {
			++self->uncapturedCount;
		}
		return D2RL::Inventory::IterationAction::Continue;
	};
	task->ok = inventory->forEachInventoryItem(context, task->player, &filter, +callback, task) == D2RL::Inventory::Result::Success;
	if (!task->ok) std::snprintf(task->error, sizeof(task->error), "escrow scan failed");
	SetEvent(task->done);
}

// Tooltip capture runs on the UI thread (getItemTooltip builds the game's
// real item tooltip there); item handles from the game-thread collect resolve
// fine here as long as the items are still live.

int AhTooltipLineCount(const char* text) noexcept {
	if (text == nullptr || text[0] == 0) return 0;
	int lines = 1;
	for (const char* p = text; *p != 0; ++p) {
		if (*p == '\n') ++lines;
	}
	return lines;
}

// The SDK has no named field-end for getItemTooltipForUnit (offset 152):
// guards against reading a pointer the loader never wrote.
inline constexpr uint32_t kItemServiceTooltipForUnitFieldEnd =
	static_cast<uint32_t>(offsetof(D2RL::ItemService, getItemTooltipForUnit))
	+ sizeof(D2RL::Items::GetItemTooltipForUnitFn);

void __cdecl OnUiCaptureTooltips(const D2RL::PluginContext* context, void* userData) noexcept {
	auto* task = static_cast<TooltipPassTask*>(userData);
	const D2RL::ItemService* items = nullptr;
	if (context->QueryService(&items) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasItemServiceField(items, D2RL::ItemServiceTooltipFieldEnd)) {
		SetEvent(task->done);
		return; // tooltips are optional: empty means the synthesized fallback
	}
	std::uint32_t failedCode = 0;
	bool reported = false;
	for (std::uint32_t i = 0; i < task->count; ++i) {
		// THREE builder variants, richest wins (more lines; ties prefer ui,
		// then unit, then the game-thread text). Field findings 2026-12-22:
		// the builds omit different things per ITEM (the original Steel
		// sword captured full stat lines; the recreated one came back
		// base-only on BOTH the handle builds), so every candidate is tried
		// and the counts are logged for diagnosis.
		const char* winner = "game";
		const char* bestText = task->gameThreadText[i];
		int bestLines = AhTooltipLineCount(bestText);
		std::uint32_t required = 0;
		char attempt[2048];
		const D2RL::Items::Result result = items->getItemTooltip(context, task->handles[i],
			attempt, sizeof(attempt), &required);
		if (result == D2RL::Items::Result::Success && attempt[0] != 0
			&& AhTooltipLineCount(attempt) >= bestLines) {
			bestText = attempt;
			bestLines = AhTooltipLineCount(attempt);
			winner = "ui";
		} else if (result != D2RL::Items::Result::Success && !reported) {
			reported = true;
			failedCode = static_cast<std::uint32_t>(result);
		}
		if (D2RL::HasItemServiceField(items, kItemServiceTooltipForUnitFieldEnd)
				&& items->getItemTooltipForUnit != nullptr
				&& task->units[i] != D2RL::InvalidUnitHandle) {
			char unitAttempt[2048];
			std::uint32_t unitRequired = 0;
			const D2RL::Items::Result unitResult = items->getItemTooltipForUnit(context, task->units[i],
				unitAttempt, sizeof(unitAttempt), &unitRequired);
			if (unitResult == D2RL::Items::Result::Success && unitAttempt[0] != 0
				&& AhTooltipLineCount(unitAttempt) > bestLines) {
				bestText = unitAttempt;
				bestLines = AhTooltipLineCount(unitAttempt);
				winner = "unit";
			}
		}
		std::snprintf(task->tooltips[i], sizeof(task->tooltips[i]), "%s", bestText);
		{
			char captureLog[128] = {};
			std::snprintf(captureLog, sizeof(captureLog),
				"tooltip: picked %s (%d lines) for escrow item %u", winner, bestLines, i);
			AhAppendLog(captureLog);
		}
	}
	if (failedCode != 0) {
		task->failedResult = failedCode;
	}
	SetEvent(task->done);
}

void __cdecl OnGameDestroyHandle(const D2RL::PluginContext* context, void* userData) noexcept {
	auto* task = static_cast<DestroyHandleTask*>(userData);
	const D2RL::ItemService* items = nullptr;
	if (context->QueryService(&items) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasItemServiceField(items, D2RL::ItemServiceSize)) {
		std::snprintf(task->error, sizeof(task->error), "item service unavailable");
		SetEvent(task->done);
		return;
	}
	// The escrowed item may legitimately carry socketed contents now; the
	// server already holds the full snapshot, so destroy the contents too.
	task->ok = items->destroyItem(context, task->player, task->item, D2RL::Items::SocketedItemPolicy::DestroyContents) == D2RL::Items::Result::Success;
	if (!task->ok) std::snprintf(task->error, sizeof(task->error), "destroyItem failed");
	SetEvent(task->done);
}

void DoListGrid(const D2RL::PluginContext* context, const std::vector<std::pair<std::string, long long>>& entries) {
	if (entries.empty()) {
		PostConsole(context, "auction-house: no listing entries -- pick at least one currency/quantity pair");
		return;
	}
	const std::string& unit = entries[0].first;
	const long long amount = entries[0].second;
	if (!g_gridBound) {
		PostConsole(context, "auction-house: the escrow grid is not available on this install (check the D2RLoader log for 'escrow grid binding was refused')");
		return;
	}
	std::string error;
	const D2RL::PlayerHandle player = CapturePlayer(context, error);
	if (player == D2RL::InvalidPlayerHandle) {
		PostConsole(context, "auction-house: " + error);
		return;
	}
	CollectEscrowTask collect;
	collect.player = player;
	{
		const D2RL::ItemService* itemService = nullptr;
		collect.itemsReady = context->QueryService(&itemService) == D2RL::ServiceQueryResult::Success
			&& D2RL::HasItemServiceField(itemService, D2RL::ItemServiceTooltipFieldEnd);
		collect.items = collect.itemsReady ? itemService : nullptr;
		const D2RL::UnitService* unitService = nullptr;
		collect.unitsReady = context->QueryService(&unitService) == D2RL::ServiceQueryResult::Success
			&& D2RL::HasUnitServiceField(unitService, D2RL::UnitServiceToItemHandleFieldEnd);
		collect.unitsService = collect.unitsReady ? unitService : nullptr;
	}
	if (!ScheduleAndWait(context, true, +OnGameCollectEscrow, collect)) {
		PostConsole(context, std::string("auction-house: escrow scan failed (") + collect.error + ")");
		return;
	}
	// The socketed-content refusal comes FIRST: an item whose contents could
	// not be captured never reaches `count`, and the empty-grid message must
	// not mask it.
	if (collect.uncapturedCount > 0) {
		PostConsole(context, std::to_string(collect.uncapturedCount)
			+ " escrow item(s) have socketed contents the snapshot cannot carry -- not listable (the exact reason is in auction-house.log)");
		return;
	}
	if (collect.count == 0) {
		PostConsole(context, "auction-house: drag an item into the escrow grid (lower left of the panel) first");
		return;
	}

	// Capture the game's REAL item tooltips (actual name, colors, affixes)
	// while the items are still live -- these are stored with each listing so
	// buyers see the true tooltip on hover instead of item codes.
	TooltipPassTask tooltips;
	tooltips.count = collect.count;
	for (std::uint32_t i = 0; i < collect.count; ++i) {
		tooltips.handles[i] = collect.handles[i];
		std::snprintf(tooltips.tooltips[i], sizeof(tooltips.tooltips[i]), "%s", collect.tooltips[i]);
		tooltips.units[i] = collect.units[i];
		// Backup of the game-thread build: the UI pass picks whichever
		// capture is richer (the two builders omit different things).
		std::snprintf(tooltips.gameThreadText[i], sizeof(tooltips.gameThreadText[i]), "%s", collect.tooltips[i]);
	}
	ScheduleAndWait(context, false, +OnUiCaptureTooltips, tooltips);
	int captured = 0;
	for (std::uint32_t i = 0; i < collect.count; ++i) {
		if (tooltips.tooltips[i][0] != 0) ++captured;
	}
	if (captured == 0) {
		PostConsole(context, "auction-house: real tooltip capture failed on both threads -- listing falls back to the item code");
	} else {
		PostConsole(context, "auction-house: captured real tooltips for " + std::to_string(captured) + " of " + std::to_string(collect.count) + " item(s)");
	}

	int listed = 0;
	for (std::uint32_t i = 0; i < collect.count; ++i) {
		const ItemSnapshot& snap = collect.snapshots[i];
		const std::string fingerprint = SnapshotFingerprint(snap);
		const std::string realTooltip = tooltips.tooltips[i];
		// The item name is the LAST tooltip line that survives color-code
		// stripping AND carries a letter. Field findings 2026-12-22: grid
		// tooltips can START with a color-code-only line ("3"), and the
		// UI-thread grid layout puts the NAME at the BOTTOM (after the
		// socket header and stat lines) -- listing #39's name became
		// "Socketed (2)" when the scan ran front to back. No usable line ->
		// omit item_name; the server then resolves the name from its excel
		// tables.
		std::string realName;
		std::string remaining = realTooltip;
		while (!remaining.empty()) {
			const std::size_t nl = remaining.find_last_of('\n');
			const std::string line = (nl == std::string::npos)
				? remaining : remaining.substr(nl + 1);
			if (AhCleanItemName(line.c_str(), realName)) break;
			realName.clear();
			if (nl == std::string::npos) break;
			remaining.resize(nl);
		}
		std::string body = "{\"snapshot\":";
		AppendSnapshotJson(body, snap);
		body += ",\"fingerprint\":" + quoted(fingerprint);
		if (entries.size() > 1) {
			body += ",\"entries\":[";
			for (std::size_t ei = 0; ei < entries.size(); ++ei) {
				if (ei > 0) body += ",";
				body += "{\"unit\":" + quoted(entries[ei].first) + ",\"amount\":" + std::to_string(entries[ei].second) + "}";
			}
			body += "]";
		} else {
			body += ",\"unit\":" + quoted(unit);
			body += ",\"amount\":" + std::to_string(amount);
		}
		if (!realTooltip.empty()) {
			body += ",\"tooltip\":" + quoted(realTooltip);
			if (!realName.empty()) {
				body += ",\"item_name\":" + quoted(realName.substr(0, 64));
			}
		}
		body += ",\"patch_tag\":\"sdk-plugin\"}";
		const HttpResult created = BlockingHttp(D2RL::Http::Method::Post, "/v1/listings", body);
		if (!created.ok) {
			std::string serverError = created.error;
			ahjson::Value payload;
			if (ParseJsonBody(created.body, payload)) {
				if (const ahjson::Value* e = payload.Find("error")) serverError = e->text;
			}
			PostConsole(context, "auction-house: listing refused (" + serverError + "); the item stays in the escrow grid");
			continue;
		}
		long long listingId = 0;
		ahjson::Value payload;
		if (ParseJsonBody(created.body, payload)) {
			if (const ahjson::Value* id = payload.Find("listing_id")) id->AsInt(listingId);
		}
		// Snapshot escrowed server-side: now pull the item out of the grid.
		DestroyHandleTask destroy;
		destroy.player = player;
		destroy.item = collect.handles[i];
		if (!ScheduleAndWait(context, true, +OnGameDestroyHandle, destroy)) {
			PostConsole(context, std::string("auction-house: removal failed (") + destroy.error
				+ "); listing stays pending -- void with /ah cancel " + std::to_string(listingId) + " or trade carefully");
			continue;
		}
		const HttpResult ack = BlockingHttp(D2RL::Http::Method::Post,
			"/v1/listings/" + std::to_string(listingId) + "/extracted",
			"{\"fingerprint\":" + quoted(fingerprint) + "}");
		if (ack.ok) {
			++listed;
			std::string payText;
			for (std::size_t ei = 0; ei < entries.size(); ++ei) {
				if (ei > 0) payText += ", ";
				payText += std::to_string(entries[ei].second) + " " + entries[ei].first;
			}
			PostConsole(context, "auction-house: listing " + std::to_string(listingId) + " live for " + payText);
		} else {
			PostConsole(context, "auction-house: item removed but the ack failed (" + ack.error + "); it will retry on the next sync");
		}
	}
	if (listed > 0) {
		PostConsole(context, "auction-house: " + std::to_string(listed) + " listing(s) created -- F8 refreshes the market");
	}
}
