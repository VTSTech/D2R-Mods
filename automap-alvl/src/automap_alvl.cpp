// vtstech-automap-alvl: D2R 1.4.2 plugin that shows the area level next to
// the level name on the Automap's top-right info, like the old
// d2rl-area-level-display (written for D2RLoader 1.3.1) did.
//
// The top-right info is the InfoText text box of the game's HUDWarnings panel
// (data/global/ui/layouts/hudwarningshd.json): one value per line, for
// example the clock, the area name and the game type. On each client update
// the plugin reads that text box, finds the line with the current area's
// name, and appends " (<aLvl>)" to it through the Widget service. Towns show
// no number. Reports go to the plugin log file; the arealevel console
// command only triggers them.

#include <D2RLPlugin/api.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Config  = D2RL::Config;
namespace Widgets = D2RL::Widgets;
namespace Threads = D2RL::Threads;
namespace Units   = D2RL::Units;
namespace Tables  = D2RL::DataTables;
namespace Strings = D2RL::Localization;
using D2RL::PluginContext;

static constexpr char PluginPrefix[]  = "vtstech-automap-alvl";
static constexpr char PluginVersion[] = "0.1.4";

static constexpr char EnabledKey[] = "vtstech-automap-alvl.enabled";
static constexpr char DebugKey[]   = "vtstech-automap-alvl.debug";
static constexpr char PollMsKey[]  = "vtstech-automap-alvl.poll_ms";

// The Automap top-right info (data/global/ui/layouts/hudwarningshd.json): the
// HUDWarnings panel holds the multi-line InfoText text box.
static constexpr char HudWarningsPanelName[] = "HUDWarnings";
static constexpr char HudWarningsPanelType[] = "HUDWarningsPanel";
static constexpr char InfoTextName[]         = "InfoText";
static constexpr char TextBoxWidgetType[]    = "TextBoxWidget";
// The large area name the game shows when the player enters it ("Entering
// The Cold Plains"): the fallback source of the area's display name.
static constexpr char LevelNamePanelName[] = "HUDLevelNames";
static constexpr char LevelNamePanelType[] = "LevelNamePanel";
static constexpr char LevelNameTextName[]  = "NameText";

// The widgets of the two layouts, by name. D2RLoader cannot visit a tree in
// which a name is not unique below its parent (HUDWarnings has two
// QuantityWarningWrapper children), but it finds a widget by name.
static constexpr const char* HudWarningsWidgetNames[] = {
	"BatteryInfoTextWrapper", "BatteryInfoText", "InfoTextWrapper",        "InfoText", "TerrorZoneInfoTextWrapper", "TerrorZoneInfoText",
	"QuantityWarningWrapper", "HostileWarning",  "DurabilityWarning",      "QuantityWarning",
};
static constexpr const char* HudLevelNamesWidgetNames[] = {"NameText", "DesecratedText"};

// The stock town levels: their names show no area level.
static constexpr uint32_t StockTownLevels[] = {1, 40, 75, 103, 109};

// The stock levels of the game (Levels.txt, 137 rows): the level id, the key
// of the level's name in the game text (the levels.json string table), and
// its English text. The game text gives the name in the player's language;
// the English text is the fallback. For 19 renamed levels the key is the
// legacy name, for example "Chaos Sanctum" for The Chaos Sanctuary.
struct StockLevelName {
	uint32_t    id;
	const char* key;
	const char* text;
};
static constexpr StockLevelName StockLevelNames[] = {
	{ 1, "Rogue Encampment", "Rogue Encampment" },
	{ 2, "Blood Moor", "Blood Moor" },
	{ 3, "Cold Plains", "Cold Plains" },
	{ 4, "Stony Field", "Stony Field" },
	{ 5, "Dark Wood", "Dark Wood" },
	{ 6, "Black Marsh", "Black Marsh" },
	{ 7, "Tamoe Highland", "Tamoe Highland" },
	{ 8, "Den of Evil", "Den of Evil" },
	{ 9, "Cave Level 1", "Cave Level 1" },
	{ 10, "Underground Passage Level 1", "Underground Passage Level 1" },
	{ 11, "Hole Level 1", "Hole Level 1" },
	{ 12, "Pit Level 1", "Pit Level 1" },
	{ 13, "Cave Level 2", "Cave Level 2" },
	{ 14, "Underground Passage Level 2", "Underground Passage Level 2" },
	{ 15, "Hole Level 2", "Hole Level 2" },
	{ 16, "Pit Level 2", "Pit Level 2" },
	{ 17, "Burial Grounds", "Burial Grounds" },
	{ 18, "Crypt", "Crypt" },
	{ 19, "Mausoleum", "Mausoleum" },
	{ 20, "Forgotten Tower", "Forgotten Tower" },
	{ 21, "Tower Cellar Level 1", "Tower Cellar Level 1" },
	{ 22, "Tower Cellar Level 2", "Tower Cellar Level 2" },
	{ 23, "Tower Cellar Level 3", "Tower Cellar Level 3" },
	{ 24, "Tower Cellar Level 4", "Tower Cellar Level 4" },
	{ 25, "Tower Cellar Level 5", "Tower Cellar Level 5" },
	{ 26, "Monastery Gate", "Monastery Gate" },
	{ 27, "Outer Cloister", "Outer Cloister" },
	{ 28, "Barracks", "Barracks" },
	{ 29, "Jail Level 1", "Jail Level 1" },
	{ 30, "Jail Level 2", "Jail Level 2" },
	{ 31, "Jail Level 3", "Jail Level 3" },
	{ 32, "Inner Cloister", "Inner Cloister" },
	{ 33, "Cathedral", "Cathedral" },
	{ 34, "Catacombs Level 1", "Catacombs Level 1" },
	{ 35, "Catacombs Level 2", "Catacombs Level 2" },
	{ 36, "Catacombs Level 3", "Catacombs Level 3" },
	{ 37, "Catacombs Level 4", "Catacombs Level 4" },
	{ 38, "Tristram", "Tristram" },
	{ 39, "Moo Moo Farm", "The Secret Cow Level" },
	{ 40, "Lut Gholein", "Lut Gholein" },
	{ 41, "Rocky Waste", "Rocky Waste" },
	{ 42, "Dry Hills", "Dry Hills" },
	{ 43, "Far Oasis", "Far Oasis" },
	{ 44, "Lost City", "Lost City" },
	{ 45, "Valley of Snakes", "Valley of Snakes" },
	{ 46, "Canyon of the Magi", "Canyon of the Magi" },
	{ 47, "Sewers Level 1", "Sewers Level 1" },
	{ 48, "Sewers Level 2", "Sewers Level 2" },
	{ 49, "Sewers Level 3", "Sewers Level 3" },
	{ 50, "Harem Level 1", "Harem Level 1" },
	{ 51, "Harem Level 2", "Harem Level 2" },
	{ 52, "Palace Cellar Level 1", "Palace Cellar Level 1" },
	{ 53, "Palace Cellar Level 2", "Palace Cellar Level 2" },
	{ 54, "Palace Cellar Level 3", "Palace Cellar Level 3" },
	{ 55, "Stony Tomb Level 1", "Stony Tomb Level 1" },
	{ 56, "Halls of the Dead Level 1", "Halls of the Dead Level 1" },
	{ 57, "Halls of the Dead Level 2", "Halls of the Dead Level 2" },
	{ 58, "Claw Viper Temple Level 1", "Claw Viper Temple Level 1" },
	{ 59, "Stony Tomb Level 2", "Stony Tomb Level 2" },
	{ 60, "Halls of the Dead Level 3", "Halls of the Dead Level 3" },
	{ 61, "Claw Viper Temple Level 2", "Claw Viper Temple Level 2" },
	{ 62, "Maggot Lair Level 1", "Maggot Lair Level 1" },
	{ 63, "Maggot Lair Level 2", "Maggot Lair Level 2" },
	{ 64, "Maggot Lair Level 3", "Maggot Lair Level 3" },
	{ 65, "Ancient Tunnels", "Ancient Tunnels" },
	{ 66, "Tal Rasha's Tomb", "Tal Rasha's Tomb" },
	{ 67, "Tal Rasha's Tomb", "Tal Rasha's Tomb" },
	{ 68, "Tal Rasha's Tomb", "Tal Rasha's Tomb" },
	{ 69, "Tal Rasha's Tomb", "Tal Rasha's Tomb" },
	{ 70, "Tal Rasha's Tomb", "Tal Rasha's Tomb" },
	{ 71, "Tal Rasha's Tomb", "Tal Rasha's Tomb" },
	{ 72, "Tal Rasha's Tomb", "Tal Rasha's Tomb" },
	{ 73, "Duriel's Lair", "Tal Rasha's Chamber" },
	{ 74, "Arcane Sanctuary", "Arcane Sanctuary" },
	{ 75, "Kurast Docktown", "Kurast Docks" },
	{ 76, "Spider Forest", "Spider Forest" },
	{ 77, "Great Marsh", "Great Marsh" },
	{ 78, "Flayer Jungle", "Flayer Jungle" },
	{ 79, "Lower Kurast", "Lower Kurast" },
	{ 80, "Kurast Bazaar", "Kurast Bazaar" },
	{ 81, "Upper Kurast", "Upper Kurast" },
	{ 82, "Kurast Causeway", "Kurast Causeway" },
	{ 83, "Travincal", "Travincal" },
	{ 84, "Spider Cave", "Arachnid Lair" },
	{ 85, "Spider Cavern", "Spider Cavern" },
	{ 86, "Swampy Pit Level 1", "Swampy Pit Level 1" },
	{ 87, "Swampy Pit Level 2", "Swampy Pit Level 2" },
	{ 88, "Flayer Dungeon Level 1", "Flayer Dungeon Level 1" },
	{ 89, "Flayer Dungeon Level 2", "Flayer Dungeon Level 2" },
	{ 90, "Swampy Pit Level 3", "Swampy Pit Level 3" },
	{ 91, "Flayer Dungeon Level 3", "Flayer Dungeon Level 3" },
	{ 92, "Sewers Level 1", "Sewers Level 1" },
	{ 93, "Sewers Level 2", "Sewers Level 2" },
	{ 94, "Ruined Temple", "Ruined Temple" },
	{ 95, "Disused Fane", "Disused Fane" },
	{ 96, "Forgotten Reliquary", "Forgotten Reliquary" },
	{ 97, "Forgotten Temple", "Forgotten Temple" },
	{ 98, "Ruined Fane", "Ruined Fane" },
	{ 99, "Disused Reliquary", "Disused Reliquary" },
	{ 100, "Durance of Hate Level 1", "Durance of Hate Level 1" },
	{ 101, "Durance of Hate Level 2", "Durance of Hate Level 2" },
	{ 102, "Durance of Hate Level 3", "Durance of Hate Level 3" },
	{ 103, "The Pandemonium Fortress", "The Pandemonium Fortress" },
	{ 104, "Outer Steppes", "Outer Steppes" },
	{ 105, "Plains of Despair", "Plains of Despair" },
	{ 106, "City of the Damned", "City of the Damned" },
	{ 107, "River of Flame", "River of Flame" },
	{ 108, "Chaos Sanctum", "The Chaos Sanctuary" },
	{ 109, "Harrogath", "Harrogath" },
	{ 110, "Bloody Foothills", "Bloody Foothills" },
	{ 111, "Rigid Highlands", "Frigid Highlands" },
	{ 112, "Arreat Plateau", "Arreat Plateau" },
	{ 113, "Crystalized Cavern Level 1", "Crystalline Passage" },
	{ 114, "Cellar of Pity", "Frozen River" },
	{ 115, "Crystalized Cavern Level 2", "Glacial Trail" },
	{ 116, "Echo Chamber", "Drifter Cavern" },
	{ 117, "Tundra Wastelands", "Frozen Tundra" },
	{ 118, "Glacial Caves Level 1", "The Ancients' Way" },
	{ 119, "Glacial Caves Level 2", "Icy Cellar" },
	{ 120, "Rocky Summit", "Arreat Summit" },
	{ 121, "Nihlathaks Temple", "Nihlathak's Temple" },
	{ 122, "Halls of Anguish", "Halls of Anguish" },
	{ 123, "Halls of Death's Calling", "Halls of Pain" },
	{ 124, "Halls of Vaught", "Halls of Vaught" },
	{ 125, "Hell1", "Abaddon" },
	{ 126, "Hell2", "Pit of Acheron" },
	{ 127, "Hell3", "Infernal Pit" },
	{ 128, "The Worldstone Keep Level 1", "Worldstone Keep Level 1" },
	{ 129, "The Worldstone Keep Level 2", "Worldstone Keep Level 2" },
	{ 130, "The Worldstone Keep Level 3", "Worldstone Keep Level 3" },
	{ 131, "Throne of Destruction", "Throne of Destruction" },
	{ 132, "The Worldstone Chamber", "The Worldstone Chamber" },
	{ 133, "Pandemonium Run 1", "Matron's Den" },
	{ 134, "Pandemonium Run 2", "Forgotten Sands" },
	{ 135, "Pandemonium Run 3", "Furnace of Pain" },
	{ 136, "Tristram", "Tristram" },
	{ 137, "ColossalSummit", "Colossal Summit" },
};

static constexpr uint32_t LookupRetryMs        = 1000; // between lookups of the text boxes
static constexpr uint32_t NameReadIntervalMs   = 1000; // between attempts to read an area name
static constexpr uint32_t FailureLogIntervalMs = 5000; // between repeated failure log lines
static constexpr uint32_t DefaultWatchMs       = 15000;
static constexpr uint32_t MaxVerboseLogsPerSec = 30;
static constexpr uint32_t MaxLoggedInfoTexts  = 8; // per area
static constexpr uint32_t HudNameDelayMs       = 500; // the HUD name of the previous area may still show right after an area change
static constexpr size_t   MaxWalkNodes         = 400; // per widget tree walk
static constexpr size_t   MaxWalkDepth         = 24;

static constexpr size_t NoIndex = std::string_view::npos;

// D2RLoader keeps the service tables valid while the plugin is loaded.
static const D2RL::WidgetService*       widgets = nullptr;
static const D2RL::ThreadService*       threads = nullptr;
static const D2RL::UnitService*         units   = nullptr;
static const D2RL::DataTableService*    tables  = nullptr; // optional: the reports use it
static const D2RL::LocalizationService* strings = nullptr; // optional: without it the names are English

static bool     Enabled      = true;
static bool     Debug        = false;
static uint32_t PollMs       = 0; // 0 reads the info text in every client update
static uint32_t LastUpdateMs = 0;
static uint32_t NowMs        = 0; // the client-update clock (the sum of ClientUpdateEvent::elapsedMs)
static uint32_t ThisSecond   = 0;
static uint32_t VerboseCount = 0;

// The area of the local player.
struct AreaState {
	uint32_t     levelId = 0; // the Levels.txt row of the player's room; 0 when the player has no room
	bool         inTown = false;
	Tables::Bank bank    = Tables::Bank::Lod;
	uint32_t     changedAtMs = 0; // NowMs when the plugin first saw this area
	std::string  name; // the area's display name as the game shows it; empty until resolved
	std::string  hudName; // what the HUD level name shows for this area; empty until seen
};
static AreaState Area;

static Widgets::WidgetHandle HudPanel = Widgets::InvalidHandle;
static Widgets::WidgetHandle InfoText = Widgets::InvalidHandle;
static Widgets::WidgetHandle LevelNamesPanel = Widgets::InvalidHandle;
static Widgets::WidgetHandle LevelNameText   = Widgets::InvalidHandle;
static uint32_t              NextLookupMs     = 0;
static uint32_t              NextNameReadMs   = 0;
static uint32_t              NextFailureLogMs = 0;
static bool                  TextUnusable     = false; // the widget is not a text box
static std::string LastLoggedText; // the info text of the last verbose report
static uint32_t    WatchUntilMs        = 0;
static bool        WatchSummaryPending = false;
static bool        LoggedTree          = false; // one widget report per session
static bool        LoggedApply         = false; // the applied area level, once per area
static std::string LoggedInfoKey;  // the info lines without the clock, as last logged
static uint32_t    LoggedInfoCount  = 0; // info texts logged for the area
static bool        LoggedNameLookup = false; // the name lookup details, once per area

struct Counters {
	uint64_t updates = 0;
	uint64_t gameUpdates = 0;
	uint64_t lookups = 0;
	uint64_t lookupFailures = 0;
	uint64_t reads = 0;
	uint64_t readFailures = 0;
	uint64_t readsWithSuffix = 0;
	uint64_t readsWithoutAreaLine = 0;
	uint64_t readsNameUnresolved = 0;
	uint64_t readsInTown = 0;
	uint64_t writes = 0;
	uint64_t writeFailures = 0;
};
static Counters Stats;

// ---- settings ----------------------------------------------------------------

// Reads a boolean setting. A missing key or file, or an unreadable value,
// keeps the default.
static auto ReadBoolSetting(const PluginContext* context, const char* key, bool fallback, bool& value) -> void {
	value                      = fallback;
	const D2RL::PluginApi* api = context->GetApi();
	if (!D2RL::HasPluginApiField(api, D2RL::PluginApiReadConfigValueFieldEnd) || api->readConfigValue == nullptr) return;
	Config::Value setting { .structSize = Config::ValueSize };
	const auto    result = api->readConfigValue(context, key, Config::ValueType::Bool, &setting);
	if (result == Config::Result::Success) {
		value = setting.boolean != 0;
	} else if (result != Config::Result::Unavailable && result != Config::Result::NotFound) {
		D2RL::LogWarnF(context, "%s: could not read the %s setting (result %u); it stays %s.", PluginPrefix, key, static_cast<unsigned>(result), fallback ? "true" : "false");
	}
}

// Reads a milliseconds setting from 0 to 60000. A missing or unreadable key
// keeps the default.
static auto ReadMillisecondsSetting(const PluginContext* context, const char* key, uint32_t fallback, uint32_t& value) -> void {
	value = fallback;
	const D2RL::PluginApi* api = context->GetApi();
	if (!D2RL::HasPluginApiField(api, D2RL::PluginApiReadConfigValueFieldEnd) || api->readConfigValue == nullptr) return;
	Config::Value setting { .structSize = Config::ValueSize };
	const auto    result = api->readConfigValue(context, key, Config::ValueType::Integer, &setting);
	if (result == Config::Result::Success && setting.integer >= 0 && setting.integer <= 60000) {
		value = static_cast<uint32_t>(setting.integer);
	} else if (result != Config::Result::Success && result != Config::Result::NotFound && result != Config::Result::Unavailable) {
		D2RL::LogWarnF(context, "%s: could not read the %s setting (result %u); it stays %u.", PluginPrefix, key, static_cast<unsigned>(result), fallback);
	}
}

// Reads the settings, at load and after a change of the config file.
static auto ReadSettings(const PluginContext* context) -> void {
	ReadBoolSetting(context, EnabledKey, true, Enabled);
	ReadBoolSetting(context, DebugKey, false, Debug);
	ReadMillisecondsSetting(context, PollMsKey, 0, PollMs);
}

static void OnConfigChanged(const PluginContext* context, const D2RL::Config::ConfigChangedEvent* /*event*/, void* /*userData*/) noexcept {
	if (context == nullptr) return;
	ReadSettings(context);
	D2RL::LogInfoF(context, "%s: settings after the config change: enabled=%s debug=%s poll_ms=%u.", PluginPrefix, Enabled ? "yes" : "no", Debug ? "yes" : "no", PollMs);
	if (!Enabled) context->LogInfo("vtstech-automap-alvl: disabled in config; the Automap is left unchanged.");
}

// ---- log helpers -------------------------------------------------------------

static constexpr const char* WidgetResultNames[]  = {"Success", "InvalidArgument", "Unsupported", "Unavailable", "NotFound", "Busy", "OwnerInactive", "OwnerMismatch", "StaleHandle", "CallbackFault", "BufferTooSmall", "WrongThread", "LimitReached"};
static constexpr const char* UnitResultNames[]    = {"Success", "InvalidArgument", "Unavailable", "WrongThread", "StaleHandle", "NotFound", "OwnerInactive", "CallbackFault", "Unsupported", "NotAuthoritative", "OwnerMismatch"};
static constexpr const char* TableResultNames[]   = {"Success", "InvalidArgument", "Unsupported", "Unavailable", "Conflict", "NotFound", "Busy", "OwnerInactive", "OwnerMismatch", "StaleHandle", "CallbackFault", "WrongThread", "TypeMismatch", "OutOfRange", "OutsideCallback"};
static constexpr const char* StringResultNames[]  = {"Success", "InvalidArgument", "Unavailable", "NotFound", "BufferTooSmall", "OwnerInactive", "CallbackFault", "WrongThread", "LimitReached"};
static constexpr const char* ThreadResultNames[]  = {"Success", "InvalidArgument", "Unavailable", "Busy", "OwnerInactive", "CallbackFault", "LimitReached", "NotFound", "OwnerMismatch"};
static constexpr const char* ServiceResultNames[] = {"Success", "InvalidArgument", "UnknownService", "UnsupportedVersion", "Unavailable", "OwnerInactive"};

template <size_t N>
static auto ResultName(uint32_t code, const char* const (&names)[N]) noexcept -> const char* {
	return code < N ? names[code] : "?";
}

static auto Count(uint64_t value) noexcept -> unsigned long long {
	return static_cast<unsigned long long>(value);
}

template <typename Enum>
static auto Count(Enum value) noexcept -> unsigned long long {
	return static_cast<unsigned long long>(value);
}

static auto IsAsciiSpace(char c) noexcept -> bool {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

static auto TrimAscii(std::string_view text) noexcept -> std::string_view {
	size_t begin = 0;
	size_t end   = text.size();
	while (begin < end && IsAsciiSpace(text[begin])) ++begin;
	while (end > begin && IsAsciiSpace(text[end - 1])) --end;
	return text.substr(begin, end - begin);
}

// Calls visit(index, begin, content) for each line of a text: its number, its
// offset, and its content without the line end. A text that ends with a line
// end has no further line.
template <typename Visit>
static auto ForEachLine(std::string_view text, Visit&& visit) -> void {
	size_t   begin = 0;
	uint32_t index = 0;
	while (begin < text.size()) {
		size_t end = text.find('\n', begin);
		if (end == NoIndex) end = text.size();
		std::string_view content = text.substr(begin, end - begin);
		if (!content.empty() && content.back() == '\r') content.remove_suffix(1);
		visit(index, begin, content);
		begin = end + 1;
		++index;
	}
}

// The clock line of the Automap info, for example "03:37AM": it changes every
// minute, so the plugin leaves it out when it compares info texts.
static auto LooksLikeClock(std::string_view clean) noexcept -> bool {
	size_t i = 0;
	while (i < clean.size() && clean[i] >= '0' && clean[i] <= '9') ++i;
	if (i == 0 || i >= clean.size() || clean[i] != ':') return false;
	++i;
	size_t digits = 0;
	while (i < clean.size() && clean[i] >= '0' && clean[i] <= '9') {
		++i;
		++digits;
	}
	if (digits == 0) return false;
	while (i < clean.size() && clean[i] == ' ') ++i;
	if (i + 2 != clean.size()) return false;
	const char hour = clean[i];
	const char meridiem = clean[i + 1];
	return (hour == 'A' || hour == 'a' || hour == 'P' || hour == 'p') && (meridiem == 'M' || meridiem == 'm');
}

// Length of the D2R color code at text[index], or 0: U+E07E (UTF-8 EE 81 BE)
// plus one code character, and the legacy 0xFF 'c' X and UTF-8 "ÿc" X forms.
static auto ColorCodeLength(std::string_view text, size_t index) noexcept -> size_t {
	const auto at = [&](size_t offset) -> unsigned char { return index + offset < text.size() ? static_cast<unsigned char>(text[index + offset]) : 0; };
	if (at(0) == 0xEE && at(1) == 0x81 && at(2) == 0xBE) return index + 3 < text.size() ? 4 : 0;
	if (at(0) == 0xFF && at(1) == 'c') return index + 2 < text.size() ? 3 : 0;
	if (at(0) == 0xC3 && at(1) == 0xBF && at(2) == 'c') return index + 3 < text.size() ? 4 : 0;
	return 0;
}

// Copies text without D2R color codes, for comparisons.
static auto WithoutColorCodes(std::string_view text) -> std::string {
	std::string out;
	out.reserve(text.size());
	for (size_t i = 0; i < text.size();) {
		const size_t code = ColorCodeLength(text, i);
		if (code != 0) {
			i += code;
			continue;
		}
		out.push_back(text[i]);
		++i;
	}
	return out;
}

// Index in a coded line where the text without color codes is cleanLength
// bytes long; NoIndex when the line is shorter.
static auto CodedOffsetAt(std::string_view line, size_t cleanLength) noexcept -> size_t {
	size_t clean = 0;
	for (size_t i = 0; i < line.size();) {
		if (clean >= cleanLength) return i;
		const size_t code = ColorCodeLength(line, i);
		if (code != 0) {
			i += code;
			continue;
		}
		++clean;
		++i;
	}
	return clean >= cleanLength ? line.size() : NoIndex;
}

// Parses a "(123)"-shaped suffix.
static auto ParseLevelSuffix(std::string_view text, uint32_t& number) noexcept -> bool {
	text = TrimAscii(text);
	if (text.size() < 3 || text.front() != '(' || text.back() != ')') return false;
	uint32_t value = 0;
	for (const char c : text.substr(1, text.size() - 2)) {
		if (c < '0' || c > '9' || value > 100000) return false;
		value = value * 10 + static_cast<uint32_t>(c - '0');
	}
	number = value;
	return true;
}

enum class LineMatch : uint8_t { None, BareName, SuffixedName };

static auto LineMatchName(LineMatch match) noexcept -> const char* {
	switch (match) {
		case LineMatch::BareName: return "bare name";
		case LineMatch::SuffixedName: return "name with a level";
		default: return "none";
	}
}

// Classifies one info line (color codes removed) against the area name.
static auto MatchAreaLine(std::string_view clean, std::string_view name, uint32_t& number) noexcept -> LineMatch {
	number = 0;
	if (name.empty() || clean.size() < name.size() || clean.compare(0, name.size(), name) != 0) return LineMatch::None;
	if (clean.size() == name.size()) return LineMatch::BareName;
	if (!ParseLevelSuffix(clean.substr(name.size()), number)) return LineMatch::None;
	return LineMatch::SuffixedName;
}

// Writes text as one printable line. Control and non-ASCII bytes become
// \xNN, so D2R color codes show up in the log.
static auto LogEscape(std::string_view text) -> std::string {
	std::string out;
	out.reserve(text.size() * 4);
	for (const char c : text) {
		const auto byte = static_cast<unsigned char>(c);
		switch (c) {
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			case '\\': out += "\\\\"; break;
			case '"': out += "\\\""; break;
			default:
				if (byte < 0x20 || byte >= 0x7F) {
					char escaped[8] {};
					std::snprintf(escaped, sizeof(escaped), "\\x%02X", byte);
					out += escaped;
				} else {
					out.push_back(c);
				}
		}
	}
	return out;
}

// Logs multi-line text one line per log entry, in chunks that fit an entry.
static auto LogText(const PluginContext* context, const char* label, std::string_view text) -> void {
	if (text.empty()) {
		D2RL::LogInfoF(context, "%s:   %s = <empty>", PluginPrefix, label);
		return;
	}
	size_t   begin = 0;
	uint32_t line  = 0;
	while (begin < text.size()) {
		size_t end = text.find('\n', begin);
		if (end == NoIndex) end = text.size();
		std::string_view content = text.substr(begin, end - begin);
		if (!content.empty() && content.back() == '\r') content.remove_suffix(1);
		const std::string escaped = LogEscape(content);
		for (size_t at = 0; at < escaped.size(); at += 600) {
			const std::string chunk = escaped.substr(at, 600);
			D2RL::LogInfoF(context, "%s:   %s[%u] = \"%s\"", PluginPrefix, label, line, chunk.c_str());
		}
		if (end == text.size()) break;
		begin = end + 1;
		++line;
	}
}

static auto LogCounters(const PluginContext* context) -> void {
	D2RL::LogInfoF(context,
		"%s: counters: updates %llu (in game %llu), lookups %llu (failed %llu), reads %llu (failed %llu, with the area level %llu,"
		" without an area line %llu, area name unresolved %llu, in town %llu), writes %llu (failed %llu).",
		PluginPrefix, Count(Stats.updates), Count(Stats.gameUpdates), Count(Stats.lookups), Count(Stats.lookupFailures), Count(Stats.reads),
		Count(Stats.readFailures), Count(Stats.readsWithSuffix), Count(Stats.readsWithoutAreaLine), Count(Stats.readsNameUnresolved), Count(Stats.readsInTown),
		Count(Stats.writes), Count(Stats.writeFailures));
}

// Converts a UTF-16 path to UTF-8 for the log (wchar_t is 16 bits on Windows).
static auto Utf8(const wchar_t* text) -> std::string {
	std::string out;
	if (text == nullptr) return out;
	for (size_t i = 0; text[i] != 0; ++i) {
		uint32_t point = static_cast<unsigned short>(text[i]);
		if (point >= 0xD800 && point <= 0xDBFF && text[i + 1] != 0) {
			const uint32_t low = static_cast<unsigned short>(text[i + 1]);
			if (low >= 0xDC00 && low <= 0xDFFF) {
				point = 0x10000 + ((point - 0xD800) << 10) + (low - 0xDC00);
				++i;
			}
		}
		if (point < 0x80) {
			out.push_back(static_cast<char>(point));
		} else if (point < 0x800) {
			out.push_back(static_cast<char>(0xC0 | (point >> 6)));
			out.push_back(static_cast<char>(0x80 | (point & 0x3F)));
		} else if (point < 0x10000) {
			out.push_back(static_cast<char>(0xE0 | (point >> 12)));
			out.push_back(static_cast<char>(0x80 | ((point >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (point & 0x3F)));
		} else {
			out.push_back(static_cast<char>(0xF0 | (point >> 18)));
			out.push_back(static_cast<char>(0x80 | ((point >> 12) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | ((point >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (point & 0x3F)));
		}
	}
	return out;
}

// ---- area and level name -----------------------------------------------------

static auto IsStockTown(uint32_t levelId) noexcept -> bool {
	for (const uint32_t town : StockTownLevels) {
		if (town == levelId) return true;
	}
	return false;
}

// Reads the area of the local player: level id, town status and data bank.
static auto ReadArea(const PluginContext* context, AreaState& area) -> bool {
	if (units == nullptr || !D2RL::HasUnitServiceField(units, D2RL::UnitServiceRequiredSize) || units->getLocalPlayer == nullptr || units->getUnitInfo == nullptr) {
		return false;
	}
	D2RL::UnitHandle player = D2RL::InvalidUnitHandle;
	if (units->getLocalPlayer(context, &player) != Units::Result::Success || player == D2RL::InvalidUnitHandle) return false;
	Units::UnitInfo info { .structSize = Units::UnitInfoSize };
	if (units->getUnitInfo(context, player, &info) != Units::Result::Success) return false;
	area.levelId = info.levelId;
	area.inTown  = (info.flags & Units::UnitInTown) != 0 || IsStockTown(info.levelId);
	area.bank    = info.bank;
	return true;
}

// The stock level with an id, or null for a level that a mod added.
static auto StockLevelNameFor(uint32_t levelId) noexcept -> const StockLevelName* {
	for (const auto& level : StockLevelNames) {
		if (level.id == levelId) return &level;
	}
	return nullptr;
}

// Copies one text column of a Levels row.
static auto ReadLevelTextColumn(const PluginContext* context, const Tables::RowView& row, const char* column, std::string& value) -> Tables::Result {
	if (tables == nullptr || tables->getColumnInfo == nullptr || tables->readColumn == nullptr) return Tables::Result::Unavailable;
	Tables::ColumnInfo info { .structSize = Tables::ColumnInfoSize };
	const auto         described = tables->getColumnInfo(context, Tables::TableId::Levels, column, &info);
	if (described != Tables::Result::Success) return described;
	if (info.type != Tables::ColumnType::Ascii) return Tables::Result::Unsupported;
	std::array<char, 128> buffer {};
	Tables::ColumnValue   cell {
		  .structSize = Tables::ColumnValueSize,
		  .type       = Tables::ColumnType::Ascii,
		  .textSize   = static_cast<uint32_t>(buffer.size()),
		  .text       = buffer.data(),
	};
	const auto read = tables->readColumn(context, &row, &info, &cell);
	if (read == Tables::Result::Success) value.assign(buffer.data());
	return read;
}

// Copies the game text of a d2r: key.
static auto ReadGameText(const PluginContext* context, std::string_view key, std::string& text) -> Strings::Result {
	if (strings == nullptr || !D2RL::HasLocalizationServiceField(strings, D2RL::LocalizationServiceRequiredSize) || strings->getStringByKey == nullptr) {
		return Strings::Result::Unavailable;
	}
	const std::string    lookup = std::string("d2r:").append(key);
	std::array<char, 512> buffer {};
	uint32_t             required = 0;
	auto                 result   = strings->getStringByKey(context, lookup.c_str(), buffer.data(), static_cast<uint32_t>(buffer.size()), &required);
	if (result == Strings::Result::BufferTooSmall && required >= 2 && required <= 4096) {
		std::vector<char> large(required);
		result = strings->getStringByKey(context, lookup.c_str(), large.data(), required, &required);
		if (result == Strings::Result::Success) text.assign(large.data());
		return result;
	}
	if (result == Strings::Result::Success) text.assign(buffer.data());
	return result;
}

// Resolves the area's display name. The stock level table gives the key of
// the name, the game text gives the name in the player's language, and the
// English text of the table is the fallback. The level of a mod is looked up
// in the name column of its Levels row. source names the way the name came.
static auto ReadAreaName(const PluginContext* context, const AreaState& area, std::string& name, const char** source) -> bool {
	if (const StockLevelName* stock = StockLevelNameFor(area.levelId)) {
		std::string text;
		const auto  result = ReadGameText(context, stock->key, text);
		if (result == Strings::Result::Success && !text.empty()) {
			name = std::string(TrimAscii(text));
			*source = "from the stock level table and the game text";
		} else {
			name = stock->text;
			*source = result == Strings::Result::NotFound ? "from the stock level table; the game text has no such key"
			                                               : "from the stock level table; the game text is not available";
		}
		return true;
	}
	if (tables == nullptr || !D2RL::HasDataTableServiceField(tables, D2RL::DataTableServiceReadColumnFieldEnd) || tables->findRowById == nullptr) return false;
	Tables::RowView row { .structSize = Tables::RowViewSize, .bank = area.bank };
	if (tables->findRowById(context, area.bank, Tables::TableId::Levels, area.levelId, &row) != Tables::Result::Success) return false;
	static constexpr const char* NameColumns[] = {"*StringName", "StringName"};
	for (const char* column : NameColumns) {
		std::string key;
		if (ReadLevelTextColumn(context, row, column, key) != Tables::Result::Success || key.empty()) continue;
		std::string text;
		const auto  result = ReadGameText(context, key, text);
		if (result == Strings::Result::Success && !text.empty()) {
			name = std::string(TrimAscii(text));
			*source = "from the Levels row and the game text";
			return true;
		}
		if (result == Strings::Result::NotFound) { // the game shows the key when the catalog has no text
			name = std::string(TrimAscii(key));
			*source = "from the Levels row";
			return true;
		}
	}
	return false;
}

// ---- widget tree walks -------------------------------------------------------

// Receives the children of one widget during a walk.
struct ChildCollector {
	std::vector<Widgets::WidgetInfo> children;
};

static auto CollectChildren(const PluginContext* /*context*/, const Widgets::WidgetInfo* info, void* userData) noexcept -> Widgets::Visit {
	static_cast<ChildCollector*>(userData)->children.push_back(*info);
	return Widgets::Visit::Continue;
}

// A fixed-size char array from D2RLoader, as a string.
template <size_t N>
static auto FieldText(const char (&field)[N]) noexcept -> std::string_view {
	size_t length = 0;
	while (length < N && field[length] != '\0') ++length;
	return std::string_view(field, length);
}

// The handles the plugin keeps between updates.
static auto IsKeptHandle(Widgets::WidgetHandle handle) noexcept -> bool {
	return handle == HudPanel || handle == InfoText || handle == LevelNamesPanel || handle == LevelNameText;
}

static auto ReleaseWidget(const PluginContext* context, Widgets::WidgetHandle handle) -> void {
	if (widgets != nullptr && widgets->releaseHandle != nullptr && handle != Widgets::InvalidHandle && !IsKeptHandle(handle)) {
		widgets->releaseHandle(context, handle);
	}
}

// Searches below root for a widget by name and layout type, one tree level at
// a time: visits must not nest. The handles of the visited widgets are
// released again, except the one returned.
static auto FindWidgetBelow(const PluginContext* context, Widgets::WidgetHandle root, const char* name, const char* type) -> Widgets::WidgetHandle {
	if (widgets == nullptr || widgets->forEachChildWidget == nullptr || !D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceForEachChildWidgetFieldEnd)) {
		return Widgets::InvalidHandle;
	}
	std::vector<Widgets::WidgetHandle> queue {root};
	std::vector<Widgets::WidgetHandle> visited;
	std::vector<uint32_t>              depths {0};
	Widgets::WidgetHandle              found = Widgets::InvalidHandle;
	for (size_t next = 0; next < queue.size() && found == Widgets::InvalidHandle && visited.size() < MaxWalkNodes; ++next) {
		if (depths[next] >= MaxWalkDepth) continue;
		ChildCollector collector;
		uint32_t       count = 0;
		if (widgets->forEachChildWidget(context, queue[next], CollectChildren, &collector, &count) != Widgets::Result::Success) continue;
		for (const auto& child : collector.children) {
			if (child.widget == Widgets::InvalidHandle) continue; // an unnamed widget cannot be a parent
			visited.push_back(child.widget);
			if (FieldText(child.name) == name && (type == nullptr || FieldText(child.typeName) == type)) {
				found = child.widget;
				break;
			}
			queue.push_back(child.widget);
			depths.push_back(depths[next] + 1);
		}
	}
	for (const auto handle : visited) {
		if (handle != found) ReleaseWidget(context, handle);
	}
	return found;
}

// Reads the label of a text box.
static auto ReadTextBox(const PluginContext* context, Widgets::WidgetHandle handle, std::string& text) -> Widgets::Result {
	if (widgets == nullptr || widgets->getText == nullptr) return Widgets::Result::Unavailable;
	std::array<char, 2048> buffer {};
	uint32_t               required = 0;
	auto                   result   = widgets->getText(context, handle, buffer.data(), static_cast<uint32_t>(buffer.size()), &required);
	if (result == Widgets::Result::Success) {
		text.assign(buffer.data(), std::strlen(buffer.data()));
		return result;
	}
	if (result != Widgets::Result::BufferTooSmall || required < 2 || required > 16384) return result;
	std::vector<char> large(required);
	result = widgets->getText(context, handle, large.data(), required, &required);
	if (result == Widgets::Result::Success) text.assign(large.data(), std::strlen(large.data()));
	return result;
}

// Logs one widget: layout type, name, handle, state, bounds and, for text
// boxes, the label.
static auto LogWidget(const PluginContext* context, Widgets::WidgetHandle handle, uint32_t depth) -> void {
	Widgets::WidgetInfo info { .structSize = Widgets::WidgetInfoSize };
	std::string         typeName;
	std::string         name;
	if (widgets->getWidgetInfo != nullptr && widgets->getWidgetInfo(context, handle, &info) == Widgets::Result::Success) {
		typeName = FieldText(info.typeName);
		name     = FieldText(info.name);
	}
	D2RL::LogInfoF(context, "%s:   %*s- %s '%s' (handle %llu)", PluginPrefix, static_cast<int>(depth * 2), "", typeName.empty() ? "<unknown type>" : typeName.c_str(),
		name.empty() ? "<unnamed>" : name.c_str(), Count(handle));

	Widgets::State state {};
	if (widgets->getWidgetState != nullptr && widgets->getWidgetState(context, handle, &state) == Widgets::Result::Success) {
		D2RL::LogInfoF(context, "%s:       state: visible=%s enabled=%s focused=%s", PluginPrefix, state.visible ? "yes" : "no", state.enabled ? "yes" : "no",
			state.focused ? "yes" : "no");
	}
	Widgets::LayoutRect rect { .structSize = Widgets::LayoutRectSize };
	if (widgets->getWidgetLayoutRect != nullptr && D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceGetWidgetLayoutRectFieldEnd)
		&& widgets->getWidgetLayoutRect(context, handle, &rect) == Widgets::Result::Success) {
		D2RL::LogInfoF(context, "%s:       layout: x=%.0f y=%.0f width=%.0f height=%.0f scale=%.2f", PluginPrefix, rect.x, rect.y, rect.width, rect.height, rect.scale);
	}
	if (typeName.find("Text") == NoIndex) return;
	std::string text;
	const auto result = ReadTextBox(context, handle, text);
	if (result != Widgets::Result::Success) {
		D2RL::LogInfoF(context, "%s:       getText: %s", PluginPrefix, ResultName(static_cast<unsigned>(result), WidgetResultNames));
		return;
	}
	const std::string label = "text(" + name + ")";
	LogText(context, label.c_str(), text);
}

// Logs the widgets below root that have one of the given layout names. This
// replaces the visit of a tree that D2RLoader cannot visit.
static auto LogWidgetsByName(const PluginContext* context, Widgets::WidgetHandle root, const char* const* names, size_t count) -> void {
	if (widgets->findWidget == nullptr) return;
	for (size_t i = 0; i < count; ++i) {
		Widgets::WidgetHandle handle = Widgets::InvalidHandle;
		const auto            result = widgets->findWidget(context, root, names[i], &handle);
		if (result != Widgets::Result::Success) {
			D2RL::LogInfoF(context, "%s:   - '%s': findWidget %s", PluginPrefix, names[i], ResultName(static_cast<unsigned>(result), WidgetResultNames));
			continue;
		}
		LogWidget(context, handle, 1);
		ReleaseWidget(context, handle);
	}
}

// Logs the widget tree below root, one level at a time. When D2RLoader cannot
// visit the tree, the widgets with the given layout names are logged instead.
// The handles of the visited widgets are released again, except the ones the
// plugin keeps.
static auto LogWidgetTree(const PluginContext* context, Widgets::WidgetHandle root, const char* const* names, size_t nameCount) -> void {
	if (widgets == nullptr) return;
	LogWidget(context, root, 0);
	const bool canVisit = widgets->forEachChildWidget != nullptr && D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceForEachChildWidgetFieldEnd);
	auto       rootVisit = canVisit ? Widgets::Result::Unavailable : Widgets::Result::Unsupported;
	if (canVisit) {
		std::vector<std::pair<Widgets::WidgetHandle, uint32_t>> queue {{root, 0}};
		std::vector<Widgets::WidgetHandle>                      visited;
		for (size_t next = 0; next < queue.size() && visited.size() < MaxWalkNodes; ++next) {
			const auto [parent, depth] = queue[next];
			if (depth >= MaxWalkDepth) continue;
			ChildCollector collector;
			uint32_t       count   = 0;
			const auto     result  = widgets->forEachChildWidget(context, parent, CollectChildren, &collector, &count);
			if (depth == 0) rootVisit = result;
			if (result != Widgets::Result::Success) {
				D2RL::LogInfoF(context, "%s:   (the children of handle %llu: %s)", PluginPrefix, Count(parent), ResultName(static_cast<unsigned>(result), WidgetResultNames));
				continue;
			}
			for (const auto& child : collector.children) {
				if (child.widget == Widgets::InvalidHandle) {
					const std::string childType = std::string(FieldText(child.typeName));
					D2RL::LogInfoF(context, "%s:   %*s- %s '<unnamed widget>' (no handle)", PluginPrefix, static_cast<int>((depth + 1) * 2), "", childType.c_str());
					continue;
				}
				visited.push_back(child.widget);
				LogWidget(context, child.widget, depth + 1);
				queue.emplace_back(child.widget, depth + 1);
			}
		}
		for (const auto handle : visited) {
			ReleaseWidget(context, handle);
		}
	}
	if (rootVisit != Widgets::Result::Success && names != nullptr && nameCount != 0) {
		D2RL::LogInfoF(context, "%s:   (so the widgets below handle %llu are looked up by their layout names)", PluginPrefix, Count(root));
		LogWidgetsByName(context, root, names, nameCount);
	}
}

// Logs the panels of the root.
static auto LogRootPanels(const PluginContext* context) -> void {
	if (widgets == nullptr || widgets->forEachChildWidget == nullptr || !D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceForEachChildWidgetFieldEnd)) return;
	ChildCollector collector;
	uint32_t       count   = 0;
	const auto     result  = widgets->forEachChildWidget(context, Widgets::InvalidHandle, CollectChildren, &collector, &count);
	if (result != Widgets::Result::Success) {
		D2RL::LogInfoF(context, "%s: the panels of the root are not available (%s).", PluginPrefix, ResultName(static_cast<unsigned>(result), WidgetResultNames));
		return;
	}
	D2RL::LogInfoF(context, "%s: the root has %u panels:", PluginPrefix, count);
	for (const auto& child : collector.children) {
		const std::string typeName = std::string(FieldText(child.typeName));
		const std::string name     = std::string(FieldText(child.name));
		D2RL::LogInfoF(context, "%s:   %s '%s'", PluginPrefix, typeName.empty() ? "<unknown type>" : typeName.c_str(), name.empty() ? "<unnamed>" : name.c_str());
	}
	for (const auto& child : collector.children) {
		ReleaseWidget(context, child.widget);
	}
}

// ---- the Automap info text box ----------------------------------------------

// Logs a failure at most once per FailureLogIntervalMs.
template <size_t N>
static auto LogFailure(const PluginContext* context, const char* what, uint32_t code, const char* const (&names)[N]) -> void {
	if (NowMs < NextFailureLogMs) return;
	NextFailureLogMs = NowMs + FailureLogIntervalMs;
	D2RL::LogWarnF(context, "%s: %s (result %u %s).", PluginPrefix, what, code, ResultName(code, names));
}

// Drops the handles of a text box and its panel, for example when the game
// says they are stale.
static auto ForgetTextBox(const PluginContext* context, Widgets::WidgetHandle& panel, Widgets::WidgetHandle& text) -> void {
	if (widgets != nullptr && widgets->releaseHandle != nullptr) {
		widgets->releaseHandle(context, text);
		widgets->releaseHandle(context, panel);
	}
	text  = Widgets::InvalidHandle;
	panel = Widgets::InvalidHandle;
}

// Finds a named text box below a named game panel and keeps both handles.
// The root-level layouts are also looked up among the panels of the root
// when D2RLoader does not list them as panels.
static auto EnsureTextBox(const PluginContext* context, const char* what, const char* panelName, const char* panelType, const char* textName, Widgets::WidgetHandle& panel,
	Widgets::WidgetHandle& text) -> bool {
	if (text != Widgets::InvalidHandle) return true;
	if (NowMs < NextLookupMs) return false;
	NextLookupMs = NowMs + LookupRetryMs;
	++Stats.lookups;
	if (widgets->findPanel == nullptr || widgets->findWidget == nullptr || !D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceGetTextFieldEnd)) return false;

	Widgets::WidgetHandle foundPanel = Widgets::InvalidHandle;
	auto                  result     = widgets->findPanel(context, panelName, &foundPanel);
	if (result != Widgets::Result::Success) {
		foundPanel = FindWidgetBelow(context, Widgets::InvalidHandle, panelName, panelType);
	}
	if (foundPanel == Widgets::InvalidHandle) {
		++Stats.lookupFailures;
		char message[192] {};
		std::snprintf(message, sizeof(message), "the %s panel (%s) was not found; the Automap info is left unchanged", what, panelName);
		LogFailure(context, message, static_cast<unsigned>(result), WidgetResultNames);
		return false;
	}

	Widgets::WidgetHandle foundText = Widgets::InvalidHandle;
	result                             = widgets->findWidget(context, foundPanel, textName, &foundText);
	if (result != Widgets::Result::Success) {
		foundText = FindWidgetBelow(context, foundPanel, textName, TextBoxWidgetType);
	}
	if (foundText == Widgets::InvalidHandle) {
		ReleaseWidget(context, foundPanel);
		++Stats.lookupFailures;
		char message[192] {};
		std::snprintf(message, sizeof(message), "the %s text box (%s/%s) was not found; the Automap info is left unchanged", what, panelName, textName);
		LogFailure(context, message, static_cast<unsigned>(result), WidgetResultNames);
		return false;
	}
	panel = foundPanel;
	text  = foundText;
	D2RL::LogInfoF(context, "%s: found the %s text box %s/%s (panel handle %llu, text handle %llu).", PluginPrefix, what, panelName, textName, Count(panel), Count(text));
	return true;
}

// The Automap info text box: the HUDWarnings panel and its InfoText child.
static auto EnsureInfoText(const PluginContext* context) -> bool {
	return EnsureTextBox(context, "Automap info", HudWarningsPanelName, HudWarningsPanelType, InfoTextName, HudPanel, InfoText);
}

// The HUD level name: the HUDLevelNames panel and its NameText child.
static auto EnsureLevelNameText(const PluginContext* context) -> bool {
	return EnsureTextBox(context, "HUD level name", LevelNamePanelName, LevelNamePanelType, LevelNameTextName, LevelNamesPanel, LevelNameText);
}

static auto ForgetInfoText(const PluginContext* context) -> void {
	ForgetTextBox(context, HudPanel, InfoText);
}

// Replaces the area line of the info text: the name keeps its place and the
// text after the name becomes " (number)", or nothing when number is 0.
static auto WithAreaLevel(std::string_view text, std::string_view line, size_t lineBegin, std::string_view name, size_t oldSuffixLength, uint32_t number) -> std::string {
	const size_t nameEnd      = CodedOffsetAt(line, name.size()); // where the name ends in the coded line
	const size_t oldSuffixEnd = CodedOffsetAt(line, name.size() + oldSuffixLength); // where a present level ends
	std::string  out;
	out.reserve(text.size() + 16);
	out.append(text.substr(0, lineBegin + (nameEnd == NoIndex ? line.size() : nameEnd)));
	if (number != 0) {
		char suffix[24] {};
		std::snprintf(suffix, sizeof(suffix), " (%u)", number);
		out.append(suffix);
	}
	out.append(text.substr(lineBegin + (oldSuffixEnd == NoIndex ? line.size() : oldSuffixEnd)));
	return out;
}

// The info line that names the area.
struct AreaLine {
	LineMatch   match     = LineMatch::None;
	uint32_t    number    = 0; // the level in a present "(N)" suffix
	size_t      cleanSize = 0; // bytes of the line without color codes and outer spaces
	size_t      begin     = 0; // the offset of the line in the text
	uint32_t    index     = 0; // the line number
	std::string content;       // the line without its line end
	std::string clean;         // content without D2R color codes and outer spaces
};

// Finds the first info line that is the area name, with or without a level.
static auto FindAreaLine(std::string_view text, std::string_view name) -> AreaLine {
	AreaLine found;
	uint32_t index = 0;
	for (size_t begin = 0; begin <= text.size(); ++index) {
		size_t end = text.find('\n', begin);
		if (end == NoIndex) end = text.size();
		std::string_view content = text.substr(begin, end - begin);
		if (!content.empty() && content.back() == '\r') content.remove_suffix(1);

		const std::string    stripped = WithoutColorCodes(content);
		const std::string_view clean  = TrimAscii(stripped);
		const LineMatch      match    = MatchAreaLine(clean, name, found.number);
		if (match != LineMatch::None) {
			found.match     = match;
			found.cleanSize = clean.size();
			found.begin     = begin;
			found.index     = index;
			found.content.assign(content);
			found.clean.assign(clean);
			return found;
		}
		if (end == text.size()) break;
		begin = end + 1;
	}
	found.number = 0;
	return found;
}

// Whether text contains part, comparing ASCII letters without case.
static auto ContainsIgnoreCase(std::string_view text, std::string_view part) noexcept -> bool {
	if (part.empty()) return false;
	const auto lower = [](char c) -> char { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
	for (size_t at = 0; at + part.size() <= text.size(); ++at) {
		size_t i = 0;
		while (i < part.size() && lower(text[at + i]) == lower(part[i])) ++i;
		if (i == part.size()) return true;
	}
	return false;
}

// The info line that the HUD level name contains: the longest one. The HUD
// shows the game's "Entering ..." text of the area, which can differ from the
// name by a leading "The " ("Entering Chaos Sanctuary" for The Chaos
// Sanctuary). The line must be the bare name.
static auto FindLineInHudName(std::string_view text, std::string_view hudName) -> AreaLine {
	AreaLine found;
	if (hudName.empty()) return found;
	ForEachLine(text, [&](uint32_t index, size_t begin, std::string_view content) {
		const std::string    stripped = WithoutColorCodes(content);
		const std::string_view clean  = TrimAscii(stripped);
		if (clean.size() < 4 || clean.size() <= found.cleanSize || LooksLikeClock(clean)) return;
		bool contains = ContainsIgnoreCase(hudName, clean);
		if (!contains && clean.size() > 4 && clean.substr(0, 4) == "The ") contains = ContainsIgnoreCase(hudName, clean.substr(4));
		if (!contains) return;
		found.match     = LineMatch::BareName;
		found.cleanSize = clean.size();
		found.begin     = begin;
		found.index     = index;
		found.content.assign(content);
		found.clean.assign(clean);
	});
	return found;
}

// Reads the HUD level name: what the game shows for the area when the player
// enters it, without color codes. Empty when it is not available.
static auto ReadHudLevelName(const PluginContext* context) -> std::string {
	if (!EnsureLevelNameText(context)) return {};
	std::string text;
	const auto read = ReadTextBox(context, LevelNameText, text);
	if (read != Widgets::Result::Success) {
		if (read == Widgets::Result::Unsupported || read == Widgets::Result::StaleHandle || read == Widgets::Result::NotFound || read == Widgets::Result::OwnerMismatch) {
			ForgetTextBox(context, LevelNamesPanel, LevelNameText);
		}
		return {};
	}
	std::string joined;
	ForEachLine(text, [&](uint32_t /*index*/, size_t /*begin*/, std::string_view content) {
		const std::string clean = std::string(TrimAscii(WithoutColorCodes(content)));
		if (clean.empty()) return;
		if (!joined.empty()) joined.push_back(' ');
		joined += clean;
	});
	return joined;
}

// Logs how the Levels row of the area gives its name: the row, its name
// columns, and the game text of the column values.
static auto LogLevelsNameLookup(const PluginContext* context, const AreaState& area) -> void {
	if (tables == nullptr || tables->findRowById == nullptr) {
		D2RL::LogInfoF(context, "%s: name lookup for level %u: the DataTable service has no row lookup.", PluginPrefix, area.levelId);
		return;
	}
	Tables::RowView row { .structSize = Tables::RowViewSize, .bank = area.bank };
	const auto found = tables->findRowById(context, area.bank, Tables::TableId::Levels, area.levelId, &row);
	D2RL::LogInfoF(context, "%s: name lookup for level %u (bank %u): findRowById %s (row index %u, row size %u).", PluginPrefix, area.levelId, static_cast<unsigned>(area.bank),
		ResultName(static_cast<unsigned>(found), TableResultNames), found == Tables::Result::Success ? row.rowIndex : 0, found == Tables::Result::Success ? row.rowSize : 0);
	if (found != Tables::Result::Success) return;
	static constexpr const char* Columns[] = {"*StringName", "StringName", "Name", "Id"};
	for (const char* column : Columns) {
		Tables::ColumnInfo info { .structSize = Tables::ColumnInfoSize };
		const auto described = tables->getColumnInfo != nullptr ? tables->getColumnInfo(context, Tables::TableId::Levels, column, &info) : Tables::Result::Unavailable;
		if (described != Tables::Result::Success) {
			D2RL::LogInfoF(context, "%s:   Levels column '%s': getColumnInfo %s.", PluginPrefix, column, ResultName(static_cast<unsigned>(described), TableResultNames));
			continue;
		}
		if (info.type == Tables::ColumnType::Ascii) {
			std::string value;
			const auto read = ReadLevelTextColumn(context, row, column, value);
			D2RL::LogInfoF(context, "%s:   Levels column '%s' (text, offset %u, size %u): readColumn %s = '%s'.", PluginPrefix, column, info.offset, info.size,
				ResultName(static_cast<unsigned>(read), TableResultNames), LogEscape(value).c_str());
			if (read == Tables::Result::Success && !value.empty()) {
				std::string gameText;
				const auto localized = ReadGameText(context, value, gameText);
				D2RL::LogInfoF(context, "%s:   the game text of d2r:%s: %s = '%s'.", PluginPrefix, LogEscape(value).c_str(), ResultName(static_cast<unsigned>(localized), StringResultNames),
					LogEscape(gameText).c_str());
			}
			continue;
		}
		if (tables->readColumn == nullptr) continue;
		Tables::ColumnValue cell { .structSize = Tables::ColumnValueSize, .type = info.type };
		const auto          read = tables->readColumn(context, &row, &info, &cell);
		D2RL::LogInfoF(context, "%s:   Levels column '%s' (type %u, offset %u, size %u): readColumn %s = %lld.", PluginPrefix, column, static_cast<unsigned>(info.type), info.offset,
			info.size, ResultName(static_cast<unsigned>(read), TableResultNames), static_cast<long long>(cell.integer));
	}
}

// One pass over the Automap info text box: read it, find the line with the
// current area's name, and give it the area level.
static auto UpdateInfoText(const PluginContext* context) -> void {
	AreaState now;
	if (!ReadArea(context, now)) return;
	if (now.levelId != Area.levelId || now.inTown != Area.inTown || now.bank != Area.bank) {
		Area             = now;
		Area.changedAtMs = NowMs;
		LoggedApply      = false;
		LoggedInfoKey.clear();
		LoggedInfoCount  = 0;
		LoggedNameLookup = false;
		if (Area.levelId != 0) {
			D2RL::LogInfoF(context, "%s: area changed to level %u (%s).", PluginPrefix, Area.levelId, Area.inTown ? "town: no area level" : "the area level is shown");
		}
	}
	if (Area.levelId == 0) return; // the player has no room yet

	if (!Area.inTown && Area.name.empty() && NowMs >= NextNameReadMs) {
		NextNameReadMs = NowMs + NameReadIntervalMs;
		const char* source = nullptr;
		if (ReadAreaName(context, Area, Area.name, &source)) {
			D2RL::LogInfoF(context, "%s: the area name is '%s' (level %u, %s).", PluginPrefix, LogEscape(Area.name).c_str(), Area.levelId, source != nullptr ? source : "?");
		} else if (!LoggedNameLookup) {
			// Neither the stock level table nor the Levels row gave the name:
			// log why, once per area. The HUD level name is the next source.
			LoggedNameLookup = true;
			D2RL::LogInfoF(context, "%s: the stock level table has no level %u.", PluginPrefix, Area.levelId);
			LogLevelsNameLookup(context, Area);
		}
	}
	if (!EnsureInfoText(context)) return;

	std::string text;
	const auto read = ReadTextBox(context, InfoText, text);
	++Stats.reads;
	if (read != Widgets::Result::Success) {
		++Stats.readFailures;
		if (read == Widgets::Result::Unsupported) {
			TextUnusable = true; // not a text box: stop looking here
			ForgetInfoText(context);
		} else if (read == Widgets::Result::StaleHandle || read == Widgets::Result::NotFound || read == Widgets::Result::OwnerMismatch) {
			ForgetInfoText(context);
		}
		LogFailure(context, "the Automap info text could not be read", static_cast<unsigned>(read), WidgetResultNames);
		return;
	}

	// What the game writes into the info text goes to the log when its lines
	// change, a few times per area.
	std::string infoKey;
	ForEachLine(text, [&](uint32_t /*index*/, size_t /*begin*/, std::string_view content) {
		const std::string    stripped = WithoutColorCodes(content);
		const std::string_view clean  = TrimAscii(stripped);
		if (!clean.empty() && !LooksLikeClock(clean)) infoKey.append(clean).append("\n");
	});
	if (infoKey != LoggedInfoKey && LoggedInfoCount < MaxLoggedInfoTexts) {
		LoggedInfoKey = infoKey;
		++LoggedInfoCount;
		D2RL::LogInfoF(context, "%s: the Automap info text as the game wrote it (level %u%s, read %llu):", PluginPrefix, Area.levelId, Area.inTown ? ", town" : "", Count(Stats.reads));
		LogText(context, "InfoText", text);
	}

	const bool verbose = Debug || NowMs < WatchUntilMs;
	if (verbose && text != LastLoggedText && VerboseCount < MaxVerboseLogsPerSec) {
		LastLoggedText = text;
		++VerboseCount;
		D2RL::LogInfoF(context, "%s: the Automap info text changed (t=%u ms, level %u%s):", PluginPrefix, NowMs, Area.levelId, Area.inTown ? ", town" : "");
		LogText(context, "InfoText", text);
	}
	if (!LoggedTree) {
		LoggedTree = true;
		D2RL::LogInfoF(context, "%s: the %s widget tree (one report per session):", PluginPrefix, HudWarningsPanelName);
		LogWidgetTree(context, HudPanel, HudWarningsWidgetNames, std::size(HudWarningsWidgetNames));
	}

	AreaLine areaLine = FindAreaLine(text, Area.name);
	if (areaLine.match == LineMatch::None && !Area.inTown && Area.name.empty() && NowMs - Area.changedAtMs >= HudNameDelayMs) {
		// The name is not known: the game shows it when the player enters the
		// area, so the info line that the HUD level name contains is the area line.
		const std::string hudName = ReadHudLevelName(context);
		if (!hudName.empty() && hudName != Area.hudName) {
			Area.hudName = hudName;
			D2RL::LogInfoF(context, "%s: the HUD level name is '%s' (level %u).", PluginPrefix, LogEscape(hudName).c_str(), Area.levelId);
		}
		if (!Area.hudName.empty()) {
			const AreaLine byHudName = FindLineInHudName(text, Area.hudName);
			if (byHudName.match != LineMatch::None) {
				Area.name = byHudName.clean;
				areaLine  = byHudName;
				D2RL::LogInfoF(context, "%s: the area name is '%s' (level %u, from the HUD level name).", PluginPrefix, LogEscape(Area.name).c_str(), Area.levelId);
			}
		}
	}
	if (areaLine.match == LineMatch::None) {
		if (Area.inTown) {
			++Stats.readsInTown; // a town name gets no level
		} else if (Area.name.empty()) {
			++Stats.readsNameUnresolved;
		} else {
			++Stats.readsWithoutAreaLine; // the Automap is closed: no area line
		}
		return;
	}

	const bool hasSuffix   = areaLine.match == LineMatch::SuffixedName;
	const bool wantsNumber = !Area.inTown;
	if (hasSuffix) ++Stats.readsWithSuffix;
	if (!hasSuffix && !wantsNumber) return; // a plain town name is correct
	if (hasSuffix && wantsNumber && areaLine.number == Area.levelId) { // the line shows the area level
		if (!LoggedApply) {
			LoggedApply = true;
			D2RL::LogInfoF(context, "%s: the Automap info line %u shows '%s (%u)'.", PluginPrefix, areaLine.index, LogEscape(Area.name).c_str(), Area.levelId);
		}
		return;
	}

	const uint32_t       level         = wantsNumber ? Area.levelId : 0;
	const size_t         oldSuffixSize = hasSuffix ? areaLine.cleanSize - Area.name.size() : 0;
	const std::string    updated       = WithAreaLevel(text, areaLine.content, areaLine.begin, Area.name, oldSuffixSize, level);
	const auto           written       = widgets->setText(context, InfoText, updated.c_str());
	if (written != Widgets::Result::Success) {
		++Stats.writeFailures;
		if (written == Widgets::Result::StaleHandle || written == Widgets::Result::NotFound || written == Widgets::Result::OwnerMismatch) {
			ForgetInfoText(context);
		}
		LogFailure(context, "the Automap info text could not be written", static_cast<unsigned>(written), WidgetResultNames);
		return;
	}
	++Stats.writes;
	if (!LoggedApply || verbose) {
		LoggedApply = true;
		const std::string shown = level == 0 ? Area.name : Area.name + " (" + std::to_string(level) + ")";
		D2RL::LogInfoF(context, "%s: Automap info line %u now shows '%s'%s.", PluginPrefix, areaLine.index, LogEscape(shown).c_str(),
			level == 0 ? " (town: no area level)" : "");
	}
}

static void OnClientUpdate(const PluginContext* context, const Threads::ClientUpdateEvent* event, void* /*userData*/) noexcept {
	if (context == nullptr || event == nullptr) return;
	++Stats.updates;
	NowMs += event->elapsedMs;
	const uint32_t second = NowMs / 1000;
	if (second != ThisSecond) {
		ThisSecond   = second;
		VerboseCount = 0;
	}
	if (WatchSummaryPending && NowMs >= WatchUntilMs) {
		WatchSummaryPending = false;
		D2RL::LogInfoF(context, "%s: the watch ended.", PluginPrefix);
		LogCounters(context);
	}
	if ((event->flags & Threads::ClientUpdateInGame) == 0 || (event->flags & Threads::ClientUpdateLocalPlayerReady) == 0) {
		if (Area.levelId != 0 || !Area.name.empty() || !Area.hudName.empty()) Area = AreaState {};
		return;
	}
	++Stats.gameUpdates;
	if (!Enabled || TextUnusable || widgets == nullptr) return;
	if (PollMs != 0 && NowMs - LastUpdateMs < PollMs) return;
	LastUpdateMs = NowMs;
	UpdateInfoText(context);
}

// ---- reports (log file) ------------------------------------------------------

static auto DescribeLine(const AreaState& area, const std::string& name) -> std::string {
	if (name.empty()) return "<name unresolved>";
	if (area.inTown) return name;
	return name + " (" + std::to_string(area.levelId) + ")";
}

static auto LogStatus(const PluginContext* context) -> void {
	AreaState area;
	if (ReadArea(context, area)) {
		std::string name;
		if (area.levelId == Area.levelId && area.bank == Area.bank) name = Area.name;
		const char* source = nullptr;
		if (name.empty() && area.levelId != 0) ReadAreaName(context, area, name, &source);
		D2RL::LogInfoF(context, "%s: status: level %u, %s, bank %u, name '%s'; the Automap info line shows %s.", PluginPrefix, area.levelId,
			area.inTown ? "town" : "outside town", static_cast<unsigned>(area.bank), LogEscape(name).c_str(), LogEscape(DescribeLine(area, name)).c_str());
	} else {
		D2RL::LogInfoF(context, "%s: status: no game, or the local player is not available yet.", PluginPrefix);
	}
	D2RL::LogInfoF(context, "%s: status: the Automap info text box is %s; enabled=%s debug=%s poll_ms=%u.", PluginPrefix,
		InfoText == Widgets::InvalidHandle ? "not found (it is looked up in a game)" : "found", Enabled ? "yes" : "no", Debug ? "yes" : "no", PollMs);
	LogCounters(context);
}

// Logs everything that is needed to check the plugin against the game: the
// services, the area and its name columns, the widget tree of the Automap
// info, and how each of its lines relates to the area.
static auto LogDebugSnapshot(const PluginContext* context) -> void {
	D2RL::LogInfoF(context, "%s: ----- debug snapshot (plugin %s) -----", PluginPrefix, PluginVersion);
	if (context->contextSize >= offsetof(PluginContext, loaderVersion) + sizeof(const char*)) {
		D2RL::LogInfoF(context, "%s: D2RLoader %s, game %s (%s), mod '%s'.", PluginPrefix, context->loaderVersion ? context->loaderVersion : "?",
			context->buildVersion ? context->buildVersion : "?", context->buildName ? context->buildName : "?", context->activeMod ? context->activeMod : "(none)");
	}
	if (context->contextSize >= offsetof(PluginContext, pluginLogPath) + sizeof(const wchar_t*)) {
		D2RL::LogInfoF(context, "%s: log file: %s", PluginPrefix, Utf8(context->pluginLogPath).c_str());
	}
	D2RL::LogInfoF(context, "%s: settings: enabled=%s debug=%s poll_ms=%u.", PluginPrefix, Enabled ? "yes" : "no", Debug ? "yes" : "no", PollMs);
	D2RL::LogInfoF(context, "%s: services: Widget %s (size %u, version %u), Thread %s (%u, %u), Unit %s (%u, %u), DataTable %s (%u, %u), Localization %s (%u, %u).", PluginPrefix,
		widgets ? "yes" : "no", widgets ? widgets->serviceSize : 0, widgets ? widgets->serviceVersion : 0, threads ? "yes" : "no", threads ? threads->serviceSize : 0,
		threads ? threads->serviceVersion : 0, units ? "yes" : "no", units ? units->serviceSize : 0, units ? units->serviceVersion : 0, tables ? "yes" : "no",
		tables ? tables->serviceSize : 0, tables ? tables->serviceVersion : 0, strings ? "yes" : "no", strings ? strings->serviceSize : 0, strings ? strings->serviceVersion : 0);

	// The area and the name columns of its Levels row.
	AreaState area;
	if (ReadArea(context, area)) {
		D2RL::LogInfoF(context, "%s: area: level %u, %s, bank %u, resolved name '%s'.", PluginPrefix, area.levelId, area.inTown ? "town" : "outside town",
			static_cast<unsigned>(area.bank), LogEscape(DescribeLine(area, Area.levelId == area.levelId ? Area.name : std::string())).c_str());
		if (const StockLevelName* stock = StockLevelNameFor(area.levelId)) {
			std::string gameText;
			const auto  localized = ReadGameText(context, stock->key, gameText);
			D2RL::LogInfoF(context, "%s: stock level table: key '%s', English '%s'; the game text of d2r:%s is %s '%s'.", PluginPrefix, LogEscape(stock->key).c_str(),
				LogEscape(stock->text).c_str(), LogEscape(stock->key).c_str(), ResultName(static_cast<unsigned>(localized), StringResultNames), LogEscape(gameText).c_str());
		} else {
			D2RL::LogInfoF(context, "%s: stock level table: no level %u (a level of a mod).", PluginPrefix, area.levelId);
		}
		LogLevelsNameLookup(context, area);
	} else {
		D2RL::LogInfoF(context, "%s: area: no game, or the local player is not available yet.", PluginPrefix);
	}

	// The Automap info widget tree, with a fresh lookup.
	ForgetInfoText(context);
	NextLookupMs = 0;
	const bool found = EnsureInfoText(context);
	D2RL::LogInfoF(context, "%s: the Automap info text box: %s.", PluginPrefix, found ? "found" : "not found (see the warning above)");
	if (found) {
		D2RL::LogInfoF(context, "%s: the %s widget tree:", PluginPrefix, HudWarningsPanelName);
		LogWidgetTree(context, HudPanel, HudWarningsWidgetNames, std::size(HudWarningsWidgetNames));
		std::string text;
		const auto read = ReadTextBox(context, InfoText, text);
		D2RL::LogInfoF(context, "%s: InfoText getText: %s", PluginPrefix, ResultName(static_cast<unsigned>(read), WidgetResultNames));
		if (read == Widgets::Result::Success && area.levelId != 0) {
			uint32_t number = 0;
			ForEachLine(text, [&](uint32_t line, size_t /*begin*/, std::string_view content) {
				const std::string clean = std::string(TrimAscii(WithoutColorCodes(content)));
				if (clean.empty()) return;
				std::string gameText;
				const auto  localized = ReadGameText(context, clean, gameText);
				D2RL::LogInfoF(context, "%s:   line %u '%s': the game text of d2r:%s is %s '%s'; name match %s.", PluginPrefix, line, LogEscape(clean).c_str(),
					LogEscape(clean).c_str(), ResultName(static_cast<unsigned>(localized), StringResultNames), LogEscape(gameText).c_str(),
					LineMatchName(MatchAreaLine(clean, Area.levelId == area.levelId ? Area.name : std::string(), number)));
			});
		}
	}

	// The HUD level name: the large name of the area.
	NextLookupMs = 0;
	if (EnsureLevelNameText(context)) {
		D2RL::LogInfoF(context, "%s: the %s widget tree:", PluginPrefix, LevelNamePanelName);
		LogWidgetTree(context, LevelNamesPanel, HudLevelNamesWidgetNames, std::size(HudLevelNamesWidgetNames));
		std::string       text;
		const auto        read    = ReadTextBox(context, LevelNameText, text);
		const std::string escaped = read == Widgets::Result::Success ? LogEscape(text) : std::string();
		D2RL::LogInfoF(context, "%s: %s/%s getText: %s = '%s'.", PluginPrefix, LevelNamePanelName, LevelNameTextName, ResultName(static_cast<unsigned>(read), WidgetResultNames),
			escaped.c_str());
	}

	LogRootPanels(context);
	LogCounters(context);
	D2RL::LogInfoF(context, "%s: ----- end of the debug snapshot -----", PluginPrefix);
}

static auto LogUsage(const PluginContext* context) -> void {
	D2RL::LogInfoF(context, "%s: arealevel commands (reports go to this log file):", PluginPrefix);
	D2RL::LogInfoF(context, "%s:   arealevel            the area and the plugin counters", PluginPrefix);
	D2RL::LogInfoF(context, "%s:   arealevel status     the same", PluginPrefix);
	D2RL::LogInfoF(context, "%s:   arealevel debug      a full diagnostic snapshot", PluginPrefix);
	D2RL::LogInfoF(context, "%s:   arealevel watch [ms] every change of the Automap info text, for ms milliseconds (default %u)", PluginPrefix, DefaultWatchMs);
	D2RL::LogInfoF(context, "%s:   arealevel on | off   turn the area level display on or off", PluginPrefix);
}

static auto AreaLevelCommand(D2R::Game::Client* /*client*/, const D2RL::ConsoleCommandContext* command, void* /*userData*/) noexcept -> D2RL::ConsoleCommandResult {
	if (command == nullptr || command->plugin == nullptr) {
		return D2RL::ConsoleCommandResult::Failed;
	}
	const PluginContext* context = command->plugin;
	std::string_view     args    = command->args != nullptr ? TrimAscii(std::string_view(command->args, command->argsLength)) : std::string_view {};
	if (args.empty() || args == "status") {
		LogStatus(context);
		context->WriteConsoleMessage("vtstech-automap-alvl: the status is in the plugin log file.");
		return D2RL::ConsoleCommandResult::Handled;
	}
	if (args == "debug") {
		LogDebugSnapshot(context);
		context->WriteConsoleMessage("vtstech-automap-alvl: the debug snapshot is in the plugin log file.");
		return D2RL::ConsoleCommandResult::Handled;
	}
	if (args == "watch") {
		std::string_view duration = TrimAscii(args.substr(5));
		uint32_t        ms        = DefaultWatchMs;
		if (!duration.empty()) {
			uint64_t parsed = 0;
			for (const char c : duration) {
				if (c < '0' || c > '9') {
					LogUsage(context);
					return D2RL::ConsoleCommandResult::InvalidArguments;
				}
				parsed = parsed * 10 + static_cast<uint64_t>(c - '0');
				if (parsed > 300000) parsed = 300000;
			}
			ms = parsed < 1000 ? 1000 : static_cast<uint32_t>(parsed);
		}
		WatchUntilMs        = NowMs + ms;
		WatchSummaryPending = true;
		LastLoggedText.clear();
		D2RL::LogInfoF(context, "%s: watch started for %u ms: every change of the Automap info text goes to this log.", PluginPrefix, ms);
		context->WriteConsoleMessage("vtstech-automap-alvl: the watch reports go to the plugin log file.");
		return D2RL::ConsoleCommandResult::Handled;
	}
	if (args == "on" || args == "off") {
		Enabled = args == "on";
		D2RL::LogInfoF(context, "%s: the area level display is %s.", PluginPrefix, Enabled ? "on" : "off; the Automap is left unchanged");
		context->WriteConsoleMessage(Enabled ? "vtstech-automap-alvl: on." : "vtstech-automap-alvl: off.");
		return D2RL::ConsoleCommandResult::Handled;
	}
	LogUsage(context);
	return args == "help" ? D2RL::ConsoleCommandResult::Handled : D2RL::ConsoleCommandResult::InvalidArguments;
}

// ---- plugin entry points -----------------------------------------------------

static constexpr D2RL::PluginInfo AutomapAlvlPluginInfo {
	.infoSize    = D2RL::PluginInfoSize,
	.abiVersion  = D2RL_PLUGIN_ABI_VERSION,
	.id          = "vtstech-automap-alvl",
	.name        = "Automap Area Level Display",
	.version     = PluginVersion,
	.author      = "VTSTech",
	.description = "Shows the area level next to the level name on the Automap.",
	.flags       = D2RL::PluginFlags::Shared,
};

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
	return &AutomapAlvlPluginInfo;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const PluginContext* context) noexcept -> bool {
	if (context == nullptr) {
		return false;
	}

	ReadSettings(context);
	if (!Enabled) {
		context->LogInfo("vtstech-automap-alvl: disabled in config; the Automap is left unchanged.");
		return false;
	}

	// The services the feature needs.
	const auto widgetQuery  = context->QueryService(&widgets);
	const auto threadQuery  = context->QueryService(&threads);
	const auto unitQuery    = context->QueryService(&units);
	const bool widgetFields = widgetQuery == D2RL::ServiceQueryResult::Success && D2RL::HasWidgetServiceField(widgets, D2RL::WidgetServiceGetTextFieldEnd);
	const bool threadFields = threadQuery == D2RL::ServiceQueryResult::Success && D2RL::HasThreadServiceField(threads, D2RL::ThreadServiceRegisterClientUpdateCallbackFieldEnd);
	const bool unitFields   = unitQuery == D2RL::ServiceQueryResult::Success && D2RL::HasUnitServiceField(units, D2RL::UnitServiceRequiredSize);
	if (!widgetFields || !threadFields || !unitFields) {
		D2RL::LogErrorF(context, "%s: a required service is not available: Widget %s%s, Thread %s%s, Unit %s%s.", PluginPrefix,
			ResultName(static_cast<unsigned>(widgetQuery), ServiceResultNames), widgetFields ? "" : " (fields)", ResultName(static_cast<unsigned>(threadQuery), ServiceResultNames),
			threadFields ? "" : " (fields)", ResultName(static_cast<unsigned>(unitQuery), ServiceResultNames), unitFields ? "" : " (fields)");
		widgets = nullptr;
		threads = nullptr;
		units   = nullptr;
		return false;
	}

	// The optional services: the game text of the names, and the data tables for the reports.
	const auto tableQuery  = context->QueryService(&tables);
	const auto stringQuery = context->QueryService(&strings);
	if (stringQuery != D2RL::ServiceQueryResult::Success) {
		context->LogWarn("vtstech-automap-alvl: the Localization service is not available; the area names are English.");
	}

	const Threads::ClientUpdateCallbackRegistration update {
		.structSize    = Threads::ClientUpdateCallbackRegistrationSize,
		.flags         = 0,
		.priority      = 0,
		.reserved      = 0,
		.minIntervalMs = 0,
		.reserved2     = 0,
		.callback      = OnClientUpdate,
		.userData      = nullptr,
	};
	Threads::CallbackHandle updateHandle = Threads::InvalidCallbackHandle;
	const auto               registered  = threads->registerClientUpdateCallback(context, &update, &updateHandle);
	if (registered != Threads::Result::Success || updateHandle == Threads::InvalidCallbackHandle) {
		D2RL::LogErrorF(context, "%s: could not register the client update callback (result %u %s).", PluginPrefix, static_cast<unsigned>(registered),
			ResultName(static_cast<unsigned>(registered), ThreadResultNames));
		return false;
	}

	// Settings that change while the game runs take effect at once.
	const D2RL::PluginApi* api = context->GetApi();
	if (D2RL::HasPluginApiField(api, D2RL::PluginApiRegisterConfigChangedListenerFieldEnd) && api->registerConfigChangedListener != nullptr) {
		const Config::ConfigChangedListener listener {
			.structSize = Config::ConfigChangedListenerSize,
			.flags      = 0,
			.priority   = 0,
			.reserved   = 0,
			.callback   = OnConfigChanged,
			.userData   = nullptr,
		};
		Config::ListenerHandle handle = Config::InvalidHandle;
		if (api->registerConfigChangedListener(context, &listener, &handle) != Config::Result::Success) {
			context->LogWarn("vtstech-automap-alvl: config changes while the game runs stay unnoticed until the next game start.");
		}
	}

	D2RL::ConsoleCommandRegistration arealevel = D2RL::MakeConsoleCommand("arealevel", AreaLevelCommand, "Show the area level of the current area. Reports go to the plugin log file.");
	arealevel.usage                           = "[status | debug | watch [ms] | on | off]";
	if (!context->RegisterConsoleCommand(arealevel)) {
		context->LogWarn("vtstech-automap-alvl: the arealevel console command was refused.");
	}

	const bool hasLoaderVersion = context->contextSize >= offsetof(PluginContext, loaderVersion) + sizeof(const char*);
	if (context->contextSize >= offsetof(PluginContext, pluginLogPath) + sizeof(const wchar_t*)) {
		D2RL::LogInfoF(context, "%s: %s loaded (D2RLoader %s); reports go to %s.", PluginPrefix, PluginVersion,
			hasLoaderVersion && context->loaderVersion != nullptr ? context->loaderVersion : "?", Utf8(context->pluginLogPath).c_str());
	} else {
		D2RL::LogInfoF(context, "%s: %s loaded.", PluginPrefix, PluginVersion);
	}
	D2RL::LogInfoF(context, "%s: Localization service %s, DataTable service %s.", PluginPrefix, ResultName(static_cast<unsigned>(stringQuery), ServiceResultNames),
		ResultName(static_cast<unsigned>(tableQuery), ServiceResultNames));
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	widgets = nullptr;
	threads = nullptr;
	units   = nullptr;
	tables  = nullptr;
	strings = nullptr;
	HudPanel        = Widgets::InvalidHandle;
	InfoText        = Widgets::InvalidHandle;
	LevelNamesPanel = Widgets::InvalidHandle;
	LevelNameText   = Widgets::InvalidHandle;
	TextUnusable    = false;
	Area            = AreaState {};
	LastLoggedText.clear();
	LoggedInfoKey.clear();
	LoggedInfoCount  = 0;
	LoggedNameLookup = false;
}
