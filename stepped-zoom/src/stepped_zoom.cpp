// stepped-zoom: a D2RLoader plugin that turns the camera zoom key (vanilla F) into a
// stepped zoom: 100% -> step (125% with the defaults) -> zoom_in (225%) -> 100%.
//
// How the game's zoom works (D2R 1.4.1, image base 0x140000000, RVA == file offset):
//   - The applied camera zoom lives in the camera object at +0x13c and is written by
//     D2R.exe RVA 0xED6FE0 (movss [rcx+0x13c], xmm1; mov byte [rcx+0x170], 1; ret),
//     which also marks the projection dirty.
//   - Every frame the camera update converts a plain zoom multiplier into that
//     parameter with RVA 0xED6220: param = 2*atan(24/(2*400*zoom))*k1/k2. The vanilla
//     zoom states are exactly 1.0 (normal) and 2.25 (zoomed in, the engine's clamp).
//   - This plugin hooks 0xED6FE0 once. The shared function also serves the menu
//     cameras (character select and friends), so the hook overrides only the one
//     gameplay per-frame call site — matched by its return address and by being
//     between D2RLoader's GameJoined and GameLeft events. Everywhere else the
//     hook only forwards, and the game behaves exactly as vanilla.
//
// The zoom action is registered as a bindable Controls-menu action defaulting to F.
// Returning Handled keeps D2RLoader from also dispatching the vanilla zoom binding
// on the same key, so F drives only the stepped zoom.

#include <D2RLPlugin/api.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <windows.h>

// ---------------------------------------------------------------------------
// Game image facts for D2R 1.4.1.
// ---------------------------------------------------------------------------

// ApplyCameraZoomParam: sets camera->zoomParam (+0x13c) and the dirty flag (+0x170).
constexpr std::uint64_t RvaApplyZoomParam = 0xED6FE0;
static const std::uint8_t ExpectedApplyZoomParam[] {
	0xF3, 0x0F, 0x11, 0x89, 0x3C, 0x01, 0x00, 0x00, // movss dword [rcx+0x13c], xmm1
	0xC6, 0x81, 0x70, 0x01, 0x00, 0x00, 0x01,       // mov byte [rcx+0x170], 1
	0xC3,                                           // ret
};

// The one call site of ApplyCameraZoomParam that runs per frame in gameplay
// (camera update RVA 0x7BD350): call 0xED6FE0 at 0x7BD48C. Only this call is
// overridden: the same function also serves menu cameras (character select and
// friends), whose projection values must pass through untouched.
constexpr std::uint64_t RvaPerFrameCallSite = 0x7BD48C;
constexpr std::uint64_t RvaPerFrameRetAddr  = RvaPerFrameCallSite + 5;
static const std::uint8_t ExpectedPerFrameCall[] {
	0xE8, 0x4F, 0x9B, 0x71, 0x00,                   // call 0xED6FE0
};

// ZoomToParam: 2*atan(24/(2*value))*k1/k2; the game calls it with 400.0f*zoom.
constexpr std::uint64_t RvaZoomToParam = 0xED6220;
static const std::uint8_t ExpectedZoomToParam[] {
	0x48, 0x83, 0xEC, 0x28,       // sub rsp, 0x28
	0x0F, 0x28, 0xC8,             // movaps xmm1, xmm0
	0xF3, 0x0F, 0x10, 0x05,       // movss xmm0, [rip+...] (24.0f)
};

using ApplyZoomParamFn = void(__fastcall*)(void* camera, float value) noexcept;
using ZoomToParamFn    = float(__fastcall*)(float value) noexcept;

// ---------------------------------------------------------------------------
// Zoom state. The action callback (UI thread) writes the control fields; the
// hook (game/render threads) reads them and advances the easing. All fields are
// atomic so torn reads are impossible; who wins a race only decides which frame
// shows the new value.
// ---------------------------------------------------------------------------

struct ZoomState {
	std::atomic<bool>     owned;        // the hook feeds its own zoom while true
	std::atomic<bool>     transitioning;
	std::atomic<float>    current;      // resting zoom multiplier
	std::atomic<float>    fromZoom;     // transition start
	std::atomic<float>    targetZoom;
	std::atomic<long long> startTick;   // QPC value when the transition began
};

static ZoomState g_zoom {
	.owned         = false,
	.transitioning = false,
	.current       = 1.0f,
	.fromZoom      = 1.0f,
	.targetZoom    = 1.0f,
	.startTick     = 0,
};

static ApplyZoomParamFn g_originalApply = nullptr; // trampoline into the hooked prologue
static ZoomToParamFn    g_zoomToParam  = nullptr; // D2R.exe 0xED6220
static const void*      g_perFrameRet  = nullptr; // D2R.exe base + RvaPerFrameRetAddr
static double           g_qpcFrequency = 0.0;

static std::atomic<bool> g_inGame { false }; // between D2RLoader GameJoined and GameLeft

// Config (stepped-zoom.toml).
static bool   g_enabled  = true;
static float  g_step     = 1.25f;  // the intermediate zoom level (1.25 = 125%)
static float  g_zoomIn   = 2.25f;  // the zoomed-in level (vanilla 225%)
static float  g_duration = 0.5f;   // transition seconds (the game's own zoom animation)

static long long NowTick() noexcept {
	LARGE_INTEGER now {};
	QueryPerformanceCounter(&now);
	return now.QuadPart;
}

// The game's own zoom easing (D2R.exe 0xED71F0): 4t^3 on the first half, then
// 1 + 0.5*(2t-2)^3. Same curve the vanilla zoom uses over its 0.5 s.
static auto GameEase(float t) noexcept -> float {
	if (t < 0.5f) {
		const float x = 4.0f * t;
		return t * (x * t);
	}
	const float u = 2.0f * t - 2.0f;
	const float v = 0.5f * u;
	return 1.0f + v * u * u;
}

static auto CurrentTickSeconds() noexcept -> double {
	const long long now = NowTick();
	return static_cast<double>(now - g_zoom.startTick.load(std::memory_order_relaxed)) / g_qpcFrequency;
}

static void __fastcall HookApplyZoomParam(void* camera, float value) noexcept {
	// Only the gameplay per-frame call site is overridden. The same function
	// serves the menu cameras (character select and friends) and camera setup;
	// their values pass through untouched.
	if (g_originalApply == nullptr
		|| !g_zoom.owned.load(std::memory_order_relaxed)
		|| !g_inGame.load(std::memory_order_relaxed)
		|| __builtin_return_address(0) != g_perFrameRet) {
		g_originalApply(camera, value);
		return;
	}

	float zoom = g_zoom.current.load(std::memory_order_relaxed);
	if (g_zoom.transitioning.load(std::memory_order_relaxed)) {
		const float from   = g_zoom.fromZoom.load(std::memory_order_relaxed);
		const float target = g_zoom.targetZoom.load(std::memory_order_relaxed);
		const double t     = CurrentTickSeconds() / static_cast<double>(g_duration);
		if (t >= 1.0) {
			zoom = target;
			g_zoom.transitioning.store(false, std::memory_order_relaxed);
			g_zoom.current.store(target, std::memory_order_relaxed);
		} else {
			zoom = from + (target - from) * GameEase(static_cast<float>(t));
		}
	}

	g_originalApply(camera, g_zoomToParam(400.0f * zoom));
}

// ---------------------------------------------------------------------------
// Config. The embedded default lives in stepped-zoom.toml; the loader copies it
// to d2rloader/config/stepped-zoom.toml on first run and never overwrites edits.
// ---------------------------------------------------------------------------

static void Trim(const char*& begin, const char*& end) noexcept {
	while (begin < end && (*begin == ' ' || *begin == '\t')) {
		++begin;
	}
	while (end > begin && (end[-1] == ' ' || end[-1] == '\t')) {
		--end;
	}
}

static auto ParseFloat(const char* begin, const char* end, float& out) noexcept -> bool {
	Trim(begin, end);
	if (begin >= end) {
		return false;
	}
	char buffer[32] {};
	const std::size_t length = static_cast<std::size_t>(end - begin);
	if (length >= sizeof(buffer)) {
		return false;
	}
	std::memcpy(buffer, begin, length);
	char* parsedEnd = nullptr;
	const float value = std::strtof(buffer, &parsedEnd);
	if (parsedEnd == buffer) {
		return false;
	}
	out = value;
	return true;
}

static void ParseConfig(const char* text) noexcept {
	const char* section = std::strstr(text, "[stepped-zoom]");
	if (section == nullptr) {
		return;
	}
	const char* line = section;
	while ((line = std::strchr(line, '\n')) != nullptr) {
		++line;
		if (*line == '[') {
			break; // next section: stop
		}
		const char* lineEnd = std::strchr(line, '\n');
		if (lineEnd == nullptr) {
			lineEnd = line + std::strlen(line);
		}
		const char* equals = static_cast<const char*>(std::memchr(line, '=', static_cast<std::size_t>(lineEnd - line)));
		if (equals == nullptr) {
			continue;
		}
		const char* keyBegin = line;
		const char* keyEnd   = equals;
		Trim(keyBegin, keyEnd);
		const char* valueBegin = equals + 1;
		const char* valueEnd   = lineEnd;
		Trim(valueBegin, valueEnd);
		const std::size_t keyLength = static_cast<std::size_t>(keyEnd - keyBegin);
		float parsed = 0.0f;
		if (keyLength == 7 && std::memcmp(keyBegin, "enabled", 7) == 0) {
			if (keyEnd - keyBegin == 7 && valueEnd - valueBegin == 5 && std::memcmp(valueBegin, "false", 5) == 0) {
				g_enabled = false;
			} else if (valueEnd - valueBegin == 4 && std::memcmp(valueBegin, "true", 4) == 0) {
				g_enabled = true;
			}
		} else if (keyLength == 7 && std::memcmp(keyBegin, "zoom_in", 7) == 0 && ParseFloat(valueBegin, valueEnd, parsed)) {
			if (parsed >= 1.0f && parsed <= 4.0f) {
				g_zoomIn = parsed;
			}
		} else if (keyLength == 4 && std::memcmp(keyBegin, "step", 4) == 0 && ParseFloat(valueBegin, valueEnd, parsed)) {
			if (parsed >= 1.0f && parsed <= 4.0f) {
				g_step = parsed;
			}
		} else if (keyLength == 8 && std::memcmp(keyBegin, "duration", 8) == 0 && ParseFloat(valueBegin, valueEnd, parsed)) {
			if (parsed > 0.05f && parsed <= 2.0f) {
				g_duration = parsed;
			}
		}
	}
}

// ---------------------------------------------------------------------------
// Actions and listeners.
// ---------------------------------------------------------------------------

// The stepped cycle: 1.0 -> step (the intermediate level) -> zoom_in -> 1.0.
// With the defaults: 100% -> 125% -> 225% -> 100%. A step that is not strictly
// between 100% and the zoomed-in level is skipped, so the cycle stays 100% ->
// zoom_in -> 100%.
static auto NextStep(float base) noexcept -> float {
	constexpr float epsilon = 0.0001f;
	if (base >= g_zoomIn - epsilon) {
		return 1.0f; // at the zoomed-in level: back to 100%
	}
	if (base <= 1.0f + epsilon) {
		if (g_step <= 1.0f + epsilon || g_step >= g_zoomIn - epsilon) {
			return g_zoomIn; // no distinct intermediate: straight to the zoomed-in level
		}
		return g_step;
	}
	return g_zoomIn; // at the intermediate step: full zoom-in
}

// Pressing again mid-transition re-targets from the value the player last chose,
// so quick presses walk the steps in order without waiting for the animation.
static void AdvanceStep() noexcept {
	float base = g_zoom.current.load(std::memory_order_relaxed);
	if (g_zoom.transitioning.load(std::memory_order_relaxed)) {
		base = g_zoom.targetZoom.load(std::memory_order_relaxed);
	}

	const float next = NextStep(base);

	g_zoom.fromZoom.store(base, std::memory_order_relaxed);
	g_zoom.targetZoom.store(next, std::memory_order_relaxed);
	g_zoom.startTick.store(NowTick(), std::memory_order_relaxed);
	g_zoom.transitioning.store(true, std::memory_order_relaxed);
}

static auto __cdecl OnZoomAction(const D2RL::PluginContext* context, const D2RL::Input::ActionEvent* event, void*) noexcept -> D2RL::Input::ActionResult {
	if (context == nullptr || !D2RL::Input::HasActionEventField(event, D2RL::Input::ActionEventRequiredSize)) {
		return D2RL::Input::ActionResult::Ignored;
	}
	if (event->kind != D2RL::Input::ActionEventKind::Pressed || !g_zoom.owned.load(std::memory_order_relaxed)) {
		return D2RL::Input::ActionResult::Handled;
	}

	AdvanceStep();

	char message[128] {};
	const float target = g_zoom.targetZoom.load(std::memory_order_relaxed);
	std::snprintf(message, sizeof(message), "stepped zoom: %.1f%%", target * 100.0f);
	context->WriteConsoleMessage(message);
	return D2RL::Input::ActionResult::Handled;
}

// A fresh game session starts at 100%, like vanilla. GameLeft stops the hook
// from touching menu cameras (character select and friends).
static void __cdecl OnGameplayEvent(const D2RL::PluginContext* context, const D2RL::Lifecycle::GameplayEvent* event, void*) noexcept {
	(void)context;
	if (event == nullptr) {
		return;
	}
	if (event->kind == D2RL::Lifecycle::GameplayEventKind::GameLeft) {
		g_inGame.store(false, std::memory_order_relaxed);
		return;
	}
	if (event->kind != D2RL::Lifecycle::GameplayEventKind::GameJoined) {
		return;
	}
	g_inGame.store(true, std::memory_order_relaxed);
	g_zoom.transitioning.store(false, std::memory_order_relaxed);
	g_zoom.fromZoom.store(1.0f, std::memory_order_relaxed);
	g_zoom.targetZoom.store(1.0f, std::memory_order_relaxed);
	g_zoom.current.store(1.0f, std::memory_order_relaxed);
}

static auto SteppedZoomCommand(D2R::Game::Client* client, const D2RL::ConsoleCommandContext* command, void*) noexcept -> D2RL::ConsoleCommandResult {
	(void)client;
	if (command == nullptr || command->plugin == nullptr) {
		return D2RL::ConsoleCommandResult::Failed;
	}

	const float current = g_zoom.current.load(std::memory_order_relaxed);
	const float next = NextStep(current);
	char message[192] {};
	std::snprintf(message, sizeof(message), "stepped zoom %s: now %.1f%%, next press %.1f%% (step %.2f, zoom-in %.1f%%, %.2f s)",
		g_zoom.owned.load(std::memory_order_relaxed) ? "active" : "inactive",
		current * 100.0f, next * 100.0f, g_step, g_zoomIn * 100.0f, g_duration);
	command->plugin->WriteConsoleMessage(message);
	return D2RL::ConsoleCommandResult::Handled;
}

// ---------------------------------------------------------------------------
// Plugin entry points.
// ---------------------------------------------------------------------------

static constexpr D2RL::PluginInfo SteppedZoomInfo {
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = "stepped-zoom",
	.name        = "Stepped Zoom",
	.version     = "0.1.1",
	.author      = "VTSTech",
	.description  = "Camera zoom key cycles 100% -> 125% -> 225% -> 100%. Change the 125% level via step = in stepped-zoom.toml.",
	.flags       = D2RL::PluginFlags::Client | D2RL::PluginFlags::NativeHooks,
};

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &SteppedZoomInfo;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (context == nullptr) {
		return false;
	}

	LARGE_INTEGER frequency {};
	QueryPerformanceFrequency(&frequency);
	g_qpcFrequency = static_cast<double>(frequency.QuadPart);
	if (g_qpcFrequency <= 0.0) {
		g_qpcFrequency = 1.0;
	}

	// Config: the loader has already created d2rloader/config/stepped-zoom.toml
	// from the embedded default if it was missing.
	char config[2'048] {};
	std::uint32_t requiredSize = 0;
	if (context->ReadConfig(config, sizeof(config), &requiredSize)) {
		ParseConfig(config);
	}

	if (!g_enabled) {
		g_zoom.owned.store(false, std::memory_order_relaxed);
		context->LogInfo("stepped-zoom: enabled = false in stepped-zoom.toml; the game is unchanged");
		return true;
	}

	// Resolve D2R.exe and confirm the image is the one these addresses are for.
	const HMODULE game = GetModuleHandleA(nullptr);
	if (game == nullptr) {
		context->LogError("stepped-zoom: could not get the D2R.exe module; nothing hooked");
		return true;
	}
	const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(game);
	if (std::memcmp(reinterpret_cast<const void*>(base + RvaApplyZoomParam), ExpectedApplyZoomParam, sizeof(ExpectedApplyZoomParam)) != 0
		|| std::memcmp(reinterpret_cast<const void*>(base + RvaZoomToParam), ExpectedZoomToParam, sizeof(ExpectedZoomToParam)) != 0) {
		char message[160] {};
		std::snprintf(message, sizeof(message), "stepped-zoom: this D2R build does not match (image 0x%08llx); nothing hooked", static_cast<unsigned long long>(base));
		context->LogError(message);
		return true;
	}
	g_zoomToParam = reinterpret_cast<ZoomToParamFn>(base + RvaZoomToParam);
	g_perFrameRet = reinterpret_cast<const void*>(base + RvaPerFrameRetAddr);

	// Confirm the per-frame call site still calls ApplyCameraZoomParam.
	if (std::memcmp(reinterpret_cast<const void*>(base + RvaPerFrameCallSite), ExpectedPerFrameCall, sizeof(ExpectedPerFrameCall)) != 0) {
		g_perFrameRet = nullptr;
		context->LogError("stepped-zoom: the gameplay zoom call site does not match; the game is unchanged");
		return true;
	}

	// One hook at the zoom apply choke point; everything the game does to zoom
	// flows through it.
	if (!context->InstallInlineHook(RvaApplyZoomParam, ExpectedApplyZoomParam, sizeof(ExpectedApplyZoomParam), reinterpret_cast<void*>(&HookApplyZoomParam), reinterpret_cast<void**>(&g_originalApply))) {
		context->LogError("stepped-zoom: the zoom hook was refused; the game is unchanged");
		return true;
	}

	// Zoom action, defaulting to the vanilla camera zoom key. The hook stays
	// passive until this succeeds: without the key there is no way to step, and
	// the vanilla zoom keeps working.
	bool actionOk = false;
	const D2RL::InputService* input = nullptr;
	if (context->QueryService(&input) == D2RL::ServiceQueryResult::Success && D2RL::HasInputServiceField(input, D2RL::InputServiceRequiredSize)) {
		const D2RL::Input::ActionRegistration registration {
			.structSize       = D2RL::Input::ActionRegistrationSize,
			.logicalId        = "stepped-zoom",
			.displayName      = "Stepped Zoom",
			.category         = "VTSTech",
			.defaultPrimary   = { .key = D2RL::Input::Key::F, .modifier = D2RL::Input::Modifier::None },
			.defaultSecondary = { .key = D2RL::Input::Key::None, .modifier = D2RL::Input::Modifier::None },
			.callback         = OnZoomAction,
		};
		D2RL::Input::ActionHandle action = D2RL::Input::InvalidHandle;
		if (input->registerAction(context, &registration, &action) == D2RL::Input::Result::Success && action != D2RL::Input::InvalidHandle) {
			actionOk = true;
		} else {
			context->LogError("stepped-zoom: the zoom action was refused; the vanilla zoom key is unchanged");
		}
	} else {
		context->LogError("stepped-zoom: no input service; the vanilla zoom key is unchanged");
	}

	// Track game sessions: the hook only acts between GameJoined and GameLeft,
	// so menu cameras (character select and friends) keep their own projections.
	const D2RL::LifecycleService* lifecycle = nullptr;
	if (context->QueryService(&lifecycle) == D2RL::ServiceQueryResult::Success && lifecycle != nullptr) {
		bool listenersOk = true;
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
				context->LogError("stepped-zoom: a gameplay listener was refused; zoom may leak into menu screens");
				listenersOk = false;
			}
		}
		if (!listenersOk) {
			g_perFrameRet = nullptr; // no session tracking: stay passive
		}
	} else {
		context->LogError("stepped-zoom: no lifecycle service; the plugin stays passive");
		g_perFrameRet = nullptr;
	}

	// The hook only feeds its own zoom once the key that drives it is live.
	g_zoom.owned.store(actionOk, std::memory_order_relaxed);

	if (!context->RegisterConsoleCommand("steppedzoom", SteppedZoomCommand, "Stepped zoom status.")) {
		context->LogError("stepped-zoom: the status console command was refused");
	}

	if (actionOk && g_perFrameRet != nullptr) {
		const bool distinct = g_step > 1.0f + 0.0001f && g_step < g_zoomIn - 0.0001f;
		char message[160] {};
		if (distinct) {
			std::snprintf(message, sizeof(message), "stepped-zoom active: F cycles 100%% -> %.1f%% -> %.1f%% -> 100%%",
				g_step * 100.0f, g_zoomIn * 100.0f);
		} else {
			std::snprintf(message, sizeof(message), "stepped-zoom active: F toggles 100%% -> %.1f%% (step is not a distinct level)", g_zoomIn * 100.0f);
		}
		context->LogInfo(message);
	}
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	g_zoom.owned.store(false, std::memory_order_relaxed);
	g_zoom.transitioning.store(false, std::memory_order_relaxed);
	g_inGame.store(false, std::memory_order_relaxed);
}
