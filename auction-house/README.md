# auction-house

An in-game auction house for Diablo II Resurrected. It is a
'Global Singleplayer' auction house: by its nature it requires the
Internet — the plugin talks to a Pi-hosted AH server (HTTP) to list,
claim and deliver items.
Buyout-only, seller-set prices, payable in runes or gems (any mix that
covers the price). The transaction ledger lives on a Raspberry Pi; the game
never trusts a client balance.

```
Pi server (ah_server.py)        D2RLoader plugin (auction-house.dll)
-------------------------       --------------------------------------
escrow: listings, claims,       materializer: snapshots items, posts to
payouts, events; never          the server, recreates/consumes items via
touches game state              the SDK ItemService on the game thread
website: register, browse, buy  console: ah list | claim | defer | payout
```

## How item fidelity works (the interesting part)

Listings do **not** store item blobs. They store a *snapshot*: base code,
quality, quality record, item level, affix IDs, sockets, ethereal/identified,
durability, stack size and **both native seeds** (D2RLoader's `ItemInfo`
exposes them). D2 item generation is seeded and deterministic, so recreating
an item through `ItemService::createItem` with `SeedMode::Deterministic` and
the same inputs reproduces it exactly. The SHA-256 of the canonical snapshot
is the item's fingerprint everywhere (listing idempotency, extraction
matching, delivery verification).

Payment + delivery commit as **one atomic** `ItemService::executeTransaction`
(currency items in, recreated item out) — D2RLoader either commits both
sides or neither, which removes the paid-but-no-item failure window by
construction. What remains is the crash-after-commit case, handled by a
journal file next to the plugin plus the server's replay-safe delivery
tokens: on the next session the plugin fingerprints the inventory; item
present → replay the ack, absent → the game rolled back, the claim re-offers.

Socketed contents (runewords, jewels in gear) cannot be expressed in a
snapshot and are refused at listing time (v1 limitation).

## Components

| Path | What |
|---|---|
| `server/` | Pi server: Python 3 stdlib only (no pip), SQLite WAL, sweep cron, tests. See [server/README.md](server/README.md). |
| `plugin/` | D2RLoader plugin (SDK 0.5.0 / ABI 5), mingw-w64 build, fully static. |
| `PROTOCOL.md` | The wire protocol: endpoints, snapshot format, state machines. |

### Plugin source layout (`plugin/src/`)

The former single `auction_house.cpp` (159 KB) is split into modules; all
types, globals and function declarations live in `ah_plugin.h`, global
state in `ah_globals.cpp`:

| File | Contents |
|---|---|
| `ah_plugin.h` | shared declarations: includes, data types, extern globals, function declarations, and the `ScheduleAndWait` task template |
| `ah_globals.cpp` | global state (config, sync caches, locks, intent queue, handles) |
| `ah_core.cpp` | config load, item snapshots, snapshot JSON/fingerprint, create specs, HTTP helpers |
| `ah_tasks.cpp` | task plumbing and the UI/game task callbacks (capture player, cursor snapshot, fingerprint scan, extract, execute claim, payout materialization, panel apply, escrow collect, tooltip capture, handle destroy) |
| `ah_runtime.cpp` | journal, intents, gameplay/input/UI-message dispatch and the worker thread |
| `ah_commands.cpp` | list/buy/claim/defer/payout/cancel handlers, replay, panel browse |
| `ah_entry.cpp` | `/ah` chat command handler and the loader entry points |

## Install

Server (Pi): see [server/README.md](server/README.md).

Plugin: build like every other mod in this repo:

```
cd plugin
cmake -S . -B build -G Ninja "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=mingw-x64.cmake" \
      "-DD2RLOADER_SDK:PATH=/path/to/PluginSDK"
cmake --build build
```

Copy `build/libauction-house.dll` into the D2RLoader plugin folder — that is
all. On first launch the plugin writes a commented default config to
`d2rloader/config/auction-house.toml` (via the loader's `EnsureConfig`; an
existing file is never touched). Register on the website's form, then paste
the token into that file next to `server_url` and restart D2R.

### Connecting

The plugin does its own HTTP (WinHTTP) — it does **not** use D2RLoader's
HttpService, so plain `http://` to the Pi works with no TLS setup:

```
server_url = "http://d2r-ah.vts-tech.org:8787"   # the Pi, directly
```

Plain http sends the account token unencrypted — that is fine for a trusted
home LAN and not fine beyond it. If the AH ever leaves the LAN, put the
server behind a reverse proxy with a real certificate (DNS-01 works without
opening ports) and switch to `https://`; the plugin's https path uses normal
certificate validation.

## Using it

```
POST /v1/register {"name": "you"}   -> token
```

(or type `/ah register <name>` in game chat: the plugin registers you, gets the
token and saves `token` and `name` into `d2rloader/config/auction-house.toml`.)

In game (SP, or a TCP/IP game **you host**), type **`/ah` in regular chat** —
no developer console needed (the chat input even suggests `/ah` as you type).
All feedback lands in your chat as local system lines:

- `/ah` — status: claims, payouts, pending extractions, registration status
- `/ah sync` — poll the server now (always acks: `sync ok -- N claim(s), …`,
  so silence can't be mistaken for failure)
- `/ah help` — list the commands
- `/ah register <name>` — register with the server (no invite code needed),
  get a token back and save it (with the name) into
  `d2rloader/config/auction-house.toml`
- `/ah log` — replay the last ~12 worker messages in chat; the recovery path
  when live chat delivery is unavailable

Creating an auction (the `/ah list` cursor path or the panel List button),
buying an auction (`/ah buy <id>` or the panel Buy), and completing a claim
(`/ah claim`) each automatically trigger a sync afterwards (the same effect
as `/ah sync`), so claims, payouts and pending extractions refresh without a
manual command. The claim a buy chains is covered too: the sync runs first,
so the bought claim is already in the local cache when the chained claim
executes.

**The market panel (F8)** is the primary surface: a native D2R panel with the
live market, a **drag-and-drop escrow grid** (drop items in, type a price
with the currency and quantity dropdowns — one listing per item, no chat,
no cursor-holding), and Sync/List buttons. The grid is a bound custom player
page (plugin id `auction-house`, page `escrow`); items dropped there persist
in the save until listed. The panel backdrop is currently tiled (a
NineTileImageWidget); a suggestion (not yet implemented) is to scale the
background asset to the panel rect instead of tiling — the escrow slot
cells will probably still need tiling.

A listing's price may cover **any mix** of currency units (any number of
entries). The server stores all of them (`entries`), and the listing's
`price_display` shows one entry per line with human-readable unit names
(e.g. `1 Chipped Ruby` / `1 Chipped Topaz`), so a multi-currency price is
never collapsed to a single line.
- `/ah claim [id]` — accept a purchase: pays from your inventory (cheapest
  cover first: Mal's before Ohm's) and materializes the
  item in one atomic exchange
- `/ah defer [id]` — buy time within the grace window (default 72 h)
- `/ah payout [id]` — collect your seller payout
- `/ah cancel <listingId>` — void your own listing (item is still in your
  inventory while a listing is pending extraction)

Website (v1): `GET /` shows active listings; register/buy via the JSON API.

## Status / limitations (v0.1.0 scaffold)

- Server: complete and covered by `server/test_ah_server.py` (full flow,
  grace expiry, cancel/relist, idempotent replay, validation).
- Plugin: compiles static (imports: kernel32, msvcrt only) with all three
  loader exports; the `/ah` chat command is registered on every load path
  (unconfigured installs reply with setup guidance instead of silence).
  **Not yet field-verified in game.** First session will need SDK behavior
  checks (deterministic recreation fidelity, shared-stash enumeration,
  chat command delivery).
- Claims execute only in SP or buyer-hosted TCP/IP games: the SDK exposes no
  remote player handles, so a host cannot write into a guest's inventory.
  Host-swap rules keep this workable for the friend group.
- Website UI, gems in the default rate table (verify gem codes against your
  data files first), and host-relay delivery are deliberate next steps.
- Currency values in `rates.json` are conventional-ladder placeholders —
  edit them for your economy. The rate table is a display/unit converter
  only; prices are whatever the seller typed.
