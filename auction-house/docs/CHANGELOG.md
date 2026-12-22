# Changelog

All notable changes to the auction-house plugin and server. Released
versions increment modestly (0.1.1 -> 0.1.2); the server carries a
parallel `REV = "Rxx"` that bumps with every `ah_server.py` change and
rides in every sync payload.

## [0.1.2] - 2026-12-22

Socketed items and runewords, end to end. Requires this plugin WITH
server R24: older servers reject socketed snapshots, older plugins refuse
to list such items (both fail safe). The server's excel dir needs
`runes.txt` (copied from the game dump) for runeword names.

### Added

- **Socketed items**: list/buy/sell items with contents in their sockets.
  Full-fidelity capture (`forEachSocketedItem`, child stats via
  `UnitService::toItemHandle` + `getItemDetails`); recreation creates each
  child from its snapshot and inserts it at its recorded socket index
  (`executeExistingItemTransaction`, kind Place, Exact, ascending order);
  escrow/extraction destroys use `DestroyContents`.
- **Runewords**: identity captured (`ItemDetailRuneword`, Runes row + name
  id), re-formed by the game when the last socket fills on recreation.
  Deterministic listing names from Runes.txt ("Steel Short Sword (2)") —
  the game's grid tooltip for runewords carries NPC gossip and misses the
  name line.
- **Snapshot format v2**: optional `sockets` (one
  `{"item": snapshot, "socket_index"}` per occupied socket, stored sorted
  on both sides) and `runeword` (`{"name_id", "record_id"}`; the runeword's
  stats ride in the normal `stats` field). Backward compatible: snapshots
  without the keys keep byte-identical canonical forms and fingerprints.
- **Socket contents section** appended to stored tooltips
  (`socket 0: Tir Rune`), synthesized server-side from the escrowed child
  snapshots.
- **Three-way tooltip capture**: game-thread, UI-thread and
  `getItemTooltipForUnit` builders each omit different things per item;
  the plugin stores the richest (most lines) and logs the decision.
- **Plugin update check**: the server carries the released plugin version
  (`plugin_version`, sync payload) and the plugin announces once per
  server version when it is older.
- **`/ah status`** now lists pending work with ids (`claims: #5 name
  (price)`, `payouts: #3 r30 x2`) and shows the plugin version — the once-
  per-session claim notice is suppressed for panel buys, so this is the
  way back to a claim number.
- **Auto-sync** after `/ah cancel`, `/ah claim cancel` and `/ah payout`
  (a cancelled listing's return payout used to wait for the next poll).
- Display-name sanitation on both sides: D2 color codes (PUA glyph +
  digit, classic `\xff c` + digit), control characters and PUA-only lines
  stripped; socket-count suffix "(N)" on socketed names.

### Changed

- Listing name priority: sanitized real tooltip name > excel resolution >
  item code (was resolver-first, which stored raw codes and masked the
  tooltip name).
- Rate-table display strings regenerate when stale or missing
  ("r02" -> "Eld (r02)"); values stay user-tunable. `server_config.json`
  persists merged defaults so new keys materialize visibly.
- Fidelity ladder acceptance is GAMEPLAY equality: seeds, durability/
  maximum durability, and the quality record row of non-record qualities
  are accepted drift (the create spec cannot force them — the loader
  refuses rows for Superior). Inferior/Set/Unique rows stay strict.
  Re-roll tiers run only when the snapshot has affixes; a forced-Superior-
  row tier documents that the loader refuses rows for that quality.
- Crash reconcile accepts a gameplay-equal delivered item (drift
  deliveries can no longer re-offer a paid claim).
- Void failures surface the server's reason ("listing is sold") instead
  of a bare HTTP code.

### Fixed

- Claims of Superior items always failed verification (unpinnable quality
  record row).
- 1000-re-roll storms on affix-less socketed items (re-roll is a no-op
  there; now skipped).
- The ladder contents compare ran on base-empty captures — every
  "contents differ" report between the first socketed build and this
  release named defaults, not drift.
- Socket inserts dropping the identified flag (repaired via
  `editItem`, `EditField::Identified`, after recreation).
- Unsorted stat-list comparison failing verifications on canonical-but-
  reordered stat lists.
- Socketed items in the escrow grid misreporting "drag an item into the
  escrow grid first" with nothing in any log (message order + missing
  capture diagnostics).

### Server

- `validate_snapshot` accepts `sockets`/`runeword` (bounds, unique
  indices < socket_count, sorted storage, depth-1 children).
- `REV` R24. Test suite: 18 cases including socketed listing/round-trip,
  runeword naming, name sanitation, and rate-display refresh.

## [0.1.1] - 2026-12-19

- Removed the cursor-hold listing flow (`/ah list`, cursor snapshot
  tasks); listing is escrow-grid (drag-and-drop) only.
- Split-widget market rows: title and currency are separate widgets
  (all currency text aligns at the same pixel).

## [0.1.0] - 2026-12-19

- First public release: market panel (F8), escrow-grid listings with
  multi-currency prices, deterministic item recreation (seeded snapshots),
  claim/payout cycle with exactly-once journaling, Pi-hosted escrow
  server (R1..R14: entries storage, price display, registration without
  invite code).
