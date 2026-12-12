// items-toggle: D2R 1.4.1 plugin making the keyboard ground-items behavior
// (the Alt show-items toggle/hold, as configured in Options) govern item
// labels in controller input mode too.
//
// Vanilla bug (RE'd 2026-12-12 against the 1.4.1 dump): the game keeps TWO
// parallel show-items panels and picks one per frame by input mode:
//
//   0x14FE105  call 0x77E10        ; "controller mode?" query
//   0x14FE10F  test al, al
//   0x14FE111  je 0x14FE122        ; keyboard branch (the one that works)
//   0x14FE113    call 0x1519B40    ; controller panel getter (static 0x29F26E8)
//   0x14FE11B    call 0x1519BB0    ; controller panel update (console-style)
//   0x14FE122  call 0x15178F0      ; keyboard panel getter (static 0x29EF670)
//   0x14FE12A  call 0x1517960      ; keyboard panel update
//
// The mode query 0x77E10 is: byte [0x2A23274] (the "controller input
// detected" latch, setter 0x77E40) OR byte [manager(0x76010) + 0xDC8]. Once
// any controller input arrives the latch flips, the keyboard panel stops
// being updated, and every Alt toggle state is ignored -- the controller
// panel has no working show-items path on PC (the console L1 "Show Items
// (Unfiltered)" mapping exists in the default controller table but never
// reaches the panel; field-verified dead). The keyboard panel implements the
// configured behavior end to end: collect room items (0x1516D50), project
// screen rects, apply the Alt hold/toggle state, de-overlap labels
// (0x1516A90), sort and draw.
//
// Fix: one byte. `je` (74 0F) -> `jmp` (EB 0F) at RVA 0x14FE111 makes the
// keyboard show-items subsystem run in both input modes. The controller-mode
// latch keeps driving everything else (UI layout, virtual cursor); only the
// dead controller items panel stops running. The 40-byte validation window
// below occurs exactly once in the image, so a Blizzard patch that moves
// anything here fails the check and the plugin stays passive.
//
// Other facts recorded along the way (same dump): keybind action id 37 =
// "CfgShowItems" (name-getter table at 0x14D711C, 4-byte RVA entries, index
// 37; display-name dispatcher 0x121B20; default keybind registration with
// ids at 0x8BB0E3); "CfgShowItemsUnfiltered" = the console unfiltered
// variant. A future controller-button bind (v0.2 idea: XInput poll thread)
// would still need the runtime toggle flag, which is not required for this
// patch and was left unlocated.

#include <D2RLPlugin/api.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>

// ---------------------------------------------------------------------------
// Game image facts (D2R 1.4.1). RVAs and expected bytes verified against the
// dump /home/vtstech/workspace/d2r/extract/D2R_game_1.4.1_image.bin (flat
// image, file offset == RVA, base 0x140000000).
// ---------------------------------------------------------------------------

// The dispatcher window: call 0x77E10; mov r14,[rsp+0x28]; test al,al;
// je +0x0f; controller getter/update; jmp +0x0d; keyboard getter/update.
// Unique in the image (full-image scan, 1 occurrence).
constexpr std::uint64_t RvaShowItemsDispatch = 0x14FE105;
static const std::uint8_t ExpectedShowItemsDispatch[] {
	0xE8, 0x06, 0x9D, 0xB7, 0xFE,       // call 0x77E10
	0x4C, 0x8B, 0x74, 0x24, 0x28,       // mov r14,[rsp+0x28]
	0x84, 0xC0,                         // test al,al
	0x74, 0x0F,                         // je 0x14FE122   <- patched byte
	0xE8, 0x28, 0xBA, 0x01, 0x00,       // call 0x1519B40 (controller getter)
	0x48, 0x8B, 0xC8,                   // mov rcx,rax
	0xE8, 0x90, 0xBA, 0x01, 0x00,       // call 0x1519BB0 (controller update)
	0xEB, 0x0D,                         // jmp 0x14FE12F
	0xE8, 0xC9, 0x97, 0x01, 0x00,       // call 0x15178F0 (keyboard getter)
	0x48, 0x8B, 0xC8,                   // mov rcx,rax
	0xE8, 0x31, 0x98, 0x01, 0x00,       // call 0x1517960 (keyboard update)
};
constexpr std::uint64_t RvaShowItemsModeJump = 0x14FE111; // the `je` opcode
constexpr std::uint8_t ShowItemsModeJumpOld = 0x74;       // je  (keyboard only)
constexpr std::uint8_t ShowItemsModeJumpNew = 0xEB;       // jmp (always keyboard)

// ---------------------------------------------------------------------------
// Config ([items-toggle] in items-toggle.toml / the embedded default).
// ---------------------------------------------------------------------------

static std::atomic<bool> g_enabled { true };
static std::atomic<bool> g_patchApplied { false };

static void Trim(const char*& b, const char*& e) noexcept {
	while (b < e && (*b == ' ' || *b == '\t')) ++b;
	while (e > b && (e[-1] == ' ' || e[-1] == '\t')) --e;
}

static void ParseConfig(const char* text) noexcept {
	const char* section = std::strstr(text, "[items-toggle]");
	if (!section) return;
	const char* line = section;
	while ((line = std::strchr(line, '\n')) != nullptr) {
		++line;
		if (*line == '[') break;
		const char* lineEnd = std::strchr(line, '\n');
		if (!lineEnd) lineEnd = line + std::strlen(line);
		const char* eq = static_cast<const char*>(std::memchr(line, '=', static_cast<std::size_t>(lineEnd - line)));
		if (!eq) continue;
		const char* kb = line; const char* ke = eq;
		Trim(kb, ke);
		const char* vb = eq + 1; const char* ve = lineEnd;
		Trim(vb, ve);
		if (ke - kb == 7 && std::memcmp(kb, "enabled", 7) == 0) {
			if (ve - vb == 5 && std::memcmp(vb, "false", 5) == 0) g_enabled.store(false, std::memory_order_relaxed);
			else if (ve - vb == 4 && std::memcmp(vb, "true", 4) == 0) g_enabled.store(true, std::memory_order_relaxed);
		}
	}
}

// ---------------------------------------------------------------------------
// Plugin entry points.
// ---------------------------------------------------------------------------

static constexpr D2RL::PluginInfo ItemsToggleInfo {
	.infoSize = D2RL::PluginInfoSize,
	.abiVersion = D2RL_PLUGIN_ABI_VERSION,
	.id = "items-toggle",
	.name = "Items Toggle",
	.version = "0.1.0",
	.author = "VTSTech",
	.description = "Makes the keyboard ground-items (Alt) toggle govern item labels in controller input mode too.",
	.flags = D2RL::PluginFlags::Client | D2RL::PluginFlags::NativeHooks,
	.reserved = { 0, 0, 0, 0 },
};

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &ItemsToggleInfo;
}

static auto ItemsToggleCommand(D2R::Game::Client* client, const D2RL::ConsoleCommandContext* command, void*) noexcept -> D2RL::ConsoleCommandResult {
	(void)client;
	if (!command || !command->plugin) return D2RL::ConsoleCommandResult::Failed;
	char message[192] {};
	std::snprintf(message, sizeof(message),
		"items-toggle: %s (keyboard show-items in controller mode)",
		g_patchApplied.load(std::memory_order_relaxed) ? "applied" : (g_enabled.load(std::memory_order_relaxed) ? "NOT applied (build check failed)" : "off"));
	command->plugin->WriteConsoleMessage(message);
	return D2RL::ConsoleCommandResult::Handled;
}

// Validate the dispatcher window against this build, then rewrite the mode
// jump `je` -> `jmp` so the keyboard show-items panel is updated in both
// input modes. Any mismatch leaves the game untouched (retail behavior).
static auto ApplyItemsTogglePatch(const D2RL::PluginContext* context) noexcept -> bool {
	if (context == nullptr) {
		return false;
	}

	const HMODULE game = GetModuleHandleA(nullptr);
	if (game == nullptr) {
		context->LogError("items-toggle: could not get the D2R.exe module; no patch applied");
		return false;
	}
	const std::uintptr_t imageBase = reinterpret_cast<std::uintptr_t>(game);
	if (std::memcmp(reinterpret_cast<const void*>(imageBase + RvaShowItemsDispatch),
			ExpectedShowItemsDispatch, sizeof(ExpectedShowItemsDispatch)) != 0) {
		char message[160] {};
		std::snprintf(message, sizeof(message),
			"items-toggle: the show-items dispatcher does not match this D2R build (image 0x%08llx); no patch applied",
			static_cast<unsigned long long>(imageBase));
		context->LogError(message);
		return false;
	}
	if (!context->CheckExpectedBytes(RvaShowItemsModeJump, &ShowItemsModeJumpOld, 1)) {
		context->LogError("items-toggle: the mode jump does not match this D2R build; no patch applied");
		return false;
	}
	if (!context->PatchWriteU8(RvaShowItemsModeJump, &ShowItemsModeJumpOld, 1, ShowItemsModeJumpNew)) {
		context->LogError("items-toggle: the mode jump patch failed");
		return false;
	}
	return true;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (!context) return false;
	char config[1024] {};
	std::uint32_t requiredSize = 0;
	if (context->ReadConfig(config, sizeof(config), &requiredSize)) {
		ParseConfig(config);
	}
	if (!g_enabled.load(std::memory_order_relaxed)) {
		context->LogInfo("items-toggle: enabled = false in items-toggle.toml; the game is unchanged");
		if (!context->RegisterConsoleCommand("items-toggle", ItemsToggleCommand, "Items Toggle status.")) {
			context->LogError("items-toggle: the status console command was refused");
		}
		return true;
	}

	g_patchApplied.store(ApplyItemsTogglePatch(context), std::memory_order_relaxed);
	if (g_patchApplied.load(std::memory_order_relaxed)) {
		context->LogInfo("items-toggle: the keyboard show-items panel now runs in controller mode as well");
	}

	if (!context->RegisterConsoleCommand("items-toggle", ItemsToggleCommand, "Items Toggle status.")) {
		context->LogError("items-toggle: the status console command was refused");
	}
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	g_patchApplied.store(false, std::memory_order_relaxed);
}
