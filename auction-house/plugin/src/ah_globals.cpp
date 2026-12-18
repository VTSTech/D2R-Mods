// ah_globals.cpp -- global state (declared extern in ah_plugin.h).
#include "ah_plugin.h"

Config g_config;
CRITICAL_SECTION g_stateLock;
std::string                  g_serverRev;   // from the last sync
std::vector<Currency>        g_currencies;
std::vector<Claim>           g_claims;
std::vector<Payout>          g_payouts;
std::vector<PendingListing>  g_pendingListings;
std::vector<long long>       g_notifiedClaims;
std::vector<long long>       g_notifiedPayouts;
std::deque<std::string>      g_chatLog;   // recent posted lines, for '/ah log'
long long                    g_lastAmount = 0;   // remembered price for bare '/ah list'
std::string                  g_lastUnit;
std::uint32_t                g_selCurrencyIndex = 27;  // Ohm (r27): a sane default
std::uint32_t                g_selQuantityIndex = 0;   // 1
bool                         g_selGoldQty = false;     // which qty dropdown is live
std::uint32_t                g_selGoldQuantityIndex = 0;
std::vector<MarketRow> g_market;
long long                    g_rowOffset = 0;  // first row index shown in the panel window
std::string                  g_defaultStatus;    // status text of the last full market refresh
std::string                  g_statusOverride;  // temporary status text (pagination window info)
DWORD                        g_statusOverrideUntil; // tick when the override expires
long long g_selectedListingId = 0;
int g_selectedRow = -1;  // checkbox row pool index, -1 = none
CRITICAL_SECTION g_logLock;
std::vector<JournalEntry> g_journal;
HANDLE g_intentEvent = nullptr;
std::deque<IntentRequest> g_intents;
CRITICAL_SECTION g_intentLock;
std::atomic<bool> g_shutdown { false };
std::atomic<bool> g_inGame { false };
bool g_runtimeInitialized = false;
D2RL::Panels::RegistrationHandle g_panelHandle = D2RL::Panels::InvalidHandle;
D2RL::Inventory::PageRegistrationHandle g_pageHandle = D2RL::Inventory::InvalidHandle;
bool g_gridBound = false;
DWORD g_workerThreadId = 0;
HANDLE g_workerThread = nullptr;
const D2RL::PluginContext* g_context = nullptr;
