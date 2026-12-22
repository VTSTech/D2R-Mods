// ah_core.cpp -- core: config, item snapshots, HTTP helpers
#include "ah_plugin.h"

// ---------------------------------------------------------------------------
// Config ([auction-house] in auction-house.toml).
// ---------------------------------------------------------------------------

std::string TomlValue(const char* text, const char* key) {
	const char* section = std::strstr(text, "[auction-house]");
	if (section == nullptr) return "";
	const char* line = section;
	const std::size_t keyLen = std::strlen(key);
	while ((line = std::strchr(line, '\n')) != nullptr) {
		++line;
		if (*line == '[') break;
		while (*line == ' ' || *line == '\t') ++line;
		if (std::strncmp(line, key, keyLen) != 0) continue;
		const char* eq = line + keyLen;
		while (*eq == ' ' || *eq == '\t') ++eq;
		if (*eq != '=') continue;
		++eq;
		while (*eq == ' ' || *eq == '\t') ++eq;
		const char* end = eq;
		while (*end != 0 && *end != '\n' && *end != '\r') ++end;
		while (end > eq && (end[-1] == ' ' || end[-1] == '\t')) --end;
		std::string value(eq, end);
		if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
			value = value.substr(1, value.size() - 2);
		}
		return value;
	}
	return "";
}

// Set (or insert) a string key in the [auction-house] section of a TOML
// text: replace the existing `key = "..."` line, or append one at the end
// of the section (the default config ends with the [auction-house] section).
std::string TomlSetString(const std::string& text, const char* key, const std::string& value) {
	std::string out;
	bool inSection = false;
	bool replaced = false;
	std::size_t pos = 0;
	while (pos < text.size()) {
		std::size_t nl = text.find('\n', pos);
		std::string line = (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
		if (!line.empty() && line[0] == '[') {
			inSection = std::strcmp(line.c_str(), "[auction-house]") == 0;
		} else if (inSection && !replaced && line.compare(0, std::strlen(key), key) == 0) {
			const char* eq = line.c_str() + std::strlen(key);
			while (*eq == ' ' || *eq == '\t') ++eq;
			if (*eq == '=') {
				line = std::string(key) + " = \"" + value + "\"";
				replaced = true;
			}
		}
		out += line;
		if (nl == std::string::npos) break;
		out += '\n';
		pos = nl + 1;
	}
	if (!replaced) {
		if (!out.empty() && out.back() != '\n') out += '\n';
		out += std::string(key) + " = \"" + value + "\"\n";
	}
	return out;
}

void LoadConfig(const char* text) {
	const std::string enabled = TomlValue(text, "enabled");
	if (enabled == "false") g_config.enabled = false;
	std::string url = TomlValue(text, "server_url");
	while (!url.empty() && url.back() == '/') url.pop_back();
	g_config.serverUrl = url;
	g_config.token = TomlValue(text, "token");
	g_config.name = TomlValue(text, "name");
	const std::string poll = TomlValue(text, "poll_seconds");
	if (!poll.empty()) {
		const int seconds = std::atoi(poll.c_str());
		if (seconds >= 5 && seconds <= 3600) g_config.pollSeconds = seconds;
	}
	g_config.autoClaimPayouts = TomlValue(text, "auto_claim_payouts") == "true";
	g_config.debug = TomlValue(text, "debug") == "true";
}

// ---------------------------------------------------------------------------
// Item snapshots: the escrowed identity of a listed item. Field names and
// the canonical encoding must stay in lockstep with server/ah_server.py
// (validate_snapshot + canonical_snapshot: sorted keys, no spaces).
// ---------------------------------------------------------------------------

bool SnapshotFromItemInfo(const D2RL::Items::ItemInfo& info, ItemSnapshot& out) {
	char code[5] = {};
	std::memcpy(code, &info.code, 4);
	out.code = code;
	// Trim trailing spaces: D2 pads short codes to four characters.
	while (!out.code.empty() && out.code.back() == ' ') out.code.pop_back();
	if (out.code.empty()) return false;
	out.quality = static_cast<int>(info.quality);
	out.qualityRecordId = info.qualityRecordId;
	out.itemLevel = static_cast<int>(info.itemLevel);
	for (int i = 0; i < 3; ++i) {
		out.prefixes[i] = static_cast<int>(info.prefixIds[i]);
		out.suffixes[i] = static_cast<int>(info.suffixIds[i]);
	}
	out.quantity = info.quantity > 0 ? info.quantity : 1;
	out.durability = info.durability;
	out.maximumDurability = info.maximumDurability;
	out.socketCount = static_cast<int>(info.socketCount);
	out.ethereal = (info.stateFlags & D2RL::Items::ItemStateEthereal) != 0;
	out.identified = (info.stateFlags & D2RL::Items::ItemStateIdentified) != 0;
	out.generationSeed = info.generationSeed;
	out.itemSeed = info.itemSeed;
	return true;
}

// qualityRecordId is a LowQualityItems/SetItems/UniqueItems row for
// Inferior/Set/Unique ONLY (item.h: "Do not use this field for other
// qualities") -- the game reports 0 there for everything else, and forcing
// row 0 on a non-record quality contradicts the requested quality and gets
// the create refused. Everything else must use RandomQualityRecord.
std::uint32_t QualityRecordForCreate(const ItemSnapshot& snap) noexcept {
	const bool recordQuality = snap.quality == static_cast<int>(D2RL::Items::Quality::Inferior)
		|| snap.quality == static_cast<int>(D2RL::Items::Quality::Set)
		|| snap.quality == static_cast<int>(D2RL::Items::Quality::Unique);
	return (recordQuality && snap.qualityRecordId >= 0)
		? static_cast<std::uint32_t>(snap.qualityRecordId)
		: D2RL::Items::RandomQualityRecord;
}

// Reads the item-owned magic stat entries and the runeword identity into the
// snapshot in ONE getItemDetails call. The doc pair (getItemDetails on a UI
// or game callback) makes this safe wherever the snapshot is taken; a failed
// read simply leaves stats empty (no capture).
void CaptureItemStats(const D2RL::PluginContext* context, const D2RL::ItemService* items,
	D2RL::ItemHandle handle, ItemSnapshot& snap) noexcept {
	if (items == nullptr || items->getItemDetails == nullptr || handle == D2RL::InvalidItemHandle) return;
	D2RL::Items::ItemDetails details {};
	details.structSize = D2RL::Items::ItemDetailsSize;
	D2RL::Items::ItemStatValue buffer[64] = {};
	if (items->getItemDetails(context, handle, &details, buffer, 64) != D2RL::Items::Result::Success) return;
	const std::uint32_t count = details.statCount < 64 ? details.statCount : 64U;
	for (std::uint32_t k = 0; k < count; ++k) {
		snap.stats.push_back({ static_cast<int>(buffer[k].statId),
			static_cast<int>(buffer[k].layer), static_cast<int>(buffer[k].value) });
	}
	snap.isRuneword = (details.flags & D2RL::Items::ItemDetailRuneword) != 0;
	snap.runewordRecordId = snap.isRuneword ? details.runewordRecordId : -1;
	snap.runewordNameId = snap.isRuneword ? details.runewordNameId : 0;
}

// Full-fidelity capture: base fields (caller ran SnapshotFromItemInfo), the
// stat list and runeword identity (getItemDetails on the parent), and the
// occupied sockets (forEachSocketedItem on the parent's unit handle; each
// child's stats come from getItemDetails through UnitService::toItemHandle --
// the socket enumeration does not allocate item handles). See the struct
// comment in ah_plugin.h for the false return conditions.
bool CaptureSnapshotContents(const D2RL::PluginContext* context, const D2RL::ItemService* items,
	const D2RL::UnitService* units, const D2RL::Items::ItemInfo& info, ItemSnapshot& snap) noexcept {
	if (items != nullptr && D2RL::HasItemServiceField(items, D2RL::ItemServiceDetailsFieldEnd)
		&& info.handle != D2RL::InvalidItemHandle) {
		CaptureItemStats(context, items, info.handle, snap);
	}
	// No services or a details failure must not silently drop a runeword:
	// the native flag is authoritative for "this item is a runeword".
	if ((info.nativeFlags & D2RL::Items::ItemFlagRuneword) != 0 && !snap.isRuneword) {
		AhAppendLog("capture: runeword-flagged item but getItemDetails gave no runeword identity -- refusing");
		return false;
	}
	if (info.socketedItemCount == 0) return true;
	// Socketed contents: every failure below is LOGGED (auction-house.log
	// next to the DLL) -- a silent false here used to surface only as a
	// misleading console message with nothing in any log.
	const bool itemServiceOk = items != nullptr && D2RL::HasItemServiceField(items, D2RL::ItemServiceUnitReadsFieldEnd);
	const bool unitServiceOk = units != nullptr && D2RL::HasUnitServiceField(units, D2RL::UnitServiceToItemHandleFieldEnd);
	if (!itemServiceOk || !unitServiceOk) {
		char line[160] = {};
		std::snprintf(line, sizeof(line),
			"capture: socketed item %s needs socket reads -- item service %s, unit service %s (loader too old?)",
			snap.code.c_str(), itemServiceOk ? "ok" : "MISSING", unitServiceOk ? "ok" : "MISSING");
		AhAppendLog(line);
		return false;
	}
	D2RL::UnitHandle parentUnit = info.unit;
	if (parentUnit == D2RL::InvalidUnitHandle && units->handleFromItem != nullptr) {
		// The loader did not fill ItemInfo.unit for this item: resolve the
		// parent's unit handle from the item handle instead.
		if (units->handleFromItem(context, info.handle, &parentUnit) != D2RL::Units::Result::Success) {
			parentUnit = D2RL::InvalidUnitHandle;
		}
	}
	if (parentUnit == D2RL::InvalidUnitHandle) {
		AhAppendLog("capture: socketed parent has no unit handle (ItemInfo.unit zero) -- refusing");
		return false;
	}
	struct ChildCapture {
		ItemSnapshot* parent;
		const D2RL::PluginContext* context;
		const D2RL::ItemService* items;
		const D2RL::UnitService* units;
		bool complete = true;
	} capture { &snap, context, items, units, true };
	const auto childCallback = [](const D2RL::PluginContext* childContext, const D2RL::Items::ItemInfo* child,
		std::uint32_t socketIndex, void* userData) noexcept -> D2RL::Units::Visit {
		auto* state = static_cast<ChildCapture*>(userData);
		if (child == nullptr) return D2RL::Units::Visit::Continue;
		ItemSnapshot childSnap;
		if (!SnapshotFromItemInfo(*child, childSnap)) {
			state->complete = false;
			return D2RL::Units::Visit::Continue;
		}
		if (state->units != nullptr && child->unit != D2RL::InvalidUnitHandle) {
			D2RL::ItemHandle childHandle = D2RL::InvalidItemHandle;
			if (state->units->toItemHandle(childContext, child->unit, &childHandle) == D2RL::Units::Result::Success
				&& childHandle != D2RL::InvalidItemHandle) {
				CaptureItemStats(childContext, state->items, childHandle, childSnap);
			}
		}
		state->parent->sockets.push_back(SocketEntry { static_cast<int>(socketIndex), std::move(childSnap) });
		return D2RL::Units::Visit::Continue;
	};
	const D2RL::Items::Result enumerated = items->forEachSocketedItem(context, parentUnit, +childCallback, &capture, nullptr);
	if (enumerated != D2RL::Items::Result::Success || !capture.complete
		|| snap.sockets.size() != info.socketedItemCount) {
		char line[192] = {};
		std::snprintf(line, sizeof(line),
			"capture: socket enumeration for %s failed (code %u, captured %zu of %u contents%s)",
			snap.code.c_str(), static_cast<unsigned>(enumerated), snap.sockets.size(),
			info.socketedItemCount, capture.complete ? "" : ", a child snapshot was unreadable");
		AhAppendLog(line);
		return false;
	}
	std::sort(snap.sockets.begin(), snap.sockets.end(),
		[](const SocketEntry& a, const SocketEntry& b) { return a.socketIndex < b.socketIndex; });
	if (g_config.debug) {
		char line[96] = {};
		std::snprintf(line, sizeof(line),
			"capture: %s carries %zu socket content(s)", snap.code.c_str(), snap.sockets.size());
		AhAppendLog(line);
	}
	return true;
}

// ---------------------------------------------------------------------------
// Sync cache: what the last successful sync taught us about the server side.
// ---------------------------------------------------------------------------

// Market rows for the panel (the 10 rows it can show), refreshed by each
// browse; also the click-to-select state.

bool WasNotified(const std::vector<long long>& list, long long id) {
	for (const long long entry : list) {
		if (entry == id) return true;
	}
	return false;
}

void MarkNotified(std::vector<long long>& list, long long id) {
	list.push_back(id);
}

// ---------------------------------------------------------------------------
// Blocking HTTP, done by the plugin itself (WinHTTP, a system library).
// Deliberately NOT D2RLoader's HttpService: the loader's service only allows
// plain http:// for localhost, which would force TLS on a home LAN.
// The session bypasses the system proxy (WINHTTP_ACCESS_TYPE_NO_PROXY), so
// the host must be directly reachable; the request target is the path only.
// https:// still uses normal certificate validation.
// ---------------------------------------------------------------------------

std::wstring Widen(const std::string& text) {
	if (text.empty()) return std::wstring();
	const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
	std::wstring wide(static_cast<std::size_t>(size), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
	return wide;
}

// Splits "http(s)://host[:port]/base/path". IPv6 literals unsupported (the
// AH runs on a LAN host name or IPv4); https keeps default cert checks.
bool ParseServerUrl(bool& secure, std::wstring& host, INTERNET_PORT& port, std::wstring& basePath) {
	const std::string& url = g_config.serverUrl;
	std::string rest;
	if (url.rfind("https://", 0) == 0) {
		secure = true;
		rest = url.substr(8);
	} else if (url.rfind("http://", 0) == 0) {
		secure = false;
		rest = url.substr(7);
	} else {
		return false;
	}
	std::string hostPort = rest;
	basePath.clear();  // a bare host gets no prefix: "/v1/x", never "//v1/x"
	const std::size_t slash = rest.find('/');
	if (slash != std::string::npos) {
		hostPort = rest.substr(0, slash);
		basePath = Widen(rest.substr(slash));
	}
	port = secure ? 443 : 80;
	const std::size_t colon = hostPort.rfind(':');
	if (colon != std::string::npos) {
		const int parsed = std::atoi(hostPort.c_str() + colon + 1);
		if (parsed > 0 && parsed < 65536) port = static_cast<INTERNET_PORT>(parsed);
		hostPort = hostPort.substr(0, colon);
	}
	if (hostPort.empty()) return false;
	host = Widen(hostPort);
	return true;
}

HttpResult BlockingHttp(D2RL::Http::Method method, const std::string& pathAndQuery, const std::string& body) {
	HttpResult out;
	bool secure = false;
	std::wstring host;
	INTERNET_PORT port = 80;
	std::wstring basePath;
	if (!ParseServerUrl(secure, host, port, basePath)) {
		out.error = "bad server_url (expected http(s)://host[:port])";
		return out;
	}
	{
		char dbg[512] = {};
		std::snprintf(dbg, sizeof(dbg), "http: url=%s host=%ls port=%u basePath=%ls",
			g_config.serverUrl.c_str(), host.c_str(), (unsigned)port, basePath.c_str());
		AhAppendLog(dbg);
	}

	const HINTERNET session = WinHttpOpen(L"auction-house-d2r/0.1", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if (session == nullptr) {
		out.error = "WinHttpOpen failed (err " + std::to_string(GetLastError()) + ")";
		return out;
	}
	WinHttpSetTimeouts(session, 5000, 5000, 5000, 15000);
	const HINTERNET connection = WinHttpConnect(session, host.c_str(), port, 0);
	{
		char dbg[256] = {};
		std::snprintf(dbg, sizeof(dbg), "http: connect for host=%ls port=%u -> %s",
			host.c_str(), (unsigned)port, connection != nullptr ? "ok" : "failed");
		AhAppendLog(dbg);
	}
	// The request target is the path only (basePath + pathAndQuery).
	// The session bypasses the proxy (see above), so WinHTTP sends the
	// path as the request target. An absolute URI here made the request
	// go out with the whole URI as the request-target ("/http://host:port/path"),
	// so the server saw a bogus path and 404'd.
	const std::wstring target = basePath + Widen(pathAndQuery);
	const HINTERNET request = connection == nullptr ? nullptr : WinHttpOpenRequest(
		connection,
		method == D2RL::Http::Method::Get ? L"GET" : L"POST",
		target.c_str(),
		nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
		secure ? WINHTTP_FLAG_SECURE : 0);
	if (request == nullptr) {
		{
			char dbg[256] = {};
			std::snprintf(dbg, sizeof(dbg), "http: connect failed for host=%ls port=%u err=%u",
				host.c_str(), (unsigned)port, (unsigned)GetLastError());
			AhAppendLog(dbg);
		}
		out.error = "connect failed (err " + std::to_string(GetLastError()) + ") -- is the server up at " + g_config.serverUrl + "?";
		if (connection != nullptr) WinHttpCloseHandle(connection);
		WinHttpCloseHandle(session);
		return out;
	}

	std::wstring headers = L"Authorization: Bearer " + Widen(g_config.token) + L"\r\nContent-Type: application/json\r\n";
	{
		char dbg[512] = {};
		std::snprintf(dbg, sizeof(dbg), "http: send target=%ls bodyLen=%u",
			target.c_str(), (unsigned)body.size());
		AhAppendLog(dbg);
	}
	const BOOL sent = WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1),
		body.empty() ? nullptr : const_cast<char*>(body.data()),
		static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
	if (!sent) {
		out.error = "send failed (err " + std::to_string(GetLastError()) + ")";
	} else if (WinHttpReceiveResponse(request, nullptr)) {
		DWORD status = 0;
		DWORD size = sizeof(status);
		if (WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
			WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
			out.status = static_cast<long>(status);
		}
		char buffer[8192];
		DWORD available = 0;
		DWORD read = 0;
		while (WinHttpQueryDataAvailable(request, &available) && available > 0 && out.body.size() < 8u * 1024u * 1024u) {
			if (available > sizeof(buffer)) available = sizeof(buffer);
			if (!WinHttpReadData(request, buffer, available, &read) || read == 0) break;
			out.body.append(buffer, read);
		}
		out.ok = out.status >= 200 && out.status < 300;
		if (!out.ok) out.error = "http " + std::to_string(out.status);
	} else {
		out.error = "receive failed (err " + std::to_string(GetLastError()) + ")";
	}

	WinHttpCloseHandle(request);
	WinHttpCloseHandle(connection);
	WinHttpCloseHandle(session);
	return out;
}

// ---------------------------------------------------------------------------
// Console feedback from the worker thread: WriteConsoleMessage is a UI-side
// call, so messages hop through a UI task. The task owns its heap string.
// Everything also lands in auction-house.log NEXT TO THE DLL, so field-test
// results can be copied instead of retyped from the game chat (VTSTech,
// 2026-12-15: "i can't actually copy from the in game chat").
// ---------------------------------------------------------------------------

void AhAppendLog(const char* message) noexcept {
	static char path[MAX_PATH] = {};
	static bool pathResolved = false;
	EnterCriticalSection(&g_logLock);
	if (!pathResolved) {
		pathResolved = true;
		// Resolve once: the log lives next to the plugin's own DLL.
		HMODULE module = nullptr;
		if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
				| GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCSTR>(&AhAppendLog), &module)
			&& module != nullptr) {
			const DWORD length = GetModuleFileNameA(module, path, MAX_PATH);
			if (length > 0 && length < MAX_PATH) {
				char* slash = std::strrchr(path, '\\');
				if (slash == nullptr) slash = std::strrchr(path, '/');
				if (slash != nullptr) {
					slash[1] = '\0';
					std::strcat(path, "auction-house.log");
				} else {
					path[0] = '\0';
				}
			} else {
				path[0] = '\0';
			}
		}
	}
	if (path[0] != '\0') {
		if (FILE* file = std::fopen(path, "a")) {
			char stamp[32] = {};
			const std::time_t now = std::time(nullptr);
			std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
			std::fprintf(file, "[%s] %s\n", stamp, message);
			std::fclose(file);
		}
	}
	LeaveCriticalSection(&g_logLock);
}

// ---------------------------------------------------------------------------
// Display-name sanitation: game tooltips carry D2 color-code sequences.
// ---------------------------------------------------------------------------

// Strips the D2 color codes from a tooltip line -- D2R writes the leads as
// Private Use Area glyphs (U+E07E plus a color digit is the known form, but
// field testing showed glyph variants the exact match missed, riding into
// stored names as an invisible "extra space"), so EVERY PUA glyph
// (U+E000..U+F8FF -- UTF-8 lead byte 0xEE) is dropped; classic D2 used
// \xFF 'c' digit. Control characters go too. Field finding (2026-12-22):
// grid-item tooltips can START with a color-code-only line, so the raw
// first line ("3") is not a name. Returns false when nothing letter-bearing
// remains; the caller then scans further tooltip lines or omits the name
// and lets the server resolve it.
bool AhCleanItemName(const char* raw, std::string& out) noexcept {
	out.clear();
	const unsigned char* p = reinterpret_cast<const unsigned char*>(raw != nullptr ? raw : "");
	while (*p != 0) {
		if (p[0] == 0xEE && p[1] != 0 && p[2] != 0) {
			p += 3;  // a PUA glyph (U+E000..U+F8FF): the D2R color lead...
			if (*p >= '0' && *p <= '9') ++p;  // ...plus its color digit
			continue;
		}
		if (p[0] == 0xFF && p[1] == 'c' && p[2] >= '0' && p[2] <= '9') {
			p += 3;  // classic \xFF c + digit
			continue;
		}
		if (*p < 0x20 || *p == 0x7F) {
			++p;
			continue;
		}
		out.push_back(static_cast<char>(*p));
		++p;
	}
	while (!out.empty() && out.front() == ' ') out.erase(out.begin());
	while (!out.empty() && out.back() == ' ') out.pop_back();
	bool hasLetter = false;
	for (const char c : out) {
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || static_cast<unsigned char>(c) >= 0x80) {
			hasLetter = true;
			break;
		}
	}
	if (!hasLetter) out.clear();
	return hasLetter;
}

// ---------------------------------------------------------------------------
// Item create specs: recreate a snapshot exactly (deterministic), and
// best-effort affix re-apply after a bare-base recreation.
// ---------------------------------------------------------------------------
// Build a recreation spec from a snapshot. deterministic=true forces the
// stored seed pair; minimal=true drops affixes/seeds/sockets (bare base at
// the original quality) for the last-resort tier.
D2RL::Items::ItemCreateSpec MakeItemSpecFromSnapshot(const ItemSnapshot& snap, bool deterministic, bool minimal) noexcept {
	D2RL::Items::ItemCreateSpec spec {};
	spec.structSize = D2RL::Items::ItemCreateSpecSize;
	const std::string padded = snap.code + "    ";
	std::memcpy(&spec.code, padded.c_str(), 4);
	spec.quality = static_cast<D2RL::Items::Quality>(snap.quality);
	spec.qualityRecordId = QualityRecordForCreate(snap);
	// Unique rows are once-per-game unless the plugin allows a duplicate
	// (ItemCreateSpec::flags, AllowDuplicateUnique). Recreating a snapshot
	// implies the row may already exist in this game.
	if (snap.quality == static_cast<int>(D2RL::Items::Quality::Unique)) {
		spec.flags |= D2RL::Items::ItemCreateFlagBit(D2RL::Items::ItemCreateFlag::AllowDuplicateUnique);
	}
	spec.itemLevel = snap.itemLevel > 0 ? static_cast<std::uint32_t>(snap.itemLevel) : 1;
	// For a completed runeword, ItemInfo.prefixIds[0] carries the game's
	// runeword NAME string ID, not a magic prefix (item.h). Forcing it would
	// ask createItem for a bogus prefix id -- runeword bases are Normal or
	// Superior with no affixes anyway, and the runeword identity is restored
	// by filling the sockets (the last rune re-forms it).
	const bool runeword = snap.isRuneword;
	if (!minimal) {
		for (int k = 0; k < 3; ++k) {
			spec.prefixIds[k] = runeword ? 0U : static_cast<std::uint32_t>(snap.prefixes[k]);
			spec.suffixIds[k] = runeword ? 0U : static_cast<std::uint32_t>(snap.suffixes[k]);
		}
		if (deterministic) {
			spec.seedMode = D2RL::Items::SeedMode::Deterministic;
			spec.generationSeed = snap.generationSeed;
			spec.itemSeed = snap.itemSeed;
		}
		// The loader refuses an EXPLICIT quantity on a non-stackable item
		// (field-proven: canary qty1 = InvalidArgument while the DefaultValue
		// baseline committed). Pass the snapshot count only for real stacks
		// (>1); a count of 1 is indistinguishable from non-stackable, so use
		// the game default.
		spec.quantity = snap.quantity > 1 ? static_cast<std::uint32_t>(snap.quantity) : D2RL::Items::DefaultValue;
		spec.durability = snap.maximumDurability > 0
			? static_cast<std::uint32_t>(snap.durability) : D2RL::Items::DefaultValue;
		spec.socketCount = static_cast<std::uint32_t>(snap.socketCount);
		spec.stateFlags = (snap.identified ? D2RL::Items::ItemStateIdentified : 0U)
			| (snap.ethereal ? D2RL::Items::ItemStateEthereal : 0U);
	} else {
		spec.quantity = snap.quantity > 1 ? static_cast<std::uint32_t>(snap.quantity) : D2RL::Items::DefaultValue;
		spec.durability = D2RL::Items::DefaultValue;
		spec.stateFlags = (snap.identified ? D2RL::Items::ItemStateIdentified : 0U)
			| (snap.ethereal ? D2RL::Items::ItemStateEthereal : 0U);
	}
	spec.destination.structSize = D2RL::Items::ItemDestinationSize;
	spec.destination.container = D2RL::Items::ItemContainer::Inventory;
	spec.destination.placement = D2RL::Items::Placement::Automatic;
	return spec;
}

// Best-effort affix re-apply after a bare-base recreation (augmentItemAffix
// is the SDK's designed affix-add path and is free with an invalid payment).
// Never fatal: the item already exists; this only restores its magic name.
void AugmentSnapshotAffixes(const D2RL::PluginContext* context, const D2RL::ItemService* items,
	D2RL::PlayerHandle player, D2RL::ItemHandle item, const ItemSnapshot& snap) noexcept {
	if (items == nullptr || items->augmentItemAffix == nullptr) return;
	// A runeword snapshot's prefix slots carry the runeword name string ID,
	// not affix ids -- there is nothing to re-apply on a runeword base.
	if (snap.isRuneword) return;
	for (int k = 0; k < 3; ++k) {
		for (int side = 0; side < 2; ++side) {
			const int id = side == 0 ? snap.prefixes[k] : snap.suffixes[k];
			if (id <= 0) continue;
			D2RL::Items::AffixAugmentRequest request {};
			request.structSize     = D2RL::Items::AffixAugmentRequestSize;
			request.player         = player;
			request.item           = item;
			request.paymentItem    = D2RL::InvalidItemHandle;
			request.paymentQuantity = 0;
			request.selection      = D2RL::Items::AffixSelection::ExplicitId;
			request.kind           = side == 0 ? D2RL::Items::AffixKind::Prefix : D2RL::Items::AffixKind::Suffix;
			request.affixId        = static_cast<std::uint32_t>(id);
			D2RL::Items::AffixAugmentResult augmentResult {};
			augmentResult.structSize = D2RL::Items::AffixAugmentResultSize;
			const D2RL::Items::Result res = items->augmentItemAffix(context, &request, &augmentResult);
			if (res != D2RL::Items::Result::Success) {
				char message[96] = {};
				std::snprintf(message, sizeof(message),
					"auction-house: affix re-apply refused (slot %d, side %s, id %d, code %u, reason %u)",
					k, side == 0 ? "prefix" : "suffix", id, static_cast<unsigned>(res),
					static_cast<unsigned>(augmentResult.failure));
				context->LogError(message);
				AhAppendLog(message);
			}
		}
	}
}

// Recreation spec for the junk-carrier's restore output. The sacrifice is
// plain by predicate (no affixes/sockets/ethereal), so a Normal-quality
// random-seed recreation is correct regardless of what quality the game
// reports for misc items -- potions can report Unknown, which createItem
// refuses as a requested quality (v0.9.8's "no-carrier" cousin).
D2RL::Items::ItemCreateSpec MakePlainRestoreSpec(const ItemSnapshot& snap) noexcept {
	D2RL::Items::ItemCreateSpec spec {};
	spec.structSize = D2RL::Items::ItemCreateSpecSize;
	const std::string padded = snap.code + "    ";
	std::memcpy(&spec.code, padded.c_str(), 4);
	spec.quality = D2RL::Items::Quality::Normal;
	spec.qualityRecordId = D2RL::Items::RandomQualityRecord;
	spec.itemLevel = snap.itemLevel > 0 ? static_cast<std::uint32_t>(snap.itemLevel) : 1;
	spec.seedMode = D2RL::Items::SeedMode::Random;
	spec.quantity = snap.quantity > 0 ? static_cast<std::uint32_t>(snap.quantity) : D2RL::Items::DefaultValue;
	spec.durability = D2RL::Items::DefaultValue;
	spec.destination.structSize = D2RL::Items::ItemDestinationSize;
	spec.destination.container = D2RL::Items::ItemContainer::Inventory;
	spec.destination.placement = D2RL::Items::Placement::Automatic;
	return spec;
}

// ---------------------------------------------------------------------------
// Socketed-content recreation: create each child from its snapshot, then
// insert it into the parent's socket. Runs on the authoritative game thread
// right after the parent committed (parent must be in the inventory -- the
// loader refuses socket inserts elsewhere).
// ---------------------------------------------------------------------------

// Sets the identified flag via editItem when a recreation came back
// unidentified (field finding 2026-12-22, claim #7: createItem with
// ItemStateIdentified, then the socket inserts -- one of which runs the
// game's socket command -- and the item reports identified=0). No-op when
// the item already matches; never fatal (the drift verify reports honestly
// if the edit is refused).
void EnsureIdentified(const D2RL::PluginContext* context, const D2RL::ItemService* items,
	D2RL::PlayerHandle player, D2RL::ItemHandle item, bool wantIdentified) noexcept {
	if (!wantIdentified || items == nullptr || items->editItem == nullptr
		|| item == D2RL::InvalidItemHandle) return;
	D2RL::Items::ItemInfo info {};
	info.structSize = D2RL::Items::ItemInfoSize;
	if (items->getItemInfo(context, item, &info) != D2RL::Items::Result::Success) return;
	if ((info.stateFlags & D2RL::Items::ItemStateIdentified) != 0) return;
	D2RL::Items::ItemEdit edit {};
	edit.structSize = D2RL::Items::ItemEditSize;
	edit.fields = D2RL::Items::EditFieldBit(D2RL::Items::EditField::Identified);
	edit.stateFlags = D2RL::Items::ItemStateIdentified;
	const D2RL::Items::Result edited = items->editItem(context, player, item, &edit);
	char line[96] = {};
	std::snprintf(line, sizeof(line), "auction-house: identify repair after recreation = code %u",
		static_cast<unsigned>(edited));
	AhAppendLog(line);
}

bool InsertSocketChildren(const D2RL::PluginContext* context, const D2RL::ItemService* items,
	D2RL::PlayerHandle player, D2RL::ItemHandle parent, D2RL::UnitHandle parentUnit,
	const ItemSnapshot& snap) noexcept {
	if (snap.sockets.empty()) return true;
	if (items == nullptr || !D2RL::HasItemServiceField(items, D2RL::ItemServiceRequiredSize)
		|| parentUnit == D2RL::InvalidUnitHandle) {
		AhAppendLog("auction-house: socket restore unavailable (services too old or no parent unit)");
		return false;
	}
	// Ascending socket order: "Exact can name only the next empty socket".
	std::vector<std::size_t> order(snap.sockets.size());
	for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
	std::sort(order.begin(), order.end(), [&snap](std::size_t a, std::size_t b) {
		return snap.sockets[a].socketIndex < snap.sockets[b].socketIndex;
	});
	for (const std::size_t i : order) {
		const SocketEntry& entry = snap.sockets[i];
		D2RL::Items::ItemCreateSpec childSpec = MakeItemSpecFromSnapshot(entry.item, true, false);
		D2RL::ItemHandle child = D2RL::InvalidItemHandle;
		const D2RL::Items::Result created = items->createItem(context, player, &childSpec, &child);
		if (created != D2RL::Items::Result::Success || child == D2RL::InvalidItemHandle) {
			char line[128] = {};
			std::snprintf(line, sizeof(line),
				"auction-house: socket child create refused (index %d, code %u)",
				entry.socketIndex, static_cast<unsigned>(created));
			AhAppendLog(line);
			return false;
		}
		// One insert per transaction: the loader runs direct inserts in
		// request order and lets at most one insert per operation use the
		// game's socket command (which is what re-forms a runeword when the
		// last socket fills). Exact names this child's recorded socket.
		D2RL::Items::ExistingItemOperation operation {};
		operation.structSize = D2RL::Items::ExistingItemOperationPlaceFieldEnd;
		operation.kind = D2RL::Items::ExistingItemOperationKind::Place;
		operation.item = child;
		operation.place.structSize = D2RL::Items::ItemPlaceSize;
		operation.place.owner = parentUnit;
		operation.place.container = D2RL::Items::ItemContainer::Socket;
		operation.place.placement = D2RL::Items::Placement::Exact;
		operation.place.x = static_cast<std::uint32_t>(entry.socketIndex);
		D2RL::Items::ExistingItemTransaction transaction {};
		transaction.structSize = D2RL::Items::ExistingItemTransactionSize;
		transaction.player = player;
		transaction.operationCount = 1;
		transaction.operations = &operation;
		D2RL::Items::ExistingItemTransactionResult result {};
		result.structSize = D2RL::Items::ExistingItemTransactionResultSize;
		const D2RL::Items::Result placed = items->executeExistingItemTransaction(context, &transaction, &result);
		if (placed != D2RL::Items::Result::Success || result.committedOperationCount != 1) {
			char line[160] = {};
			std::snprintf(line, sizeof(line),
				"auction-house: socket insert refused (index %d, code %u, committed %u, failure %u)",
				entry.socketIndex, static_cast<unsigned>(placed),
				result.committedOperationCount, result.failureIndex);
			AhAppendLog(line);
			items->destroyItem(context, player, child, D2RL::Items::SocketedItemPolicy::RejectIfNotEmpty);
			return false;
		}
	}
	return true;
}
