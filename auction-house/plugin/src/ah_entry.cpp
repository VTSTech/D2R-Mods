// ah_entry.cpp -- entry: chat command handler and loader entry points
#include "ah_plugin.h"

static constexpr D2RL::PluginInfo AuctionHouseInfo {
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = "auction-house",
	.name        = "Auction House",
	.version     = "0.1.2",
	.author      = "VTSTech",
	.description = "In-game client for the Pi-hosted D2R auction house: market panel (F8), claim purchases, collect payouts, socketed items and runewords.",
	.flags       = D2RL::PluginFlags::Shared,
};

// ---------------------------------------------------------------------------
// Chat command: /ah [status|help|register <name>|sync|claim [id]|claim cancel <id]|defer [id]|payout [id]|cancel <listingId>]
// Registered for regular chat input, so it works without the developer
// console. Immediate answers go through ChatCommandService::reply here; the
// worker's results arrive later as local chat lines (postLocalLine).
// ---------------------------------------------------------------------------

void __cdecl OnAhChat(const D2RL::PluginContext* context, const char* arguments, void*) noexcept {
	if (context == nullptr) return;
	const D2RL::ChatCommandService* chat = nullptr;
	if (context->QueryService(&chat) != D2RL::ServiceQueryResult::Success
		|| !D2RL::HasChatCommandServiceField(chat, D2RL::ChatCommandServiceRequiredSize)) {
		return;
	}

	if (!g_config.enabled) {
		chat->reply(context, "auction-house: disabled in d2rloader/config/auction-house.toml");
		return;
	}

	const std::string args(arguments != nullptr ? arguments : "");
	std::string head;
	std::string rest;
	{
		const std::size_t space = args.find(' ');
		head = space == std::string::npos ? args : args.substr(0, space);
		rest = space == std::string::npos ? "" : args.substr(space + 1);
		while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.erase(rest.begin());
	}

	// server_url is needed by every command; the token is only needed once
	// the plugin acts on the server (status/help/register work without it).
	if (g_config.serverUrl.empty()) {
		chat->reply(context, "auction-house: not configured -- set server_url in d2rloader/config/auction-house.toml (then use /ah register <name>)");
		return;
	}
	if (g_config.token.empty()
		&& !(args.empty() || head == "status" || head == "help" || head == "register")) {
		chat->reply(context, "auction-house: not registered yet -- run /ah register <name> to get a token (set server_url and token in d2rloader/config/auction-house.toml and restart D2R)");
		return;
	}

	IntentRequest request {};
	if (args.empty() || head == "status") {
		EnterCriticalSection(&g_stateLock);
		const std::string revCopy = g_serverRev;
		// List the pending WORK with its ids: the once-per-session sync
		// notice is suppressed for panel buys (the plugin chains the claim
		// itself), so /ah status is the user's way back to the claim number
		// (field finding 2026-12-22).
		std::string claimList;
		int claimCount = 0;
		for (const Claim& claim : g_claims) {
			if (claim.state != "pending" && claim.state != "authorized") continue;
			++claimCount;
			if (claimCount <= 4) {
				if (!claimList.empty()) claimList += ", ";
				std::string label = claim.itemName.empty() ? claim.fingerprint.substr(0, 8) : claim.itemName;
				// 32 chars covers names like "Superior Quilted Armor (12) (2)"
				// without cutting mid-parenthesis.
				if (label.size() > 32) label.resize(32);
				claimList += "#" + std::to_string(claim.id) + " " + label + " (" + claim.priceDisplay + ")";
			}
		}
		if (claimCount > 4) claimList += " +" + std::to_string(claimCount - 4) + " more";
		std::string payoutList;
		int payoutCount = 0;
		for (const Payout& payout : g_payouts) {
			++payoutCount;
			if (payoutCount <= 4) {
				if (!payoutList.empty()) payoutList += ", ";
				payoutList += "#" + std::to_string(payout.id) + " " + payout.code
					+ " x" + std::to_string(payout.quantity);
			}
		}
		if (payoutCount > 4) payoutList += " +" + std::to_string(payoutCount - 4) + " more";
		const int pendingCount = static_cast<int>(g_pendingListings.size());
		LeaveCriticalSection(&g_stateLock);
		std::string regText = g_config.token.empty()
			? "not registered"
			: "registered as " + g_config.name;
		char message[512] {};
		std::snprintf(message, sizeof(message),
			"auction-house: %s, server %s, plugin v%s, registration: %s, %d pending extraction(s) -- %s -- %s",
			g_inGame.load(std::memory_order_relaxed) ? "in game" : "out of game",
			revCopy.empty() ? "?" : revCopy.c_str(),
			AhPluginVersion(),
			regText.c_str(),
			pendingCount,
			claimCount == 0 ? "no pending claims" : claimList.c_str(),
			payoutCount == 0 ? "no pending payouts" : payoutList.c_str());
		chat->reply(context, message);
		AhAppendLog(message);
		return;
	}

	if (head == "help") {
		chat->reply(context, "auction-house: commands:\n"
			"/ah status\n"
			"/ah sync\n"
			"/ah help\n"
			"/ah register <name>\n"
			"/ah claim [id]\n"
			"/ah claim cancel <id>\n"
			"/ah defer [id]\n"
			"/ah payout [id]\n"
			"/ah cancel <id>\n"
			"/ah panel\n"
			"/ah buy <id>\n"
			"/ah log");
		return;
	}

	auto numericArg = [&rest]() -> long long {
		const std::size_t space = rest.find(' ');
		const std::string headArg = space == std::string::npos ? rest : rest.substr(0, space);
		rest = space == std::string::npos ? "" : rest.substr(space + 1);
		return std::atoll(headArg.c_str());
	};

	if (head == "sync") {
		request.kind = Intent::Sync;
	} else if (head == "claim") {
		const std::size_t space = rest.find(' ');
		const std::string sub = space == std::string::npos ? rest : rest.substr(0, space);
		const std::string subRest = space == std::string::npos ? "" : rest.substr(space + 1);
		if (sub == "cancel") {
			request.kind = Intent::CancelClaim;
			request.numeric = subRest.empty() ? 0 : std::atoll(subRest.c_str());
		} else {
			request.kind = Intent::Claim;
			request.numeric = sub.empty() ? 0 : std::atoll(sub.c_str());
		}
	} else if (head == "defer") {
		request.kind = Intent::Defer;
		request.numeric = numericArg();
	} else if (head == "payout") {
		request.kind = Intent::Payout;
		request.numeric = numericArg();
	} else if (head == "cancel") {
		request.kind = Intent::CancelListing;
		request.numeric = numericArg();
	} else if (head == "panel") {
		request.kind = Intent::Panel;
	} else if (head == "register") {
		// Registration does not need a game: it only calls the server.
		if (rest.empty()) {
			chat->reply(context, "usage: /ah register <name>");
			return;
		}
		request.kind = Intent::Register;
		request.registerName = rest;
		EnqueueIntent(request);
		std::string queued = "auction-house: queued -- I will register as " + rest
			+ " and save the token to d2rloader/config/auction-house.toml";
		chat->reply(context, queued.c_str());
		return;
	} else if (head == "buy") {
		request.kind = Intent::Buy;
		request.numeric = numericArg();
	} else if (head == "log") {
		// Replays recent worker lines through reply(), which works on every
		// loader -- the recovery path when live postLocalLine delivery fails.
		EnterCriticalSection(&g_stateLock);
		const std::deque<std::string> recent(g_chatLog.begin(), g_chatLog.end());
		LeaveCriticalSection(&g_stateLock);
		if (recent.empty()) {
			chat->reply(context, "auction-house: nothing logged yet");
		} else {
			for (const std::string& line : recent) {
				chat->reply(context, line.substr(0, 250).c_str());
			}
		}
		return;
	} else {
		chat->reply(context, "unknown subcommand; try: /ah status | /ah sync | /ah help | /ah register <name> | /ah claim [id] | /ah defer [id] | /ah payout [id] | /ah cancel <id> | /ah panel | /ah buy <id> | /ah log");
		return;
	}

	if (!g_inGame.load(std::memory_order_relaxed)) {
		chat->reply(context, "auction-house: join a game first (single player, or a TCP/IP game you host)");
		return;
	}
	EnqueueIntent(request);
	chat->reply(context, "auction-house: queued -- I will report here in chat");
}

// ---------------------------------------------------------------------------
// Plugin entry points.
// ---------------------------------------------------------------------------

// Written to d2rloader/config/auction-house.toml on first launch (EnsureConfig
// leaves an existing file untouched). Comments carry the connection guide.
// The plugin does its own HTTP (WinHTTP): plain http:// to a LAN host works;
// tokens travel unencrypted on http, so keep it on the trusted LAN.
static constexpr const char* kDefaultConfigToml =
	"# Auction House plugin -- d2rloader/config/auction-house.toml\n"
	"#\n"
	"# 1. Set server_url below (required for every command).\n"
	"# 2. Register with '/ah register <name>' in chat (or on the AH website);\n"
	"#    the plugin saves token and name to this file.\n"
	"#\n"
	"# Connection notes:\n"
	"#   - domain (Cloudflare -> Pi): http://d2r-ah.vts-tech.org:8787\n"
	"#   - server on this PC: http://127.0.0.1:8787\n"
	"#   - plain http sends your token unencrypted: keep it on your trusted\n"
	"#     LAN; use https:// behind a reverse proxy if you ever go wider\n"
	"[auction-house]\n"
	"enabled = true\n"
	"server_url = \"http://d2r-ah.vts-tech.org:8787\"\n"
	"token = \"\"\n"
	"name = \"\"\n"
	"poll_seconds = 45\n"
	"auto_claim_payouts = false\n"
	"debug = false\n";

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &AuctionHouseInfo;
}

// The plugin's own version ("major.minor.patch"), used for the server-side
// update check (DoSync compares it against the sync payload's plugin_version).
const char* AhPluginVersion() noexcept {
	return AuctionHouseInfo.version;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (context == nullptr) return false;
	g_context = context;

	// First launch: materialize the commented default config. An existing
	// file is left untouched.
	context->EnsureConfig(kDefaultConfigToml);

	char config[4096] {};
	std::uint32_t requiredSize = 0;
	if (context->ReadConfig(config, sizeof(config), &requiredSize)) {
		LoadConfig(config);
	}

	// Runtime state FIRST, unconditionally. Everything below -- including
	// the config early-returns -- must leave a coherent plugin behind.
	// v0.1.1 returned between chat-command registration and this block: a
	// disapproved server_url left /ah live over an uninitialized critical
	// section (crash on /ah) with no lifecycle listeners ("join a game
	// first" while in a game) and no worker thread.
	InitializeCriticalSection(&g_stateLock);
	InitializeCriticalSection(&g_intentLock);
	InitializeCriticalSection(&g_logLock);
	{
		char loadLine[96] = {};
		std::snprintf(loadLine, sizeof(loadLine), "auction-house %s loaded -- logging to auction-house.log next to this DLL",
			AuctionHouseInfo.version);
		AhAppendLog(loadLine);
	}
	g_intentEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	g_journal = LoadJournal();
	g_runtimeInitialized = true;

	// The player-facing surface: /ah in regular chat -- no developer console
	// needed. Registered on every path, so an unconfigured install still
	// answers with setup guidance instead of silence. Registrations become
	// visible only after the load succeeds; the loader removes them on unload.
	const D2RL::ChatCommandService* chat = nullptr;
	if (context->QueryService(&chat) == D2RL::ServiceQueryResult::Success
		&& D2RL::HasChatCommandServiceField(chat, D2RL::ChatCommandServiceRequiredSize)) {
		if (chat->registerCommand(context, "ah", OnAhChat, nullptr) != D2RL::ChatCommands::Result::Success) {
			context->LogError("auction-house: the '/ah' chat command was refused");
		}
	} else {
		context->LogError("auction-house: no chat command service; /ah is unavailable (loader too old?)");
	}

	if (!g_config.enabled) {
		context->LogInfo("auction-house: enabled = false in d2rloader/config/auction-house.toml; the game is unchanged");
		return true;
	}
	if (g_config.serverUrl.empty() || g_config.token.empty()) {
		context->LogInfo("auction-house: no token yet -- set server_url and token in d2rloader/config/auction-house.toml (register on the AH website first)");
		return true;
	}
	// Note: no URL policy here. The plugin does its own HTTP (WinHTTP), so
	// plain http:// to a LAN host is fine; https keeps certificate checks.

	const D2RL::LifecycleService* lifecycle = nullptr;
	if (context->QueryService(&lifecycle) == D2RL::ServiceQueryResult::Success && lifecycle != nullptr) {
		for (const D2RL::Lifecycle::GameplayEventKind kind : { D2RL::Lifecycle::GameplayEventKind::GameJoined, D2RL::Lifecycle::GameplayEventKind::GameLeft }) {
			const D2RL::Lifecycle::GameplayEventListener listener {
				.structSize = D2RL::Lifecycle::GameplayEventListenerSize,
				.flags      = 0,
				.kind       = kind,
				.reserved   = 0,
				.callback   = OnGameplayEvent,
				.userData   = nullptr,
			};
			D2RL::Lifecycle::ListenerHandle handle = D2RL::Lifecycle::InvalidHandle;
			if (lifecycle->registerGameplayEventListener(context, &listener, &handle) != D2RL::Lifecycle::Result::Success) {
				context->LogError("auction-house: a gameplay listener was refused; sync will not trigger on game join");
			}
		}
	} else {
		context->LogError("auction-house: no lifecycle service; use '/ah sync' manually");
	}

	// The market panel: layout JSON registered from memory (ResourceService),
	// then the panel registration. Following the SDK ui-panel example; the
	// loader records the registration thread here at load.
	const D2RL::ResourceService* resources = nullptr;
	const D2RL::PanelService* panels = nullptr;
	if (context->QueryService(&resources) == D2RL::ServiceQueryResult::Success
		&& D2RL::HasResourceServiceField(resources, D2RL::ResourceServiceRequiredSize)
		&& context->QueryService(&panels) == D2RL::ServiceQueryResult::Success
		&& D2RL::HasPanelServiceField(panels, D2RL::PanelServiceSize)) {
		BuildPanelLayout();
		const D2RL::Resources::ResourceRegistration resource {
			.structSize = D2RL::Resources::ResourceRegistrationSize,
			.path       = "data/global/ui/layouts/auction-house/MarketPanelhd.json",
			.bytes      = g_panelLayout.c_str(),
			.byteCount  = static_cast<std::uint32_t>(g_panelLayout.size()),
		};
		D2RL::Resources::RegistrationHandle resourceHandle = D2RL::Resources::InvalidHandle;
		if (resources->registerResource(context, &resource, &resourceHandle) == D2RL::Resources::Result::Success) {
			const D2RL::Panels::PanelRegistration registration {
				.structSize = D2RL::Panels::PanelRegistrationSize,
				.flags      = D2RL::Panels::PanelFlags::CloseOnEscape | D2RL::Panels::PanelFlags::GameplayLeftSlot
					| D2RL::Panels::PanelFlags::TextEntry,
				.localId    = "MarketPanel",
			};
			if (panels->registerPanel(context, &registration, &g_panelHandle) != D2RL::Panels::Result::Success
				|| g_panelHandle == D2RL::Panels::InvalidHandle) {
				context->LogError("auction-house: the market panel registration was refused; /ah panel will not open it");
				g_panelHandle = D2RL::Panels::InvalidHandle;
			} else {
				// The escrow grid: a custom player page bound to the panel's
				// InventoryGridWidget, so items can be dragged straight into
				// the panel. Both registrations must still be staged here.
				const D2RL::InventoryService* inventory = nullptr;
				if (context->QueryService(&inventory) == D2RL::ServiceQueryResult::Success
					&& D2RL::HasInventoryServiceField(inventory, D2RL::InventoryServiceRequiredSize)) {
					const D2RL::Inventory::PlayerPageRegistration pageRegistration {
						.structSize = D2RL::Inventory::PlayerPageRegistrationSize,
						.flags      = 0,
						.logicalId  = "escrow",
					};
					if (inventory->registerPlayerPage(context, &pageRegistration, &g_pageHandle) == D2RL::Inventory::Result::Success
						&& g_pageHandle != D2RL::Inventory::InvalidHandle) {
						const D2RL::Inventory::PlayerPageConfiguration gridConfiguration {
							.structSize = D2RL::Inventory::PlayerPageConfigurationSize,
							.flags      = 0,
							.width      = 2,
							.height     = 5,
						};
						if (inventory->configurePlayerPage(context, g_pageHandle, &gridConfiguration) != D2RL::Inventory::Result::Success) {
							context->LogError("auction-house: the escrow grid configuration (2x5) was refused");
						}
						const D2RL::Panels::PlayerPageGridBinding binding {
							.structSize = D2RL::Panels::PlayerPageGridBindingSize,
							.flags      = 0,
							.panel      = g_panelHandle,
							.page       = g_pageHandle,
							.childName  = "Escrow",
						};
						if (panels->bindPlayerPageGrid(context, &binding) == D2RL::Panels::Result::Success) {
							g_gridBound = true;
							context->LogInfo("auction-house: escrow grid bound (page 'escrow', 2x5, widget 'Escrow')");
						} else {
							context->LogError("auction-house: the escrow grid binding was refused; drag-and-drop listing is unavailable");
						}
					} else {
						g_pageHandle = D2RL::Inventory::InvalidHandle;
						context->LogError("auction-house: the escrow page registration was refused; drag-and-drop listing is unavailable");
					}
				}
			}
		} else {
			context->LogError("auction-house: the panel layout resource was refused; /ah panel will not open it");
		}
	} else {
		context->LogError("auction-house: no resource/panel services; /ah panel is unavailable");
	}

	// Receive the panel buttons' onClickMessage broadcasts. The layout sends
	// "auctionhouse:Sync" and "auctionhouse:ListHeld"; this listener turns
	// them into worker intents.
	const D2RL::SharedEventService* shared = nullptr;
	if (context->QueryService(&shared) == D2RL::ServiceQueryResult::Success
		&& D2RL::HasSharedEventServiceField(shared, D2RL::SharedEventServiceSize)) {
		const D2RL::SharedEvents::UiMessageListener listener {
			.structSize = D2RL::SharedEvents::UiMessageListenerSize,
			.flags      = 0,
			.priority   = 0,
			.reserved   = 0,
			.callback   = OnUiMessage,
			.userData   = nullptr,
		};
		D2RL::SharedEvents::ListenerHandle listenerHandle = D2RL::SharedEvents::InvalidHandle;
		if (shared->registerUiMessageListener(context, &listener, &listenerHandle) != D2RL::SharedEvents::Result::Success) {
			context->LogError("auction-house: the ui-message listener was refused; the panel buttons will do nothing");
		}
	} else {
		context->LogError("auction-house: no shared-event service; the panel buttons will do nothing");
	}

	// F8 toggles the market panel (rebindable in the game's key list; the
	// chat command /ah panel always works).
	const D2RL::InputService* input = nullptr;
	if (context->QueryService(&input) == D2RL::ServiceQueryResult::Success
		&& D2RL::HasInputServiceField(input, D2RL::InputServiceRequiredSize)) {
		const D2RL::Input::ActionRegistration actionRegistration {
			.structSize       = D2RL::Input::ActionRegistrationSize,
			.logicalId        = "auction-house-panel",
			.displayName      = "Auction House Market",
			.category         = "VTSTech",
			.defaultPrimary   = { .key = D2RL::Input::Key::F8, .modifier = D2RL::Input::Modifier::None },
			.defaultSecondary = { .key = D2RL::Input::Key::None, .modifier = D2RL::Input::Modifier::None },
			.callback         = OnPanelKey,
		};
		D2RL::Input::ActionHandle actionHandle = D2RL::Input::InvalidHandle;
		if (input->registerAction(context, &actionRegistration, &actionHandle) != D2RL::Input::Result::Success) {
			context->LogError("auction-house: the F8 panel action was refused; use /ah panel");
		}
	} else {
		context->LogError("auction-house: no input service; use /ah panel");
	}

	g_workerThread = CreateThread(nullptr, 0, WorkerProc, const_cast<D2RL::PluginContext*>(context), 0, &g_workerThreadId);
	if (g_workerThread == nullptr) {
		context->LogError("auction-house: the worker thread failed to start; the plugin is inert");
	}
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	g_shutdown.store(true, std::memory_order_relaxed);
	if (g_intentEvent != nullptr) SetEvent(g_intentEvent);
	if (g_workerThread != nullptr) {
		if (WaitForSingleObject(g_workerThread, 3000) == WAIT_TIMEOUT) {
			TerminateThread(g_workerThread, 0);
		}
		CloseHandle(g_workerThread);
		g_workerThread = nullptr;
	}
	if (g_runtimeInitialized) {
		if (g_intentEvent != nullptr) {
			CloseHandle(g_intentEvent);
			g_intentEvent = nullptr;
		}
		DeleteCriticalSection(&g_intentLock);
		DeleteCriticalSection(&g_stateLock);
		g_runtimeInitialized = false;
	}
	g_context = nullptr;
}
