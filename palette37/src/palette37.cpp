// palette37: D2R 1.4.1 plugin porting the D2VP-QoL R168 "30 vs 37 palettes"
// fix (config gate `palette_37`). Retail roll: nSeedLow % 0x1e + 9 (domain
// 9..38) but the global RandTransforms table serves rows 8..37; retail
// create-time clamp >= 0x1e (30) dropped rows 30..37 (community-documented
// as "Utrans >= 30 defaults to 2" in the Dataguide). Fix: roll +8 (domain
// 8..37) and clamp >= 0x26 (38) -> index 2. The draw-time window guard
// (idx outside 8..37 -> out-of-window fallback) stays retail-faithful; the
// halt 0x160 + exit(-1) is the 1.14d behavior from D2VP-QoL's source, the
// 1.4.1 dump's out-of-window path falls back to default rendering instead.
//
// HD pipeline (RE'd 2026-12-11): both modes consume the same stored index.
// The Prism translation layer (D2Prism\src\Translation\unit_translation.cpp)
// reads it raw (thunk 0x9a530 -> getters 0x151890/0x1518a0 =
// mov eax,[gfx+0x454/0x450], no clamp) and resolves idx>7 as
// row = renderer_ctx + 0xc3f8 + 96*(idx-8) into the 30-row randtransforms.json
// ColorTransform table (site 0x750c89-0x750cad; idx 0..7 via jump table
// 0x75184c entry/blood arms). The two creation-time patches therefore cover
// HD automatically. Data caveat: the shipped randtransforms.json rows 22..29
// (idx 30..37) are identity/empty -- Blizzard never filled them because the
// retail clamp made those indices unreachable. hd_fill (below) writes fitted
// rows into the renderer's table at runtime so the 8 new tints show in HD too.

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
// dump /home/vtstech/workspace/d2r/extract/D2R_game_1.4.1_image.bin.
// ---------------------------------------------------------------------------

// Roll site: `lea eax,[r8+0x9]` right after the mod-by-0x1e (0..29).
constexpr std::uint64_t RvaRollShiftAdd = 0xF9217;
static const std::uint8_t ExpectedRollShiftAdd[] {
	0x41, 0x8D, 0x40, 0x09, // lea eax,[r8+0x9]
};
constexpr std::uint8_t RollShiftAddImmediateOld = 0x09;
constexpr std::uint8_t RollShiftAddImmediateNew = 0x08;

// Create-time clamp: `cmp ebx,0x1e` followed by `cmovge ebx,r14d` (r14d=2).
constexpr std::uint64_t RvaClampShiftIndex = 0x99445;
static const std::uint8_t ExpectedClampShiftIndex[] {
	0x83, 0xFB, 0x1E, // cmp ebx,0x1e
};
constexpr std::uint8_t ClampShiftIndexImmediateOld = 0x1E;
constexpr std::uint8_t ClampShiftIndexImmediateNew = 0x26;

// Draw-time guard (idx outside 8..37 -> out-of-window fallback); NOT patched.
// RVA 0x10682BE: 41 8d 40 f8 (lea eax,[r8-0x8]); 83 f8 1d (cmp eax,0x1d);
// 0f 87 ... (ja -> out-of-window handler 0x10686de; fallback continues at
// 0x106ade3, no halt in this dump).

// ---------------------------------------------------------------------------
// HD fill anchors. The renderer context pointer lives in a global read by the
// ctx getter 0xE21140 (the getter's rip-relative displacements pin both the
// TLS slot 0x35B44C8 and the global 0x34F6480 for this build). The
// randtransforms.json load thunk 0xF2D510 pins the table offset 0xC3F8 and
// the 30-row count for this build. Rows are 96 bytes = 6 vec4s:
// colorAdjustment, hueAdjustment0/1, satAdjustment0/1, colorTint.
// ---------------------------------------------------------------------------

constexpr std::uint64_t RvaRendererCtxGlobal = 0x34F6480;
constexpr std::uint64_t RvaCtxGetter = 0xE21140;
static const std::uint8_t ExpectedCtxGetter[] {
	0x48, 0x83, 0xEC, 0x28,                         // sub rsp,0x28
	0x65, 0x48, 0x8B, 0x04, 0x25, 0x58, 0x00, 0x00, 0x00, // mov rax,gs:[0x58]
	0x8B, 0x0D, 0x75, 0x33, 0x79, 0x02,             // mov ecx,[rip+0x2793375] (0x35B44C8)
	0xBA, 0x6C, 0x12, 0x00, 0x00,                   // mov edx,0x126c
	0x48, 0x8B, 0x0C, 0xC8,                         // mov rcx,[rax+rcx*8]
	0x8B, 0x04, 0x0A,                               // mov eax,[rdx+rcx]
	0x39, 0x05, 0x23, 0x53, 0x6D, 0x02,             // cmp [rip+0x26d5323],eax (0x34F6488)
	0x7F, 0x4C,                                     // jg 0xE211B3 (assert path)
	0x48, 0x8B, 0x05, 0x12, 0x53, 0x6D, 0x02,       // mov rax,[rip+0x26d5312] (0x34F6480)
	0x48, 0x85, 0xC0,                               // test rax,rax
	0x75, 0x1A,                                     // jne 0xE2118D
	0x48, 0x8D, 0x4C, 0x24, 0x30,                   // lea rcx,[rsp+0x30]
	0x88, 0x44, 0x24, 0x30,                         // mov [rsp+0x30],al
	0xE8, 0xAF, 0x89, 0xFE, 0xFF,                   // call 0xE09B30 (init)
	0x84, 0xC0,                                     // test al,al
	0x74, 0x01,                                     // je 0xE21186
	0xCC,                                           // int3
	0x48, 0x8B,                                     // (start of the reload mov)
};
constexpr std::uint64_t RvaRandLoadThunk = 0xF2D510;
static const std::uint8_t ExpectedRandLoadThunk[] {
	0x48, 0x8D, 0x91, 0xF8, 0xC3, 0x00, 0x00,       // lea rdx,[rcx+0xc3f8]
	0x41, 0xB8, 0x1E, 0x00, 0x00, 0x00,             // mov r8d,0x1e (30 rows)
};

constexpr std::uint32_t HdRandTableCtxOffset = 0xC3F8;
constexpr int HdRowFloats = 24;                      // 96 bytes
constexpr int HdFillFirstRow = 22;                   // shift index 30
constexpr int HdFillRows = 8;                        // shift indices 30..37

// ---------------------------------------------------------------------------
// The 8 fill rows (shift indices 30..37). The shipped randtransforms.json
// ships these as identity; the classic RandTransforms.dat (30 x 256-byte
// palette remaps) has them fully loaded. The 30 classic tints form one
// continuous hue cycle (mean-delta hue descends 251 -> 14 deg, wraps at rows
// 22-23 -> 254), and the 22 shipped HD rows track it as hue ~ 238 deg -
// classic_hue (+/-20 deg, hand-amplified by the artists). Extrapolated hues
// for rows 22..29: 235, 243, 251, 260, 270, 291, 336, 344 deg. Encoded in the
// shipped house style: colorTint.xyz = multiplicative channel scales (HSV of
// the target hue at sat=1/val=1, normalized to the dominant channel, blended
// toward [1,1,1] by the row's strength), colorTint.w = 1 (full tint),
// colorAdjustment = 0 (no offset; w = 1 per house style), hue/sat = 0.
// Effects are approximations by design (the original R168 plan's stance:
// "worst case is cosmetic"); tune per row via palette37.toml.
// ---------------------------------------------------------------------------

struct ColorTransformRow {
	float v[24]; // ca(4) hue0(4) hue1(4) sat0(4) sat1(4) tint(4)
};

// Hue 235, strength 1.00 (continues row 21's blue; classic step is small).
static const ColorTransformRow kFillRow30 {{
	0, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0.00f, 0.08f, 1.00f, 1.00f,
}};
// Hue 243, strength 1.00 (blue-violet).
static const ColorTransformRow kFillRow31 {{
	0, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0.05f, 0.00f, 1.00f, 1.00f,
}};
// Hue 251, strength 1.00 (violet-blue).
static const ColorTransformRow kFillRow32 {{
	0, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0.18f, 0.00f, 1.00f, 1.00f,
}};
// Hue 260, strength 1.00 (violet).
static const ColorTransformRow kFillRow33 {{
	0, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0.33f, 0.00f, 1.00f, 1.00f,
}};
// Hue 270, strength 0.90 (blue-violet, softer).
static const ColorTransformRow kFillRow34 {{
	0, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0.55f, 0.10f, 1.00f, 1.00f,
}};
// Hue 291, strength 0.80 (purple).
static const ColorTransformRow kFillRow35 {{
	0, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0.88f, 0.20f, 1.00f, 1.00f,
}};
// Hue 336, strength 0.55 (subtle rose).
static const ColorTransformRow kFillRow36 {{
	0, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  1.00f, 0.45f, 0.67f, 1.00f,
}};
// Hue 344, strength 0.70 (soft magenta-red; wraps the cycle).
static const ColorTransformRow kFillRow37 {{
	0, 0, 0, 1,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,  1.00f, 0.30f, 0.59f, 1.00f,
}};

static const ColorTransformRow* const kFillRows[HdFillRows] {
	&kFillRow30, &kFillRow31, &kFillRow32, &kFillRow33,
	&kFillRow34, &kFillRow35, &kFillRow36, &kFillRow37,
};

// The vanilla identity row (what the ctor and the shipped JSON put in rows
// 22..29): colorAdjustment = (0,0,0,1), every other float 0. Row 22 is used
// as the sentinel: while it reads identity, the block is vanilla and needs
// the fill; a modded randtransforms.json with real rows never matches.
static const float kIdentityRow[HdRowFloats] {
	0.0f, 0.0f, 0.0f, 1.0f, // colorAdjustment = (0,0,0,1)
	0, 0, 0, 0,             // hueAdjustment0
	0, 0, 0, 0,             // hueAdjustment1
	0, 0, 0, 0,             // satAdjustment0
	0, 0, 0, 0,             // satAdjustment1
	0, 0, 0, 0,             // colorTint
};

// ---------------------------------------------------------------------------
// Config ([palette37] in palette37.toml / the embedded default).
// ---------------------------------------------------------------------------

static std::atomic<bool> g_enabled { true };
static std::atomic<bool> g_hdFill { true };
static std::atomic<bool> g_patchesApplied { false };
static std::atomic<bool> g_hdCtxSeen { false };
static std::atomic<unsigned> g_hdFillWrites { 0 };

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
			if (ve - vb == 5 && std::memcmp(vb, "false", 5) == 0) g_enabled.store(false, std::memory_order_relaxed);
			else if (ve - vb == 4 && std::memcmp(vb, "true", 4) == 0) g_enabled.store(true, std::memory_order_relaxed);
		} else if (ke - kb == 7 && std::memcmp(kb, "hd_fill", 7) == 0) {
			if (ve - vb == 5 && std::memcmp(vb, "false", 5) == 0) g_hdFill.store(false, std::memory_order_relaxed);
			else if (ve - vb == 4 && std::memcmp(vb, "true", 4) == 0) g_hdFill.store(true, std::memory_order_relaxed);
		}
	}
}

// ---------------------------------------------------------------------------
// HD fill. A poll thread (1 s) watches the renderer context global; whenever
// the vanilla identity sentinel (row 22) is present -- first load and after
// every renderer reinit -- rows 22..29 are overwritten with the fitted rows.
// A modded randtransforms.json with real rows never matches the sentinel and
// is left alone. Writes are plain 96-byte row copies into heap data; a torn
// row can show for at most one frame at fill time.
// ---------------------------------------------------------------------------

static std::uintptr_t g_imageBase = 0; // D2R.exe base, set at load

static void TryFillRowsOnce() noexcept {
	if (g_imageBase == 0) return;
	const std::uintptr_t ctx = *reinterpret_cast<std::uintptr_t volatile*>(g_imageBase + RvaRendererCtxGlobal);
	if (ctx == 0) return;
	g_hdCtxSeen.store(true, std::memory_order_relaxed);
	float* rows = reinterpret_cast<float*>(ctx + HdRandTableCtxOffset);
	float* sentinel = rows + static_cast<std::size_t>(HdFillFirstRow) * HdRowFloats;
	if (std::memcmp(sentinel, kIdentityRow, sizeof(kIdentityRow)) != 0) {
		return; // already filled (by us) or mod data; nothing to do
	}
	static_assert(sizeof(kIdentityRow) == HdRowFloats * sizeof(float), "identity row size");
	for (int r = 0; r < HdFillRows; ++r) {
		std::uint8_t* dst = reinterpret_cast<std::uint8_t*>(rows) + static_cast<std::size_t>(HdFillFirstRow + r) * (HdRowFloats * sizeof(float));
		std::memcpy(dst, kFillRows[r]->v, sizeof(kFillRows[r]->v));
	}
	g_hdFillWrites.fetch_add(1, std::memory_order_relaxed);
}

static std::atomic<bool> g_fillStop { false };
static HANDLE g_fillThread = nullptr;

static auto WINAPI FillThreadProc(void*) -> DWORD {
	while (!g_fillStop.load(std::memory_order_relaxed)) {
		if (g_hdFill.load(std::memory_order_relaxed)) {
			TryFillRowsOnce();
		}
		Sleep(1000);
	}
	return 0;
}

static void StartFillThread() noexcept {
	g_fillStop.store(false, std::memory_order_relaxed);
	g_fillThread = CreateThread(nullptr, 0, FillThreadProc, nullptr, 0, nullptr);
}

static void StopFillThread() noexcept {
	if (g_fillThread == nullptr) return;
	g_fillStop.store(true, std::memory_order_relaxed);
	if (WaitForSingleObject(g_fillThread, 2000) == WAIT_TIMEOUT) {
		TerminateThread(g_fillThread, 0); // a mid-memcpy kill can only leave one torn row
	}
	CloseHandle(g_fillThread);
	g_fillThread = nullptr;
}

// ---------------------------------------------------------------------------
// Plugin entry points.
// ---------------------------------------------------------------------------

static constexpr D2RL::PluginInfo Palette37Info {
	.infoSize = D2RL::PluginInfoSize,
	.abiVersion = D2RL_PLUGIN_ABI_VERSION,
	.id = "palette37",
	.name = "Palette 37",
	.version = "0.2.0",
	.author = "VTSTech",
	.description = "Ports the D2VP-QoL R168 30-vs-37 palette fix to D2R 1.4.1 and fills the 8 dead HD tints (30..37).",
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
	std::snprintf(message, sizeof(message),
		"palette37: patches=%s; hd_fill=%s (ctx seen=%s, fills=%u)",
		g_patchesApplied.load(std::memory_order_relaxed) ? "applied" : (g_enabled.load(std::memory_order_relaxed) ? "NOT applied" : "off"),
		g_hdFill.load(std::memory_order_relaxed) ? "on" : "off",
		g_hdCtxSeen.load(std::memory_order_relaxed) ? "yes" : "no",
		g_hdFillWrites.load(std::memory_order_relaxed));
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

// Verify the HD anchors (ctx getter code bytes pin the global 0x34F6480; the
// load thunk pins the table offset 0xC3F8 and the 30-row count).
static auto VerifyHdAnchors(const D2RL::PluginContext* context) noexcept -> bool {
	const HMODULE game = GetModuleHandleA(nullptr);
	if (game == nullptr) {
		context->LogError("palette37: could not get the D2R.exe module; hd_fill disabled");
		return false;
	}
	g_imageBase = reinterpret_cast<std::uintptr_t>(game);
	if (std::memcmp(reinterpret_cast<const void*>(g_imageBase + RvaCtxGetter), ExpectedCtxGetter, sizeof(ExpectedCtxGetter)) != 0
		|| std::memcmp(reinterpret_cast<const void*>(g_imageBase + RvaRandLoadThunk), ExpectedRandLoadThunk, sizeof(ExpectedRandLoadThunk)) != 0) {
		char message[160] {};
		std::snprintf(message, sizeof(message), "palette37: the HD palette anchors do not match this D2R build (image 0x%08llx); hd_fill disabled",
			static_cast<unsigned long long>(g_imageBase));
		context->LogError(message);
		g_imageBase = 0;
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
	if (!g_enabled.load(std::memory_order_relaxed)) {
		context->LogInfo("palette37: enabled = false in palette37.toml; the game is unchanged");
		if (!context->RegisterConsoleCommand("palette37", Palette37Command, "Palette 37 status.")) {
			context->LogError("palette37: the status console command was refused");
		}
		return true;
	}

	// The two creation-time immediates cover both draw paths (classic and HD).
	g_patchesApplied.store(ApplyPalette37Patches(context), std::memory_order_relaxed);
	if (!g_patchesApplied.load(std::memory_order_relaxed)) {
		// Patches are optional extras; the plugin still loads for hd_fill.
	}

	// HD fill: writes the 8 missing rows (idx 30..37) into the renderer's
	// randtransforms table so the new tints render in HD mode too.
	if (g_hdFill.load(std::memory_order_relaxed)) {
		if (VerifyHdAnchors(context)) {
			StartFillThread();
		}
	} else {
		context->LogInfo("palette37: hd_fill = false; the HD tint rows are left as shipped");
	}

	if (!context->RegisterConsoleCommand("palette37", Palette37Command, "Palette 37 status.")) {
		context->LogError("palette37: the status console command was refused");
	}
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	StopFillThread();
	g_patchesApplied.store(false, std::memory_order_relaxed);
}
