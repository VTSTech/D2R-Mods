// palette37: D2R 1.4.1 plugin porting the D2VP-QoL R168 "30 vs 37 palettes"
// fix (config gate `palette_37`). Retail roll: nSeedLow % 0x1e + 9 (domain
// 9..38) but the global RandTransforms table serves rows 8..37; retail
// create-time clamp >= 0x1e (30) dropped rows 30..37. Fix: roll +8 (domain
// 8..37) and clamp >= 0x26 (38) -> index 2. The draw-time guard (idx outside
// 8..37 -> halt 0x160 + exit(-1)) stays retail-faithful.
// RVAs located in the D2R 1.4.1 flat dump (offset == RVA):
//   roll site:  0xF9217  lea eax,[r8+0x9]  (bytes 41 8d 40 09) -> immediate
//                 changes 9 -> 8 (domain 8..37 instead of 9..38)
//   clamp site: 0x99445  cmp ebx,0x1e (bytes 83 fb 1e) -> immediate changes
//                 0x1e (30) -> 0x26 (38)

#include <D2RLPlugin/api.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>

// ---------------------------------------------------------------------------
// Game image facts (D2R 1.4.1). RVAs and expected bytes verified against the
// dump /home/vtstech/workspace/d2r/extract/D2R_game_1.4.1_image.bin.
// ---------------------------------------------------------------------------

// Roll site: `lea eax,[r8+0x9]` right after the mod-by-0x1e (0..29).
constexpr std::uint64_t RvaRollShiftAdd = 0xF9217;
static const std::uint8_t ExpectedRollShiftAdd[] {
	0x41, 0x8D, 0x40, 0x09, // lea eax,[r8+0x9]
};
// The byte to rewrite in the roll's lea immediate (last byte of the expected
// instruction): 0x09 -> 0x08.
constexpr std::uint8_t RollShiftAddImmediateOld = 0x09;
constexpr std::uint8_t RollShiftAddImmediateNew = 0x08;

// Create-time clamp: `cmp ebx,0x1e` followed by `cmovge ebx,r14d` (r14d=2).
constexpr std::uint64_t RvaClampShiftIndex = 0x99445;
static const std::uint8_t ExpectedClampShiftIndex[] {
	0x83, 0xFB, 0x1E, // cmp ebx,0x1e
};
// The byte to rewrite in the clamp's cmp immediate: 0x1e -> 0x26.
constexpr std::uint8_t ClampShiftIndexImmediateOld = 0x1E;
constexpr std::uint8_t ClampShiftIndexImmediateNew = 0x26;

// Draw-time guard (idx outside 8..37 -> halt 0x160 + exit(-1)); NOT patched.
// RVA 0x10682BE: 41 8d 40 f8 (lea eax,[r8-0x8]); 83 f8 1d (cmp eax,0x1d);
// 0f 87 ... (ja -> halt path).

// ---------------------------------------------------------------------------
// Config ([palette37] in palette37.toml / the embedded default).
// ---------------------------------------------------------------------------

static bool g_enabled = true;

static void Trim(const char*& b, const char*& e) noexcept {
	while (b < e && (*b == ' ' || *b == '\t')) ++b;
	while (e > b && (e[-1] == ' ' || e[-1] == '\t')) --e;
}

static void ParseConfig(const char* text) noexcept {
	const char* section = std::strstr(text, "[palette37]");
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
			if (ve - vb == 5 && std::memcmp(vb, "false", 5) == 0) g_enabled = false;
			else if (ve - vb == 4 && std::memcmp(vb, "true", 4) == 0) g_enabled = true;
		}
	}
}

// ---------------------------------------------------------------------------
// Plugin entry points.
// ---------------------------------------------------------------------------

static constexpr D2RL::PluginInfo Palette37Info {
	.infoSize = D2RL::PluginInfoSize,
	.abiVersion = D2RL_PLUGIN_ABI_VERSION,
	.id = "palette37",
	.name = "Palette 37",
	.version = "0.1.0",
	.author = "VTSTech",
	.description = "Ports the D2VP-QoL R168 30-vs-37 palette fix to D2R 1.4.1.",
	.flags = D2RL::PluginFlags::Client | D2RL::PluginFlags::NativeHooks,
	.reserved = { 0, 0, 0, 0 },
};

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &Palette37Info;
}

static auto Palette37Command(D2R::Game::Client* client, const D2RL::ConsoleCommandContext* command, void*) noexcept -> D2RL::ConsoleCommandResult {
	(void)client;
	if (!command || !command->plugin) return D2RL::ConsoleCommandResult::Failed;
	char message[192] {};
	std::snprintf(message, sizeof(message), "palette37: enabled = %s", g_enabled ? "true" : "false");
	command->plugin->WriteConsoleMessage(message);
	return D2RL::ConsoleCommandResult::Handled;
}

// Verify both patch sites against the dump bytes; if they match, rewrite the
// two immediates (roll +9 -> +8; clamp 0x1e -> 0x26). Any mismatch leaves
// the game untouched (retail behavior).
static auto ApplyPalette37Patches(const D2RL::PluginContext* context) noexcept -> bool {
	if (context == nullptr) {
		return false;
	}

	// Validate the roll site: lea eax,[r8+0x9] (41 8d 40 09).
	if (!context->CheckExpectedBytes(RvaRollShiftAdd, ExpectedRollShiftAdd, sizeof(ExpectedRollShiftAdd))) {
		context->LogError("palette37: the roll site does not match this D2R build; no patch applied");
		return false;
	}
	// Validate the clamp site: cmp ebx,0x1e (83 fb 1e).
	if (!context->CheckExpectedBytes(RvaClampShiftIndex, ExpectedClampShiftIndex, sizeof(ExpectedClampShiftIndex))) {
		context->LogError("palette37: the clamp site does not match this D2R build; no patch applied");
		return false;
	}

	// Roll immediate: byte at RvaRollShiftAdd + 3 changes 0x09 -> 0x08.
	const std::uint8_t rollImmediateOld = RollShiftAddImmediateOld;
	if (!context->PatchWriteU8(RvaRollShiftAdd + 3, &rollImmediateOld, 1, RollShiftAddImmediateNew)) {
		context->LogError("palette37: the roll immediate patch failed");
		return false;
	}
	// Clamp immediate: byte at RvaClampShiftIndex + 2 changes 0x1e -> 0x26.
	const std::uint8_t clampImmediateOld = ClampShiftIndexImmediateOld;
	if (!context->PatchWriteU8(RvaClampShiftIndex + 2, &clampImmediateOld, 1, ClampShiftIndexImmediateNew)) {
		context->LogError("palette37: the clamp immediate patch failed");
		return false;
	}
	return true;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (!context) return false;
	char config[2048] {};
	std::uint32_t requiredSize = 0;
	if (context->ReadConfig(config, sizeof(config), &requiredSize)) {
		ParseConfig(config);
	}
	if (!g_enabled) {
		context->LogInfo("palette37: enabled = false in palette37.toml; the game is unchanged");
		if (!context->RegisterConsoleCommand("palette37", Palette37Command, "Palette 37 status.")) {
			context->LogError("palette37: the status console command was refused");
		}
		return true;
	}
	if (!ApplyPalette37Patches(context)) {
		// Patches are optional extras; the plugin still loads.
	}
	if (!context->RegisterConsoleCommand("palette37", Palette37Command, "Palette 37 status.")) {
		context->LogError("palette37: the status console command was refused");
	}
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
}
