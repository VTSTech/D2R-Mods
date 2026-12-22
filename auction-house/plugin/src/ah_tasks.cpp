// ah_tasks.cpp -- tasks: task plumbing and UI/game-thread task callbacks
#include "ah_plugin.h"

void __cdecl OnUiDeliverMessage(const D2RL::PluginContext* context, void* userData) noexcept {
	std::string* message = static_cast<std::string*>(userData);
	if (message == nullptr) return;
	bool delivered = false;
	bool serviceTooOld = false;
	if (context != nullptr) {
		const D2RL::ChatCommandService* chat = nullptr;
		if (context->QueryService(&chat) == D2RL::ServiceQueryResult::Success
			&& D2RL::HasChatCommandServiceField(chat, D2RL::ChatCommandServiceRequiredSize)) {
			if (D2RL::HasChatCommandServiceField(chat, D2RL::ChatCommandServicePostLocalLineFieldEnd)) {
				// 0.5.0+ loader: real-time chat delivery.
				delivered = chat->postLocalLine(context, message->c_str()) == D2RL::ChatCommands::Result::Success;
			} else {
				// 0.4.0-era chat service: reply()/registerCommand exist but
				// postLocalLine does not.
				serviceTooOld = true;
			}
		}
		if (!delivered) {
			// Console fallback keeps a trace the loader log and the dev
			// console can see; '/ah log' replays these lines in chat.
			context->WriteConsoleMessage(message->c_str());
		}
	}
	{
		EnterCriticalSection(&g_stateLock);
		g_chatLog.push_back(*message);
		if (g_chatLog.size() > 12) g_chatLog.pop_front();
		LeaveCriticalSection(&g_stateLock);
	}
	if (serviceTooOld && context != nullptr) {
		static bool s_told = false;
		if (!s_told) {
			s_told = true;
			context->LogError("auction-house: this loader's chat service predates postLocalLine -- live lines fall back to the console; '/ah log' shows the recent lines in chat");
		}
	}
	delete message;
}

void PostConsole(const D2RL::PluginContext* context, const std::string& message) {
	AhAppendLog(message.c_str());
	const D2RL::ThreadService* threads = nullptr;
	if (context->QueryService(&threads) != D2RL::ServiceQueryResult::Success || !D2RL::HasThreadServiceField(threads, D2RL::ThreadServiceSize)) {
		return;
	}
	std::string* copy = new (std::nothrow) std::string(message);
	if (copy == nullptr) return;
	if (threads->runOnUiThread(context, OnUiDeliverMessage, copy) != D2RL::Threads::Result::Success) {
		delete copy;
	}
}

// Names the FIRST gameplay difference between the captured socket contents
// and the expected ones, for the fidelity-drift log (field finding
// 2026-12-22: "contents differ (captured 2 socket(s))" with no hint which
// child or field). Returns nothing when everything visible matches.
void AhSocketDiffHint(const ItemSnapshot& captured, const ItemSnapshot& expected,
	char* out, std::size_t outSize) noexcept {
	out[0] = 0;
	for (std::size_t i = 0; i < captured.sockets.size() && i < expected.sockets.size(); ++i) {
		const SocketEntry& got = captured.sockets[i];
		const SocketEntry& want = expected.sockets[i];
		if (got.socketIndex != want.socketIndex) {
			std::snprintf(out, outSize, "child %zu landed in socket %d, expected socket %d",
				i, got.socketIndex, want.socketIndex);
			return;
		}
		if (got.item.code != want.item.code) {
			std::snprintf(out, outSize, "socket %d holds %.4s, expected %.4s",
				want.socketIndex, got.item.code.c_str(), want.item.code.c_str());
			return;
		}
		if (got.item.quality != want.item.quality) {
			std::snprintf(out, outSize, "socket %d (%.4s): quality %d, expected %d",
				want.socketIndex, got.item.code.c_str(), got.item.quality, want.item.quality);
			return;
		}
		if (got.item.stats != want.item.stats) {
			std::snprintf(out, outSize, "socket %d (%.4s): stat values differ (got %zu entries, want %zu)",
				want.socketIndex, got.item.code.c_str(), got.item.stats.size(), want.item.stats.size());
			return;
		}
		bool affixesDiffer = false;
		for (int a = 0; a < 3; ++a) {
			if (got.item.prefixes[a] != want.item.prefixes[a] || got.item.suffixes[a] != want.item.suffixes[a]) {
				affixesDiffer = true;
			}
		}
		if (affixesDiffer) {
			std::snprintf(out, outSize, "socket %d (%.4s): affix ids differ",
				want.socketIndex, got.item.code.c_str());
			return;
		}
		if (got.item.ethereal != want.item.ethereal || got.item.identified != want.item.identified) {
			std::snprintf(out, outSize, "socket %d (%.4s): state flags differ",
				want.socketIndex, got.item.code.c_str());
			return;
		}
	}
	if (captured.sockets.size() != expected.sockets.size()) {
		std::snprintf(out, outSize, "content count %zu, expected %zu",
			captured.sockets.size(), expected.sockets.size());
		return;
	}
	// The children can all match while the PARENT differs. The ladder's base
	// checks cover quality/sockets/quantity/ethereal/affixes, so the usual
	// suspects here are the quality record row (only identity for
	// Inferior/Set/Unique -- for other qualities the loader refuses rows in
	// the create spec, so a mismatch there is not the blocker), identified,
	// and the parent's stat list (order-insensitive).
	const bool recordQuality = expected.quality == 1 || expected.quality == 5 || expected.quality == 7;
	if (recordQuality && captured.qualityRecordId != expected.qualityRecordId) {
		std::snprintf(out, outSize, "parent quality record %d vs %d",
			captured.qualityRecordId, expected.qualityRecordId);
		return;
	}
	if (captured.identified != expected.identified) {
		std::snprintf(out, outSize, "parent identified %d vs %d",
			captured.identified ? 1 : 0, expected.identified ? 1 : 0);
		return;
	}
	if (!StatListsEqual(captured.stats, expected.stats)) {
		std::snprintf(out, outSize, "parent stat values differ (got %zu entries, want %zu)",
			captured.stats.size(), expected.stats.size());
		return;
	}
	if (captured.isRuneword != expected.isRuneword
		|| captured.runewordRecordId != expected.runewordRecordId
		|| captured.runewordNameId != expected.runewordNameId) {
		std::snprintf(out, outSize, "runeword identity differs");
		return;
	}
	std::snprintf(out, outSize, "parent difference not localized (seed/durability-only drift?)");
}

// ---------------------------------------------------------------------------
// Scheduled task plumbing: worker schedules, waits (it owns all blocking),
// callbacks stay short and touch only their task struct.
// ---------------------------------------------------------------------------

void __cdecl OnUiCapturePlayer(const D2RL::PluginContext* context, void* userData) noexcept {
	auto* task = static_cast<CapturePlayerTask*>(userData);
	const D2RL::InventoryService* inventory = nullptr;
	if (context->QueryService(&inventory) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasInventoryServiceField(inventory, D2RL::InventoryServiceRequiredSize)) {
		std::snprintf(task->error, sizeof(task->error), "no inventory service");
		SetEvent(task->done);
		return;
	}
	task->ok = inventory->getLocalPlayer(context, &task->player) == D2RL::Inventory::Result::Success
		&& task->player != D2RL::InvalidPlayerHandle;
	if (!task->ok) std::snprintf(task->error, sizeof(task->error), "no local player (in a game?)");
	SetEvent(task->done);
}

D2RL::PlayerHandle CapturePlayer(const D2RL::PluginContext* context, std::string& error) {
	CapturePlayerTask task;
	if (!ScheduleAndWait(context, false, +OnUiCapturePlayer, task)) {
		error = task.error;
		return D2RL::InvalidPlayerHandle;
	}
	return task.player;
}

// ---------------------------------------------------------------------------
// Game task: fingerprint scan. Reads the authoritative inventory and reports
// whether an item matching the fingerprint exists (stored containers only --
// never equipped or ground items).
// ---------------------------------------------------------------------------

void __cdecl OnGameScanFingerprint(const D2RL::PluginContext* context, void* userData) noexcept {
	auto* task = static_cast<FingerprintScanTask*>(userData);
	const D2RL::InventoryService* inventory = nullptr;
	if (context->QueryService(&inventory) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasInventoryServiceField(inventory, D2RL::InventoryServiceRequiredSize)) {
		std::snprintf(task->error, sizeof(task->error), "no inventory service");
		SetEvent(task->done);
		return;
	}
	// Full-fidelity capture services: a socketed item's fingerprint covers
	// its sockets and runeword, so the scan must capture them too.
	if (context->QueryService(&task->items) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasItemServiceField(task->items, D2RL::ItemServiceDetailsFieldEnd)) {
		task->items = nullptr;
	}
	if (context->QueryService(&task->units) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasUnitServiceField(task->units, D2RL::UnitServiceToItemHandleFieldEnd)) {
		task->units = nullptr;
	}
	const auto callback = [](const D2RL::PluginContext* callbackContext, const D2RL::Items::ItemInfo* info, void* userData) noexcept -> D2RL::Inventory::IterationAction {
		auto* scan = static_cast<FingerprintScanTask*>(userData);
		if (info == nullptr) return D2RL::Inventory::IterationAction::Continue;
		if (info->container == D2RL::Items::ItemContainer::Equipment || info->container == D2RL::Items::ItemContainer::Ground) {
			return D2RL::Inventory::IterationAction::Continue;
		}
		ItemSnapshot snap;
		if (SnapshotFromItemInfo(*info, snap)
			&& CaptureSnapshotContents(callbackContext, scan->items, scan->units, *info, snap)) {
			// Strict identity first (the escrow fingerprint); then the
			// gameplay-level fallback so a drift-delivered item (random
			// seed / durability roll) reconciles as "already delivered"
			// instead of re-offering the claim.
			if (SnapshotFingerprint(snap).compare(scan->fingerprint) == 0
				|| (scan->looseExpectedValid && SnapshotEqualGameplay(snap, scan->looseExpected))) {
				scan->found = true;
				return D2RL::Inventory::IterationAction::Stop;
			}
		}
		return D2RL::Inventory::IterationAction::Continue;
	};
	task->ok = true;
	if (inventory->forEachInventoryItem(context, task->player, nullptr, +callback, task) != D2RL::Inventory::Result::Success) {
		task->found = false; // enumerate failure must never read as "found"
	}
	SetEvent(task->done);
}

// ---------------------------------------------------------------------------
// Game task: extraction. Find the listed item in the authoritative inventory
// and destroy it (the server already holds the snapshot).
// ---------------------------------------------------------------------------

void __cdecl OnGameExtract(const D2RL::PluginContext* context, void* userData) noexcept {
	auto* task = static_cast<ExtractTask*>(userData);
	const D2RL::InventoryService* inventory = nullptr;
	const D2RL::ItemService* items = nullptr;
	if (context->QueryService(&inventory) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasInventoryServiceField(inventory, D2RL::InventoryServiceRequiredSize)
		|| context->QueryService(&items) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasItemServiceField(items, D2RL::ItemServiceSize)) {
		std::snprintf(task->error, sizeof(task->error), "inventory/item services unavailable");
		SetEvent(task->done);
		return;
	}
	const D2RL::UnitService* units = nullptr;
	if (context->QueryService(&units) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasUnitServiceField(units, D2RL::UnitServiceToItemHandleFieldEnd)) {
		units = nullptr;
	}
	task->items = items;
	task->units = units;
	const auto callback = [](const D2RL::PluginContext* callbackContext, const D2RL::Items::ItemInfo* info, void* userData) noexcept -> D2RL::Inventory::IterationAction {
		auto* self = static_cast<ExtractTask*>(userData);
		if (info == nullptr || info->container == D2RL::Items::ItemContainer::Equipment
			|| info->container == D2RL::Items::ItemContainer::Ground) {
			return D2RL::Inventory::IterationAction::Continue;
		}
		ItemSnapshot snap;
		if (SnapshotFromItemInfo(*info, snap)
			&& CaptureSnapshotContents(callbackContext, self->items, self->units, *info, snap)
			&& SnapshotFingerprint(snap).compare(self->fingerprint) == 0) {
			self->match = info->handle;
			return D2RL::Inventory::IterationAction::Stop;
		}
		return D2RL::Inventory::IterationAction::Continue;
	};
	if (inventory->forEachInventoryItem(context, task->player, nullptr, +callback, task) != D2RL::Inventory::Result::Success
		|| task->match == D2RL::InvalidItemHandle) {
		std::snprintf(task->error, sizeof(task->error), "listed item is no longer in your inventory (traded? dropped?)");
		SetEvent(task->done);
		return;
	}
	// The listed item may carry socketed contents; the server holds the full
	// snapshot, so the contents are destroyed with it.
	task->ok = items->destroyItem(context, task->player, task->match, D2RL::Items::SocketedItemPolicy::DestroyContents) == D2RL::Items::Result::Success;
	if (!task->ok) std::snprintf(task->error, sizeof(task->error), "destroyItem failed");
	SetEvent(task->done);
}

// ---------------------------------------------------------------------------
// Game task: claim execution. Scan the inventory for currency items, build
// the cheapest-cover mix, then commit ONE atomic exchange: currency in,
// recreated listed item out. D2RLoader either commits both sides or neither,
// which removes the paid-but-no-item window by construction.
// ---------------------------------------------------------------------------

void __cdecl OnGameExecuteClaim(const D2RL::PluginContext* context, void* userData) noexcept {
	auto* task = static_cast<ExecuteClaimTask*>(userData);
	const D2RL::InventoryService* inventory = nullptr;
	const D2RL::ItemService* items = nullptr;
	if (context->QueryService(&inventory) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasInventoryServiceField(inventory, D2RL::InventoryServiceRequiredSize)
		|| context->QueryService(&items) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasItemServiceField(items, D2RL::ItemServiceSize)) {
		std::snprintf(task->error, sizeof(task->error), "inventory/item services unavailable");
		SetEvent(task->done);
		return;
	}
	// Socket-content restore and full-fidelity verification (SDK 0.6.0).
	const D2RL::UnitService* units = nullptr;
	if (context->QueryService(&units) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasUnitServiceField(units, D2RL::UnitServiceToItemHandleFieldEnd)) {
		units = nullptr;
	}
	// Resolve the authoritative player HERE, on the game thread (proven
	// pattern from the SDK item-transaction example).
	D2RL::PlayerHandle claimPlayer = D2RL::InvalidPlayerHandle;
	if (inventory->getLocalPlayer(context, &claimPlayer) != D2RL::Inventory::Result::Success
		|| claimPlayer == D2RL::InvalidPlayerHandle) {
		std::snprintf(task->error, sizeof(task->error), "no local player on the game thread");
		SetEvent(task->done);
		return;
	}

	// Collect owned currency: (handle, per-item value, quantity). Only stored
	// containers count -- never equipped or ground items.
	struct Candidate {
		D2RL::ItemHandle handle;
		std::string      code;
		long long        unitValue;
		long long        quantity;
		bool             gold;
	};
	std::vector<Candidate> candidates;
	D2RL::Inventory::ItemFilter filter {};
	filter.structSize = D2RL::Inventory::ItemFilterSize;
	// Only search containers that are valid for transaction inputs:
	// Inventory (main grid), Belt, and Cube. SharedStash/PersonalStash
	// items have handles that may not be valid for executeTransaction.
	const std::uint32_t mask =
		D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::Inventory) |
		D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::Belt) |
		D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::Cube);
	filter.containerMask = mask;

	struct CollectState {
		ExecuteClaimTask*       task;
		std::vector<Candidate>* candidates;
	} collect { task, &candidates };
	const auto collectCallback = [](const D2RL::PluginContext*, const D2RL::Items::ItemInfo* info, void* userData) noexcept -> D2RL::Inventory::IterationAction {
		auto* state = static_cast<CollectState*>(userData);
		if (info == nullptr) return D2RL::Inventory::IterationAction::Continue;
		char code[5] = {};
		std::memcpy(code, &info->code, 4);
		for (char* p = code + 4; p > code && p[-1] == ' '; --p) *(p - 1) = 0;
		for (const Currency& currency : state->task->currencies) {
			if (currency.code != code) continue;
			Candidate candidate;
			candidate.handle = info->handle;
			candidate.code = code;
			candidate.unitValue = currency.value;
			candidate.gold = currency.isGold;
			candidate.quantity = currency.isGold && info->quantity > 0 ? info->quantity : 1;
			state->candidates->push_back(candidate);
			break;
		}
		return D2RL::Inventory::IterationAction::Continue;
	};
	if (inventory->forEachInventoryItem(context, claimPlayer, &filter, +collectCallback, &collect) != D2RL::Inventory::Result::Success) {
		std::snprintf(task->error, sizeof(task->error), "inventory scan failed");
		SetEvent(task->done);
		return;
	}

	// Cheapest cover: smallest value first, so Mal's pay before Ohm's and big
	// runes survive. Gold (value 1/point) is always cheapest per unit.
	for (std::size_t i = 1; i < candidates.size(); ++i) {
		for (std::size_t j = i; j > 0 && candidates[j - 1].unitValue > candidates[j].unitValue; --j) {
			std::swap(candidates[j - 1], candidates[j]);
		}
	}
	std::vector<D2RL::Items::TransactionInput> inputs;
	std::string mixJson;
	long long covered = 0;
	long long remaining = task->scalar;
	mixJson = "[";
	for (const Candidate& candidate : candidates) {
		if (remaining <= 0) break;
		if (inputs.size() >= D2RL::Items::MaxTransactionInputs) break;
		long long useQuantity = 0;
		if (candidate.gold) {
			// Partial debit: pay exactly what is needed from the gold pile.
			useQuantity = candidate.quantity < remaining ? candidate.quantity : remaining;
		} else {
			useQuantity = candidate.unitValue <= remaining ? 1 : 0;
		}
		if (useQuantity <= 0) continue;
		D2RL::Items::TransactionInput input {};
		input.item = candidate.handle;
		// Non-stackable items (gems, runes, etc.): use DefaultValue (0)
		// which means "consume the whole item". Only gold uses explicit quantity.
		input.quantity = candidate.gold ? static_cast<std::uint32_t>(useQuantity)
			: 0u;
		input.socketedItemPolicy = D2RL::Items::SocketedItemPolicy::RejectIfNotEmpty;
		inputs.push_back(input);
		if (mixJson.back() != '[') mixJson += ",";
		mixJson += "{\"code\":";
		ahjson::AppendEscaped(mixJson, candidate.code.c_str());
		mixJson += ",\"quantity\":";
		ahjson::AppendInt(mixJson, useQuantity);
		mixJson += "}";
		covered += candidate.unitValue * useQuantity;
		remaining -= candidate.unitValue * useQuantity;
	}
	mixJson += "]";
	// Debug: log candidates found
	if (g_config.debug) {
		char candLog[256] = {};
		std::snprintf(candLog, sizeof(candLog),
			"auction-house: claim pay found %zu candidate(s):",
			candidates.size());
		context->LogInfo(candLog);
		AhAppendLog(candLog);
		for (const Candidate& c : candidates) {
			char line[128] = {};
			std::snprintf(line, sizeof(line),
				"auction-house:   cand %s qty=%lld val=%lld gold=%d",
				c.code.c_str(), c.quantity, c.unitValue, c.gold ? 1 : 0);
			context->LogInfo(line);
			AhAppendLog(line);
		}
	}
	if (remaining > 0) {
		std::snprintf(task->error, sizeof(task->error), "inventory covers %lld of %lld -- not enough currency (ah defer to wait)", covered, task->scalar);
		SetEvent(task->done);
		return;
	}

	// Output: the recreated listed item, deterministic seeds.
	D2RL::Items::ItemCreateSpec spec = MakeItemSpecFromSnapshot(task->snapshot, true, false);

	D2RL::Items::Transaction transaction {};
	transaction.structSize = D2RL::Items::TransactionSize;
	transaction.player = claimPlayer;
	transaction.inputCount = static_cast<std::uint32_t>(inputs.size());
	transaction.outputCount = 1;
	transaction.inputs = inputs.data();
	transaction.outputs = &spec;
	D2RL::ItemHandle outputItems[1] = { D2RL::InvalidItemHandle };
	transaction.outputItems = outputItems;
	transaction.outputCapacity = 1;
	D2RL::Items::TransactionResult result {};
	result.structSize = D2RL::Items::TransactionResultSize;
	// Debug: log output spec
	if (g_config.debug) {
		char specLog[256] = {};
		std::snprintf(specLog, sizeof(specLog),
			"auction-house: output spec: code=%08X quality=%u qRec=%u ilvl=%u qty=%u sock=%u flags=%u seedMode=%u",
			spec.code, static_cast<unsigned>(spec.quality), spec.qualityRecordId,
			spec.itemLevel, spec.quantity, spec.socketCount, spec.stateFlags, static_cast<unsigned>(spec.seedMode));
		context->LogInfo(specLog);
		AhAppendLog(specLog);
	}
	// Debug: log transaction inputs
	if (g_config.debug) {
		char txLog[256] = {};
		std::snprintf(txLog, sizeof(txLog),
			"auction-house: executeTransaction: %zu input(s), scalar=%lld",
			inputs.size(), task->scalar);
		context->LogInfo(txLog);
		AhAppendLog(txLog);
		for (std::size_t i = 0; i < inputs.size(); ++i) {
			char inLog[128] = {};
			std::snprintf(inLog, sizeof(inLog),
				"auction-house:   input %zu: handle=%llu qty=%u policy=%u",
				i, (unsigned long long)inputs[i].item, inputs[i].quantity, inputs[i].socketedItemPolicy);
			context->LogInfo(inLog);
			AhAppendLog(inLog);
		}
	}
	// Pre-validate input handles: ensure they still exist and are valid for transaction
	for (std::size_t i = 0; i < inputs.size(); ++i) {
		D2RL::Items::ItemInfo checkInfo {};
		checkInfo.structSize = D2RL::Items::ItemInfoSize;
		if (items->getItemInfo(context, inputs[i].item, &checkInfo) != D2RL::Items::Result::Success) {
			std::snprintf(task->error, sizeof(task->error),
				"payment input %zu handle invalid (stale/moved) before transaction", i);
			SetEvent(task->done);
			return;
		}
		// Log container for debugging (enum value: 3=Belt, 4=Inventory, 5=Cube, 7=PersonalStash, 8=SharedStash)
		if (g_config.debug) {
			char containerLog[128] = {};
			std::snprintf(containerLog, sizeof(containerLog),
				"auction-house: payment input %zu container=%u",
				i, static_cast<unsigned>(checkInfo.container));
			context->LogInfo(containerLog);
			AhAppendLog(containerLog);
		}
		// Check it's not socketed/ethereal/cursed etc. that would block transaction
		if (checkInfo.socketedItemCount > 0) {
			std::snprintf(task->error, sizeof(task->error),
				"payment input %zu has socketed items (cannot transact)", i);
			SetEvent(task->done);
			return;
		}
	}
	const D2RL::Items::Result execRes = items->executeTransaction(context, &transaction, &result);
	if (execRes != D2RL::Items::Result::Success || result.outputCount != 1) {
		// Fallback: if exec code 1 (InvalidArgument), try createItem + destroy payment
		// separately. executeTransaction may reject deterministic+forced on Rare.
		if (execRes == D2RL::Items::Result::InvalidArgument) {
			char fbLog[128] = {};
			std::snprintf(fbLog, sizeof(fbLog),
				"auction-house: executeTransaction InvalidArgument, falling back to createItem + destroy payment");
			context->LogInfo(fbLog);
			AhAppendLog(fbLog);
			
			// The transaction path is refused (InvalidArgument). Create
			// the output item with createItem instead, using the same
			// snapshot fidelity ladder as the /ah payout: exact-forced,
			// then deterministic-unforced, then the re-roll matcher (up
			// to 1000 tries). Keep the first item that reproduces the
			// snapshot; destroy the other attempts. Only on an exact
			// match do we destroy the payment inputs (the currency).
			struct FallbackTier { D2RL::Items::ItemCreateSpec spec; int tries; };
			std::vector<FallbackTier> tiers;
			{
				const bool snapHasAffixes = task->snapshot.prefixes[0] || task->snapshot.prefixes[1] || task->snapshot.prefixes[2]
					|| task->snapshot.suffixes[0] || task->snapshot.suffixes[1] || task->snapshot.suffixes[2];
				// Forced Superior row first (see the payout ladder's
				// forced-superior-row tier): pins the ED/durability rolls if
				// the loader accepts a Superior row in the create spec.
				if (task->snapshot.quality == 3 && task->snapshot.qualityRecordId >= 0) {
					D2RL::Items::ItemCreateSpec forcedRow = MakeItemSpecFromSnapshot(task->snapshot, true, false);
					forcedRow.qualityRecordId = static_cast<std::uint32_t>(task->snapshot.qualityRecordId);
					tiers.push_back({forcedRow, 1});
				}
				D2RL::Items::ItemCreateSpec exact = MakeItemSpecFromSnapshot(task->snapshot, true, false);
				tiers.push_back({exact, 1});
				D2RL::Items::ItemCreateSpec unforced = exact;
				for (int k = 0; k < 3; ++k) { unforced.prefixIds[k] = 0; unforced.suffixIds[k] = 0; }
				tiers.push_back({unforced, 1});
				// Without affixes there is nothing to re-roll: a white base
				// or a runeword would just be recreated 1000 times.
				if (snapHasAffixes && !task->snapshot.isRuneword) {
					tiers.push_back({MakeItemSpecFromSnapshot(task->snapshot, false, false), 1000});
				}
			}
			bool matched = false;
			char matchReason[128] = {};  // why the last attempt failed
			// Same field/stat comparison as the payout ladder's
			// verifyAgainstSnapshot: affix IDs alone are not fidelity.
			// Socketed contents (and a runeword) are compared through a full
			// capture and gameplay-level equality.
			auto snapshotMatches = [&](D2RL::ItemHandle h) -> bool {
				matchReason[0] = 0;
				D2RL::Items::ItemInfo info {};
				info.structSize = D2RL::Items::ItemInfoSize;
				if (items->getItemInfo(context, h, &info) != D2RL::Items::Result::Success) {
					std::snprintf(matchReason, sizeof(matchReason), "item info read failed");
					return false;
				}
				if (info.quality != static_cast<D2RL::Items::Quality>(task->snapshot.quality)
					|| info.socketCount != static_cast<std::uint32_t>(task->snapshot.socketCount)
					|| info.quantity != task->snapshot.quantity
					|| ((info.stateFlags & D2RL::Items::ItemStateEthereal) != 0) != task->snapshot.ethereal) return false;
				for (int a = 0; a < 3; ++a) {
					if (info.prefixIds[a] != static_cast<std::uint32_t>(task->snapshot.prefixes[a])
						|| info.suffixIds[a] != static_cast<std::uint32_t>(task->snapshot.suffixes[a])) return false;
				}
				if (!task->snapshot.stats.empty()) {
					D2RL::Items::ItemDetails details {};
					details.structSize = D2RL::Items::ItemDetailsSize;
					D2RL::Items::ItemStatValue buffer[64] = {};
					if (items->getItemDetails(context, h, &details, buffer, 64) != D2RL::Items::Result::Success) return false;
					const std::uint32_t count = details.statCount < 64 ? details.statCount : 64U;
					std::vector<std::array<int, 3>> got;
					for (std::uint32_t k = 0; k < count; ++k) {
						got.push_back({ static_cast<int>(buffer[k].statId),
							static_cast<int>(buffer[k].layer), static_cast<int>(buffer[k].value) });
					}
					std::vector<std::array<int, 3>> want(task->snapshot.stats.begin(), task->snapshot.stats.end());
					std::sort(got.begin(), got.end());
					std::sort(want.begin(), want.end());
					if (got != want) return false;
				}
				const bool claimRecordQuality = task->snapshot.quality == 1 || task->snapshot.quality == 5 || task->snapshot.quality == 7;
				if (!task->snapshot.sockets.empty() || task->snapshot.isRuneword || claimRecordQuality) {
					// Base fields FIRST (field finding 2026-12-22: the compare
					// ran on a base-empty snapshot -- CaptureSnapshotContents
					// fills stats/runeword/sockets only -- so every contents
					// compare since 0.2.5 failed on identified/code/quality
					// defaults instead of real drift).
					ItemSnapshot captured;
					if (!SnapshotFromItemInfo(info, captured)) {
						std::snprintf(matchReason, sizeof(matchReason), "base capture failed");
						return false;
					}
					if (!CaptureSnapshotContents(context, items, units, info, captured)) {
						std::snprintf(matchReason, sizeof(matchReason), "socket capture failed");
						return false;
					}
					// Gameplay-level equality: the ladder cannot control
					// seeds (re-roll tier) or the maximum durability (seed
					// roll), so byte identity is the wrong standard here.
					if (!SnapshotEqualGameplay(captured, task->snapshot)) {
						char hint[96];
						AhSocketDiffHint(captured, task->snapshot, hint, sizeof(hint));
						std::snprintf(matchReason, sizeof(matchReason), "contents differ: %s", hint);
						return false;
					}
				}
				return true;
			};
			for (const auto& tier : tiers) {
				for (int attempt = 0; attempt < tier.tries; ++attempt) {
					D2RL::ItemHandle h = D2RL::InvalidItemHandle;
					const D2RL::Items::Result createRes = items->createItem(context, claimPlayer, &tier.spec, &h);
					if (createRes != D2RL::Items::Result::Success) {
						char failLog[96] = {};
						std::snprintf(failLog, sizeof(failLog),
							"auction-house: fallback createItem failed (code %u)", static_cast<unsigned>(createRes));
						context->LogError(failLog);
						AhAppendLog(failLog);
						continue;
					}
					// Restore the socketed contents on the fresh base before
					// verification. On failure the base (holding any children
					// inserted so far) is destroyed with its contents.
					if (!task->snapshot.sockets.empty()) {
						D2RL::Items::ItemInfo unitRead {};
						unitRead.structSize = D2RL::Items::ItemInfoSize;
						D2RL::UnitHandle createdUnit = D2RL::InvalidUnitHandle;
						if (items->getItemInfo(context, h, &unitRead) == D2RL::Items::Result::Success) {
							createdUnit = unitRead.unit;
						}
						if (!InsertSocketChildren(context, items, claimPlayer, h, createdUnit, task->snapshot)) {
							items->destroyItem(context, claimPlayer, h,
								D2RL::Items::SocketedItemPolicy::DestroyContents);
							continue;
						}
					}
					// Socket inserts can drop the identified flag (the game's
					// socket command re-initializes the item); repair it.
					EnsureIdentified(context, items, claimPlayer, h, task->snapshot.identified);
					if (snapshotMatches(h)) {
						matched = true;
						break;
					}
					// Drift: destroy the attempt (children included) and try
					// the next one.
					items->destroyItem(context, claimPlayer, h,
						D2RL::Items::SocketedItemPolicy::DestroyContents);
					char driftLog[256] = {};
					std::snprintf(driftLog, sizeof(driftLog),
						"auction-house: fallback drift (attempt %d, cause: %s): item does not match snapshot, destroyed",
						attempt + 1, matchReason);
					context->LogInfo(driftLog);
					AhAppendLog(driftLog);
				}
				if (matched) break;
			}
			if (!matched) {
				char vfailLog[128] = {};
				std::snprintf(vfailLog, sizeof(vfailLog),
					"auction-house: fallback createItem verification failed");
				context->LogError(vfailLog);
				AhAppendLog(vfailLog);
				std::snprintf(task->error, sizeof(task->error),
					"fallback createItem verification failed");
				SetEvent(task->done);
				return;
			}
			// Exact match: the output item is created; destroy the
			// payment inputs (the currency the buyer paid).
			for (const auto& input : inputs) {
				items->destroyItem(context, claimPlayer, input.item,
					D2RL::Items::SocketedItemPolicy::RejectIfNotEmpty);
			}
			char successLog[128] = {};
			std::snprintf(successLog, sizeof(successLog),
				"auction-house: fallback VERIFICATION PASSED, claim collected");
			context->LogInfo(successLog);
			AhAppendLog(successLog);
			task->paymentJson = std::move(mixJson);
			task->ok = true;
			SetEvent(task->done);
			return;
		}
		std::snprintf(task->error, sizeof(task->error),
			"transaction refused (code %u)", static_cast<unsigned>(execRes));
		SetEvent(task->done);
		return;
	}

	// Restore the socketed contents after the commit (children are created
	// and inserted into the transaction output -- the outputs land in the
	// inventory, which the socket-insert path requires). On failure nothing
	// is acked: destroy the parent WITH its inserted children and let the
	// claim re-offer.
	if (!task->snapshot.sockets.empty()) {
		D2RL::Items::ItemInfo outputRead {};
		outputRead.structSize = D2RL::Items::ItemInfoSize;
		D2RL::UnitHandle outputUnit = D2RL::InvalidUnitHandle;
		if (items->getItemInfo(context, outputItems[0], &outputRead) == D2RL::Items::Result::Success) {
			outputUnit = outputRead.unit;
		}
		if (!InsertSocketChildren(context, items, claimPlayer, outputItems[0], outputUnit, task->snapshot)) {
			items->destroyItem(context, claimPlayer, outputItems[0], D2RL::Items::SocketedItemPolicy::DestroyContents);
			std::snprintf(task->error, sizeof(task->error),
				"socket contents could not be restored; the recreation was destroyed, nothing was acked");
			SetEvent(task->done);
			return;
		}
	}
	// Socket inserts can drop the identified flag; repair before the
	// delivered-fingerprint capture.
	EnsureIdentified(context, items, claimPlayer, outputItems[0], task->snapshot.identified);
	// Verify what actually appeared before reporting success to the server.
	// The fingerprint covers the full snapshot: base, socketed contents and
	// the runeword identity.
	D2RL::Items::ItemInfo delivered {};
	delivered.structSize = D2RL::Items::ItemInfoSize;
	if (items->getItemInfo(context, outputItems[0], &delivered) == D2RL::Items::Result::Success) {
		ItemSnapshot deliveredSnap;
		if (SnapshotFromItemInfo(delivered, deliveredSnap)
			&& CaptureSnapshotContents(context, items, units, delivered, deliveredSnap)) {
			const std::string deliveredFingerprint = SnapshotFingerprint(deliveredSnap);
			if (deliveredFingerprint.compare(task->fingerprint) != 0) {
				// Deterministic recreation should be exact; if the game
				// altered anything, hand over the item anyway but flag it.
				task->mismatch = true;
				std::snprintf(task->fingerprint, sizeof(task->fingerprint), "%s", deliveredFingerprint.c_str());
			}
		} else {
			// The delivered item could not be captured (unreadable code or
			// socketed contents the services cannot enumerate): hand it over
			// but flag the fidelity as unverified.
			task->mismatch = true;
		}
	}
	task->paymentJson = std::move(mixJson);
	task->ok = true;
	SetEvent(task->done);
}

// ---------------------------------------------------------------------------
// Game task: payout materialization (seller side). Gold arrives as one
// createItem; rune/gem payouts are looped single-item creates.
// ---------------------------------------------------------------------------

void __cdecl OnGameMaterializePayout(const D2RL::PluginContext* context, void* userData) noexcept {
	auto* task = static_cast<PayoutTask*>(userData);
	const D2RL::InventoryService* inventory = nullptr;
	const D2RL::ItemService* items = nullptr;
	if (context->QueryService(&inventory) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasInventoryServiceField(inventory, D2RL::InventoryServiceRequiredSize)
		|| context->QueryService(&items) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasItemServiceField(items, D2RL::ItemServiceSize)) {
		std::snprintf(task->error, sizeof(task->error), "item service unavailable");
		SetEvent(task->done);
		return;
	}
	// Resolve the authoritative player HERE, on the game thread (SDK
	// item-transaction example pattern).
	D2RL::PlayerHandle player = D2RL::InvalidPlayerHandle;
	if (inventory->getLocalPlayer(context, &player) != D2RL::Inventory::Result::Success
		|| player == D2RL::InvalidPlayerHandle) {
		std::snprintf(task->error, sizeof(task->error), "no local player on the game thread");
		SetEvent(task->done);
		return;
	}

	char codes[192] = "";
	auto noteCode = [&](const char* tag, D2RL::Items::Result code) {
		char line[48] = {};
		std::snprintf(line, sizeof(line), "%s=%u ", tag, static_cast<unsigned>(code));
		const size_t used = std::strlen(codes);
		if (used + 1 < sizeof(codes)) std::snprintf(codes + used, sizeof(codes) - used, "%s", line);
	};
	auto noteMarker = [&](const char* marker) {
		const size_t used = std::strlen(codes);
		if (used + 1 < sizeof(codes)) std::snprintf(codes + used, sizeof(codes) - used, "%s", marker);
	};

	// Parse the snapshot once, for both the carrier outputs and the fallback
	// ladder.
	ItemSnapshot snap;
	bool haveSnapshot = false;
	if (task->snapshot[0] != 0) {
		ahjson::Value snapshotValue;
		if (!ahjson::Parser::Parse(task->snapshot, std::strlen(task->snapshot), snapshotValue)
			|| !SnapshotFromJson(snapshotValue, snap)) {
			std::snprintf(task->error, sizeof(task->error), "snapshot unreadable; nothing to return");
			SetEvent(task->done);
			return;
		}
		haveSnapshot = true;
	}
	// Socketed-content restore and full-fidelity verification (SDK 0.6.0).
	const D2RL::UnitService* units = nullptr;
	if (context->QueryService(&units) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasUnitServiceField(units, D2RL::UnitServiceToItemHandleFieldEnd)) {
		units = nullptr;
	}

	// ---- Attempt 1: DIRECT createItem FIDELITY-VERIFYING ladder -- FREE,
	// the ideal (VTSTech: "we should be able to just create an item, using
	// the stored item values from the database"). Field findings:
	//  - createItem WORKS on this install (canary cap = code 0), but an
	//    EXPLICIT quantity on a non-stackable is InvalidArgument (canary
	//    qty1 = code 1) -- snapshot counts of 1 map to DefaultValue.
	//  - UNFORCED affix slots ROLL even with the stored seeds, and creation
	//    consumes the seed stream differently than the original drop did, so
	//    deterministic one-shot tiers drift (a prefix-less charm came back
	//    "Bronze", then "Lizard's"). The API cannot force an empty affix.
	// The ladder therefore VERIFIES each creation with getItemInfo against
	// the snapshot and destroys any drift. Tiers:
	//   0 exact-forced            (deterministic seeds + forced affixes) x1
	//   1 deterministic-unforced  (seed-replay bet)                    x1
	//   2 RE-ROLL MATCHER         (random seeds, forced nonzero slots; the
	//                             unforced slots re-roll fresh on every
	//                             try -- up to 1000 creates, keep the first
	//                             exact match)
	//   3 bare + augment          (last resort, drift expected)         x1
	// If NOTHING matches, the first committed recreation is delivered with
	// an explicit fidelity-drift warning (a drifted item beats a lost one).
	if (haveSnapshot) {
		const bool hasAffixes = snap.prefixes[0] || snap.prefixes[1] || snap.prefixes[2]
			|| snap.suffixes[0] || snap.suffixes[1] || snap.suffixes[2];
		const bool plain = snap.quality == 2 && !hasAffixes
			&& snap.socketCount == 0 && !snap.ethereal && snap.sockets.empty();
		// A socketed snapshot never uses the bare tier: the minimal spec
		// drops the sockets, so the contents could not be restored and the
		// fidelity check could not pass.
		const bool hasSocketContents = !snap.sockets.empty();
		struct FidelityTier { D2RL::Items::ItemCreateSpec spec; const char* name; int tries; bool augmentAfter; };
		std::vector<FidelityTier> tiers;
		if (plain) {
			tiers.push_back({ MakeItemSpecFromSnapshot(snap, false, true), "plain", 1, false });
		} else {
			// FIELD EXPERIMENT: the create spec's qualityRecordId is
			// documented for Inferior/Set/Unique rows, but a Superior item's
			// row pins its ED/durability rolls -- try FORCING the recorded
			// row first; if the loader refuses, this tier just fails and the
			// ladder continues (field finding 2026-12-22: claim #7's
			// Superior armor could never match its random Superior row).
			if (snap.quality == 3 && snap.qualityRecordId >= 0) {
				D2RL::Items::ItemCreateSpec forcedRow = MakeItemSpecFromSnapshot(snap, true, false);
				forcedRow.qualityRecordId = static_cast<std::uint32_t>(snap.qualityRecordId);
				tiers.push_back({ forcedRow, "forced-superior-row", 1, false });
			}
			tiers.push_back({ MakeItemSpecFromSnapshot(snap, true, false), "exact-forced", 1, false });
			D2RL::Items::ItemCreateSpec unforced = tiers.back().spec;
			for (int k = 0; k < 3; ++k) { unforced.prefixIds[k] = 0; unforced.suffixIds[k] = 0; }
			tiers.push_back({ unforced, "deterministic-unforced", 1, false });
			// The re-roll matcher only helps when the affix slots can
			// re-roll: a white socketed base or a runeword has no affixes,
			// so 1000 re-rolls are 1000 identical creates (field finding
			// 2026-12-22: the gemmed-armor payout rerolled 1000 times).
			if (hasAffixes && !snap.isRuneword) {
				tiers.push_back({ MakeItemSpecFromSnapshot(snap, false, false), "reroll", 1000, false });
			}
			if (!hasSocketContents && !snap.isRuneword) {
				tiers.push_back({ MakeItemSpecFromSnapshot(snap, false, true), "bare", 1, true });
			}
		}
		D2RL::ItemHandle fallbackItem = D2RL::InvalidItemHandle;
		char fallbackNote[160] = {};
		char verifyReason[96] = {};   // WHY the last attempt failed (drift log)
		auto verifyAgainstSnapshot = [&](D2RL::ItemHandle created, D2RL::Items::ItemInfo& info, const FidelityTier& tier, int attempt) -> bool {
			verifyReason[0] = 0;
			info.structSize = D2RL::Items::ItemInfoSize;
			if (items->getItemInfo(context, created, &info) != D2RL::Items::Result::Success) {
				std::snprintf(verifyReason, sizeof(verifyReason), "item info read failed");
				return false;
			}
			if (info.quality != static_cast<D2RL::Items::Quality>(snap.quality)
				|| info.socketCount != static_cast<std::uint32_t>(snap.socketCount)
				|| info.quantity != snap.quantity
				|| ((info.stateFlags & D2RL::Items::ItemStateEthereal) != 0) != snap.ethereal) {
				std::snprintf(verifyReason, sizeof(verifyReason),
					"base fields (quality/sockets/qty/ethereal)");
				return false;
			}
			for (int a = 0; a < 3; ++a) {
				if (info.prefixIds[a] != static_cast<std::uint32_t>(snap.prefixes[a])
					|| info.suffixIds[a] != static_cast<std::uint32_t>(snap.suffixes[a])) {
					std::snprintf(verifyReason, sizeof(verifyReason), "affix slot %d", a);
					return false;
				}
			}
			// Stat VALUES too: the +2-strength charm that came back +3
			// proved the affix IDs alone are not fidelity.
			if (!snap.stats.empty()) {
				D2RL::Items::ItemDetails details {};
				details.structSize = D2RL::Items::ItemDetailsSize;
				D2RL::Items::ItemStatValue buffer[64] = {};
				if (items->getItemDetails(context, created, &details, buffer, 64) != D2RL::Items::Result::Success) {
					std::snprintf(verifyReason, sizeof(verifyReason), "stat list read failed");
					return false;
				}
				const std::uint32_t count = details.statCount < 64 ? details.statCount : 64U;
				std::vector<std::array<int, 3>> got;
				for (std::uint32_t k = 0; k < count; ++k) {
					got.push_back({ static_cast<int>(buffer[k].statId),
						static_cast<int>(buffer[k].layer), static_cast<int>(buffer[k].value) });
				}
				std::vector<std::array<int, 3>> want(snap.stats.begin(), snap.stats.end());
				std::sort(got.begin(), got.end());
				std::sort(want.begin(), want.end());
				if (got != want) {
					std::snprintf(verifyReason, sizeof(verifyReason),
						"stat values (got %zu want %zu entries)", got.size(), want.size());
					// Log the stat mismatch for debugging (only first attempt per tier)
					if (g_config.debug && tier.tries > 1 && attempt == 0) {
						char statLog[192] = {};
						std::snprintf(statLog, sizeof(statLog),
							"auction-house: stat mismatch on %s (got %zu entries, want %zu) - will re-roll",
							tier.name, got.size(), want.size());
						context->LogInfo(statLog);
						AhAppendLog(statLog);
					}
					return false;
				}
			}
			// Socketed contents and the runeword identity: full capture and
			// GAMEPLAY-level equality (covers the child snapshots and
			// whether the game re-formed the runeword when the last socket
			// filled). Record qualities (Inferior/Set/Unique) are included
			// even without sockets so their forced quality row is verified.
			// Byte identity is the escrow-fingerprint standard, not the
			// ladder standard: seeds are uncontrollable on the re-roll tier
			// and the maximum durability is a seed roll.
			const bool recordQuality = snap.quality == 1 || snap.quality == 5 || snap.quality == 7;
			if (!snap.sockets.empty() || snap.isRuneword || recordQuality) {
				// Base fields first: CaptureSnapshotContents fills
				// stats/runeword/sockets only (see the claim fallback note).
				ItemSnapshot captured;
				if (!SnapshotFromItemInfo(info, captured)) {
					std::snprintf(verifyReason, sizeof(verifyReason), "base capture failed");
					return false;
				}
				if (!CaptureSnapshotContents(context, items, units, info, captured)) {
					std::snprintf(verifyReason, sizeof(verifyReason), "socket capture failed (see earlier capture lines)");
					return false;
				}
				if (!SnapshotEqualGameplay(captured, snap)) {
					char hint[128];
					AhSocketDiffHint(captured, snap, hint, sizeof(hint));
					std::snprintf(verifyReason, sizeof(verifyReason),
						"contents differ (captured %zu socket(s), runeword %d vs %d): %s",
						captured.sockets.size(), captured.isRuneword ? 1 : 0,
						snap.isRuneword ? 1 : 0, hint);
					return false;
				}
			}
			return true;
		};
		for (std::size_t k = 0; k < tiers.size(); ++k) {
			const FidelityTier& tier = tiers[k];
			for (int attempt = 0; attempt < tier.tries; ++attempt) {
				D2RL::ItemHandle created = D2RL::InvalidItemHandle;
				const D2RL::Items::Result res = items->createItem(context, player, &tier.spec, &created);
				char tag[20] = {};
				if (tier.tries > 1) {
					std::snprintf(tag, sizeof(tag), "%s%u", tier.name, static_cast<unsigned>(attempt));
				} else {
					std::snprintf(tag, sizeof(tag), "%s", tier.name);
				}
				noteCode(tag, res);
				if (res != D2RL::Items::Result::Success) {
                    if (tier.tries > 1) {
                        char failLog[96] = {};
                        std::snprintf(failLog, sizeof(failLog),
                            "auction-house: fidelity create failed on %s try %d/%d (code %u)",
                            tier.name, attempt + 1, tier.tries, static_cast<unsigned>(res));
                        context->LogError(failLog);
                        AhAppendLog(failLog);
                    }
                    continue;  // try next attempt, don't break
                }
				// Restore the socketed contents on the fresh base before
				// verification. On failure destroy the base WITH the children
				// inserted so far and try the next attempt.
				if (hasSocketContents) {
					D2RL::Items::ItemInfo unitRead {};
					unitRead.structSize = D2RL::Items::ItemInfoSize;
					D2RL::UnitHandle createdUnit = D2RL::InvalidUnitHandle;
					if (items->getItemInfo(context, created, &unitRead) == D2RL::Items::Result::Success) {
						createdUnit = unitRead.unit;
					}
					if (!InsertSocketChildren(context, items, player, created, createdUnit, snap)) {
						items->destroyItem(context, player, created, D2RL::Items::SocketedItemPolicy::DestroyContents);
						continue;
					}
				}
				// Socket inserts can drop the identified flag; repair before
				// verification.
				EnsureIdentified(context, items, player, created, snap.identified);
				if (tier.augmentAfter) {
					AugmentSnapshotAffixes(context, items, player, created, snap);
				}
				D2RL::Items::ItemInfo info {};
				if (verifyAgainstSnapshot(created, info, tier, attempt)) {
					if (fallbackItem != D2RL::InvalidItemHandle) {
						items->destroyItem(context, player, fallbackItem, D2RL::Items::SocketedItemPolicy::DestroyContents);
						fallbackItem = D2RL::InvalidItemHandle;
					}
					if (tier.tries > 1) {
						char matched[96] = {};
						std::snprintf(matched, sizeof(matched),
							"auction-house: fidelity re-roll matched on try %d", attempt + 1);
						context->LogInfo(matched);
						AhAppendLog(matched);
					}
					task->ok = true;
					SetEvent(task->done);
					return;
				}
				char drift[256] = {};
				std::snprintf(drift, sizeof(drift),
					"auction-house: fidelity drift on %s (try %d/%d, cause: %s; prefixes %u/%u/%u suffixes %u/%u/%u vs snapshot %d/%d/%d / %d/%d/%d)",
					tier.name, attempt + 1, tier.tries, verifyReason,
					info.prefixIds[0], info.prefixIds[1], info.prefixIds[2],
					info.suffixIds[0], info.suffixIds[1], info.suffixIds[2],
					snap.prefixes[0], snap.prefixes[1], snap.prefixes[2],
					snap.suffixes[0], snap.suffixes[1], snap.suffixes[2]);
				context->LogError(drift);
				AhAppendLog(drift);
				if (fallbackItem == D2RL::InvalidItemHandle) {
					// First committed recreation: keep as the no-match fallback.
					fallbackItem = created;
					std::snprintf(fallbackNote, sizeof(fallbackNote), "%s", tier.name);
				} else {
					items->destroyItem(context, player, created, D2RL::Items::SocketedItemPolicy::DestroyContents);
				}
				if (tier.tries == 1) break;
			}
		}
		if (fallbackItem != D2RL::InvalidItemHandle) {
			// No tier reproduced the snapshot exactly: deliver the first
			// committed recreation with a clear drift warning.
			char notice[192] = {};
			std::snprintf(notice, sizeof(notice),
				"auction-house: payout delivered with fidelity drift (best tier %s) -- the snapshot could not be reproduced exactly",
				fallbackNote);
			context->LogError(notice);
			AhAppendLog(notice);
			task->ok = true;
			SetEvent(task->done);
			return;
		}
	} else if (task->gold) {
		D2RL::Items::ItemCreateSpec spec {};
		spec.structSize = D2RL::Items::ItemCreateSpecSize;
		const std::string padded = std::string("gld") + "    ";
		std::memcpy(&spec.code, padded.c_str(), 4);
		spec.quality = D2RL::Items::Quality::Normal;
		spec.qualityRecordId = D2RL::Items::RandomQualityRecord;
		spec.itemLevel = 1;
		spec.seedMode = D2RL::Items::SeedMode::Random;
		spec.quantity = static_cast<std::uint32_t>(task->quantity);
		spec.durability = D2RL::Items::DefaultValue;
		spec.destination.structSize = D2RL::Items::ItemDestinationSize;
		spec.destination.container = D2RL::Items::ItemContainer::Inventory;
		spec.destination.placement = D2RL::Items::Placement::Automatic;
		D2RL::ItemHandle created = D2RL::InvalidItemHandle;
		const D2RL::Items::Result res = items->createItem(context, player, &spec, &created);
		noteCode("cg", res);
		if (res == D2RL::Items::Result::Success) {
			task->ok = true;
			SetEvent(task->done);
			return;
		}
	} else {
		const int maxCreates = 64;
		const long long count = task->quantity < maxCreates ? task->quantity : maxCreates;
		bool allCreated = count > 0;
		for (long long k = 0; k < count; ++k) {
			D2RL::Items::ItemCreateSpec spec {};
			spec.structSize = D2RL::Items::ItemCreateSpecSize;
			spec.stateFlags = D2RL::Items::ItemStateIdentified;
			const std::string padded = std::string(task->code) + "    ";
			std::memcpy(&spec.code, padded.c_str(), 4);
			spec.quality = D2RL::Items::Quality::Normal;
			spec.qualityRecordId = D2RL::Items::RandomQualityRecord;
			spec.itemLevel = 1;
			spec.seedMode = D2RL::Items::SeedMode::Random;
			spec.quantity = D2RL::Items::DefaultValue;
			spec.durability = D2RL::Items::DefaultValue;
			spec.destination.structSize = D2RL::Items::ItemDestinationSize;
			spec.destination.container = D2RL::Items::ItemContainer::Inventory;
			spec.destination.placement = D2RL::Items::Placement::Automatic;
			D2RL::ItemHandle created = D2RL::InvalidItemHandle;
			if (items->createItem(context, player, &spec, &created) != D2RL::Items::Result::Success) {
				allCreated = false;
				break;
			}
		}
		if (allCreated) {
			task->ok = true;
			SetEvent(task->done);
			return;
		}
	}

	// ---- Attempt 2: gold carrier. VTSTech design call: sacrificing an item
	// is NOT releasable ("something I never want to happen -- remove that
	// flow"); the plain-junk carrier flow was REMOVED by that decision (its
	// callback also carried an inverted sentinel that made it unrunnable in
	// every build -- found via the v0.9.9 carrier scan). The carrier gold is
	// CREATED by the plugin (see below) and consumed by the exchange, so the
	// payout costs the player NOTHING of theirs.
	D2RL::ItemHandle goldHandle = D2RL::InvalidItemHandle;
	bool hadGoldInput = false;
	{
		std::vector<std::vector<D2RL::Items::ItemCreateSpec>> sets;
		bool augmentLast = false;
		if (haveSnapshot) {
			std::vector<D2RL::Items::ItemCreateSpec> exact, relaxed, bare;
			exact.push_back(MakeItemSpecFromSnapshot(snap, true, false));
			relaxed.push_back(MakeItemSpecFromSnapshot(snap, false, false));
			bare.push_back(MakeItemSpecFromSnapshot(snap, false, true));
			sets.push_back(std::move(exact));
			sets.push_back(std::move(relaxed));
			sets.push_back(std::move(bare));
			augmentLast = true;
		} else if (task->gold) {
			D2RL::Items::ItemCreateSpec spec {};
			spec.structSize = D2RL::Items::ItemCreateSpecSize;
			const std::string padded = std::string("gold") + "    ";
			std::memcpy(&spec.code, padded.c_str(), 4);
			spec.quality = D2RL::Items::Quality::Normal;
			spec.qualityRecordId = D2RL::Items::RandomQualityRecord;
			spec.itemLevel = 1;
			spec.seedMode = D2RL::Items::SeedMode::Random;
			spec.quantity = static_cast<std::uint32_t>(task->quantity);
			spec.durability = D2RL::Items::DefaultValue;
			spec.destination.structSize = D2RL::Items::ItemDestinationSize;
			spec.destination.container = D2RL::Items::ItemContainer::Inventory;
			spec.destination.placement = D2RL::Items::Placement::Automatic;
			sets.push_back({spec});
		} else {
			const int count = static_cast<int>(task->quantity < 32 ? task->quantity : 32);
			std::vector<D2RL::Items::ItemCreateSpec> copies;
			for (int k = 0; k < count; ++k) {
				D2RL::Items::ItemCreateSpec spec {};
				spec.structSize = D2RL::Items::ItemCreateSpecSize;
				spec.stateFlags = D2RL::Items::ItemStateIdentified;
				const std::string padded = std::string(task->code) + "    ";
				std::memcpy(&spec.code, padded.c_str(), 4);
				spec.quality = D2RL::Items::Quality::Normal;
				spec.qualityRecordId = D2RL::Items::RandomQualityRecord;
				spec.itemLevel = 1;
				spec.seedMode = D2RL::Items::SeedMode::Random;
				// Runes/gems are individual non-stackable items: an explicit
				// quantity 1 is refused (canary qty1) -- use the default.
				spec.quantity = D2RL::Items::DefaultValue;
				spec.durability = D2RL::Items::DefaultValue;
				spec.destination.structSize = D2RL::Items::ItemDestinationSize;
				spec.destination.container = D2RL::Items::ItemContainer::Inventory;
				spec.destination.placement = D2RL::Items::Placement::Automatic;
				copies.push_back(spec);
			}
			if (!copies.empty()) sets.push_back(std::move(copies));
		}

		// REQUIRED by the loader contract (item.h): outputItems must be a
		// writable handle array with capacity >= outputCount whenever
		// outputCount > 0 (v0.9.0 left it null -> InvalidArgument).
		auto runCarrier = [&](const char* tag) -> bool {
			for (std::size_t tier = 0; tier < sets.size(); ++tier) {
				std::vector<D2RL::Items::ItemCreateSpec> set = sets[tier];
				std::vector<D2RL::ItemHandle> outHandles(set.size(), D2RL::InvalidItemHandle);
				D2RL::Items::TransactionInput input {};
				input.item = goldHandle;
				input.quantity = 1U;  // partial debit: the pile survives
				input.socketedItemPolicy = D2RL::Items::SocketedItemPolicy::RejectIfNotEmpty;
				D2RL::Items::Transaction transaction {};
				transaction.structSize     = D2RL::Items::TransactionSize;
				transaction.player         = player;
				transaction.inputCount     = 1;
				transaction.outputCount    = static_cast<std::uint32_t>(set.size());
				transaction.inputs         = &input;
				transaction.outputs        = set.data();
				transaction.outputItems    = outHandles.data();
				transaction.outputCapacity = static_cast<std::uint32_t>(outHandles.size());
				D2RL::Items::TransactionResult result {};
				result.structSize = D2RL::Items::TransactionResultSize;
				const D2RL::Items::Result res = items->executeTransaction(context, &transaction, &result);
				char tierTag[12] = {};
				std::snprintf(tierTag, sizeof(tierTag), "%s%u", tag, static_cast<unsigned>(tier));
				noteCode(tierTag, res);
				if (res == D2RL::Items::Result::Success && result.outputCount == set.size()) {
					if (augmentLast && tier + 1 == sets.size()) {
						// The bare tier committed: the payout item is the
						// FIRST output -- re-apply its affixes, restore its
						// socketed contents (the carrier otherwise delivers a
						// base-only item) and its identification.
						AugmentSnapshotAffixes(context, items, player, outHandles[0], snap);
						D2RL::Items::ItemInfo carrierRead {};
						carrierRead.structSize = D2RL::Items::ItemInfoSize;
						if (items->getItemInfo(context, outHandles[0], &carrierRead) == D2RL::Items::Result::Success) {
							InsertSocketChildren(context, items, player, outHandles[0], carrierRead.unit, snap);
						}
						EnsureIdentified(context, items, player, outHandles[0], snap.identified);
					} else if (haveSnapshot) {
						// Exact/relaxed carrier tiers: restore the socketed
						// contents of the FIRST output too.
						D2RL::Items::ItemInfo carrierRead {};
						carrierRead.structSize = D2RL::Items::ItemInfoSize;
						if (items->getItemInfo(context, outHandles[0], &carrierRead) == D2RL::Items::Result::Success) {
							InsertSocketChildren(context, items, player, outHandles[0], carrierRead.unit, snap);
						}
						EnsureIdentified(context, items, player, outHandles[0], snap.identified);
					}
					return true;
				}
			}
			return false;
		};

		// D2R keeps stored gold as a player STAT, not an inventory item --
		// picked-up gold is absorbed (item.h: "If it was absorbed, for
		// example gold or a scroll added to a tome"), so there is nothing to
		// enumerate (v0.10.0 field proof: 28 gold in the stat, scan found
		// none). CREATE the carrier gold instead: createItem is proven
		// working on this install (canary cap = code 0). Gold on the CURSOR
		// is a real item with a handle, and the transaction contract
		// explicitly allows cursor items as whole-debit inputs; the 1-gold
		// input is consumed by the exchange -- net-zero cost, nothing of the
		// player's is ever touched.
		{
			D2RL::Items::ItemCreateSpec goldSpec {};
			goldSpec.structSize = D2RL::Items::ItemCreateSpecSize;
			goldSpec.code = D2RL::Items::MakeItemCode("gld");
			goldSpec.quality = D2RL::Items::Quality::Normal;
			goldSpec.qualityRecordId = D2RL::Items::RandomQualityRecord;
			goldSpec.itemLevel = 1;
			goldSpec.seedMode = D2RL::Items::SeedMode::Random;
			goldSpec.quantity = 1;
			goldSpec.durability = D2RL::Items::DefaultValue;
			goldSpec.destination.structSize = D2RL::Items::ItemDestinationSize;
			goldSpec.destination.container = D2RL::Items::ItemContainer::Cursor;
			goldSpec.destination.placement = D2RL::Items::Placement::Automatic;
			D2RL::ItemHandle createdGold = D2RL::InvalidItemHandle;
			const D2RL::Items::Result goldRes = items->createItem(context, player, &goldSpec, &createdGold);
			char goldLine[128] = {};
			std::snprintf(goldLine, sizeof(goldLine),
				"auction-house: carrier gold createItem (cursor) = code %u",
				static_cast<unsigned>(goldRes));
			context->LogError(goldLine);
			AhAppendLog(goldLine);
			if (goldRes == D2RL::Items::Result::Success && createdGold != D2RL::InvalidItemHandle) {
				hadGoldInput = true;
				goldHandle = createdGold;
				if (runCarrier("gold")) {
					task->ok = true;
					SetEvent(task->done);
					return;
				}
			} else {
				noteMarker(goldRes == D2RL::Items::Result::Conflict ? "cursor-busy " : "no-gold ");
			}
		}
	}

	// ---- Attempt 3: diagnostics (everything so far refused). The canary is
	// the SDK item-transaction sample's EXACT reward spec through direct
	// createItem: if it commits while the payout tiers refused, OUR spec
	// construction is at fault; if it also fails, createItem is broken on
	// this loader build and D2RLoader needs the update. A committed canary
	// leaves a plain cap in the inventory -- a harmless diagnostic artifact.
	{
		const D2RL::Items::PropertySpec defense = D2RL::Items::MakeExactProperty(0, 25);
		D2RL::Items::ItemCreateSpec cap {};
		cap.structSize = D2RL::Items::ItemCreateSpecSize;
		cap.code = D2RL::Items::MakeItemCode("cap");
		cap.quality = D2RL::Items::Quality::Normal;
		cap.qualityRecordId = D2RL::Items::RandomQualityRecord;
		cap.itemLevel = 12;
		cap.seedMode = D2RL::Items::SeedMode::Random;
		cap.quantity = D2RL::Items::DefaultValue;
		cap.durability = D2RL::Items::DefaultValue;
		cap.socketCount = 2;
		cap.stateFlags = D2RL::Items::ItemStateIdentified | D2RL::Items::ItemStateEthereal;
		cap.propertyCount = 1;
		cap.properties = &defense;
		cap.destination.structSize = D2RL::Items::ItemDestinationSize;
		cap.destination.container = D2RL::Items::ItemContainer::Inventory;
		cap.destination.placement = D2RL::Items::Placement::Automatic;
		D2RL::ItemHandle created = D2RL::InvalidItemHandle;
		const D2RL::Items::Result capRes = items->createItem(context, player, &cap, &created);
		char canaryLine[192] = {};
		std::snprintf(canaryLine, sizeof(canaryLine),
			"auction-house: canary createItem (sample cap spec) = code %u -- success means createItem works and the payout spec is at fault",
			static_cast<unsigned>(capRes));
		context->LogError(canaryLine);
		AhAppendLog(canaryLine);

		// Pinpoint canaries: the baseline cap spec with ONE field changed
		// each, isolating which value the loader refuses on the payout specs
		// (ci ladder) while the sample spec commits. Every success drops one
		// diagnostic artifact item -- acceptable during field testing.
		struct PinpointCanary { const char* name; D2RL::Items::ItemCreateSpec spec; };
		std::vector<PinpointCanary> probes;
		{
			D2RL::Items::ItemCreateSpec s = cap;
			s.quantity = 1;  // the payout specs carry explicit quantities
			probes.push_back({ "qty1 (cap spec, quantity 1)", s });
		}
		{
			D2RL::Items::ItemCreateSpec s = cap;
			s.quality = D2RL::Items::Quality::Magic;  // the charm's quality, no affixes
			probes.push_back({ "magic (cap spec, Magic quality)", s });
		}
		{
			D2RL::Items::ItemCreateSpec s = cap;
			s.code = D2RL::Items::MakeItemCode("cm2");  // the charm's base code
			probes.push_back({ "cm2 (cap spec, charm code)", s });
		}
		for (const PinpointCanary& probe : probes) {
			D2RL::ItemHandle probeHandle = D2RL::InvalidItemHandle;
			const D2RL::Items::Result probeRes = items->createItem(context, player, &probe.spec, &probeHandle);
			char probeLine[160] = {};
			std::snprintf(probeLine, sizeof(probeLine),
				"auction-house: canary %s = code %u", probe.name, static_cast<unsigned>(probeRes));
			context->LogError(probeLine);
			AhAppendLog(probeLine);
		}
	}

	// ---- Final: report honestly and leave the payout pending.
	std::snprintf(task->error, sizeof(task->error),
		"payout refused (%s%s)", codes,
		hadGoldInput ? "" : " -- free the mouse cursor and retry (the carrier creates its own gold there)");
	SetEvent(task->done);
}
