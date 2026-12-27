// vtstech-automap-alvl: D2R 1.4.2 plugin that shows the area level next to
// the level name on the Automap's top-right info, like the old
// d2rl-area-level-display (written for D2RLoader 1.3.1) did.
//
// The game builds the info text itself from the level's name in its string
// table (levels.json, key "Cold Plains"). It builds and draws that text
// between the client update and every later callback of a plugin, so a
// plugin cannot change the text box in time. It can change the game text
// the name comes from: the plugin registers a string file that replaces the
// text of level name keys (PluginSDK LOCALIZATION.md, "Replace existing
// text") with the name and the area level, for example "Cold Plains (3)".
// The game shows the same name keys in the waypoint panel, so the setting
// waypoint_panel selects the reach: off (default) only the name of the
// current area carries its level, and the file is registered again on every
// area change; on, every stock level name outside the towns does. Towns
// stay plain. The plugin reads the info text box only to report what the
// game shows. Reports go to the plugin log file; the arealevel console
// command only triggers them.

#include <D2RLPlugin/api.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Config    = D2RL::Config;
namespace Widgets   = D2RL::Widgets;
namespace Threads   = D2RL::Threads;
namespace Units     = D2RL::Units;
namespace Tables    = D2RL::DataTables;
namespace Strings   = D2RL::Localization;
namespace Resources = D2RL::Resources;
using D2RL::PluginContext;

static constexpr char PluginPrefix[]  = "vtstech-automap-alvl";
static constexpr char PluginVersion[] = "0.1.1"; // the public release; the development builds were 0.1.2 to 0.1.7

static constexpr char EnabledKey[] = "vtstech-automap-alvl.enabled";
static constexpr char DebugKey[]   = "vtstech-automap-alvl.debug";
static constexpr char PollMsKey[]  = "vtstech-automap-alvl.poll_ms";
static constexpr char WaypointPanelKey[] = "vtstech-automap-alvl.waypoint_panel";

// The Automap top-right info (data/global/ui/layouts/hudwarningshd.json): the
// HUDWarnings panel holds the multi-line InfoText text box.
static constexpr char HudWarningsPanelName[] = "HUDWarnings";
static constexpr char HudWarningsPanelType[] = "HUDWarningsPanel";
static constexpr char InfoTextName[]         = "InfoText";
static constexpr char TextBoxWidgetType[]    = "TextBoxWidget";

// The widgets of the layout, by name. D2RLoader cannot visit a tree in which
// a name is not unique below its parent (HUDWarnings has two
// QuantityWarningWrapper children), but it finds a widget by name.
static constexpr const char* HudWarningsWidgetNames[] = {
	"BatteryInfoTextWrapper", "BatteryInfoText", "InfoTextWrapper",        "InfoText", "TerrorZoneInfoTextWrapper", "TerrorZoneInfoText",
	"QuantityWarningWrapper", "HostileWarning",  "DurabilityWarning",      "QuantityWarning",
};

// The string file of the plugin (PluginSDK LOCALIZATION.md): its records
// replace the game text of the level name keys. D2RLoader refreshes the
// string tables when the file is registered and when it is removed.
static constexpr char OverridePath[]     = "data/local/lng/strings/d2rloader/vtstech-automap-alvl/automap-levels.json";
static constexpr char GameKeyPrefix[]    = "d2r:";
static constexpr char EnglishCode[]      = "enUS";
static constexpr uint32_t OverrideRetryMs = 1000; // between tries while the game text is not available yet

// The stock town levels: their names show no area level.
static constexpr uint32_t StockTownLevels[] = {1, 40, 75, 103, 109};

// The area levels (aLvl) of one zone, by difficulty: Normal, Nightmare,
// Hell. A zone that has no aLvl for a difficulty has 0 there.
struct AreaLevels {
	uint32_t    normal;
	uint32_t    nightmare;
	uint32_t    hell;
};

// The stock levels of the game (Levels.txt, 137 rows): the level id, the key
// of the level's name in the game text (the levels.json string table), its
// English text, and the area levels of the zone. The game text gives the
// name in the player's language; the English text is the fallback. For 19
// renamed levels the key is the legacy name, for example
// "Chaos Sanctum" for The Chaos Sanctuary.
struct StockLevelName {
	uint32_t    id;
	const char* key;
	const char* text;
	AreaLevels  areaLevels;
};
static constexpr StockLevelName StockLevelNames[] = {
	{ 1, "Rogue Encampment", "Rogue Encampment", { 0, 0, 0 } },
	{ 2, "Blood Moor", "Blood Moor", { 1, 36, 67 } },
	{ 3, "Cold Plains", "Cold Plains", { 2, 36, 68 } },
	{ 4, "Stony Field", "Stony Field", { 4, 37, 68 } },
	{ 5, "Dark Wood", "Dark Wood", { 5, 38, 68 } },
	{ 6, "Black Marsh", "Black Marsh", { 6, 38, 69 } },
	{ 7, "Tamoe Highland", "Tamoe Highland", { 8, 39, 69 } },
	{ 8, "Den of Evil", "Den of Evil", { 1, 36, 79 } },
	{ 9, "Cave Level 1", "Cave Level 1", { 2, 36, 77 } },
	{ 10, "Underground Passage Level 1", "Underground Passage Level 1", { 4, 37, 69 } },
	{ 11, "Hole Level 1", "Hole Level 1", { 5, 38, 80 } },
	{ 12, "Pit Level 1", "Pit Level 1", { 7, 39, 85 } },
	{ 13, "Cave Level 2", "Cave Level 2", { 2, 37, 78 } },
	{ 14, "Underground Passage Level 2", "Underground Passage Level 2", { 4, 38, 85 } },
	{ 15, "Hole Level 2", "Hole Level 2", { 5, 39, 81 } },
	{ 16, "Pit Level 2", "Pit Level 2", { 7, 40, 85 } },
	{ 17, "Burial Grounds", "Burial Grounds", { 3, 36, 80 } },
	{ 18, "Crypt", "Crypt", { 3, 37, 83 } },
	{ 19, "Mausoleum", "Mausoleum", { 3, 37, 85 } },
	{ 20, "Forgotten Tower", "Forgotten Tower", { 0, 0, 0 } },
	{ 21, "Tower Cellar Level 1", "Tower Cellar Level 1", { 7, 38, 75 } },
	{ 22, "Tower Cellar Level 2", "Tower Cellar Level 2", { 7, 39, 76 } },
	{ 23, "Tower Cellar Level 3", "Tower Cellar Level 3", { 7, 40, 77 } },
	{ 24, "Tower Cellar Level 4", "Tower Cellar Level 4", { 7, 41, 78 } },
	{ 25, "Tower Cellar Level 5", "Tower Cellar Level 5", { 7, 42, 79 } },
	{ 26, "Monastery Gate", "Monastery Gate", { 8, 40, 70 } },
	{ 27, "Outer Cloister", "Outer Cloister", { 9, 40, 70 } },
	{ 28, "Barracks", "Barracks", { 9, 40, 70 } },
	{ 29, "Jail Level 1", "Jail Level 1", { 10, 41, 71 } },
	{ 30, "Jail Level 2", "Jail Level 2", { 10, 41, 71 } },
	{ 31, "Jail Level 3", "Jail Level 3", { 10, 41, 71 } },
	{ 32, "Inner Cloister", "Inner Cloister", { 10, 41, 72 } },
	{ 33, "Cathedral", "Cathedral", { 11, 42, 72 } },
	{ 34, "Catacombs Level 1", "Catacombs Level 1", { 11, 42, 72 } },
	{ 35, "Catacombs Level 2", "Catacombs Level 2", { 11, 42, 73 } },
	{ 36, "Catacombs Level 3", "Catacombs Level 3", { 12, 43, 73 } },
	{ 37, "Catacombs Level 4", "Catacombs Level 4", { 12, 43, 73 } },
	{ 38, "Tristram", "Tristram", { 6, 39, 76 } },
	{ 39, "Moo Moo Farm", "The Secret Cow Level", { 28, 64, 81 } },
	{ 40, "Lut Gholein", "Lut Gholein", { 0, 0, 0 } },
	{ 41, "Rocky Waste", "Rocky Waste", { 14, 43, 75 } },
	{ 42, "Dry Hills", "Dry Hills", { 15, 44, 76 } },
	{ 43, "Far Oasis", "Far Oasis", { 16, 45, 76 } },
	{ 44, "Lost City", "Lost City", { 17, 46, 77 } },
	{ 45, "Valley of Snakes", "Valley of Snakes", { 18, 46, 77 } },
	{ 46, "Canyon of the Magi", "Canyon of the Magi", { 16, 48, 79 } },
	{ 47, "Sewers Level 1", "Sewers Level 1", { 13, 43, 74 } },
	{ 48, "Sewers Level 2", "Sewers Level 2", { 13, 43, 74 } },
	{ 49, "Sewers Level 3", "Sewers Level 3", { 14, 44, 75 } },
	{ 50, "Harem Level 1", "Harem Level 1", { 0, 0, 0 } },
	{ 51, "Harem Level 2", "Harem Level 2", { 13, 47, 78 } },
	{ 52, "Palace Cellar Level 1", "Palace Cellar Level 1", { 13, 47, 78 } },
	{ 53, "Palace Cellar Level 2", "Palace Cellar Level 2", { 13, 47, 78 } },
	{ 54, "Palace Cellar Level 3", "Palace Cellar Level 3", { 13, 48, 78 } },
	{ 55, "Stony Tomb Level 1", "Stony Tomb Level 1", { 12, 44, 85 } },
	{ 56, "Halls of the Dead Level 1", "Halls of the Dead Level 1", { 12, 44, 79 } },
	{ 57, "Halls of the Dead Level 2", "Halls of the Dead Level 2", { 13, 45, 81 } },
	{ 58, "Claw Viper Temple Level 1", "Claw Viper Temple Level 1", { 14, 47, 82 } },
	{ 59, "Stony Tomb Level 2", "Stony Tomb Level 2", { 12, 44, 85 } },
	{ 60, "Halls of the Dead Level 3", "Halls of the Dead Level 3", { 13, 45, 82 } },
	{ 61, "Claw Viper Temple Level 2", "Claw Viper Temple Level 2", { 14, 47, 83 } },
	{ 62, "Maggot Lair Level 1", "Maggot Lair Level 1", { 17, 45, 84 } },
	{ 63, "Maggot Lair Level 2", "Maggot Lair Level 2", { 17, 45, 84 } },
	{ 64, "Maggot Lair Level 3", "Maggot Lair Level 3", { 17, 46, 85 } },
	{ 65, "Ancient Tunnels", "Ancient Tunnels", { 17, 46, 85 } },
	{ 66, "Tal Rasha's Tomb", "Tal Rasha's Tomb", { 17, 49, 80 } },
	{ 67, "Tal Rasha's Tomb", "Tal Rasha's Tomb", { 17, 49, 80 } },
	{ 68, "Tal Rasha's Tomb", "Tal Rasha's Tomb", { 17, 49, 80 } },
	{ 69, "Tal Rasha's Tomb", "Tal Rasha's Tomb", { 17, 49, 80 } },
	{ 70, "Tal Rasha's Tomb", "Tal Rasha's Tomb", { 17, 49, 80 } },
	{ 71, "Tal Rasha's Tomb", "Tal Rasha's Tomb", { 17, 49, 80 } },
	{ 72, "Tal Rasha's Tomb", "Tal Rasha's Tomb", { 17, 49, 80 } },
	{ 73, "Duriel's Lair", "Tal Rasha's Chamber", { 17, 49, 80 } },
	{ 74, "Arcane Sanctuary", "Arcane Sanctuary", { 14, 48, 79 } },
	{ 75, "Kurast Docktown", "Kurast Docks", { 0, 0, 0 } },
	{ 76, "Spider Forest", "Spider Forest", { 21, 49, 79 } },
	{ 77, "Great Marsh", "Great Marsh", { 21, 50, 80 } },
	{ 78, "Flayer Jungle", "Flayer Jungle", { 22, 50, 80 } },
	{ 79, "Lower Kurast", "Lower Kurast", { 22, 52, 80 } },
	{ 80, "Kurast Bazaar", "Kurast Bazaar", { 22, 52, 81 } },
	{ 81, "Upper Kurast", "Upper Kurast", { 23, 52, 81 } },
	{ 82, "Kurast Causeway", "Kurast Causeway", { 24, 53, 81 } },
	{ 83, "Travincal", "Travincal", { 24, 54, 82 } },
	{ 84, "Spider Cave", "Arachnid Lair", { 21, 50, 85 } },
	{ 85, "Spider Cavern", "Spider Cavern", { 21, 50, 79 } },
	{ 86, "Swampy Pit Level 1", "Swampy Pit Level 1", { 21, 51, 85 } },
	{ 87, "Swampy Pit Level 2", "Swampy Pit Level 2", { 21, 51, 85 } },
	{ 88, "Flayer Dungeon Level 1", "Flayer Dungeon Level 1", { 22, 51, 81 } },
	{ 89, "Flayer Dungeon Level 2", "Flayer Dungeon Level 2", { 22, 51, 82 } },
	{ 90, "Swampy Pit Level 3", "Swampy Pit Level 3", { 21, 51, 85 } },
	{ 91, "Flayer Dungeon Level 3", "Flayer Dungeon Level 3", { 22, 51, 83 } },
	{ 92, "Sewers Level 1", "Sewers Level 1", { 23, 52, 85 } },
	{ 93, "Sewers Level 2", "Sewers Level 2", { 24, 53, 85 } },
	{ 94, "Ruined Temple", "Ruined Temple", { 23, 53, 85 } },
	{ 95, "Disused Fane", "Disused Fane", { 23, 53, 85 } },
	{ 96, "Forgotten Reliquary", "Forgotten Reliquary", { 23, 53, 85 } },
	{ 97, "Forgotten Temple", "Forgotten Temple", { 24, 54, 85 } },
	{ 98, "Ruined Fane", "Ruined Fane", { 24, 54, 85 } },
	{ 99, "Disused Reliquary", "Disused Reliquary", { 24, 54, 85 } },
	{ 100, "Durance of Hate Level 1", "Durance of Hate Level 1", { 25, 55, 83 } },
	{ 101, "Durance of Hate Level 2", "Durance of Hate Level 2", { 25, 55, 83 } },
	{ 102, "Durance of Hate Level 3", "Durance of Hate Level 3", { 25, 55, 83 } },
	{ 103, "The Pandemonium Fortress", "The Pandemonium Fortress", { 0, 0, 0 } },
	{ 104, "Outer Steppes", "Outer Steppes", { 26, 56, 82 } },
	{ 105, "Plains of Despair", "Plains of Despair", { 26, 56, 83 } },
	{ 106, "City of the Damned", "City of the Damned", { 27, 57, 84 } },
	{ 107, "River of Flame", "River of Flame", { 27, 57, 85 } },
	{ 108, "Chaos Sanctum", "The Chaos Sanctuary", { 28, 58, 85 } },
	{ 109, "Harrogath", "Harrogath", { 0, 0, 0 } },
	{ 110, "Bloody Foothills", "Bloody Foothills", { 24, 58, 80 } },
	{ 111, "Rigid Highlands", "Frigid Highlands", { 25, 59, 81 } },
	{ 112, "Arreat Plateau", "Arreat Plateau", { 26, 60, 81 } },
	{ 113, "Crystalized Cavern Level 1", "Crystalline Passage", { 29, 61, 82 } },
	{ 114, "Cellar of Pity", "Frozen River", { 29, 61, 83 } },
	{ 115, "Crystalized Cavern Level 2", "Glacial Trail", { 29, 61, 83 } },
	{ 116, "Echo Chamber", "Drifter Cavern", { 29, 61, 85 } },
	{ 117, "Tundra Wastelands", "Frozen Tundra", { 27, 60, 81 } },
	{ 118, "Glacial Caves Level 1", "The Ancients' Way", { 29, 62, 82 } },
	{ 119, "Glacial Caves Level 2", "Icy Cellar", { 29, 62, 85 } },
	{ 120, "Rocky Summit", "Arreat Summit", { 37, 68, 87 } },
	{ 121, "Nihlathaks Temple", "Nihlathak's Temple", { 32, 63, 83 } },
	{ 122, "Halls of Anguish", "Halls of Anguish", { 33, 63, 83 } },
	{ 123, "Halls of Death's Calling", "Halls of Pain", { 34, 64, 84 } },
	{ 124, "Halls of Vaught", "Halls of Vaught", { 36, 64, 84 } },
	{ 125, "Hell1", "Abaddon", { 39, 60, 85 } },
	{ 126, "Hell2", "Pit of Acheron", { 39, 61, 85 } },
	{ 127, "Hell3", "Infernal Pit", { 39, 62, 85 } },
	{ 128, "The Worldstone Keep Level 1", "Worldstone Keep Level 1", { 39, 65, 85 } },
	{ 129, "The Worldstone Keep Level 2", "Worldstone Keep Level 2", { 40, 65, 85 } },
	{ 130, "The Worldstone Keep Level 3", "Worldstone Keep Level 3", { 42, 66, 85 } },
	{ 131, "Throne of Destruction", "Throne of Destruction", { 43, 66, 85 } },
	{ 132, "The Worldstone Chamber", "The Worldstone Chamber", { 43, 66, 85 } },
	{ 133, "Pandemonium Run 1", "Matron's Den", { 50, 75, 83 } },
	{ 134, "Pandemonium Run 2", "Forgotten Sands", { 50, 75, 83 } },
	{ 135, "Pandemonium Run 3", "Furnace of Pain", { 50, 75, 83 } },
	{ 136, "Tristram", "Tristram", { 50, 75, 83 } },
	{ 137, "ColossalSummit", "Colossal Summit", { 37, 68, 87 } },
};

static constexpr uint32_t LookupRetryMs        = 1000; // between lookups of the text box
static constexpr uint32_t NameReadIntervalMs   = 1000; // between attempts to read an area name
static constexpr uint32_t FailureLogIntervalMs = 5000; // between repeated failure log lines
static constexpr uint32_t DefaultWatchMs       = 15000;
static constexpr uint32_t MaxVerboseLogsPerSec = 30;
static constexpr uint32_t MaxLoggedInfoTexts  = 8; // per area
static constexpr size_t   MaxWalkNodes         = 400; // per widget tree walk
static constexpr size_t   MaxWalkDepth         = 24;

static constexpr size_t NoIndex = std::string_view::npos;

// D2RLoader keeps the service tables valid while the plugin is loaded.
static const D2RL::WidgetService*       widgets   = nullptr;
static const D2RL::ThreadService*       threads   = nullptr;
static const D2RL::UnitService*         units     = nullptr;
static const D2RL::DataTableService*    tables    = nullptr; // optional: the reports use it
static const D2RL::LocalizationService* strings   = nullptr; // optional: without it the names are English
static const D2RL::ResourceService*     resources = nullptr; // optional: without it the game text stays unchanged

static bool     Enabled      = true;
static bool     WaypointPanel = false; // on: every level name carries its area level; off: only the name of the current area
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
	uint32_t     difficulty = 0; // the current game difficulty: 0 (Normal), 1 (Nightmare), 2 (Hell)
	uint32_t     changedAtMs = 0; // NowMs when the plugin first saw this area
	std::string  name; // the area's display name without the area level; empty until resolved
};
static AreaState Area;

static Widgets::WidgetHandle HudPanel  = Widgets::InvalidHandle;
static Widgets::WidgetHandle InfoText  = Widgets::InvalidHandle;
static uint32_t              NextLookupMs     = 0;
static uint32_t              NextNameReadMs   = 0;
static uint32_t              NextFailureLogMs = 0;
static bool                  TextUnusable     = false; // the widget is not a text box
static std::string LastLoggedText; // the info text of the last verbose report
static uint32_t    WatchUntilMs        = 0;
static bool        WatchSummaryPending = false;
static bool        LoggedTree          = false; // one widget report per session
static bool        LoggedLine          = false; // what the Automap info line shows, once per area
static std::string LastLineShown; // the area line of the last read, as the game shows it
static std::string LoggedInfoKey;  // the info lines without the clock, as last logged
static uint32_t    LoggedInfoCount  = 0; // info texts logged for the area
static bool        LoggedNameLookup = false; // the name lookup details, once per area

// The string file: its registration, the language of its records, and
// whether the plugin is done trying to register it.
static Resources::RegistrationHandle Override         = Resources::InvalidHandle;
static std::string                   OverrideLanguage;
static std::string                   OverrideKey; // the key of the file with the current area only; empty for the file with every level name
static std::string                   OverrideText; // the new text of that key
static size_t                       OverrideRecords = 0;
static bool                         OverrideDone    = false;
static uint32_t                     NextOverrideTryMs = 0;
static Strings::LanguageListenerHandle LanguageListener = 0;
static bool                         LanguageListenerTried = false;
static uint32_t                     NextLanguageTryMs = 0;

struct Counters {
	uint64_t updates = 0;
	uint64_t gameUpdates = 0;
	uint64_t lookups = 0;
	uint64_t lookupFailures = 0;
	uint64_t reads = 0;
	uint64_t readFailures = 0;
	uint64_t readsWithLevel = 0; // the area line had the area level
	uint64_t readsBareName = 0; // the area line was the bare name
	uint64_t readsOtherLevel = 0; // the area line had another number
	uint64_t readsWithoutAreaLine = 0;
	uint64_t readsNameUnresolved = 0;
	uint64_t readsInTown = 0;
	uint64_t overrideTries = 0;
	uint64_t registrations = 0;
	uint64_t registrationFailures = 0;
};
static Counters Stats;

// ---- log helpers -------------------------------------------------------------

static constexpr const char* WidgetResultNames[]  = {"Success", "InvalidArgument", "Unsupported", "Unavailable", "NotFound", "Busy", "OwnerInactive", "OwnerMismatch", "StaleHandle", "CallbackFault", "BufferTooSmall", "WrongThread", "LimitReached"};
static constexpr const char* TableResultNames[]   = {"Success", "InvalidArgument", "Unsupported", "Unavailable", "Conflict", "NotFound", "Busy", "OwnerInactive", "OwnerMismatch", "StaleHandle", "CallbackFault", "WrongThread", "TypeMismatch", "OutOfRange", "OutsideCallback"};
static constexpr const char* StringResultNames[]  = {"Success", "InvalidArgument", "Unavailable", "NotFound", "BufferTooSmall", "OwnerInactive", "CallbackFault", "WrongThread", "LimitReached"};
static constexpr const char* ThreadResultNames[]  = {"Success", "InvalidArgument", "Unavailable", "Busy", "OwnerInactive", "CallbackFault", "LimitReached", "NotFound", "OwnerMismatch"};
static constexpr const char* ResourceResultNames[] = {"Success", "InvalidArgument", "Unsupported", "Unavailable", "Conflict", "NotFound", "Busy", "OwnerInactive", "OwnerMismatch", "StaleHandle", "CallbackFault", "TooLarge", "WrongThread", "LimitReached"};
static constexpr const char* ServiceResultNames[] = {"Success", "InvalidArgument", "UnknownService", "UnsupportedVersion", "Unavailable", "OwnerInactive"};
static constexpr const char* RegistrationStateNames[] = {"Unknown", "Staged", "Active", "Closing"};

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

// A fixed-size char array from D2RLoader, as a string.
template <size_t N>
static auto FieldText(const char (&field)[N]) noexcept -> std::string_view {
	size_t length = 0;
	while (length < N && field[length] != '\0') ++length;
	return std::string_view(field, length);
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
		"%s: counters: updates %llu (in game %llu), lookups %llu (failed %llu), reads %llu (failed %llu, with the area level %llu, bare name %llu,"
		" another number %llu, without an area line %llu, area name unresolved %llu, in town %llu), string file tries %llu, registrations %llu (failed %llu).",
		PluginPrefix, Count(Stats.updates), Count(Stats.gameUpdates), Count(Stats.lookups), Count(Stats.lookupFailures), Count(Stats.reads), Count(Stats.readFailures),
		Count(Stats.readsWithLevel), Count(Stats.readsBareName), Count(Stats.readsOtherLevel), Count(Stats.readsWithoutAreaLine), Count(Stats.readsNameUnresolved),
		Count(Stats.readsInTown), Count(Stats.overrideTries), Count(Stats.registrations), Count(Stats.registrationFailures));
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

// ---- the string file (pure parts) --------------------------------------------

// The area level as it follows a level name: " (12)". Empty for a level
// without an area level.
static auto AreaLevelSuffix(uint32_t areaLevel) -> std::string {
	if (areaLevel == 0) return std::string();
	return " (" + std::to_string(areaLevel) + ")";
}

// A level name without the area level of the plugin: "Cold Plains (2)" is
// "Cold Plains". The game text of a level key carries the area level as
// long as the string file of the plugin is registered.
static auto WithoutAreaLevel(std::string_view name, uint32_t areaLevel) -> std::string_view {
	const std::string suffix = AreaLevelSuffix(areaLevel);
	if (suffix.empty()) return name;
	if (name.size() > suffix.size() && name.substr(name.size() - suffix.size()) == suffix) name.remove_suffix(suffix.size());
	return name;
}

// One record of the string file: the key of a level name and its new text.
struct OverrideRecord {
	std::string key; // without the d2r: prefix
	std::string text;
};

// A JSON string. UTF-8 stays as it is; quotes, backslashes and control
// bytes are escaped.
static auto JsonQuote(std::string_view text) -> std::string {
	std::string out;
	out.reserve(text.size() + 2);
	out.push_back('"');
	for (const char c : text) {
		switch (c) {
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default:
				if (static_cast<unsigned char>(c) < 0x20) {
					char escaped[8] {};
					std::snprintf(escaped, sizeof(escaped), "\\u%04X", static_cast<unsigned>(static_cast<unsigned char>(c)));
					out += escaped;
				} else {
					out.push_back(c);
				}
		}
	}
	out.push_back('"');
	return out;
}

// Builds the string file: a JSON array with one record per entry, each for
// one language, as PluginSDK LOCALIZATION.md describes it.
static auto BuildOverrideJson(std::string_view language, const std::vector<OverrideRecord>& records) -> std::string {
	std::string out = "[\n";
	for (size_t i = 0; i < records.size(); ++i) {
		out += "  { \"Key\": ";
		out += JsonQuote(std::string(GameKeyPrefix) + records[i].key);
		out += ", ";
		out += JsonQuote(language);
		out += ": ";
		out += JsonQuote(records[i].text);
		out += i + 1 < records.size() ? " },\n" : " }\n";
	}
	out += "]\n";
	return out;
}

// ---- area and level name -----------------------------------------------------

static auto IsStockTown(uint32_t levelId) noexcept -> bool {
	for (const uint32_t town : StockTownLevels) {
		if (town == levelId) return true;
	}
	return false;
}

// The stock level with an id, or null for a level that a mod added.
static auto StockLevelNameFor(uint32_t levelId) noexcept -> const StockLevelName* {
	for (const auto& level : StockLevelNames) {
		if (level.id == levelId) return &level;
	}
	return nullptr;
}

// How many stock levels use a name key. Levels that share one name (the
// seven Tombs of Tal Rasha) have one game text, so they cannot each show
// their own level.
static auto StockKeyUseCount(std::string_view key) noexcept -> size_t {
	size_t count = 0;
	for (const auto& level : StockLevelNames) {
		if (key == level.key) ++count;
	}
	return count;
}

// The area level of a level id for the current difficulty: the aLvl of the
// zone for the current game difficulty (0 (Normal), 1 (Nightmare),
// 2 (Hell)); 0 for a level the plugin does not know or that has no aLvl.
static auto AreaLevelOf(uint32_t levelId) noexcept -> uint32_t {
	const StockLevelName* stock = StockLevelNameFor(levelId);
	if (stock == nullptr) return 0;
	const AreaLevels& levels = stock->areaLevels;
	switch (Area.difficulty) {
		case 1: return levels.nightmare;
		case 2: return levels.hell;
		default: return levels.normal;
	}
}

// Reads the difficulty of the current game: 0 (Normal), 1 (Nightmare),
// 2 (Hell). Without the Unit service the difficulty stays 0.
static auto ReadDifficulty(const PluginContext* context) -> uint32_t {
	if (units == nullptr || !D2RL::HasUnitServiceField(units, D2RL::UnitServiceGetSessionInfoFieldEnd) || units->getSessionInfo == nullptr) return 0;
	Units::SessionInfo info { .structSize = Units::SessionInfoSize };
	if (units->getSessionInfo(context, &info) != Units::Result::Success) return 0;
	return info.difficulty;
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
	area.difficulty = ReadDifficulty(context);
	return true;
}

// Copies the game text of a d2r: key.
static auto ReadGameText(const PluginContext* context, std::string_view key, std::string& text) -> Strings::Result {
	if (strings == nullptr || !D2RL::HasLocalizationServiceField(strings, D2RL::LocalizationServiceRequiredSize) || strings->getStringByKey == nullptr) {
		return Strings::Result::Unavailable;
	}
	const std::string    lookup = std::string(GameKeyPrefix).append(key);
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

// The code of the game's text language, for example enUS. Empty while no
// string catalog is published.
static auto ReadLanguage(const PluginContext* context) -> std::string {
	if (strings == nullptr || !D2RL::HasLocalizationServiceField(strings, D2RL::LocalizationServiceGetLanguageFieldEnd) || strings->getLanguage == nullptr) return {};
	Strings::LanguageInfo info { .structSize = Strings::LanguageInfoSize };
	if (strings->getLanguage(context, &info) != Strings::Result::Success) return {};
	return std::string(FieldText(info.code));
}

// Resolves the area's display name without the area level. The stock level
// table gives the key of the name and the game text gives the name in the
// player's language; the English text of the table is the fallback. source
// names the way the name came.
static auto ReadAreaName(const PluginContext* context, const AreaState& area, std::string& name, const char** source) -> bool {
	const StockLevelName* stock = StockLevelNameFor(area.levelId);
	if (stock == nullptr) return false; // a level that a mod added
	std::string text;
	const auto  result = ReadGameText(context, stock->key, text);
	if (result == Strings::Result::Success && !TrimAscii(text).empty()) {
		name = std::string(TrimAscii(WithoutAreaLevel(TrimAscii(text), AreaLevelOf(area.levelId))));
		*source = "from the stock level table and the game text";
	} else {
		name = stock->text;
		*source = result == Strings::Result::NotFound ? "from the stock level table; the game text has no such key" : "from the stock level table; the game text is not available";
	}
	return true;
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

// ---- the string file ---------------------------------------------------------

// The milliseconds a call took.
static auto ElapsedMs(const std::chrono::steady_clock::time_point& start) noexcept -> unsigned long long {
	return static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

// The stock level with an id when it is outside the towns and has an area
// level, or null: the levels whose names get an area level.
static auto StockLevelWithAreaLevel(uint32_t levelId) noexcept -> const StockLevelName* {
	const StockLevelName* stock = StockLevelNameFor(levelId);
	return stock != nullptr && !IsStockTown(levelId) && AreaLevelOf(levelId) != 0 ? stock : nullptr;
}

// Collects the records of the string file with every stock level outside
// the towns whose name key no other stock level uses, with the game text of
// the key and its area level. The game text is read before the plugin
// changes it, so the names are the game's, in the player's language.
// Returns false while no string catalog is published.
static auto CollectOverrides(const PluginContext* context, std::vector<OverrideRecord>& records, std::string& language, size_t& missing) -> bool {
	records.clear();
	missing  = 0;
	language = EnglishCode;
	if (strings != nullptr) {
		language = ReadLanguage(context);
		if (language.empty()) return false;
	}
	for (const auto& level : StockLevelNames) {
		if (StockLevelWithAreaLevel(level.id) == nullptr || StockKeyUseCount(level.key) != 1) continue;
		std::string name;
		if (strings != nullptr) {
			std::string text;
			if (ReadGameText(context, level.key, text) != Strings::Result::Success || TrimAscii(text).empty()) {
				++missing;
				continue;
			}
			name.assign(TrimAscii(text));
		} else {
			name = level.text; // without the Localization service the names are English
		}
		const uint32_t areaLevel = AreaLevelOf(level.id);
		const std::string_view base = TrimAscii(WithoutAreaLevel(name, areaLevel));
		records.push_back({ level.key, std::string(base) + AreaLevelSuffix(areaLevel) });
	}
	return true;
}

// The record of the string file with the name of the current area only: the
// game text of its key with its area level. Levels may share a name key (the
// seven Tombs of Tal Rasha); as the only record it still gives the area its
// own level. Returns false while no string catalog is published. The record
// is empty in a town and for a level that a mod added.
static auto CollectAreaOverride(const PluginContext* context, const AreaState& area, OverrideRecord& record, std::string& language) -> bool {
	record.key.clear();
	record.text.clear();
	language = EnglishCode;
	const StockLevelName* stock = StockLevelWithAreaLevel(area.levelId);
	if (stock == nullptr) return true;
	if (strings != nullptr) {
		language = ReadLanguage(context);
		if (language.empty()) return false;
	}
	std::string name;
	if (strings != nullptr) {
		std::string text;
		if (ReadGameText(context, stock->key, text) != Strings::Result::Success || TrimAscii(text).empty()) {
			D2RL::LogWarnF(context, "%s: the key '%s' of level %u has no game text; the Automap shows the plain name.", PluginPrefix, LogEscape(stock->key).c_str(), area.levelId);
			return true;
		}
		name.assign(TrimAscii(text));
	} else {
		name = stock->text; // without the Localization service the names are English
	}
	record.key  = stock->key;
	const uint32_t areaLevel = AreaLevelOf(area.levelId);
	record.text = std::string(TrimAscii(WithoutAreaLevel(name, areaLevel))) + AreaLevelSuffix(areaLevel);
	return true;
}

// Removes the string file. D2RLoader refreshes the string tables, so the
// level names are the game's again.
static auto RemoveOverride(const PluginContext* context) -> void {
	if (resources == nullptr || Override == Resources::InvalidHandle) return;
	const auto           handle = Override;
	Override                    = Resources::InvalidHandle;
	OverrideRecords             = 0;
	OverrideKey.clear();
	OverrideText.clear();
	const auto start  = std::chrono::steady_clock::now();
	const auto result = resources->unregisterResource(context, handle);
	OverrideLanguage.clear();
	D2RL::LogInfoF(context, "%s: the string file is removed (%s, %llu ms): the level names are the game's again.", PluginPrefix,
		ResultName(static_cast<unsigned>(result), ResourceResultNames), ElapsedMs(start));
}

// Registers the string file with records for one language. what names the
// content for the log. Returns false when no string catalog is published, so
// that the caller tries again later.
static auto RegisterOverrideFile(const PluginContext* context, std::string_view language, const std::vector<OverrideRecord>& records, const char* what) -> bool {
	RemoveOverride(context);
	const std::string json = BuildOverrideJson(language, records);
	const Resources::ResourceRegistration registration {
		.structSize = Resources::ResourceRegistrationSize,
		.flags      = 0,
		.path       = OverridePath,
		.bytes      = json.data(),
		.byteCount  = json.size(),
	};
	Resources::RegistrationHandle handle = Resources::InvalidHandle;
	const auto                     start  = std::chrono::steady_clock::now();
	const auto result = resources == nullptr ? Resources::Result::Unavailable : resources->registerResource(context, &registration, &handle);
	const auto elapsed = ElapsedMs(start);
	++Stats.registrations;
	if (result != Resources::Result::Success || handle == Resources::InvalidHandle) {
		++Stats.registrationFailures;
		D2RL::LogWarnF(context, "%s: the string file %s could not be registered for %s (result %u %s); the level names are the game's.", PluginPrefix, OverridePath, what,
			static_cast<unsigned>(result), ResultName(static_cast<unsigned>(result), ResourceResultNames));
		return true;
	}
	Override          = handle;
	OverrideLanguage  = language;
	OverrideRecords   = records.size();
	OverrideKey       = records.size() == 1 ? records[0].key : std::string(); // the current-area file names one key
	OverrideText      = records.size() == 1 ? records[0].text : std::string();
	D2RL::LogInfoF(context, "%s: the string file %s is registered for %s: %llu level names of the game text end with their area level now (language %s, %llu bytes, %llu ms).",
		PluginPrefix, OverridePath, what, Count(OverrideRecords), OverrideLanguage.c_str(), Count(json.size()), elapsed);
	return true;
}

// Registers the string file with every stock level whose name key is used
// by one level: every level name of the game carries its area level, in the
// Automap and wherever the game shows the name, for example in the waypoint
// panel. Returns false while no string catalog is published.
static auto RegisterAllOverrides(const PluginContext* context) -> bool {
	std::vector<OverrideRecord> records;
	std::string                 language;
	size_t                      missing = 0;
	if (!CollectOverrides(context, records, language, missing)) return false;
	if (records.empty()) {
		RemoveOverride(context);
		D2RL::LogWarnF(context, "%s: no stock level name has game text, so there is nothing to register; the level names are the game's.", PluginPrefix);
		return true;
	}
	if (missing != 0) {
		for (const auto& level : StockLevelNames) {
			if (StockLevelWithAreaLevel(level.id) == nullptr || StockKeyUseCount(level.key) != 1) continue;
			std::string text;
			if (ReadGameText(context, level.key, text) != Strings::Result::Success || TrimAscii(text).empty()) {
				D2RL::LogInfoF(context, "%s:   level %u: the key '%s' has no game text and stays plain.", PluginPrefix, level.id, LogEscape(level.key).c_str());
			}
		}
	}
	return RegisterOverrideFile(context, language, records, "every stock level outside the towns");
}

// Brings the string file in line with the enabled and waypoint_panel
// settings. With waypoint_panel on, every level name carries its area level.
// Otherwise only the name of the current area does: the Automap shows the
// level of the area the player is in, and the waypoint panel is plain except
// for that area. Returns false while no string catalog is published.
static auto ApplyOverride(const PluginContext* context) -> bool {
	if (!Enabled) {
		RemoveOverride(context);
		return true;
	}
	if (WaypointPanel) {
		if (Override != Resources::InvalidHandle && !OverrideKey.empty()) RemoveOverride(context); // the file of the current area only
		return Override != Resources::InvalidHandle ? true : RegisterAllOverrides(context);
	}
	if (Override != Resources::InvalidHandle && OverrideKey.empty()) RemoveOverride(context); // the file with every level name
	OverrideRecord record;
	std::string    language;
	if (!CollectAreaOverride(context, Area, record, language)) return false;
	if (record.key.empty()) { // a town, a level of a mod, or no game: nothing carries a level
		RemoveOverride(context);
		return true;
	}
	if (Override != Resources::InvalidHandle && OverrideText == record.text && OverrideLanguage == language) return true; // registered for this area
	char what[160] {};
	std::snprintf(what, sizeof(what), "level %u ('%s')", Area.levelId, LogEscape(record.key).c_str());
	return RegisterOverrideFile(context, language, { record }, what);
}

// Registers the string file again after a change: the settings, the text
// language, or a new try.
static auto ReapplyOverride(const PluginContext* context) -> void {
	OverrideDone         = ApplyOverride(context);
	NextOverrideTryMs    = NowMs + OverrideRetryMs;
}

// D2RLoader calls this after the game changed its text language: the records
// of the string file are in the old language, so it is registered again.
static void OnLanguageChanged(const PluginContext* context, const Strings::LanguageChangedEvent* event, void* /*userData*/) noexcept {
	if (context == nullptr || event == nullptr) return;
	const std::string previous = std::string(FieldText(event->previousCode));
	const std::string current  = std::string(FieldText(event->currentCode));
	D2RL::LogInfoF(context, "%s: the text language changed from %s to %s: the string file is registered again.", PluginPrefix, previous.c_str(), current.c_str());
	RemoveOverride(context);
	ReapplyOverride(context);
}

// Logs the state of the string file.
static auto LogOverride(const PluginContext* context) -> void {
	D2RL::LogInfoF(context, "%s: level names with an area level: %s (waypoint_panel=%s).", PluginPrefix,
		WaypointPanel ? "every stock level outside the towns whose name key is used by one level" : "the current area only, outside the towns",
		WaypointPanel ? "yes" : "no");
	if (resources == nullptr) {
		D2RL::LogInfoF(context, "%s: string file: the Resource service is not available; the level names are the game's.", PluginPrefix);
		return;
	}
	D2RL::LogInfoF(context, "%s: string file: %s.", PluginPrefix, OverridePath);
	if (Override == Resources::InvalidHandle) {
		D2RL::LogInfoF(context, "%s:   not registered (%s).", PluginPrefix,
			!Enabled ? "the display is off; arealevel on registers it"
			         : OverrideDone ? "nothing to register for this area, or see the warning above; arealevel on tries again"
			                        : "the game text is not available yet; the client updates try again");
		return;
	}
	Resources::RegistrationInfo info { .structSize = Resources::RegistrationInfoSize };
	const auto described = resources->getRegistrationInfo != nullptr ? resources->getRegistrationInfo(context, Override, &info) : Resources::Result::Unavailable;
	if (described != Resources::Result::Success) {
		D2RL::LogInfoF(context, "%s:   registered (handle %llu); its state is not available (%s).", PluginPrefix, Count(Override),
			ResultName(static_cast<unsigned>(described), ResourceResultNames));
		return;
	}
	const std::string forKey = OverrideKey.empty() ? std::string() : ", for the key '" + LogEscape(OverrideKey) + "'";
	D2RL::LogInfoF(context, "%s:   registered (handle %llu, state %s, %llu bytes): %llu records in language %s%s.", PluginPrefix, Count(Override),
		ResultName(static_cast<unsigned>(info.state), RegistrationStateNames), Count(info.byteCount), Count(OverrideRecords), OverrideLanguage.c_str(), forKey.c_str());
}

// ---- settings ----------------------------------------------------------------

// Reads a boolean setting. A missing key or file, or an unreadable value,
// keeps the default.
static auto ReadBoolSetting(const PluginContext* context, const char* key, bool fallback, bool& value) -> void {
	value = fallback;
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
	ReadBoolSetting(context, WaypointPanelKey, false, WaypointPanel);
	ReadMillisecondsSetting(context, PollMsKey, 0, PollMs);
}

static void OnConfigChanged(const PluginContext* context, const D2RL::Config::ConfigChangedEvent* /*event*/, void* /*userData*/) noexcept {
	if (context == nullptr) return;
	ReadSettings(context);
	D2RL::LogInfoF(context, "%s: settings after the config change: enabled=%s waypoint_panel=%s debug=%s poll_ms=%u.", PluginPrefix, Enabled ? "yes" : "no", WaypointPanel ? "yes" : "no",
		Debug ? "yes" : "no", PollMs);
	RemoveOverride(context); // the file of the previous settings
	ReapplyOverride(context);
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

// The handles the plugin keeps between updates.
static auto IsKeptHandle(Widgets::WidgetHandle handle) noexcept -> bool {
	return handle == HudPanel || handle == InfoText;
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
		std::snprintf(message, sizeof(message), "the %s panel (%s) was not found; the Automap info is not reported", what, panelName);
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
		std::snprintf(message, sizeof(message), "the %s text box (%s/%s) was not found; the Automap info is not reported", what, panelName, textName);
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

static auto ForgetInfoText(const PluginContext* context) -> void {
	ForgetTextBox(context, HudPanel, InfoText);
}

// Reads the area of the local player and logs every change. Returns false
// while the player has no room. changed tells that the area is new.
static auto TrackArea(const PluginContext* context, bool& changed) -> bool {
	changed = false;
	AreaState now;
	if (!ReadArea(context, now)) return false;
	if (now.levelId == Area.levelId && now.inTown == Area.inTown && now.bank == Area.bank && now.difficulty == Area.difficulty) return Area.levelId != 0;
	changed          = true;
	Area             = now;
	Area.changedAtMs = NowMs;
	LoggedInfoKey.clear();
	LoggedInfoCount  = 0;
	LoggedNameLookup = false;
	LoggedLine       = false;
	LastLineShown.clear();
	if (Area.levelId == 0) return false;
	const StockLevelName* stock = StockLevelNameFor(Area.levelId);
	const char*           what  = Area.inTown ? "town: no area level"
	                               : stock == nullptr ? "not a stock level: the plugin does not know its name key, so no area level"
	                                                  : WaypointPanel ? "the area level is shown with every level name"
	                                                                  : "the area level is shown with the name of this area";
	D2RL::LogInfoF(context, "%s: area changed to level %u (%s).", PluginPrefix, Area.levelId, what);
	return true;
}

// Reads the Automap info text box and reports whether the game shows the
// area level. The game builds the text itself from the level's name in its
// string table; the plugin changes that game text (the string file), not
// the text box, which the game builds and draws before any later callback.
static auto CheckInfoText(const PluginContext* context) -> void {
	if (Area.levelId == 0) return; // the player has no room yet

	if (Area.name.empty() && NowMs >= NextNameReadMs) {
		NextNameReadMs = NowMs + NameReadIntervalMs;
		const char* source = nullptr;
		if (ReadAreaName(context, Area, Area.name, &source)) {
			D2RL::LogInfoF(context, "%s: the area name is '%s' (level %u, %s).", PluginPrefix, LogEscape(Area.name).c_str(), Area.levelId, source != nullptr ? source : "?");
		} else if (!LoggedNameLookup) {
			LoggedNameLookup = true;
			D2RL::LogInfoF(context, "%s: the stock level table has no level %u: its name key is unknown, so the string file leaves it alone.", PluginPrefix, Area.levelId);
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

	const AreaLine areaLine = FindAreaLine(text, Area.name);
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

	const bool withLevel = areaLine.match == LineMatch::SuffixedName && areaLine.number == AreaLevelOf(Area.levelId);
	if (withLevel) {
		++Stats.readsWithLevel;
	} else if (areaLine.match == LineMatch::SuffixedName) {
		++Stats.readsOtherLevel;
	} else {
		++Stats.readsBareName;
	}
	LastLineShown = areaLine.clean;
	if (LoggedLine) return;
	LoggedLine = true;

	const StockLevelName* stock = StockLevelNameFor(Area.levelId);
	if (Area.inTown) {
		if (areaLine.match == LineMatch::SuffixedName) {
			D2RL::LogInfoF(context, "%s: the Automap info line %u shows '%s' in a town: a mod or another plugin adds the level.", PluginPrefix, areaLine.index,
				LogEscape(areaLine.clean).c_str());
		}
		return;
	}
	if (withLevel) {
		D2RL::LogInfoF(context, "%s: the Automap info line %u shows '%s'%s.", PluginPrefix, areaLine.index, LogEscape(areaLine.clean).c_str(),
			Override != Resources::InvalidHandle ? ": the game takes the name from the string file" : ": the string file is not registered, so another source adds the level");
	} else if (areaLine.match == LineMatch::SuffixedName) {
		D2RL::LogInfoF(context, "%s: the Automap info line %u shows '%s': the number is not the area level %u.", PluginPrefix, areaLine.index, LogEscape(areaLine.clean).c_str(),
			AreaLevelOf(Area.levelId));
	} else if (WaypointPanel && stock != nullptr && StockKeyUseCount(stock->key) != 1) {
		D2RL::LogInfoF(context, "%s: the Automap info line %u shows '%s': %llu stock levels share this name, so the string file leaves it alone.", PluginPrefix, areaLine.index,
			LogEscape(areaLine.clean).c_str(), Count(StockKeyUseCount(stock->key)));
	} else {
		D2RL::LogInfoF(context, "%s: the Automap info line %u shows '%s' without the area level%s.", PluginPrefix, areaLine.index, LogEscape(areaLine.clean).c_str(),
			Override != Resources::InvalidHandle ? ", although the string file is registered: the game does not take this name from the overridden key" : " (the string file is not registered)");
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
	// The language listener needs the UI thread: the load runs on another one.
	if (!LanguageListenerTried && NowMs >= NextLanguageTryMs && strings != nullptr && strings->registerLanguageListener != nullptr
		&& D2RL::HasLocalizationServiceField(strings, D2RL::LocalizationServiceRegisterLanguageListenerFieldEnd)) {
		const Strings::LanguageListener listener {
			.structSize = Strings::LanguageListenerSize,
			.flags      = 0,
			.priority   = 0,
			.reserved   = 0,
			.callback   = OnLanguageChanged,
			.userData   = nullptr,
		};
		LanguageListener = 0;
		const auto listened = strings->registerLanguageListener(context, &listener, &LanguageListener);
		if (listened == Strings::Result::Success) {
			LanguageListenerTried = true;
		} else if (listened != Strings::Result::Unavailable) {
			LanguageListenerTried = true;
			D2RL::LogWarnF(context, "%s: a change of the text language is not noticed (result %u %s); the area levels stay in the language of the last registration.",
				PluginPrefix, static_cast<unsigned>(listened), ResultName(static_cast<unsigned>(listened), StringResultNames));
		} else {
			NextLanguageTryMs = NowMs + OverrideRetryMs; // without a client UI there is nothing to listen for yet
		}
	}

	// The area, also while the display is off, so that arealevel on knows it.
	bool changed = false;
	TrackArea(context, changed);
	if ((event->flags & Threads::ClientUpdateInGame) == 0 || (event->flags & Threads::ClientUpdateLocalPlayerReady) == 0) {
		if (Area.levelId != 0 || !Area.name.empty()) {
			Area = AreaState {};
			if (Enabled && !WaypointPanel) RemoveOverride(context); // the name of the area of the last game is not the current one
		}
		return;
	}
	++Stats.gameUpdates;
	if (!Enabled) return;
	if (resources != nullptr) {
		if (changed) {
			ReapplyOverride(context);
		} else if (!OverrideDone && NowMs >= NextOverrideTryMs) { // the game text may not be available yet
			++Stats.overrideTries;
			ReapplyOverride(context);
		}
	}
	if (TextUnusable || widgets == nullptr) return;
	if (PollMs != 0 && NowMs - LastUpdateMs < PollMs) return;
	LastUpdateMs = NowMs;
	CheckInfoText(context);
}

// ---- reports (log file) ------------------------------------------------------

static auto DescribeLine(const AreaState& area, const std::string& name) -> std::string {
	if (name.empty()) return "<name unresolved>";
	if (area.inTown) return name;
	return name + AreaLevelSuffix(AreaLevelOf(area.levelId));
}

static auto LogStatus(const PluginContext* context) -> void {
	AreaState area;
	if (ReadArea(context, area)) {
		std::string name;
		if (area.levelId == Area.levelId && area.bank == Area.bank) name = Area.name;
		const char* source = nullptr;
		if (name.empty() && area.levelId != 0) ReadAreaName(context, area, name, &source);
		D2RL::LogInfoF(context, "%s: status: level %u, %s, bank %u, name '%s'; the Automap info line should show %s.", PluginPrefix, area.levelId,
			area.inTown ? "town" : "outside town", static_cast<unsigned>(area.bank), LogEscape(name).c_str(), LogEscape(DescribeLine(area, name)).c_str());
	} else {
		D2RL::LogInfoF(context, "%s: status: no game, or the local player is not available yet.", PluginPrefix);
	}
	D2RL::LogInfoF(context, "%s: status: the Automap info text box is %s; its area line last showed %s; enabled=%s waypoint_panel=%s debug=%s poll_ms=%u.", PluginPrefix,
		InfoText == Widgets::InvalidHandle ? "not found (it is looked up in a game)" : "found", LastLineShown.empty() ? "<nothing>" : LogEscape(LastLineShown).c_str(),
		Enabled ? "yes" : "no", WaypointPanel ? "yes" : "no", Debug ? "yes" : "no", PollMs);
	LogOverride(context);
	LogCounters(context);
}

// Logs everything that is needed to check the plugin against the game: the
// services, the string file, the area and its name columns, the widget tree
// of the Automap info, and how each of its lines relates to the area.
static auto LogDebugSnapshot(const PluginContext* context) -> void {
	D2RL::LogInfoF(context, "%s: ----- debug snapshot (plugin %s) -----", PluginPrefix, PluginVersion);
	if (context->contextSize >= offsetof(PluginContext, loaderVersion) + sizeof(const char*)) {
		D2RL::LogInfoF(context, "%s: D2RLoader %s, game %s (%s), mod '%s'.", PluginPrefix, context->loaderVersion ? context->loaderVersion : "?",
			context->buildVersion ? context->buildVersion : "?", context->buildName ? context->buildName : "?", context->activeMod ? context->activeMod : "(none)");
	}
	if (context->contextSize >= offsetof(PluginContext, pluginLogPath) + sizeof(const wchar_t*)) {
		D2RL::LogInfoF(context, "%s: log file: %s", PluginPrefix, Utf8(context->pluginLogPath).c_str());
	}
	D2RL::LogInfoF(context, "%s: settings: enabled=%s waypoint_panel=%s debug=%s poll_ms=%u.", PluginPrefix, Enabled ? "yes" : "no", WaypointPanel ? "yes" : "no",
		Debug ? "yes" : "no", PollMs);
	D2RL::LogInfoF(context, "%s: services: Widget %s (size %u, version %u), Thread %s (%u, %u), Unit %s (%u, %u), DataTable %s (%u, %u), Localization %s (%u, %u),"
		" Resource %s (%u, %u).", PluginPrefix,
		widgets ? "yes" : "no", widgets ? widgets->serviceSize : 0, widgets ? widgets->serviceVersion : 0, threads ? "yes" : "no", threads ? threads->serviceSize : 0,
		threads ? threads->serviceVersion : 0, units ? "yes" : "no", units ? units->serviceSize : 0, units ? units->serviceVersion : 0, tables ? "yes" : "no",
		tables ? tables->serviceSize : 0, tables ? tables->serviceVersion : 0, strings ? "yes" : "no", strings ? strings->serviceSize : 0, strings ? strings->serviceVersion : 0,
		resources ? "yes" : "no", resources ? resources->serviceSize : 0, resources ? resources->serviceVersion : 0);
	D2RL::LogInfoF(context, "%s: the text language is %s.", PluginPrefix, LogEscape(ReadLanguage(context)).c_str());
	LogOverride(context);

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
			D2RL::LogInfoF(context, "%s: stock level table: %llu stock levels use this key.", PluginPrefix, Count(StockKeyUseCount(stock->key)));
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
	D2RL::LogInfoF(context, "%s:   arealevel on | off   register or remove the string file with the area levels", PluginPrefix);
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
		D2RL::LogInfoF(context, "%s: the area level display is %s.", PluginPrefix, Enabled ? "on" : "off");
		if (Enabled) ReapplyOverride(context);
		else RemoveOverride(context);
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
		context->LogInfo("vtstech-automap-alvl: disabled in config; the level names are the game's.");
		return false;
	}

	// The services the reports need.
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

	// The optional services: the Resource service registers the string file,
	// the Localization service gives the game text, and the data tables are
	// for the reports.
	const auto tableQuery    = context->QueryService(&tables);
	const auto stringQuery   = context->QueryService(&strings);
	const auto resourceQuery = context->QueryService(&resources);
	if (resourceQuery != D2RL::ServiceQueryResult::Success || !D2RL::HasResourceServiceField(resources, D2RL::ResourceServiceRequiredSize)) {
		resources = nullptr;
		D2RL::LogWarnF(context, "%s: the Resource service is not available (result %u %s); the level names are the game's.", PluginPrefix,
			static_cast<unsigned>(resourceQuery), ResultName(static_cast<unsigned>(resourceQuery), ServiceResultNames));
	}
	if (stringQuery != D2RL::ServiceQueryResult::Success) {
		context->LogWarn("vtstech-automap-alvl: the Localization service is not available; the area names are English.");
	}

	const bool hasLoaderVersion = context->contextSize >= offsetof(PluginContext, loaderVersion) + sizeof(const char*);
	if (context->contextSize >= offsetof(PluginContext, pluginLogPath) + sizeof(const wchar_t*)) {
		D2RL::LogInfoF(context, "%s: %s loaded (D2RLoader %s); reports go to %s.", PluginPrefix, PluginVersion,
			hasLoaderVersion && context->loaderVersion != nullptr ? context->loaderVersion : "?", Utf8(context->pluginLogPath).c_str());
	} else {
		D2RL::LogInfoF(context, "%s: %s loaded.", PluginPrefix, PluginVersion);
	}
	D2RL::LogInfoF(context, "%s: Resource service %s, Localization service %s, DataTable service %s.", PluginPrefix, ResultName(static_cast<unsigned>(resourceQuery), ServiceResultNames),
		ResultName(static_cast<unsigned>(stringQuery), ServiceResultNames), ResultName(static_cast<unsigned>(tableQuery), ServiceResultNames));

	// The string file, as far as the game text and the area are available now.
	// Until they are, the client updates try again. The language listener is
	// registered from the client updates: it needs the UI thread.
	ReapplyOverride(context);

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
	return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
	widgets   = nullptr;
	threads   = nullptr;
	units     = nullptr;
	tables    = nullptr;
	strings   = nullptr;
	resources = nullptr;
	HudPanel         = Widgets::InvalidHandle;
	InfoText         = Widgets::InvalidHandle;
	TextUnusable     = false;
	Area             = AreaState {};
	LastLoggedText.clear();
	LastLineShown.clear();
	LoggedInfoKey.clear();
	LoggedInfoCount  = 0;
	LoggedNameLookup = false;
	Override         = Resources::InvalidHandle; // D2RLoader removes the registration and the language listener itself
	OverrideLanguage.clear();
	OverrideKey.clear();
	OverrideText.clear();
	LanguageListenerTried = false;
	NextLanguageTryMs = 0;
	OverrideRecords      = 0;
	OverrideDone         = false;
	NextOverrideTryMs    = 0;
}
