# Auction House wire protocol (v1)

JSON over HTTP(S) (plugin → server; the plugin does its own WinHTTP client,
so plain http:// on a trusted LAN works and https:// keeps normal certificate
validation). Every authenticated call carries
`Authorization: Bearer <player token>`. The server holds the escrow; the
plugin is the only actor that touches game state.

## Identity and tokens

- **Player token** — issued by `POST /v1/register` (an invite code is
  optional), lives in `auction-house.toml`. Identifies the player to the server.
- **Delivery token** — issued per claim at buy time, carried by `execute`,
  `defer`-free completion paths and payouts. `execute` is **idempotent keyed
  by (claim, token)**: a replayed execute on a completed claim returns the
  same success instead of double-finalizing. This is the exactly-once
  mechanism paired with the plugin's journal.

## Item snapshots

The escrowed identity of an item. Canonical encoding: JSON object, sorted
keys, no whitespace — e.g.

```json
{"code":"shk","durability":0,"ethereal":false,"generation_seed":123456789,
 "identified":true,"item_level":87,"item_seed":987654321,
 "maximum_durability":0,"prefixes":[0,0,0],"quality":7,
 "quality_record_id":27,"quantity":1,"socket_count":0,"suffixes":[0,0,0]}
```

- **fingerprint** = SHA-256 of the canonical encoding (lowercase hex).
- The server validates and re-canonicalizes every incoming snapshot, so both
  sides hash identical bytes.

Socketed contents and runewords (plugin builds on SDK 0.6.0, server 1.4.2+):

- `sockets` (optional) — the occupied sockets, each
  `{"item": {child snapshot}, "socket_index": 0..5}`. The child is a full
  snapshot (its own seeds, affixes, stats); it cannot carry `sockets` or
  `runeword` of its own (D2 socket contents cannot be socketed). The server
  stores the array sorted by `socket_index`, so the client's enumeration
  order cannot change the fingerprint; empty sockets stay implied by
  `socket_count`.
- `runeword` (optional) — `{"name_id": N, "record_id": N}` for a completed
  runeword: the game's stored runeword name string ID and the zero-based
  Runes row (or -1). The runeword's stat list rides in the normal `stats`
  field (a runeword base has no magic affixes, so the item-owned list IS the
  runeword list).
- Both keys are optional with defaults ("no contents"): pre-socket snapshots
  validate unchanged and keep their old fingerprint. Snapshots with socket
  contents require a current plugin + server pair (older plugins refuse to
  list such items; older servers reject the new keys' snapshots).
- Recreation: the plugin creates the base item with `socket_count` empty
  sockets, then creates each child from its snapshot and inserts it at its
  recorded index; filling the last socket of a recipe re-forms the runeword
  in the game. Fidelity checks compare the full snapshot (base + sockets +
  runeword) via the fingerprint.
- Display names and tooltips: the listing's `item_name` is the plugin's
  real tooltip name (sanitized), falling back to the server's excel-table
  resolution, then the code. The game's grid tooltip omits the socketed
  contents, so the server appends a synthesized `Socket contents (N):`
  section (one `socket <index>: <resolved child name>` line per occupied
  socket) to the stored tooltip — that is what the website and the plugin's
  market-row hover display.

## State machines

```
listing:  pending --extracted--> active --buy--> sold --execute--> delivered
             |--sweep void (no extraction within 7d)--> voided
                                              |--cancel/expire--> active (relist)

claim:    pending --authorize--> authorized --execute--> complete
             |--defer (restart 72h grace)--> pending/authorized
             |--sweep expire / buyer cancel--> expired | cancelled (item relists)

payout:   pending --received--> received   (one row per payment-mix entry)
```

## Endpoints

| Method + path | Auth | Body → response |
|---|---|---|
| `POST /v1/register` | none | `{name}` (an optional `invite_code` is checked when provided) → `{player_id, name, token}` (first player is admin) |
| `GET /v1/rates` | none | → `{rates: {unit: {value, code, is_gold}}}` (gold-equivalent per unit) |
| `GET /v1/browse` | none | → `{listings[]}` — active market (newest 50 active); each listing: id, item_name, tooltip, code, quality, quality_name, item_level, socket_count, ethereal, price_display, price_scalar, entries, seller |
| `POST /v1/sync` | player | `{}` → `{server_time, server_rev, rate_table, grace_hours, plugin_version, listings_pending_extraction[], listings_mine[], claims[], payouts[], notices[]}` — the workhorse; polls drive all UX. `plugin_version` is the server's configured current release; the plugin announces an update once per server version when it is older |
| `POST /v1/listings` | player | `{snapshot, fingerprint, entries?, patch_tag?, item_name?}` (or the legacy single `{snapshot, fingerprint, unit, amount, patch_tag?, item_name?}`) → `{listing_id, state, existing?, fingerprint, price_scalar, entries}` — idempotent on fingerprint among live listings; price scalar = Σ amount × rate[unit] over the entries |
| `POST /v1/listings/{id}/extracted` | seller | `{fingerprint}` → `active` |
| `POST /v1/listings/{id}/void` | seller | `{}` → `voided` |
| `POST /v1/listings/{id}/buy` | buyer | `{}` → `{claim_id, grace_until}` (item leaves the market instantly) |
| `POST /v1/claims/{id}/authorize` | buyer | `{}` → `{delivery_token}` (idempotent) |
| `POST /v1/claims/{id}/execute` | buyer | `{delivery_token, spawned_fingerprint, payment_mix:[{code, quantity}], mismatch?}` → `{state, covered?, replayed?}` |
| `POST /v1/claims/{id}/defer` | buyer | `{}` → grace restarted |
| `POST /v1/claims/{id}/cancel` | buyer | `{}` → claim cancelled, item relisted |
| `POST /v1/payouts/{id}/received` | seller | `{delivery_token}` → done (idempotent) |
| `GET /v1/events?since=N` | player | → `{events[]}` for toasts (v1: immediate; long-poll later) |

## Listing display

Each listing dict carries `entries` (the payment entries) and
`price_display`: one line per entry, each formatted `amount Display Name`
(e.g. `1 Chipped Ruby` / `1 Chipped Topaz`), joined with newlines. Display
names come from the rate table (the unit code is stripped if the display
carries a `(unit)` suffix). `price_scalar` is the gold-equivalent total
(Σ amount × rate[unit]) and is unchanged.

## Execute semantics

- The server refuses `execute` unless `spawned_fingerprint` equals the
  listing fingerprint — deterministic recreation must reproduce the item
  exactly. `mismatch: true` records a deviation as a loud event instead of
  rejecting (the buyer already physically holds the recreated item; the
  friend group gets told).
- `payment_mix` must cover the price scalar: `Σ quantity × rate[code] ≥
  price_scalar`. Overshoot belongs to the seller's payout (the plugin's
  greedy picker minimizes it: cheapest units first).
- On success the server completes the claim, marks the listing delivered and
  creates one payout row per mix entry (`kind: gold|item`).

## Exactly-once flow (plugin side)

1. Journal `{claim_id, token, fingerprint}` **before** scheduling the
   in-game transaction.
2. Transaction refuses → nothing committed → journal entry dropped.
3. Transaction commits → execute POST. Ack lost / game crashes:
   next session the plugin fingerprints the inventory —
   item present → replay `execute` (idempotent) → journal entry dropped;
   item absent → the save rolled back → journal entry dropped, the claim
   re-offers through the normal sync path (no dupe, no loss).

## v1 constraints

- `execute` only from SP or buyer-hosted TCP/IP games (SDK exposes no remote
  player handles; host-relay delivery is a planned extension: Pi tags the
  claim `execute_as: host-for:<buyer>`, a hosted plugin executes it).
- `payment_mix: []` with `replay: true` is reserved for reconcile replays:
  it completes only claims that are already complete, never live ones.
