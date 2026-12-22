// The item snapshot core: the escrowed identity of a listed item, its
// canonical JSON encoding, fingerprint, parser and deep equality. Kept free
// of SDK and Windows includes so the test harness can build and check the
// exact same canonical bytes the plugin emits (tests/snapshot_dump.cpp).
//
// Field names and the canonical encoding must stay in lockstep with
// server/ah_server.py (validate_snapshot + canonical_snapshot: sorted keys,
// no spaces, recursive json.dumps).
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "ah_json.h"
#include "ah_sha256.h"

struct ItemSnapshot;
// One occupied socket: the zero-based socket index plus the full snapshot of
// the inserted item (jewel, rune, gem). Empty sockets are implied by the
// parent's socket_count. Socket children are captured one level deep: D2
// socket contents (jewels/runes/gems) cannot themselves hold sockets. The
// definition follows ItemSnapshot (the vector member accepts the incomplete
// type; the by-value child needs the completed struct).
struct SocketEntry;
struct ItemSnapshot {
	std::string code;
	int  quality = 2;
	int  qualityRecordId = -1;
	int  itemLevel = 1;
	int  prefixes[3] = { 0, 0, 0 };
	int  suffixes[3] = { 0, 0, 0 };
	int  quantity = 1;
	int  durability = 0;
	int  maximumDurability = 0;
	int  socketCount = 0;
	bool ethereal = false;
	bool identified = false;
	unsigned generationSeed = 0;
	unsigned itemSeed = 0;
	// Item-owned magic stat entries from getItemDetails: the affix VALUES
	// (+2 vs +3 strength) that the ID lists alone cannot pin. Empty for
	// snapshots taken before v0.11.3. For a completed runeword this list is
	// the runeword's stat list (the runeword base has no magic affixes).
	std::vector<std::array<int, 3>> stats;
	// Occupied sockets, ascending by socket index. Captured with
	// forEachSocketedItem (SDK 0.6.0); absent for plain items.
	std::vector<SocketEntry> sockets;
	// Completed runeword identity from getItemDetails (ItemDetailRuneword):
	// the Runes row and the game's runeword name string ID. isRuneword is
	// false unless the game flagged the item; recordId is the zero-based
	// Runes row (or -1 when the row lookup failed).
	bool     isRuneword = false;
	int      runewordRecordId = -1;
	unsigned runewordNameId = 0;
};
struct SocketEntry {
	int          socketIndex = 0;
	ItemSnapshot item;
};

// Canonical JSON: sorted keys, no spaces -- byte-identical to the server's
// json.dumps(clean, sort_keys=True, separators=(',',':')) over the validated
// snapshot, so the SHA-256 fingerprints match on both sides. Absent keys:
// stats/sockets empty and no runeword emit nothing (old snapshots keep their
// old fingerprint).
inline void AppendSnapshotJson(std::string& out, const ItemSnapshot& snap) {
	auto appendIds = [&out](const int (&ids)[3]) {
		out.push_back('[');
		out += std::to_string(ids[0]);
		out.push_back(',');
		out += std::to_string(ids[1]);
		out.push_back(',');
		out += std::to_string(ids[2]);
		out.push_back(']');
	};
	out.push_back('{');
	out += "\"code\":";
	ahjson::AppendEscaped(out, snap.code.c_str());
	out += ",\"durability\":" + std::to_string(snap.durability);
	out += ",\"ethereal\":";
	out += snap.ethereal ? "true" : "false";
	out += ",\"generation_seed\":" + std::to_string(static_cast<long long>(snap.generationSeed));
	out += ",\"identified\":";
	out += snap.identified ? "true" : "false";
	out += ",\"item_level\":" + std::to_string(snap.itemLevel);
	out += ",\"item_seed\":" + std::to_string(static_cast<long long>(snap.itemSeed));
	out += ",\"maximum_durability\":" + std::to_string(snap.maximumDurability);
	out += ",\"prefixes\":";
	appendIds(snap.prefixes);
	out += ",\"quality\":" + std::to_string(snap.quality);
	out += ",\"quality_record_id\":" + std::to_string(snap.qualityRecordId);
	out += ",\"quantity\":" + std::to_string(snap.quantity);
	// Keys stay alphabetical (sorted-key canonical form shared with the
	// server): quantity < runeword < socket_count < sockets < stats.
	if (snap.isRuneword) {
		out += ",\"runeword\":{\"name_id\":" + std::to_string(static_cast<long long>(snap.runewordNameId))
			+ ",\"record_id\":" + std::to_string(snap.runewordRecordId) + "}";
	}
	out += ",\"socket_count\":" + std::to_string(snap.socketCount);
	if (!snap.sockets.empty()) {
		// Occupied sockets in ascending index order. The array order is part
		// of the canonical fingerprint, so the emission sorts defensively
		// (capture and parse keep the vector sorted; this pins the bytes).
		std::vector<std::size_t> order(snap.sockets.size());
		for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
		std::sort(order.begin(), order.end(), [&snap](std::size_t a, std::size_t b) {
			return snap.sockets[a].socketIndex < snap.sockets[b].socketIndex;
		});
		out += ",\"sockets\":[";
		for (std::size_t i = 0; i < order.size(); ++i) {
			if (i) out.push_back(',');
			out += "{\"item\":";
			AppendSnapshotJson(out, snap.sockets[order[i]].item);
			out += ",\"socket_index\":" + std::to_string(snap.sockets[order[i]].socketIndex) + "}";
		}
		out.push_back(']');
	}
	if (!snap.stats.empty()) {
		out += ",\"stats\":[";
		for (std::size_t i = 0; i < snap.stats.size(); ++i) {
			if (i) out.push_back(',');
			out += "[" + std::to_string(snap.stats[i][0]) + "," + std::to_string(snap.stats[i][1])
				+ "," + std::to_string(snap.stats[i][2]) + "]";
		}
		out.push_back(']');
	}
	out += ",\"suffixes\":";
	appendIds(snap.suffixes);
	out.push_back('}');
}

inline std::string SnapshotFingerprint(const ItemSnapshot& snap) {
	std::string canonical;
	AppendSnapshotJson(canonical, snap);
	return ah::Sha256::Hex(canonical.data(), canonical.size());
}

// Parses a snapshot the server canonicalized (or a plugin captured). The new
// keys are optional; missing means "no sockets / no runeword". Rejects
// structurally broken socket entries (bad index, missing/unreadable child).
inline bool SnapshotFromJson(const ahjson::Value& value, ItemSnapshot& out) {
	out = ItemSnapshot {};
	const ahjson::Value* code = value.Find("code");
	if (code == nullptr || !code->AsText(out.code) || out.code.empty() || out.code.size() > 4) return false;
	// Parse into a long long first: aliasing an int as long long writes 8
	// bytes into 4-byte fields and corrupts adjacent struct members.
	auto getInt = [&](const char* key, int& target, int fallback) {
		long long parsed = fallback;
		const ahjson::Value* found = value.Find(key);
		if (found != nullptr && found->AsInt(parsed)) {
			target = static_cast<int>(parsed);
		} else {
			target = fallback;
		}
	};
	getInt("quality", out.quality, 2);
	getInt("quality_record_id", out.qualityRecordId, -1);
	getInt("item_level", out.itemLevel, 1);
	getInt("quantity", out.quantity, 1);
	getInt("durability", out.durability, 0);
	getInt("maximum_durability", out.maximumDurability, 0);
	getInt("socket_count", out.socketCount, 0);
	if (const ahjson::Value* ids = value.Find("prefixes"); ids != nullptr && ids->type == ahjson::Type::Array && ids->items.size() == 3) {
		for (int i = 0; i < 3; ++i) {
			long long parsed = 0;
			ids->items[i].AsInt(parsed);
			out.prefixes[i] = static_cast<int>(parsed);
		}
	}
	if (const ahjson::Value* ids = value.Find("suffixes"); ids != nullptr && ids->type == ahjson::Type::Array && ids->items.size() == 3) {
		for (int i = 0; i < 3; ++i) {
			long long parsed = 0;
			ids->items[i].AsInt(parsed);
			out.suffixes[i] = static_cast<int>(parsed);
		}
	}
	out.ethereal = value.Find("ethereal") != nullptr && value.Find("ethereal")->boolean;
	out.identified = value.Find("identified") != nullptr && value.Find("identified")->boolean;
	if (const ahjson::Value* seed = value.Find("generation_seed")) {
		long long parsed = 0;
		seed->AsInt(parsed);
		out.generationSeed = static_cast<unsigned>(parsed);
	}
	if (const ahjson::Value* seed = value.Find("item_seed")) {
		long long parsed = 0;
		seed->AsInt(parsed);
		out.itemSeed = static_cast<unsigned>(parsed);
	}
	if (const ahjson::Value* s = value.Find("stats"); s != nullptr && s->type == ahjson::Type::Array) {
		for (const ahjson::Value& entry : s->items) {
			if (entry.type != ahjson::Type::Array || entry.items.size() != 3) continue;
			long long v[3] = { 0, 0, 0 };
			bool ok = true;
			for (int k = 0; k < 3; ++k) ok = ok && entry.items[k].AsInt(v[k]);
			if (ok) out.stats.push_back({ static_cast<int>(v[0]), static_cast<int>(v[1]), static_cast<int>(v[2]) });
		}
	}
	if (const ahjson::Value* runeword = value.Find("runeword"); runeword != nullptr && runeword->type == ahjson::Type::Object) {
		long long parsed = 0;
		if (const ahjson::Value* id = runeword->Find("record_id"); id != nullptr && id->AsInt(parsed)) {
			out.runewordRecordId = static_cast<int>(parsed);
		}
		parsed = 0;
		if (const ahjson::Value* id = runeword->Find("name_id"); id != nullptr && id->AsInt(parsed)) {
			out.runewordNameId = static_cast<unsigned>(parsed);
		}
		// The server only stores the runeword object for a completed
		// runeword; record -1 with a stored name id still means "runeword".
		out.isRuneword = out.runewordNameId != 0 || out.runewordRecordId >= 0;
	}
	if (const ahjson::Value* sockets = value.Find("sockets"); sockets != nullptr && sockets->type == ahjson::Type::Array) {
		for (const ahjson::Value& entry : sockets->items) {
			if (entry.type != ahjson::Type::Object) return false;
			SocketEntry socketEntry;
			if (const ahjson::Value* index = entry.Find("socket_index"); index != nullptr) {
				long long parsed = -1;
				if (!index->AsInt(parsed) || parsed < 0 || parsed > 5) return false;
				socketEntry.socketIndex = static_cast<int>(parsed);
			} else {
				return false;
			}
			if (const ahjson::Value* child = entry.Find("item"); child != nullptr
				&& child->type == ahjson::Type::Object
				&& SnapshotFromJson(*child, socketEntry.item)) {
				out.sockets.push_back(std::move(socketEntry));
			} else {
				return false;
			}
		}
		std::sort(out.sockets.begin(), out.sockets.end(),
			[](const SocketEntry& a, const SocketEntry& b) { return a.socketIndex < b.socketIndex; });
	}
	return true;
}

// Deep equality: every base field, then sockets (recursive on the child
// snapshots), then the runeword identity. Socket entries are compared in
// stored order (both sides sort ascending at capture/parse).
inline bool SnapshotEqual(const ItemSnapshot& a, const ItemSnapshot& b) {
	if (a.code != b.code || a.quality != b.quality || a.qualityRecordId != b.qualityRecordId
		|| a.itemLevel != b.itemLevel || a.quantity != b.quantity
		|| a.durability != b.durability || a.maximumDurability != b.maximumDurability
		|| a.socketCount != b.socketCount || a.ethereal != b.ethereal
		|| a.identified != b.identified || a.generationSeed != b.generationSeed
		|| a.itemSeed != b.itemSeed || a.stats != b.stats
		|| a.isRuneword != b.isRuneword || a.runewordRecordId != b.runewordRecordId
		|| a.runewordNameId != b.runewordNameId
		|| a.sockets.size() != b.sockets.size()) {
		return false;
	}
	for (int k = 0; k < 3; ++k) {
		if (a.prefixes[k] != b.prefixes[k] || a.suffixes[k] != b.suffixes[k]) return false;
	}
	for (std::size_t i = 0; i < a.sockets.size(); ++i) {
		if (a.sockets[i].socketIndex != b.sockets[i].socketIndex
			|| !SnapshotEqual(a.sockets[i].item, b.sockets[i].item)) {
			return false;
		}
	}
	return true;
}

// Stat lists compare as MULTISETS: the game's item-owned list order is not
// canonical (field finding 2026-12-22, claim #7: the ladder's sorted stat
// check passed, then the contents branch failed on order alone).
inline bool StatListsEqual(std::vector<std::array<int, 3>> a, std::vector<std::array<int, 3>> b) {
	std::sort(a.begin(), a.end());
	std::sort(b.begin(), b.end());
	return a == b;
}

// Gameplay-level equality: everything a player experiences (identity,
// affix ids, stat VALUES, sockets, runeword), IGNORING the fields the
// recreation ladder cannot control -- both seeds (the re-roll tier creates
// with random seeds by design), durability/maximum durability (the create
// spec cannot force the maximum; it is derived from a seed roll whose
// stream may differ from the original drop), and the quality record row
// for non-record qualities (a Superior item's row pins its ED/durability
// rolls, but the loader refuses rows in the create spec for that quality --
// field finding 2026-12-22: createItem code 1 on a Superior row). This is
// the fidelity-ladder acceptance standard; SnapshotEqual stays the escrow
// fingerprint standard.
inline bool SnapshotEqualGameplay(const ItemSnapshot& a, const ItemSnapshot& b) {
	// qualityRecordId is only FORCEable through the create spec for Inferior,
	// Set and Unique (QualityRecordForCreate). For every other quality the
	// game assigns the row -- a Superior item's row pins its ED/durability
	// rolls, but the plugin cannot pin it on recreation -- so a row mismatch
	// there must not block delivery (field finding 2026-12-22: claim #7
	// refused forever on an unpinnable Superior row).
	static constexpr int kQualityInferior = 1;
	static constexpr int kQualitySet = 5;
	static constexpr int kQualityUnique = 7;
	const bool rowForced = a.quality == kQualityInferior || a.quality == kQualitySet || a.quality == kQualityUnique;
	if (a.code != b.code || a.quality != b.quality
		|| (rowForced && a.qualityRecordId != b.qualityRecordId)
		|| a.quantity != b.quantity
		|| a.socketCount != b.socketCount || a.ethereal != b.ethereal
		|| a.identified != b.identified || !StatListsEqual(a.stats, b.stats)
		|| a.isRuneword != b.isRuneword || a.runewordRecordId != b.runewordRecordId
		|| a.runewordNameId != b.runewordNameId
		|| a.sockets.size() != b.sockets.size()) {
		return false;
	}
	for (int k = 0; k < 3; ++k) {
		if (a.prefixes[k] != b.prefixes[k] || a.suffixes[k] != b.suffixes[k]) return false;
	}
	for (std::size_t i = 0; i < a.sockets.size(); ++i) {
		if (a.sockets[i].socketIndex != b.sockets[i].socketIndex
			|| !SnapshotEqualGameplay(a.sockets[i].item, b.sockets[i].item)) {
			return false;
		}
	}
	return true;
}
