// better-sort: D2R 1.4.2 plugin replacing the native AutoSort layout for the
// inventory and stash item lists with a better one: grouped by base item
// type, then item level descending, then a stable tiebreak.
//
// The game's sort is the AutoSort pipeline (RE'd from the 1.4.2 image; facts
// from ref/ruffdood/research/d2r/known-rvas.json, entries INVENTORY_*):
//
//   INVENTORY_AutoSort          @ 0x160B00  (playerUnitId, inventoryPage)
//     resolves the local player, enumerates <= 256 items from exactly the
//     requested inventory page, calls the planner below, compares current
//     and target coordinates, applies the moves client-side, then sends the
//     authoritative packet (CLIENT_SendAutoSortPacket @ 0xECC70, opcode
//     0x4E, page, player GUID, itemCount-1, then per item a packed nibble
//     coordinate (y << 4) | x + uint32 guid; length 7 + 5*N).
//   INVENTORY_AutoSortPlanner   @ 0x15E790  (targetPositions,
//     currentPositions, itemGuids, itemCount, player, inventoryPage) -> bool
//     validates the complete source layout and fills targetPositions: one
//     uint32 per item, uint16 x at +0 and uint16 y at +2. Both position
//     arrays are indexed by the same order as itemGuids.
//   SERVER_AutoSortCallback     @ 0x4AE440  validates the packet server-side
//     (bounds, identity, count, dimensions, occupancy, conflicts), so the
//     sort is an all-or-nothing same-container transaction; a bad layout is
//     refused whole, never half-applied.
//
// The vanilla trigger is controller-only: the sole trigger call site in the
// image (0x2C7012) loads the player unit id and the page from UI context
// fields and calls the wrapper; the only prompt string is the controller
// "Hold to Sort". Keyboard mode has no route, and there is no stash sort.
//
// This plugin adds the trigger and replaces the layout:
//
//   - A D2RLoader action (InputService::registerAction), Panel-scoped to
//     "d2r:PlayerInventoryPanel", with configurable primary/secondary
//     keyboard+mouse bindings and a configurable controller binding
//     (better-sort.toml, then rebindable in Options -> Controls like any
//     plugin action). The press is consumed, so a game binding on the same
//     key does not double-fire.
//   - On press: Units service getLocalPlayer -> getUnitInfo gives the
//     native unit id; the plugin calls the wrapper (playerUnitId, page)
//     directly on the ui thread, exactly like the vanilla trigger does.
//     `sort_page` (default 0) carries the page until field-verified; the
//     server callback refuses a wrong-page layout whole, so a wrong guess
//     fails safe.
//   - One inline hook at the planner entry (0x15E790). The hook calls the
//     original planner first (vanilla layout), then overwrites the complete
//     target array with the better layout before returning. That write is
//     the seam: the caller consumes targetPositions only after the planner
//     returns, so a layout written there is exactly what AutoSort applies
//     and what the packet carries. The plugin never touches the packet or
//     the move path.
//
// Version safety: the RVAs are byte-identical between the 1.4.1 and 1.4.2
// image dumps. The hook validates the 36-byte prologue window below, unique
// in the image, and stays passive on any mismatch (vanilla behavior).
//
// Status: v0.2. The trigger works (bind + `better-sort sort`); the layout
// computation is still a pass-through, so a sort reorders exactly like
// vanilla. The sort core's open questions live in docs/PLAN.md section 5.

#include <D2RLPlugin/api.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>

// ---------------------------------------------------------------------------
// Game image facts (D2R 1.4.2). RVAs and expected bytes verified against the
// dump /home/vtstech/workspace/d2r/extract-1.4.2/D2R_game_1.4.2_image.bin
// (flat image, file offset == RVA, base 0x140000000). The same windows are
// byte-identical in the 1.4.1 dump.
// ---------------------------------------------------------------------------

// The planner prologue:
//   mov [rsp+20h],rbx ; push rbp ; push rsi ; push rdi
//   push r12 ; push r13 ; push r14 ; push r15
//   lea rbp,[rsp-240h] ; sub rsp,3A0h ; mov rax,[rip+...] (cut)
// 36 bytes: unique in the image (full-image scan, 1 occurrence); the first
// 31 bytes end on an instruction boundary, ample room for the trampoline.
constexpr std::uint64_t RvaAutoSortPlanner = 0x15E790;
static const std::uint8_t ExpectedAutoSortPlanner[] {
	0x48, 0x89, 0x5C, 0x24, 0x20,       // mov [rsp+20h],rbx
	0x55, 0x56, 0x57,                   // push rbp ; push rsi ; push rdi
	0x41, 0x54,                         // push r12
	0x41, 0x55,                         // push r13
	0x41, 0x56,                         // push r14
	0x41, 0x57,                         // push r15
	0x48, 0x8D, 0xAC, 0x24, 0x60, 0xFD, 0xFF, 0xFF, // lea rbp,[rsp-240h]
	0x48, 0x81, 0xEC, 0xA0, 0x03, 0x00, 0x00,       // sub rsp,3A0h
	0x48, 0x8B, 0x05, 0x12, 0xCB,       // mov rax,[rip+0xCB12..] (window cut)
};

// Validation-only windows: the AutoSort wrapper (also the function the
// plugin calls on a bind press) and the packet sender. Not hooked; pinned so
// a load against an unexpectedly different build logs which pipeline entry
// moved and refuses to wire the trigger.
constexpr std::uint64_t RvaAutoSortWrapper = 0x160B00;
static const std::uint8_t ExpectedAutoSortWrapper[] {
	0x40, 0x55, 0x56,                   // push rbp ; push rsi
	0x41, 0x54,                         // push r12
	0x41, 0x55,                         // push r13
	0x48, 0x8D, 0xAC, 0x24, 0x58, 0xEC, 0xFF, 0xFF, // lea rbp,[rsp-1400h...]
	0xB8, 0xA8, 0x14, 0x00, 0x00,       // mov eax,14A8h
	0xE8, 0xC7, 0x05, 0x17, 0x01,       // call (stack probe)
	0x48, 0x2B, 0xE0,                   // sub rsp,rax
	0x48, 0x8B, 0x05, 0xA5, 0xA7,       // mov rax,[rip+...] (window cut)
};
constexpr std::uint64_t RvaSendAutoSortPacket = 0xECC70;
static const std::uint8_t ExpectedSendAutoSortPacket[] {
	0x48, 0x81, 0xEC, 0x48, 0x05, 0x00, 0x00,       // sub rsp,548h
	0x48, 0x8B, 0x05, 0x4A, 0xE6, 0x8D, 0x02,       // mov rax,[rip+...] (security cookie)
	0x48, 0x33, 0xC4,                   // xor rax,rsp
	0x48, 0x89, 0x84, 0x24, 0x30, 0x05, // mov [rsp+530h],rax (window cut)
};

// The planner's native ABI (Windows x64): RCX target positions, RDX current
// positions, R8 item guids, R9 item count, then two stack slots read raw
// (formerly assumed to be player + page; field readings were inconsistent,
// so they are passed through bit-exact and reported uninterpreted).
using AutoSortPlannerFn = bool (*)(std::uint32_t* targetPositions,
	const std::uint32_t* currentPositions, const std::uint32_t* itemGuids,
	std::uint32_t itemCount, std::uintptr_t stackArg5, std::uintptr_t stackArg6) noexcept;

// The AutoSort wrapper's observed ABI: (playerUnitId, inventoryPage) -> void.
// The vanilla trigger call site 0x2C7012 proves it: mov rcx,[ctx+5C4h];
// movzx edx,byte [ctx+630h]; call this.
using AutoSortFn = void (*)(std::uint32_t playerUnitId, std::int32_t inventoryPage) noexcept;

// ---------------------------------------------------------------------------
// Config ([better-sort] in better-sort.toml / the embedded default).
// ---------------------------------------------------------------------------

static std::atomic<bool> g_enabled { true };
static std::atomic<bool> g_verbose { false };
static std::atomic<bool> g_hookInstalled { false };
static std::atomic<bool> g_actionRegistered { false };
// World scope is the default: the Panel scope ("d2r:PlayerInventoryPanel")
// delivered zero presses across two field tests, while World-scoped actions
// are field-proven (the auction-house F8). The sort itself is safe anywhere:
// the wrapper validates and the server refuses a bad layout whole.
static std::atomic<bool> g_worldScope { true };
static std::atomic<std::int32_t> g_sortPage { 0 };
// Set by 'better-sort page <n>': sort that page regardless of the open
// container (the probe path for mapping the stash page ids). 'page auto'
// clears it.
static std::atomic<bool> g_pageOverride { false };
static AutoSortPlannerFn g_originalPlanner = nullptr;
static AutoSortFn g_autoSort = nullptr;
static const D2RL::UnitService* g_units = nullptr;
static const D2RL::InventoryService* g_inventory = nullptr;
static const D2RL::PanelService* g_panels = nullptr;
static const D2RL::PluginContext* g_context = nullptr;

// The last trigger outcome, for the status command.
enum class TriggerState : std::uint32_t { Never = 0, Sorted = 1, NoGame = 2, NoPlayer = 3, NotWired = 4, StashUnmapped = 5 };
static std::atomic<TriggerState> g_lastTrigger { TriggerState::Never };

// Telemetry: the planner hook records every invocation (proof the trigger
// ran end to end, and the page it was asked about); the action callback
// records the last press (proof a binding reached the action). The hook and
// the console command both run on the ui thread.
static std::atomic<std::uint32_t> g_plannerCalls { 0 };
static std::atomic<std::int32_t> g_plannerLastPage { -1 };
static std::atomic<std::uint32_t> g_plannerLastCount { 0 };
static std::atomic<std::uint32_t> g_presses { 0 };
static std::atomic<std::uint32_t> g_lastPressKey { 0 };
static std::atomic<std::uint32_t> g_lastPressModifier { 0 };
static std::atomic<std::uint32_t> g_lastPressDevice { 0 };

// Layout capture: the planner hook copies the last layout it saw (guids,
// current and target positions) so `better-sort dump` can print the game's
// own ordering rule and position encoding without a debugger. The two raw
// stack slots (args 5 and 6 of the planner ABI) are stored uninterpreted:
// the 6th slot was assumed to be the page id, but field readings ranged
// from clean ids (0, 4) to pointer-like values (0x7F8BE0) — the dump now
// shows the raw truth.
inline constexpr std::uint32_t kMaxCapture = 256;
static std::atomic<std::uint32_t> g_captureCount { 0 };
static std::atomic<std::int32_t> g_capturePage { -1 };
static std::atomic<std::uint64_t> g_captureArg5 { 0 };
static std::atomic<std::uint64_t> g_captureArg6 { 0 };
static std::uint32_t g_captureGuids[kMaxCapture];
static std::uint32_t g_captureCurrent[kMaxCapture];
static std::uint32_t g_captureTarget[kMaxCapture];

static D2RL::Input::Binding g_bindPrimary { D2RL::Input::Key::None, D2RL::Input::Modifier::None };
static D2RL::Input::Binding g_bindSecondary { D2RL::Input::Key::None, D2RL::Input::Modifier::None };
static D2RL::Input::ControllerBinding g_bindController { D2RL::Input::ControllerButton::None, D2RL::Input::ControllerButton::None };

static void Trim(const char*& b, const char*& e) noexcept {
	while (b < e && (*b == ' ' || *b == '\t')) ++b;
	while (e > b && (e[-1] == ' ' || e[-1] == '\t')) --e;
}

// Case-insensitive ASCII compare.
static auto EqualsNoCase(const char* a, const char* b, std::size_t len) noexcept -> bool {
	for (std::size_t i = 0; i < len; ++i) {
		char ca = a[i], cb = b[i];
		if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
		if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
		if (ca != cb) return false;
	}
	return true;
}

// Parses a key name (or 0xNN virtual-key code) into a Key. The names cover
// the Key enum of SDK 0.6.0; a numeric code passes through for keys the
// enum does not name (the loader validates and can refuse the registration;
// the plugin then retries unbound).
static auto ParseKey(const char* b, const char* e) noexcept -> D2RL::Input::Key {
	using K = D2RL::Input::Key;
	const std::size_t len = static_cast<std::size_t>(e - b);
	if (len == 0 || EqualsNoCase(b, "none", len)) return K::None;
	if (len == 3 && EqualsNoCase(b, "0x", 2)) { // 0xNN numeric pass-through
		char hex[3] = { b[2], 0, 0 };
		return static_cast<K>(std::strtoul(hex, nullptr, 16));
	}
	if (len == 4 && EqualsNoCase(b, "0x", 2)) {
		char hex[3] = { b[2], b[3], 0 };
		return static_cast<K>(std::strtoul(hex, nullptr, 16));
	}
	auto single = [&](char c, D2RL::Input::Key k) -> bool {
		return len == 1 && (b[0] == c || b[0] == static_cast<char>(c - 'A' + 'a'));
	};
	auto word = [&](const char* w, D2RL::Input::Key k) -> bool {
		const std::size_t wl = std::strlen(w);
		return len == wl && EqualsNoCase(b, w, wl);
	};
	if (len == 1 && b[0] >= 'a' && b[0] <= 'z') return static_cast<K>(0x41 + (b[0] - 'a'));
	if (len == 1 && b[0] >= 'A' && b[0] <= 'Z') return static_cast<K>(0x41 + (b[0] - 'A'));
	if (len == 2 && b[0] >= '0' && b[0] <= '9' && b[1] >= '0' && b[1] <= '9') {
		// "00".."99": two digits would be ambiguous; treat as 0xNN decimal reject.
		return K::None;
	}
	if (len == 1 && b[0] >= '0' && b[0] <= '9') return static_cast<K>(0x30 + (b[0] - '0'));
	for (int f = 1; f <= 12; ++f) {
		char name[8] {};
		std::snprintf(name, sizeof(name), "f%d", f);
		if (word(name, static_cast<K>(0x70 + (f - 1)))) return static_cast<K>(0x70 + (f - 1));
	}
	struct Named { const char* name; D2RL::Input::Key key; };
	static constexpr Named kNames[] {
		{ "space", K::Space },         { "tab", K::Tab },
		{ "enter", K::Enter },         { "return", K::Enter },
		{ "backspace", K::Backspace }, { "delete", K::Delete },
		{ "del", K::Delete },          { "insert", K::Insert },
		{ "ins", K::Insert },          { "home", K::Home },
		{ "end", K::End },             { "pageup", K::PageUp },
		{ "pgup", K::PageUp },         { "pagedown", K::PageDown },
		{ "pgdn", K::PageDown },       { "pause", K::Pause },
		{ "capslock", K::CapsLock },   { "printscreen", K::PrintScreen },
		{ "scrolllock", K::ScrollLock }, { "semicolon", K::Semicolon },
		{ "equal", K::Equals },        { "comma", K::Comma },
		{ "minus", K::Minus },         { "period", K::Period },
		{ "dot", K::Period },          { "slash", K::Slash },
		{ "backquote", K::Backquote }, { "grave", K::Backquote },
		{ "lbracket", K::LeftBracket }, { "rbracket", K::RightBracket },
		{ "backslash", K::Backslash }, { "quote", K::Quote },
		{ "equals", K::Equals },
		{ "middle", K::MiddleMouse },  { "mouse3", K::MiddleMouse },
		{ "mouseback", K::MouseBack }, { "mouse4", K::MouseBack },
		{ "mouseforward", K::MouseForward }, { "mouse5", K::MouseForward },
		{ "wheelup", K::WheelUp },     { "wheeldown", K::WheelDown },
		{ "up", static_cast<K>(0x26) }, { "down", static_cast<K>(0x28) },
		{ "left", static_cast<K>(0x25) }, { "right", static_cast<K>(0x27) },
		{ "num0", K::Numpad0 }, { "num1", K::Numpad1 }, { "num2", K::Numpad2 },
		{ "num3", K::Numpad3 }, { "num4", K::Numpad4 }, { "num5", K::Numpad5 },
		{ "num6", K::Numpad6 }, { "num7", K::Numpad7 }, { "num8", K::Numpad8 },
		{ "num9", K::Numpad9 }, { "num*", K::Multiply }, { "num+", K::Add },
		{ "num-", K::Subtract }, { "num.", K::Decimal }, { "num/", K::Divide },
	};
	for (const Named& n : kNames) {
		if (word(n.name, n.key)) return n.key;
	}
	(void)single;
	return K::None;
}

static auto ParseModifier(const char* b, const char* e) noexcept -> D2RL::Input::Modifier {
	using M = D2RL::Input::Modifier;
	const std::size_t len = static_cast<std::size_t>(e - b);
	auto word = [&](const char* w) -> bool {
		const std::size_t wl = std::strlen(w);
		return len == wl && EqualsNoCase(b, w, wl);
	};
	if (len == 0 || word("none")) return M::None;
	if (word("shift")) return M::Shift;
	if (word("ctrl") || word("control")) return M::Control;
	if (word("alt")) return M::Alt;
	if (word("shift+ctrl") || word("ctrl+shift")) return M::ShiftControl;
	if (word("shift+alt") || word("alt+shift")) return M::ShiftAlt;
	if (word("ctrl+alt") || word("alt+ctrl")) return M::ControlAlt;
	if (word("shift+ctrl+alt") || word("ctrl+shift+alt") || word("shift+alt+ctrl")
		|| word("alt+shift+ctrl") || word("ctrl+alt+shift") || word("alt+ctrl+shift")) return M::ShiftControlAlt;
	return M::None;
}

// Parses a binding: a key name, or modifier words then a key ("R", "ctrl+R",
// "shift+ctrl+R"). The split is at the LAST '+' and only accepted when the
// remainder parses as a key and the lead parses as a modifier — so a key
// name that contains '+' itself ("num+") still works.
static auto ParseBinding(const char* value) noexcept -> D2RL::Input::Binding {
	D2RL::Input::Binding binding { D2RL::Input::Key::None, D2RL::Input::Modifier::None };
	if (*value == '\0') return binding;
	const char* last = std::strrchr(value, '+');
	if (last != nullptr && last[1] != '\0') {
		const D2RL::Input::Key key = ParseKey(last + 1, value + std::strlen(value));
		const D2RL::Input::Modifier modifier = ParseModifier(value, last);
		if (key != D2RL::Input::Key::None && modifier != D2RL::Input::Modifier::None) {
			binding.key = key;
			binding.modifier = modifier;
			return binding;
		}
	}
	binding.key = ParseKey(value, value + std::strlen(value));
	return binding;
}

// Parses "Y" or "HoldButton+Y" ("LB+Y": hold LB, press Y). Start (Menu) and
// Select (View) are reserved by the Controls menu and rejected here.
static auto ParseControllerBinding(const char* value) noexcept -> D2RL::Input::ControllerBinding {
	using B = D2RL::Input::ControllerButton;
	D2RL::Input::ControllerBinding binding { B::None, B::None };
	auto button = [](const char* b, const char* e) -> B {
		const std::size_t len = static_cast<std::size_t>(e - b);
		auto word = [&](const char* w) -> bool {
			const std::size_t wl = std::strlen(w);
			return len == wl && EqualsNoCase(b, w, wl);
		};
		if (word("a")) return B::A;
		if (word("b")) return B::B;
		if (word("x")) return B::X;
		if (word("y")) return B::Y;
		if (word("lb") || word("l1")) return B::LeftBumper;
		if (word("rb") || word("r1")) return B::RightBumper;
		if (word("lt") || word("l2")) return B::LeftTrigger;
		if (word("rt") || word("r2")) return B::RightTrigger;
		if (word("ls") || word("l3")) return B::LeftStick;
		if (word("rs") || word("r3")) return B::RightStick;
		if (word("up") || word("dpadup")) return B::DPadUp;
		if (word("down") || word("dpaddown")) return B::DPadDown;
		if (word("left") || word("dpadleft")) return B::DPadLeft;
		if (word("right") || word("dpadright")) return B::DPadRight;
		return B::None;
	};
	const char* plus = std::strchr(value, '+');
	if (plus != nullptr) {
		const B hold = button(value, plus);
		const B press = button(plus + 1, value + std::strlen(value));
		if (hold != B::None && press != B::None && hold != B::Start && hold != B::Select
			&& press != B::Start && press != B::Select) {
			return { press, hold };
		}
		return binding;
	}
	const B press = button(value, value + std::strlen(value));
	if (press != B::None && press != B::Start && press != B::Select) {
		return { press, B::None };
	}
	return binding;
}

static void ParseConfig(const char* text) noexcept {
	const char* section = std::strstr(text, "[better-sort]");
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
		const std::size_t keyLen = static_cast<std::size_t>(ke - kb);
		const std::size_t valueLen = static_cast<std::size_t>(ve - vb);
		if (keyLen == 0) continue;
		char value[96] {};
		const std::size_t copy = valueLen < sizeof(value) - 1 ? valueLen : sizeof(value) - 1;
		std::memcpy(value, vb, copy);
		auto word = [&](const char* w) -> bool {
			const std::size_t wl = std::strlen(w);
			return valueLen == wl && EqualsNoCase(vb, w, wl);
		};
		const bool isTrue = valueLen == 4 && std::memcmp(vb, "true", 4) == 0;
		const bool isFalse = valueLen == 5 && std::memcmp(vb, "false", 5) == 0;
		if (keyLen == 7 && std::memcmp(kb, "enabled", 7) == 0) {
			if (isFalse) g_enabled.store(false, std::memory_order_relaxed);
			else if (isTrue) g_enabled.store(true, std::memory_order_relaxed);
		} else if (keyLen == 7 && std::memcmp(kb, "verbose", 7) == 0) {
			if (isTrue) g_verbose.store(true, std::memory_order_relaxed);
			else if (isFalse) g_verbose.store(false, std::memory_order_relaxed);
		} else if (keyLen == 9 && std::memcmp(kb, "sort_page", 9) == 0) {
			g_sortPage.store(static_cast<std::int32_t>(std::strtol(value, nullptr, 10)), std::memory_order_relaxed);
		} else if (keyLen == 7 && std::memcmp(kb, "context", 7) == 0) {
			// panel: only while the inventory panel has focus (default).
			// world: anywhere in game — the field-test fallback in case the
			// stock panel focus does not reach the action.
			if (word("world")) g_worldScope.store(true, std::memory_order_relaxed);
			else if (word("panel")) g_worldScope.store(false, std::memory_order_relaxed);
		} else if (keyLen == 4 && std::memcmp(kb, "bind", 4) == 0) {
			g_bindPrimary = ParseBinding(value);
		} else if (keyLen == 13 && std::memcmp(kb, "bind_modifier", 13) == 0) {
			g_bindPrimary.modifier = ParseModifier(vb, ve);
		} else if (keyLen == 5 && std::memcmp(kb, "bind2", 5) == 0) {
			g_bindSecondary = ParseBinding(value);
		} else if (keyLen == 14 && std::memcmp(kb, "bind2_modifier", 14) == 0) {
			g_bindSecondary.modifier = ParseModifier(vb, ve);
		} else if (keyLen == 15 && std::memcmp(kb, "controller_bind", 15) == 0) {
			g_bindController = ParseControllerBinding(value);
		}
	}
}

// ---------------------------------------------------------------------------
// The trigger: resolve the local player and call the AutoSort wrapper, the
// same entry and thread the vanilla controller path uses. FIELD-PROVEN
// argument mapping (wrapper-hook capture, 2026-12-23): the wrapper selects
// the grid by (owner unit id, page) — (playerId, 0) = player inventory,
// (playerId, 4) = personal stash, (tabProxyId, 4) = a shared stash tab —
// and EACH shared stash tab has its own proxy unit id (charms 2, gems 3,
// ...), so the owner comes from the focused tab's items.
// ---------------------------------------------------------------------------

// The pre-sort fact stash: the trigger fills it right before calling the
// wrapper — OUTSIDE the game's sort flow, where enumerations return full
// ItemInfos. Inside the flow the copies come back base-empty (code and
// ilvl zero — field-proven 2026-12-23: the first sort-core attempt packed
// in vanilla order because every sort key collapsed), which is why the
// planner hook matches its guids against THIS stash instead of
// enumerating mid-sort.
struct SortItem {
	std::uint32_t runtimeId;
	std::uint32_t code;
	std::uint32_t ilvl;
	std::uint32_t width;
	std::uint32_t height;
	std::uint32_t curX;
	std::uint32_t curY;
	std::uint32_t containerKind;
	std::uint32_t sharedStashPage;
	std::uint32_t owner;
};
inline constexpr std::uint32_t kMaxSortItems = 512;
static SortItem g_sortItems[kMaxSortItems];
static std::uint32_t g_sortItemCount = 0;

static auto __cdecl SortProbeCallback(const D2RL::PluginContext*,
	const D2RL::Items::ItemInfo* item, void*) noexcept -> D2RL::Inventory::IterationAction {
	if (item == nullptr) return D2RL::Inventory::IterationAction::Stop;
	if (g_sortItemCount >= kMaxSortItems) return D2RL::Inventory::IterationAction::Stop;
	SortItem& s = g_sortItems[g_sortItemCount++];
	s.runtimeId = item->runtimeId;
	s.code = item->code;
	s.ilvl = item->itemLevel;
	s.width = item->width;
	s.height = item->height;
	s.curX = static_cast<std::uint32_t>(item->x);
	s.curY = static_cast<std::uint32_t>(item->y);
	s.containerKind = static_cast<std::uint32_t>(item->container);
	s.sharedStashPage = item->sharedStashPage;
	s.owner = item->owner;
	return D2RL::Inventory::IterationAction::Continue;
}

// One enumeration serving both needs: the sort facts for the planner hook
// and the focused shared tab's owner (proxy unit id) for the wrapper call.
static auto ProbeSortFacts(const D2RL::PluginContext* context,
	std::uint32_t sharedTab, std::uint32_t& outTabOwner) noexcept -> bool {
	outTabOwner = 0;
	if (g_inventory == nullptr || g_inventory->getLocalPlayer == nullptr
		|| g_inventory->forEachInventoryItem == nullptr) return false;
	D2RL::PlayerHandle player {};
	if (g_inventory->getLocalPlayer(context, &player) != D2RL::Inventory::Result::Success) return false;
	g_sortItemCount = 0;
	D2RL::Inventory::ItemFilter filter {};
	filter.structSize = D2RL::Inventory::ItemFilterSize;
	filter.containerMask = D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::Inventory)
		| D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::PersonalStash)
		| D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::SharedStash);
	if (g_inventory->forEachInventoryItem(context, player, &filter, &SortProbeCallback, nullptr)
		!= D2RL::Inventory::Result::Success) return false;
	for (std::uint32_t i = 0; i < g_sortItemCount; ++i) {
		if (g_sortItems[i].containerKind == 8 && g_sortItems[i].sharedStashPage == sharedTab
			&& g_sortItems[i].owner != 0) {
			outTabOwner = g_sortItems[i].owner;
			break;
		}
	}
	return true;
}

// The wrapper-hook observer: log the full focused-view fields at every
// observed call. FIELD MODEL (2026-12-23): each shared stash tab has its
// OWN proxy unit id (charms sorted via unitId 2, gems via unitId 3 — both
// with page byte 4), so the tab is selected by the OWNER id and the page
// byte is constant. ContainerView.tab read 1 on two different tabs (useless
// as a tab id); ContainerView.page matched the focused sstab on gems
// (sstab 1 -> page 1) and is the hypothesis under test for the trigger.
static auto LearnTabPage(std::uint32_t page) noexcept -> void {
	if (g_panels == nullptr || g_panels->getContainerView == nullptr || g_context == nullptr) return;
	D2RL::Panels::ContainerView view {};
	view.structSize = D2RL::Panels::ContainerViewSize;
	if (g_panels->getContainerView(g_context, &view) != D2RL::Panels::Result::Success) return;
	if (view.kind != D2RL::Panels::ContainerKind::SharedStash) return;
	char message[160] {};
	std::snprintf(message, sizeof(message),
		"better-sort: observed call (owner-page %u) while the view reports tab %u page %u",
		page, view.tab, view.page);
	g_context->LogInfo(message);
}

// The cursor-follow target: with a stash panel open and a stash view
// selected, sort that stash (shared tab -> the proxy unit id from its
// items; personal stash -> the player id); with anything else, sort the
// player inventory. Reports what it detected through `detected`.
static auto TriggerSort(const D2RL::PluginContext* context, char* detected,
	std::size_t detectedSize) noexcept -> TriggerState {
	if (!g_enabled.load(std::memory_order_relaxed)) return TriggerState::NotWired;
	if (g_autoSort == nullptr || g_units == nullptr || g_units->getLocalPlayer == nullptr
		|| g_units->getUnitInfo == nullptr) {
		return TriggerState::NotWired;
	}
	D2RL::UnitHandle unit {};
	if (g_units->getLocalPlayer(context, &unit) != D2RL::Units::Result::Success) {
		return TriggerState::NoGame;
	}
	D2RL::Units::UnitInfo info {};
	info.structSize = D2RL::Units::UnitInfoSize;
	if (g_units->getUnitInfo(context, unit, &info) != D2RL::Units::Result::Success) {
		return TriggerState::NoPlayer;
	}

	if (detected != nullptr && detectedSize > 0) detected[0] = '\0';
	std::int32_t page = g_sortPage.load(std::memory_order_relaxed);
	std::uint32_t sortUnitId = info.identity.id;
	if (!g_pageOverride.load(std::memory_order_relaxed) && g_panels != nullptr
		&& g_panels->getUiState != nullptr && g_panels->getContainerView != nullptr) {
		D2RL::Panels::UiState ui {};
		ui.structSize = D2RL::Panels::UiStateSize;
		if (g_panels->getUiState(context, &ui) == D2RL::Panels::Result::Success
			&& (ui.openStockPanels & (1ULL << static_cast<std::uint64_t>(D2RL::Panels::StockPanel::Stash))) != 0) {
			D2RL::Panels::ContainerView view {};
			view.structSize = D2RL::Panels::ContainerViewSize;
			if (g_panels->getContainerView(context, &view) == D2RL::Panels::Result::Success
				&& view.kind != D2RL::Panels::ContainerKind::None) {
				// A stash view is focused: sort that stash. FIELD MODEL
				// (2026-12-23): every stash grid uses page byte 4; the tab is
				// selected by the OWNER unit id — each shared stash tab has
				// its own proxy unit (charms = 2, gems = 3 in one session),
				// which is the `owner` of the tab's items. The focused tab is
				// read from ContainerView.page (matched the focused sstab on
				// gems; ContainerView.tab stayed 1 across tabs and is not a
				// tab id). The personal stash uses the player id. The probe
				// also stashes the item facts for the planner hook.
				std::uint32_t tabOwner = 0;
				if (view.kind == D2RL::Panels::ContainerKind::SharedStash) {
					if (!ProbeSortFacts(context, view.page, tabOwner)) {
						if (detected != nullptr && detectedSize > 0) {
							std::snprintf(detected, detectedSize, "shared stash focused but the item probe failed");
						}
						return TriggerState::StashUnmapped;
					}
					if (tabOwner == 0) {
						if (detected != nullptr && detectedSize > 0) {
							std::snprintf(detected, detectedSize, "no items for sstab %u (view tab %u page %u) - empty tab, or the page field did not track the focused tab",
								view.page, view.tab, view.page);
						}
						return TriggerState::StashUnmapped;
					}
					sortUnitId = tabOwner;
				} else {
					if (!ProbeSortFacts(context, 0xFFFFFFFFu, tabOwner)) {
						if (detected != nullptr && detectedSize > 0) {
							std::snprintf(detected, detectedSize, "stash focused but the item probe failed");
						}
						return TriggerState::StashUnmapped;
					}
				}
				page = 4;
				if (detected != nullptr && detectedSize > 0) {
					if (view.kind == D2RL::Panels::ContainerKind::SharedStash) {
						std::snprintf(detected, detectedSize, "stash open: kind %u (view tab %u page %u) -> sorting sstab %u (unitId %08X page 4, %u facts stashed)",
							static_cast<unsigned>(view.kind), view.tab, view.page, view.page, sortUnitId, g_sortItemCount);
					} else {
						std::snprintf(detected, detectedSize, "stash open: kind %u (view tab %u page %u) -> sorting the personal stash (unitId %08X page 4, %u facts stashed)",
							static_cast<unsigned>(view.kind), view.tab, view.page, sortUnitId, g_sortItemCount);
					}
				}
			}
		}
	}
	if (detected != nullptr && detectedSize > 0 && detected[0] == '\0' && page != 0) {
		std::snprintf(detected, detectedSize, "page %d (override)", page);
	}
	g_autoSort(sortUnitId, page);
	return TriggerState::Sorted;
}

// The planner hook. The caller consumes targetPositions only after this
// returns, so the order matters: the original planner fills its layout
// first, then the hook overwrites the complete target array. Anything that
// goes wrong falls through to the vanilla layout (fail-open to vanilla sort,
// never to a broken one). Args 5/6 are read as raw 64-bit stack slots: the
// assumed (player, page) semantics produced inconsistent field readings,
// so the dump now reports them uninterpreted.
static auto ApplyBetterLayout(std::uint32_t* targetPositions,
	const std::uint32_t* currentPositions, const std::uint32_t* itemGuids,
	std::uint32_t itemCount) noexcept -> bool;

static auto BetterSortPlannerHook(std::uint32_t* targetPositions,
	const std::uint32_t* currentPositions, const std::uint32_t* itemGuids,
	std::uint32_t itemCount, std::uintptr_t stackArg5, std::uintptr_t stackArg6) noexcept -> bool {
	const AutoSortPlannerFn original = g_originalPlanner;
	if (original == nullptr) return false;
	const bool ok = original(targetPositions, currentPositions, itemGuids, itemCount,
		stackArg5, stackArg6);
	// Telemetry (ui thread): every call here proves the trigger ran all the
	// way into the game's planner; capture the layout for `better-sort dump`.
	g_plannerCalls.fetch_add(1, std::memory_order_relaxed);
	g_plannerLastPage.store(static_cast<std::int32_t>(stackArg6), std::memory_order_relaxed);
	g_plannerLastCount.store(itemCount, std::memory_order_relaxed);
	g_captureArg5.store(static_cast<std::uint64_t>(stackArg5), std::memory_order_relaxed);
	g_captureArg6.store(static_cast<std::uint64_t>(stackArg6), std::memory_order_relaxed);
	const std::uint32_t captured = itemCount < kMaxCapture ? itemCount : kMaxCapture;
	if (itemGuids != nullptr && currentPositions != nullptr && targetPositions != nullptr) {
		for (std::uint32_t i = 0; i < captured; ++i) {
			g_captureGuids[i] = itemGuids[i];
			g_captureCurrent[i] = currentPositions[i];
			g_captureTarget[i] = targetPositions[i];
		}
		g_captureCount.store(captured, std::memory_order_relaxed);
		g_capturePage.store(static_cast<std::int32_t>(stackArg6), std::memory_order_relaxed);
	}
	if (g_context != nullptr) {
		char message[160] {};
		std::snprintf(message, sizeof(message),
			"better-sort: planner call #%u: %u items, planner %s, arg5 %016llX arg6 %016llX",
			g_plannerCalls.load(std::memory_order_relaxed), itemCount,
			ok ? "accepted" : "refused",
			static_cast<unsigned long long>(stackArg5), static_cast<unsigned long long>(stackArg6));
		g_context->LogInfo(message);
	}
	if (!ok || itemCount == 0 || targetPositions == nullptr) return ok;
	if (!g_enabled.load(std::memory_order_relaxed)) return ok;
	// The better sort: overwrite the complete target layout with one
	// ordered by base item type, then item level descending, then a stable
	// position tiebreak, packed first-fit into the grid. Any failure keeps
	// the vanilla layout that the original planner just wrote (fail-open).
	ApplyBetterLayout(targetPositions, currentPositions, itemGuids, itemCount);
	return ok;
}

// ---------------------------------------------------------------------------
// The sort core. Consumes the fact stash the trigger filled BEFORE calling
// the wrapper (enumerations inside the wrapper's sort flow come back
// base-empty — code and ilvl zero — which silently reduced the first
// attempt to vanilla order). Geometry + packing live here.
// ---------------------------------------------------------------------------

// First-fit placement: scan the occupancy grid y-major, x-minor and take
// the first cell where the w x h rectangle fits. Marks the cells on
// success. The grid is capped at 16x16 (real grids are 10x4 and 10x10).
inline constexpr std::uint32_t kMaxGridDim = 16;
static bool g_occupied[kMaxGridDim][kMaxGridDim];

static auto PackItem(std::uint32_t w, std::uint32_t h, std::uint32_t gridW,
	std::uint32_t gridH, std::uint32_t& outX, std::uint32_t& outY) noexcept -> bool {
	if (w == 0 || h == 0 || w > kMaxGridDim || h > kMaxGridDim) return false;
	for (std::uint32_t y = 0; y + h <= gridH; ++y) {
		for (std::uint32_t x = 0; x + w <= gridW; ++x) {
			bool free = true;
			for (std::uint32_t cy = y; cy < y + h && free; ++cy) {
				for (std::uint32_t cx = x; cx < x + w && free; ++cx) {
					if (g_occupied[cy][cx]) free = false;
				}
			}
			if (!free) continue;
			for (std::uint32_t cy = y; cy < y + h; ++cy) {
				for (std::uint32_t cx = x; cx < x + w; ++cx) {
					g_occupied[cy][cx] = true;
				}
			}
			outX = x;
			outY = y;
			return true;
		}
	}
	return false;
}

// Overwrites the complete target layout. Returns false on any problem — the
// caller then leaves the vanilla layout untouched. Item facts come from the
// trigger's pre-sort stash (g_sortItems); a vanilla controller hold has no
// fresh stash, and a guid that misses the stash passes vanilla through.
static auto ApplyBetterLayout(std::uint32_t* targetPositions,
	const std::uint32_t* currentPositions, const std::uint32_t* itemGuids,
	std::uint32_t itemCount) noexcept -> bool {
	if (g_sortItemCount == 0) return false;

	// 1. Match every planner guid; the container kind decides the geometry.
	const SortItem* items[kMaxSortItems];
	std::uint32_t containerKind = 0;
	for (std::uint32_t i = 0; i < itemCount; ++i) {
		items[i] = nullptr;
		for (std::uint32_t j = 0; j < g_sortItemCount; ++j) {
			if (g_sortItems[j].runtimeId == itemGuids[i]) {
				items[i] = &g_sortItems[j];
				break;
			}
		}
		if (items[i] == nullptr) return false;
		if (containerKind == 0) containerKind = items[i]->containerKind;
	}

	// Grid geometry: exact from the game when it reports, observed fallbacks
	// otherwise (player inventory 10x4, stashes 10x10). The shared-stash tab
	// does not matter here — every tab shares the same grid shape.
	std::uint32_t gridW = containerKind == 4 ? 10 : 10;
	std::uint32_t gridH = containerKind == 4 ? 4 : 10;
	{
		D2RL::UnitHandle unitHandle {};
		if (g_units != nullptr && g_units->getLocalPlayer(g_context, &unitHandle) == D2RL::Units::Result::Success) {
			D2RL::Items::ItemPlace place {};
			place.structSize = D2RL::Items::ItemPlaceSize;
			place.owner = unitHandle;
			place.container = static_cast<D2RL::Items::ItemContainer>(containerKind);
			place.placement = D2RL::Items::Placement::Exact;
			place.x = 0;
			place.y = 0;
			D2RL::Inventory::ContainerInfo geo {};
			geo.structSize = D2RL::Inventory::ContainerInfoSize;
			if (g_inventory->getContainerInfo(g_context, &place, &geo) == D2RL::Inventory::Result::Success
				&& geo.width > 0 && geo.height > 0
				&& geo.width <= kMaxGridDim && geo.height <= kMaxGridDim) {
				gridW = geo.width;
				gridH = geo.height;
			}
		}
	}

	// 3. Sort the indices: base code asc, ilvl desc, current position asc
	// (stable). Insertion sort — counts are tiny and stability matters.
	std::uint32_t order[kMaxSortItems];
	for (std::uint32_t i = 0; i < itemCount; ++i) order[i] = i;
	for (std::uint32_t a = 1; a < itemCount; ++a) {
		const std::uint32_t v = order[a];
		const SortItem* vi = items[v];
		std::uint32_t b = a;
		while (b > 0) {
			const SortItem* ub = items[order[b - 1]];
			const std::uint64_t keyV = (static_cast<std::uint64_t>(vi->code) << 32)
				| ((0xFFFFFFFFull - vi->ilvl) << 16) | (vi->curY * 64 + vi->curX);
			const std::uint64_t keyU = (static_cast<std::uint64_t>(ub->code) << 32)
				| ((0xFFFFFFFFull - ub->ilvl) << 16) | (ub->curY * 64 + ub->curX);
			if (keyU <= keyV) break;
			order[b] = order[b - 1];
			--b;
		}
		order[b] = v;
	}

	// 4. Pack first-fit in the sorted order and write the target slots.
	for (std::uint32_t y = 0; y < kMaxGridDim; ++y) {
		for (std::uint32_t x = 0; x < kMaxGridDim; ++x) g_occupied[y][x] = false;
	}
	std::uint32_t moved = 0;
	for (std::uint32_t k = 0; k < itemCount; ++k) {
		const std::uint32_t slot = order[k];
		const SortItem* s = items[slot];
		std::uint32_t x = 0;
		std::uint32_t y = 0;
		const std::uint32_t w = s->width ? s->width : 1;
		const std::uint32_t h = s->height ? s->height : 1;
		if (!PackItem(w, h, gridW, gridH, x, y)) return false;
		const std::uint32_t packed = (y << 16) | x;
		if (currentPositions[slot] != packed) ++moved;
		targetPositions[slot] = packed;
	}
	if (g_context != nullptr) {
		char message[128] {};
		std::snprintf(message, sizeof(message),
			"better-sort: layout applied: %u items (%u moved), grid %ux%u",
			itemCount, moved, gridW, gridH);
		g_context->LogInfo(message);
	}
	return true;
}

// Outcome text per trigger state. A switch, not an index into an array:
// v0.2.5 indexed state-1 into a 4-entry array while StashUnmapped is state
// 5 — an out-of-bounds read the loader swallowed as CallbackFault, which is
// why the stash-focused outcome lines never appeared in the field log.
static auto TriggerOutcome(TriggerState state) noexcept -> const char* {
	switch (state) {
		case TriggerState::Never: return "never";
		case TriggerState::Sorted: return "sorted";
		case TriggerState::NoGame: return "no game session";
		case TriggerState::NoPlayer: return "no player unit";
		case TriggerState::NotWired: return "not wired (hook or action missing)";
		case TriggerState::StashUnmapped:
			return "stash is focused: the shared-grid call is being instrumented - hold the controller sort now, then run 'better-sort dump'";
	}
	return "unknown state";
}

// ---------------------------------------------------------------------------
// The wrapper capture hook: INVENTORY_AutoSort (0x160B00) is the only path
// to the planner, and the vanilla hold-sort resolves the focused shared tab
// through it while our direct call with the same page resolves the personal
// stash. Capturing the game's own (unitId, page) arguments settles what the
// trigger must pass.
// ---------------------------------------------------------------------------

static std::atomic<std::uint32_t> g_wrapCalls { 0 };
static std::atomic<std::uint32_t> g_wrapLastUnitId { 0 };
static std::atomic<std::uint32_t> g_wrapLastPage { 0 };
static AutoSortFn g_originalWrapper = nullptr;

static auto BetterSortWrapperHook(std::uint32_t playerUnitId, std::int32_t inventoryPage) noexcept -> void {
	g_wrapCalls.fetch_add(1, std::memory_order_relaxed);
	g_wrapLastUnitId.store(playerUnitId, std::memory_order_relaxed);
	g_wrapLastPage.store(static_cast<std::uint32_t>(inventoryPage), std::memory_order_relaxed);
	if (g_context != nullptr) {
		char message[128] {};
		std::snprintf(message, sizeof(message),
			"better-sort: wrapper call #%u: unitId %08X page %d",
			g_wrapCalls.load(std::memory_order_relaxed), playerUnitId, inventoryPage);
		g_context->LogInfo(message);
	}
	// Teach the tab map from observed calls (vanilla holds are the teacher;
	// our own calls re-confirm the known mapping).
	LearnTabPage(static_cast<std::uint32_t>(inventoryPage));
	const AutoSortFn original = g_originalWrapper;
	if (original != nullptr) original(playerUnitId, inventoryPage);
}

static auto __cdecl BetterSortActionCallback(const D2RL::PluginContext* context,
	const D2RL::Input::ActionEvent* event, void*) noexcept -> D2RL::Input::ActionResult {
	if (context == nullptr || event == nullptr
		|| !D2RL::Input::HasActionEventField(event, D2RL::Input::ActionEventRequiredSize)) {
		return D2RL::Input::ActionResult::Ignored;
	}
	if (event->kind != D2RL::Input::ActionEventKind::Pressed) {
		return D2RL::Input::ActionResult::Ignored;
	}
	// Telemetry: the press reached the action.
	g_presses.fetch_add(1, std::memory_order_relaxed);
	g_lastPressKey.store(static_cast<std::uint32_t>(event->binding.key), std::memory_order_relaxed);
	g_lastPressModifier.store(static_cast<std::uint32_t>(event->binding.modifier), std::memory_order_relaxed);
	g_lastPressDevice.store(D2RL::Input::HasActionEventField(event, D2RL::Input::ActionEventDeviceFieldEnd)
		? static_cast<std::uint32_t>(event->device) : 0, std::memory_order_relaxed);
	char detected[96] {};
	const TriggerState state = TriggerSort(context, detected, sizeof(detected));
	g_lastTrigger.store(state, std::memory_order_relaxed);
	// Always report: with a pass-through layout a fired sort shows no
	// visible change, so this line is the only observable for a bind press.
	char message[224] {};
	if (state == TriggerState::Sorted) {
		std::snprintf(message, sizeof(message), "better-sort: press 0x%X dev %u -> sorted (page %d%s%s)",
			g_lastPressKey.load(std::memory_order_relaxed), g_lastPressDevice.load(std::memory_order_relaxed),
			g_sortPage.load(std::memory_order_relaxed),
			detected[0] != '\0' ? "; " : "", detected);
	} else {
		std::snprintf(message, sizeof(message), "better-sort: press 0x%X dev %u -> %s%s%s",
			g_lastPressKey.load(std::memory_order_relaxed), g_lastPressDevice.load(std::memory_order_relaxed),
			TriggerOutcome(state),
			detected[0] != '\0' ? "; " : "", detected);
	}
	context->WriteConsoleMessage(message);
	if (g_context != nullptr) g_context->LogInfo(message);
	// Consume the press: a game binding on the same key must not double-fire.
	return state == TriggerState::Sorted ? D2RL::Input::ActionResult::Handled
										 : D2RL::Input::ActionResult::Ignored;
}

// ---------------------------------------------------------------------------
// Plugin entry points.
// ---------------------------------------------------------------------------

static constexpr D2RL::PluginInfo BetterSortInfo {
	.infoSize = D2RL::PluginInfoSize,
	.abiVersion = D2RL_PLUGIN_ABI_VERSION,
	.id = "better-sort",
	.name = "Better Sort",
	.version = "0.3.8",
	.author = "VTSTech",
	.description = "Replaces the AutoSort layout with one sorted by base item type, then item level descending.",
	.flags = D2RL::PluginFlags::Client | D2RL::PluginFlags::NativeHooks,
	.reserved = { 0, 0, 0, 0 },
};

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &BetterSortInfo;
}

static auto DescribeBinding(char* out, std::size_t size, D2RL::Input::Binding binding) noexcept -> void {
	if (binding.key == D2RL::Input::Key::None) {
		std::snprintf(out, size, "unbound");
		return;
	}
	const unsigned key = static_cast<unsigned>(binding.key);
	if (binding.modifier == D2RL::Input::Modifier::None) std::snprintf(out, size, "0x%02X", key);
	else std::snprintf(out, size, "0x%02X+%u", key, static_cast<unsigned>(binding.modifier));
}

// Runs the trigger and reports the outcome on the console and in the log.
static auto RunSortCommand(const D2RL::ConsoleCommandContext* command) noexcept -> void {
	char detected[96] {};
	const TriggerState state = TriggerSort(command->plugin, detected, sizeof(detected));
	g_lastTrigger.store(state, std::memory_order_relaxed);
	char line[224] {};
	if (state == TriggerState::Sorted) {
		std::snprintf(line, sizeof(line), "better-sort: sorted (page %d%s%s); planner calls: %u",
			g_sortPage.load(std::memory_order_relaxed),
			detected[0] != '\0' ? "; " : "", detected,
			g_plannerCalls.load(std::memory_order_relaxed));
	} else {
		std::snprintf(line, sizeof(line), "better-sort: %s%s%s",
			TriggerOutcome(state),
			detected[0] != '\0' ? "; " : "", detected);
	}
	command->plugin->WriteConsoleMessage(line);
	if (g_context != nullptr) g_context->LogInfo(line);
}

// ---------------------------------------------------------------------------
// `better-sort dump`: the captured planner layout plus a live enumeration of
// the local player's items (runtime id, base code, ilvl, position, page).
// Both run on the ui thread; the capture buffers are hook-owned.
// ---------------------------------------------------------------------------

struct DumpItem {
	std::uint32_t runtimeId;
	std::uint32_t code;
	std::uint32_t ilvl;
	std::int32_t  x;
	std::int32_t  y;
	std::int32_t  page;
	std::uint32_t container;
	std::uint32_t sharedStashPage;
	std::uint32_t owner;
};
inline constexpr std::uint32_t kMaxDumpItems = 512;
static DumpItem g_dumpItems[kMaxDumpItems];
static std::uint32_t g_dumpItemCount = 0;

static auto __cdecl DumpItemCallback(const D2RL::PluginContext*,
	const D2RL::Items::ItemInfo* item, void*) noexcept -> D2RL::Inventory::IterationAction {
	if (item == nullptr) return D2RL::Inventory::IterationAction::Stop;
	if (g_dumpItemCount >= kMaxDumpItems) return D2RL::Inventory::IterationAction::Stop;
	DumpItem& d = g_dumpItems[g_dumpItemCount++];
	d.runtimeId = item->runtimeId;
	d.code = item->code;
	d.ilvl = item->itemLevel;
	d.x = item->x;
	d.y = item->y;
	d.page = item->inventoryPage;
	d.container = static_cast<std::uint32_t>(item->container);
	d.sharedStashPage = item->sharedStashPage;
	d.owner = item->owner;
	return D2RL::Inventory::IterationAction::Continue;
}

static auto FormatCode(char* out, std::size_t size, std::uint32_t code) noexcept -> void {
	const char bytes[4] {
		static_cast<char>(code & 0xFF), static_cast<char>((code >> 8) & 0xFF),
		static_cast<char>((code >> 16) & 0xFF), static_cast<char>((code >> 24) & 0xFF) };
	bool printable = true;
	for (const char b : bytes) if (b < 0x20 || b > 0x7E) printable = false;
	if (printable) std::snprintf(out, size, "'%c%c%c%c'", bytes[0], bytes[1], bytes[2], bytes[3]);
	else std::snprintf(out, size, "0x%08X", code);
}

// One dump line goes to the console AND the log file: the developer console
// cannot be copy-pasted, so the log is the copyable channel (field request,
// 2026-12-22). The console shows a capped preview; the log gets every row.
static auto EmitDumpLine(const D2RL::ConsoleCommandContext* command, const char* line) noexcept -> void {
	command->plugin->WriteConsoleMessage(line);
	if (g_context != nullptr) g_context->LogInfo(line);
}

static auto RunDumpCommand(const D2RL::ConsoleCommandContext* command) noexcept -> void {
	char line[192] {};
	// 1. The captured planner layout (what the game itself computed last).
	const std::uint32_t captured = g_captureCount.load(std::memory_order_relaxed);
	std::snprintf(line, sizeof(line), "better-sort: dump: last planner call: %u items, arg5 %016llX arg6 %016llX",
		captured,
		static_cast<unsigned long long>(g_captureArg5.load(std::memory_order_relaxed)),
		static_cast<unsigned long long>(g_captureArg6.load(std::memory_order_relaxed)));
	EmitDumpLine(command, line);
	const std::uint32_t consoleRows = captured < 32 ? captured : 32;
	for (std::uint32_t i = 0; i < captured; ++i) {
		const std::uint32_t cur = g_captureCurrent[i];
		const std::uint32_t tgt = g_captureTarget[i];
		std::snprintf(line, sizeof(line),
			"better-sort: dump: [%u] guid %08X cur (%u,%u) -> tgt (%u,%u)", i, g_captureGuids[i],
			cur & 0xFFFF, cur >> 16, tgt & 0xFFFF, tgt >> 16);
		if (i < consoleRows) command->plugin->WriteConsoleMessage(line);
		if (g_context != nullptr) g_context->LogInfo(line);
	}
	// 2. The live items of the local player (guid -> data mapping check).
	if (g_inventory == nullptr || g_units == nullptr || g_context == nullptr) {
		EmitDumpLine(command, "better-sort: dump: item enumeration unavailable (service missing)");
		return;
	}
	D2RL::UnitHandle unit {};
	if (g_units->getLocalPlayer(g_context, &unit) != D2RL::Units::Result::Success) {
		EmitDumpLine(command, "better-sort: dump: no player in this session; no item enumeration");
		return;
	}
	g_dumpItemCount = 0;
	const std::uint32_t mask = D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::Inventory)
		| D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::PersonalStash)
		| D2RL::Items::ContainerBit(D2RL::Items::ItemContainer::SharedStash);
	std::uint32_t count = 0;
	const D2RL::Inventory::Result result =
		g_inventory->forEachItemOfUnit(g_context, unit, mask, &DumpItemCallback, nullptr, &count);
	std::snprintf(line, sizeof(line), "better-sort: dump: unit scan: %u items (result %d)", g_dumpItemCount,
		static_cast<int>(result));
	EmitDumpLine(command, line);
	const std::uint32_t consoleItemRows = g_dumpItemCount < 48 ? g_dumpItemCount : 48;
	for (std::uint32_t i = 0; i < g_dumpItemCount; ++i) {
		char code[16] {};
		FormatCode(code, sizeof(code), g_dumpItems[i].code);
		const DumpItem& d = g_dumpItems[i];
		std::snprintf(line, sizeof(line), "better-sort: dump: unit-scan id %08X %s ilvl %u at (%d,%d) page %d container %u sstab %u owner %08X",
			d.runtimeId, code, d.ilvl, d.x, d.y, d.page, d.container, d.sharedStashPage, d.owner);
		if (i < consoleItemRows) command->plugin->WriteConsoleMessage(line);
		if (g_context != nullptr) g_context->LogInfo(line);
	}
	// 3. The player-handle scan: the shared stash is NOT owned by the player
	// unit (field fact: the unit scan above never lists container 8), so the
	// shared-stash rows can only come from forEachInventoryItem with a
	// container filter.
	if (g_inventory->getLocalPlayer == nullptr || g_inventory->forEachInventoryItem == nullptr) {
		EmitDumpLine(command, "better-sort: dump: player scan unavailable (service functions missing)");
		return;
	}
	D2RL::PlayerHandle player {};
	if (g_inventory->getLocalPlayer(g_context, &player) != D2RL::Inventory::Result::Success) {
		EmitDumpLine(command, "better-sort: dump: player scan: no player handle in this session");
		return;
	}
	// The player scan doubles as the guid -> item lookup for the capture
	// match below, so run it into the same buffer before printing.
	g_dumpItemCount = 0;
	D2RL::Inventory::ItemFilter filter {};
	filter.structSize = D2RL::Inventory::ItemFilterSize;
	filter.containerMask = mask;
	const D2RL::Inventory::Result playerResult =
		g_inventory->forEachInventoryItem(g_context, player, &filter, &DumpItemCallback, nullptr);
	std::snprintf(line, sizeof(line), "better-sort: dump: player scan: %u items (result %d)",
		g_dumpItemCount, static_cast<int>(playerResult));
	EmitDumpLine(command, line);
	for (std::uint32_t i = 0; i < g_dumpItemCount; ++i) {
		char code[16] {};
		FormatCode(code, sizeof(code), g_dumpItems[i].code);
		const DumpItem& d = g_dumpItems[i];
		std::snprintf(line, sizeof(line), "better-sort: dump: player-scan id %08X %s ilvl %u at (%d,%d) page %d container %u sstab %u owner %08X",
			d.runtimeId, code, d.ilvl, d.x, d.y, d.page, d.container, d.sharedStashPage, d.owner);
		if (i < consoleItemRows) command->plugin->WriteConsoleMessage(line);
		if (g_context != nullptr) g_context->LogInfo(line);
	}
	// 4. The capture match: which container/tab did the last planner call
	// actually touch, and did the written target layout survive? (guids are
	// runtime ids — field-proven by matching dumps.) If the live positions
	// equal the captured targets, the layout was applied and kept; if not,
	// it was refused/reverted or overwritten downstream.
	const std::uint32_t matchRows = captured < 32 ? captured : 32;
	std::uint32_t kept = 0;
	std::uint32_t matched = 0;
	for (std::uint32_t i = 0; i < captured; ++i) {
		const std::uint32_t guid = g_captureGuids[i];
		const std::uint32_t tgtX = g_captureTarget[i] & 0xFFFF;
		const std::uint32_t tgtY = g_captureTarget[i] >> 16;
		for (std::uint32_t j = 0; j < g_dumpItemCount; ++j) {
			if (g_dumpItems[j].runtimeId != guid) continue;
			++matched;
			const std::uint32_t liveX = static_cast<std::uint32_t>(g_dumpItems[j].x);
			const std::uint32_t liveY = static_cast<std::uint32_t>(g_dumpItems[j].y);
			const bool same = liveX == tgtX && liveY == tgtY;
			if (same) ++kept;
			std::snprintf(line, sizeof(line),
				"better-sort: dump: match [%u] -> container %u sstab %u live (%u,%u) tgt (%u,%u) %s",
				i, g_dumpItems[j].container, g_dumpItems[j].sharedStashPage,
				liveX, liveY, tgtX, tgtY, same ? "KEPT" : "moved-on");
			break;
		}
		if (i >= matchRows) continue;
		bool printed = false;
		for (std::uint32_t j = 0; j < g_dumpItemCount; ++j) {
			if (g_dumpItems[j].runtimeId == guid) { printed = true; break; }
		}
		if (!printed) {
			std::snprintf(line, sizeof(line), "better-sort: dump: match [%u] -> NOT in the enumeration (guid %08X)", i, guid);
			command->plugin->WriteConsoleMessage(line);
			if (g_context != nullptr) g_context->LogInfo(line);
		}
	}
	std::snprintf(line, sizeof(line), "better-sort: dump: target vs live: %u/%u matched, %u kept our layout",
		matched, captured, kept);
	EmitDumpLine(command, line);
	// 5. The wrapper capture (what the game itself passed to the sorter).
	std::snprintf(line, sizeof(line), "better-sort: dump: wrapper calls %u; last unitId %08X page %u",
		g_wrapCalls.load(std::memory_order_relaxed),
		g_wrapLastUnitId.load(std::memory_order_relaxed),
		g_wrapLastPage.load(std::memory_order_relaxed));
	EmitDumpLine(command, line);
}

static auto BetterSortCommand(D2R::Game::Client* client, const D2RL::ConsoleCommandContext* command, void*) noexcept -> D2RL::ConsoleCommandResult {
	(void)client;
	if (!command || !command->plugin) return D2RL::ConsoleCommandResult::Failed;
	// Arguments: "sort" fires the trigger; "page <n>" sets the page at
	// runtime; "dump" prints the captured layout + live items; anything
	// else (or nothing) prints status.
	const char* args = command->args;
	const std::uint32_t argsLen = command->argsLength;
	if (args != nullptr && argsLen >= 4 && std::memcmp(args, "sort", 4) == 0) {
		RunSortCommand(command);
		return D2RL::ConsoleCommandResult::Handled;
	}
	if (args != nullptr && argsLen >= 4 && std::memcmp(args, "dump", 4) == 0) {
		RunDumpCommand(command);
		return D2RL::ConsoleCommandResult::Handled;
	}
	if (args != nullptr && argsLen >= 5 && std::memcmp(args, "page ", 5) == 0) {
		char line[160] {};
		if (argsLen >= 10 && std::memcmp(args + 5, "auto", 4) == 0) {
			g_pageOverride.store(false, std::memory_order_relaxed);
			g_sortPage.store(0, std::memory_order_relaxed);
			std::snprintf(line, sizeof(line), "better-sort: page override cleared (cursor-follow active)");
		} else {
			// FIELD LESSON (v0.2.3 crash): the wrapper is only proven for
			// page 0; an unproven page id can crash it client-side before
			// any server validation. Refuse everything else until a stash
			// page id is mapped through 'better-sort dump'.
			const int page = std::strtol(args + 5, nullptr, 10);
			if (page != 0) {
				std::snprintf(line, sizeof(line),
					"better-sort: page %d refused - only page 0 (player inventory) is proven for the override; "
					"the stash (page 4) is handled automatically when the stash view is focused.",
					page);
				command->plugin->WriteConsoleMessage(line);
				if (g_context != nullptr) g_context->LogInfo(line);
				return D2RL::ConsoleCommandResult::Handled;
			}
			g_sortPage.store(0, std::memory_order_relaxed);
			g_pageOverride.store(true, std::memory_order_relaxed);
			std::snprintf(line, sizeof(line), "better-sort: page 0 override set (sorts the player inventory regardless of the open container; 'better-sort page auto' clears)");
		}
		command->plugin->WriteConsoleMessage(line);
		if (g_context != nullptr) g_context->LogInfo(line);
		return D2RL::ConsoleCommandResult::Handled;
	}

	char line[160] {};
	if (!g_enabled.load(std::memory_order_relaxed)) {
		command->plugin->WriteConsoleMessage("better-sort: disabled in better-sort.toml");
		return D2RL::ConsoleCommandResult::Handled;
	}
	std::snprintf(line, sizeof(line), "better-sort v0.3.8: planner hook %s, action %s (%s scope)",
		g_hookInstalled.load(std::memory_order_relaxed) ? "installed" : "NOT installed",
		g_actionRegistered.load(std::memory_order_relaxed) ? "registered" : "NOT registered",
		g_worldScope.load(std::memory_order_relaxed) ? "world" : "panel");
	command->plugin->WriteConsoleMessage(line);
	std::snprintf(line, sizeof(line), "better-sort: page %d - 'better-sort sort' sorts now",
		g_sortPage.load(std::memory_order_relaxed));
	command->plugin->WriteConsoleMessage(line);
	const TriggerState last = g_lastTrigger.load(std::memory_order_relaxed);
	std::snprintf(line, sizeof(line), "better-sort: last trigger %s; presses %u; planner calls %u (last page %d, %u items)",
		TriggerOutcome(last),
		g_presses.load(std::memory_order_relaxed), g_plannerCalls.load(std::memory_order_relaxed),
		g_plannerLastPage.load(std::memory_order_relaxed), g_plannerLastCount.load(std::memory_order_relaxed));
	command->plugin->WriteConsoleMessage(line);
	return D2RL::ConsoleCommandResult::Handled;
}

// Validate the pinned pipeline windows against this build, then hook the
// planner and resolve the wrapper address. Any mismatch leaves the game
// untouched (vanilla behavior; the trigger reports "not wired").
static auto InstallBetterSortHook(const D2RL::PluginContext* context) noexcept -> bool {
	if (!context->CheckExpectedBytes(RvaAutoSortWrapper, ExpectedAutoSortWrapper,
			static_cast<std::uint32_t>(sizeof(ExpectedAutoSortWrapper)))) {
		context->LogError("better-sort: the AutoSort wrapper does not match this D2R build; no hook, no trigger");
		return false;
	}
	if (!context->CheckExpectedBytes(RvaSendAutoSortPacket, ExpectedSendAutoSortPacket,
			static_cast<std::uint32_t>(sizeof(ExpectedSendAutoSortPacket)))) {
		context->LogError("better-sort: the AutoSort packet sender does not match this D2R build; no hook, no trigger");
		return false;
	}
	const HMODULE game = GetModuleHandleA(nullptr);
	if (game == nullptr) {
		context->LogError("better-sort: could not get the D2R.exe module; no trigger wired");
		return false;
	}
	g_autoSort = reinterpret_cast<AutoSortFn>(reinterpret_cast<std::uintptr_t>(game) + RvaAutoSortWrapper);
	if (!context->InstallInlineHook(RvaAutoSortPlanner, ExpectedAutoSortPlanner,
			static_cast<std::uint32_t>(sizeof(ExpectedAutoSortPlanner)),
			&BetterSortPlannerHook, &g_originalPlanner)) {
		context->LogError("better-sort: the planner hook was refused; the trigger stays off");
		g_autoSort = nullptr;
		return false;
	}
	// The wrapper capture hook is instrumentation (what the game passes to
	// the sorter); a refusal here does not affect the planner hook.
	if (!context->InstallInlineHook(RvaAutoSortWrapper, ExpectedAutoSortWrapper,
			static_cast<std::uint32_t>(sizeof(ExpectedAutoSortWrapper)),
			&BetterSortWrapperHook, &g_originalWrapper)) {
		context->LogError("better-sort: the wrapper capture hook was refused (planner hook still active)");
		g_originalWrapper = nullptr;
	}
	return g_originalPlanner != nullptr;
}

// Registers the Controls-menu action. A refused binding (an unknown key name,
// a reserved controller button) falls back to all-unbound defaults so the
// action still exists in Options -> Controls for manual binding.
static auto RegisterBetterSortAction(const D2RL::PluginContext* context) noexcept -> bool {
	const D2RL::InputService* input = nullptr;
	if (context->QueryService(&input) != D2RL::ServiceQueryResult::Success) {
		context->LogError("better-sort: the input service is unavailable; no bindable action");
		return false;
	}
	if (!D2RL::HasInputServiceField(input, D2RL::InputServiceRequiredSize) || !input->registerAction) {
		context->LogError("better-sort: the input service has no registerAction; no bindable action");
		return false;
	}

	D2RL::Input::ActionHandle action = D2RL::Input::InvalidHandle;
	const bool world = g_worldScope.load(std::memory_order_relaxed);
	const D2RL::Input::ActionRegistration registration {
		.structSize       = D2RL::Input::ActionRegistrationSize,
		.flags            = 0,
		.logicalId        = "sort",
		.displayName      = "Better Sort",
		.category         = "VTSTech",
		.defaultPrimary   = g_bindPrimary,
		.defaultSecondary = g_bindSecondary,
		.callback         = &BetterSortActionCallback,
		.userData         = nullptr,
		.defaultController = g_bindController,
		.context          = world ? D2RL::Input::ActionContext::World : D2RL::Input::ActionContext::Panel,
		.reserved         = 0,
		.panelName        = world ? nullptr : "d2r:PlayerInventoryPanel",
	};
	if (input->registerAction(context, &registration, &action) == D2RL::Input::Result::Success
		&& action != D2RL::Input::InvalidHandle) {
		return true;
	}

	context->LogError("better-sort: the configured binding was refused; registering unbound (bind in Options -> Controls)");
	const D2RL::Input::ActionRegistration unbound {
		.structSize       = D2RL::Input::ActionRegistrationSize,
		.flags            = 0,
		.logicalId        = "sort",
		.displayName      = "Better Sort",
		.category         = "VTSTech",
		.defaultPrimary   = { D2RL::Input::Key::None, D2RL::Input::Modifier::None },
		.defaultSecondary = { D2RL::Input::Key::None, D2RL::Input::Modifier::None },
		.callback         = &BetterSortActionCallback,
		.userData         = nullptr,
		.defaultController = { D2RL::Input::ControllerButton::None, D2RL::Input::ControllerButton::None },
		.context          = world ? D2RL::Input::ActionContext::World : D2RL::Input::ActionContext::Panel,
		.reserved         = 0,
		.panelName        = world ? nullptr : "d2r:PlayerInventoryPanel",
	};
	return input->registerAction(context, &unbound, &action) == D2RL::Input::Result::Success
		&& action != D2RL::Input::InvalidHandle;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
	if (!context) return false;
	g_context = context;
	char config[1024] {};
	std::uint32_t requiredSize = 0;
	if (context->ReadConfig(config, sizeof(config), &requiredSize)) {
		ParseConfig(config);
	}

	if (!context->RegisterConsoleCommand("better-sort", BetterSortCommand,
			"Better Sort status; 'better-sort sort' sorts now; 'better-sort page <n>' sets the page; 'better-sort dump' prints the last sort layout.")) {
		context->LogError("better-sort: the console command was refused");
	}

	if (!g_enabled.load(std::memory_order_relaxed)) {
		context->LogInfo("better-sort: enabled = false in better-sort.toml; the game is unchanged");
		return true;
	}

	// The Units service feeds the trigger; the Inventory service feeds the
	// dump command (both ui-thread safe).
	if (context->QueryService(&g_units) != D2RL::ServiceQueryResult::Success
		|| g_units == nullptr || !D2RL::HasUnitServiceField(g_units, D2RL::UnitServiceGetLocalPlayerFieldEnd)
		|| g_units->getLocalPlayer == nullptr || g_units->getUnitInfo == nullptr) {
		g_units = nullptr;
	}
	if (context->QueryService(&g_inventory) != D2RL::ServiceQueryResult::Success
		|| g_inventory == nullptr || !D2RL::HasInventoryServiceField(g_inventory, D2RL::InventoryServiceUnitItemsFieldEnd)
		|| g_inventory->forEachItemOfUnit == nullptr) {
		g_inventory = nullptr;
	}
	// The Panels service feeds the cursor-follow detection (ui state + the
	// selected stash view).
	if (context->QueryService(&g_panels) != D2RL::ServiceQueryResult::Success
		|| g_panels == nullptr || !D2RL::HasPanelServiceField(g_panels, D2RL::PanelServiceGetContainerViewFieldEnd)
		|| g_panels->getUiState == nullptr || g_panels->getContainerView == nullptr) {
		g_panels = nullptr;
	}

	g_hookInstalled.store(InstallBetterSortHook(context), std::memory_order_relaxed);
	if (g_hookInstalled.load(std::memory_order_relaxed)) {
		context->LogInfo("better-sort v0.3.8: the AutoSort planner is hooked");
	} else {
		context->LogError("better-sort v0.3.8: the planner hook failed; the vanilla sort is unchanged and the trigger stays off");
		return true;
	}

	// Neighbor inventory: another sort plugin in this folder hooking the
	// planner after us would overwrite our layouts with its own (field
	// symptom: the core reports "layout applied" but the game always shows
	// a vanilla-like sort). Log every sibling DLL so the log answers it.
	{
		HMODULE self = nullptr;
		if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
				| GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCSTR>(&BetterSortInfo), &self)) {
			char path[MAX_PATH] {};
			if (GetModuleFileNameA(self, path, MAX_PATH) > 0) {
				char* slash = std::strrchr(path, '\\');
				if (slash != nullptr) {
					*(slash + 1) = '\0';
					char pattern[MAX_PATH] {};
					std::snprintf(pattern, sizeof(pattern), "%s*.dll", path);
					WIN32_FIND_DATAA findData {};
					HANDLE find = FindFirstFileA(pattern, &findData);
					if (find != INVALID_HANDLE_VALUE) {
						do {
							char message[MAX_PATH + 64] {};
							std::snprintf(message, sizeof(message),
								"better-sort: plugin folder contains: %s", findData.cFileName);
							context->LogInfo(message);
						} while (FindNextFileA(find, &findData));
						FindClose(find);
					}
				}
			}
		}
	}

	g_actionRegistered.store(RegisterBetterSortAction(context), std::memory_order_relaxed);
	if (g_actionRegistered.load(std::memory_order_relaxed)) {
		char bind[48] {};
		DescribeBinding(bind, sizeof(bind), g_bindPrimary);
		char message[160] {};
		std::snprintf(message, sizeof(message),
			"better-sort v0.3.8: action registered (VTSTech -> Better Sort, %s scope; config default bind %s - your Controls binding wins, page %d)",
			g_worldScope.load(std::memory_order_relaxed) ? "world" : "inventory-panel",
			bind, g_sortPage.load(std::memory_order_relaxed));
		context->LogInfo(message);
	} else {
		context->LogError("better-sort: the bindable action could not be registered; use 'better-sort sort'");
	}
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	g_hookInstalled.store(false, std::memory_order_relaxed);
	g_actionRegistered.store(false, std::memory_order_relaxed);
	g_originalPlanner = nullptr;
	g_autoSort = nullptr;
	g_units = nullptr;
	g_inventory = nullptr;
	g_panels = nullptr;
	g_context = nullptr;
}
