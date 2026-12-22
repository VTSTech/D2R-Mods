# Socketed items and runewords — implementation plan

Status: IMPLEMENTED (plugin + server, 2026-12-22). The implementation notes
at the bottom of this file record what was built and the design decisions
that go beyond the plan; the "open questions" in section 6 are the items
that still need a live 1.4.2 session. No game function patching is needed:
the 1.4.2 game already provides the socket/runeword functions, and the
updated PluginSDK (0.6.0, for D2RLoader 1.4.2-beta+candidate.2) exposes the
read and create/edit bindings for them.

This plan covers socketed items (jewels and other items inserted into the
sockets of an item) and runewords. The gold question is handled separately
(see "Out of scope").

## 1. Current behavior (why socketed contents are refused)

The auction house stores the identity of a listed item as a snapshot. The
plugin struct is `ItemSnapshot` in `plugin/src/ah_plugin.h:74-92`
(`code`, `quality`, `quality_record_id`, `item_level`, `prefixes`,
`suffixes`, `quantity`, `durability`, `maximum_durability`, `socket_count`,
`ethereal`, `identified`, `generation_seed`, `item_seed`, `stats`). The
snapshot JSON is built by `AppendSnapshotJson` (`plugin/src/ah_core.cpp:147-189`)
and parsed back by `SnapshotFromJson` (`plugin/src/ah_core.cpp:197-255`);
the wire format is validated and canonicalized by the server
(`server/ah_server.py:151-218`). The fingerprint is the SHA-256 of the
canonical JSON, so any snapshot field change automatically changes
fingerprints on both sides.

Capture of a base item happens in `SnapshotFromItemInfo`
(`plugin/src/ah_core.cpp:91-114`, `socket_count` copied at :108) plus
`CaptureItemStats` (`plugin/src/ah_core.cpp:133-145`). Recreation goes
through `MakeItemSpecFromSnapshot` (`plugin/src/ah_core.cpp:470-513`),
which already copies `spec.socketCount` from the snapshot in the
non-minimal branch (:505); the "minimal" tier drops sockets.

Refusals that must be removed or relaxed:

- Escrow collect skips items with `info->socketedItemCount > 0`
  (`plugin/src/ah_commands.cpp:766-769`) and `DoListGrid` then refuses with
  a console message when any skipped item was found
  (`plugin/src/ah_commands.cpp:875-879`).
- The claim payment-input pre-check rejects inputs with
  `checkInfo.socketedItemCount > 0` (`plugin/src/ah_tasks.cpp:367-372`).
- Several destroy / transaction paths use
  `SocketedItemPolicy::RejectIfNotEmpty`
  (`plugin/src/ah_commands.cpp:837`, `plugin/src/ah_tasks.cpp:157,270,453,478,683,712`).
  For the escrow item that is listed and destroyed after the listing POST,
  the policy must become `DestroyContents` so the socketed children are
  destroyed with it.

Fidelity checks compare only the base snapshot (claim `snapshotMatches`
at `plugin/src/ah_tasks.cpp:405-433`, payout `verifyAgainstSnapshot` at
`plugin/src/ah_tasks.cpp:606-640`); they compare `socketCount` only
(`:410`, `:616`).

## 2. Verified SDK (0.6.0) facts

All paths below are from the updated local PluginSDK headers
(`/home/vtstech/workspace/d2r/PluginSDK/include/D2RLPlugin/`).

### 2.1 Read APIs

- `ItemInfo` (`item.h:435-521`) already carries what is needed:
  - `socketCount` (total, including empty) and `socketedItemCount`
    (number of items inserted into the sockets)
    (`item.h:479-482`).
  - For a completed runeword, `prefixIds[0]` contains the game's runeword
    name string ID instead of a prefix ID (`item.h:483-484`).
  - `nativeFlags` with `ItemFlagRuneword` / `ItemFlagSocketed`
    (`item.h:409,424`).
  - A socket child's `ItemInfo` has `container == ItemContainer::Socket`
    (`item.h:147-149`), its `socketParent` (the socket parent item) and
    `owner` (the socket parent's owner) (`item.h:491-496`).
- `ItemService.forEachSocketedItem`
  (`item.h:1231`, service doc `item.h:1904-1922`) lists the items held in
  an item's sockets, "without allocating item handles", giving each
  callback the socketed item's `ItemInfo` copy plus its zero-based
  `socketIndex`. Signature: `ForEachSocketedItemFn(context, item, callback, userData, count)`;
  the callback returns `Continue` or `Stop`
  (`item.h:561-572`).
- `ItemService.getItemDetails`
  (`item.h:1234-1238`) also reports runewords: `ItemDetails.flags` with
  `ItemDetailRuneword` (`item.h:574-575`), `runewordRecordId` (zero-based
  Runes row, or -1), `runewordNameId`, and the item-owned magic stat
  list (`item.h:594-607`). The stat list uses the two-call protocol
  (null stats / capacity 0 to read `statCount`, then a buffer).
- `InventoryService.getItemAtPlace` (`inventory.h:649`, doc `inventory.h:1241-1250`)
  can read the item at a socket by index: owner = the socket parent's unit
  handle, `x` = the zero-based socket index.
- `GameRules.getMaxSockets` (`game_rules.h:111`, doc `:226-242`) gives the
  maximum socket count for an item (includes Larzuk and Cube recipe rules).
- Runeword recipe rows are available through the data tables:
  `TableId::Runes = 66` (`data_tables.h:207-208`); the rows carry the
  rune columns (`Rune1..Rune6`, `*RunesUsed`) and item type columns, which
  can be used to check that the number of runes in a runeword recipe
  matches the socket count.

### 2.2 Create/edit APIs

- `ItemCreateSpec.socketCount`
  ("The exact number of empty sockets requested, from zero to six and
  subject to the item's limit", `item.h:382-383`).
- `ItemEdit` with `EditField::Sockets`
  ("Uses ItemEdit::socketCount as the exact total number of sockets",
  `item.h:262-263`, `item.h:690-692`): the new total cannot be less than
  the occupied socket count.
- `ItemPlace` (`item.h:173-192`): `container` selects the kind
  (`ItemContainer::Socket`), `x` is the zero-based socket index
  (`item.h:187-188`), `owner` is the unit that holds the socket parent.
  A socket insert needs the parent "in the inventory, Cube or personal
  stash" and "Exact can name only the next empty socket"
  (`inventory.h:1443`).
- Move routes into a socket: `requestItemMove` with a target
  `ItemPlace` (target doc: "For a socket, use the parent item's unit
  handle", `inventory.h:828`), and `ExistingItemOperation` with
  `kind = Place` (item.h:759-770; "Socket inserts follow the other
  moves. Direct inserts run in request order, then at most one insert
  uses the game's socket command... It selects an already flagged
  runeword or a matching, allowed recipe that fills the last socket
  and has no runeword stat list yet").
- There is no runeword field in `ItemCreateSpec` or `ItemEdit`. A
  completed runeword is identified by `ItemInfo.prefixIds[0]` (name
  string ID), `ItemDetails.runewordRecordId` / `runewordNameId`, and
  (for previews) `ItemPreviewSpec.runewordRecordId` with
  `socketCount` that must match the rune count.

## 3. Snapshot format extension

The snapshot must be able to represent, for a listed/recreated item:

1. the base fields (already present), plus the total socket count
   (already present as `socket_count`);
2. the occupied sockets: for each socket index in
   `[0, socketCount)`, either empty or holding a socketed item. The
   socketed items are ordinary items (jewel, rune, etc.) and can reuse
   the existing snapshot representation. Recommended shape:
   `struct SocketEntry { uint32_t socketIndex; ItemSnapshot item; }`
   with a vector of them (empty slots are implied by the total
   `socket_count`);
3. the runeword, if the item is a completed runeword: `runewordRecordId`
   (or -1), `runewordNameId`, and the runeword stat list (the
   `stats` entries of the runeword; distinguish from the item's own
   stats if both exist).

JSON keys (alphabetical, matching the existing canonical form):

- `sockets`: array of objects, each with `socket_index` and the child's
  snapshot fields (or a nested `item` object with the child snapshot
  keys). Missing/empty means no occupied sockets.
- `runeword`: object with `record_id` (or `-1`), `name_id`, and the
  runeword stat list; absent if the item is not a completed runeword.

Server changes (`server/ah_server.py`):

- `SNAPSHOT_INT_FIELDS` (line 151) gains bounds for the new integer
  fields (record id, name id, socket index).
- `validate_snapshot` (line 165) accepts the new keys, defaulting
  missing ones to "no sockets" / "no runeword" so existing snapshots
  (without the new keys) keep validating. The canonical form is
  produced by `canonical_snapshot` (line 213), so the fingerprint
  follows automatically.

Backward compatibility: old server rows / old plugin builds can still
exchange snapshots without the new keys, as long as the new keys are
optional with defaults. The plugin and server must ship together for
listings that use socketed contents.

## 4. Capture design (plugin)

In the escrow collect callback (`plugin/src/ah_commands.cpp:760-789`)
and in any other place that builds a snapshot from a live `ItemInfo`
(e.g. extraction matching), after the base capture:

1. From the base `ItemInfo`, keep `socketCount` and `socketedItemCount`.
2. Call `items->forEachSocketedItem` with the socket parent handle and a
   callback that receives each socketed item's `ItemInfo` copy and its
   `socketIndex`. Store each as a `SocketEntry` (socketIndex + the
   child's snapshot, filled from its `ItemInfo` the same way the base
   snapshot is filled, including seeds and affix IDs; the child's
   stats can be read with `getItemDetails`).
3. For the parent item, read runeword data: `getItemDetails` on the
   parent (already used for stats) — if `flags & ItemDetailRuneword`,
   store `runewordRecordId`, `runewordNameId` and the stat list. Also
   cross-check with the Runes table row if needed (rune count vs
   `socketCount`).
4. Remove the skip at `plugin/src/ah_commands.cpp:766-769` and the
   refusal at `:875-879`; the `socketedCount` counter and its console
   message go away.

## 5. Recreation design (plugin)

Recreating a claimed or payout item from a snapshot must reproduce the
socketed contents, not just the base item:

1. Create the base item via `createItem` with the snapshot's forced
   affixes/quality/seeds, and with `spec.socketCount` set to the total
   socket count (the create spec requests empty sockets; verify the
   exact semantics of "exact number of empty sockets" against a live
   game session).
2. For each `SocketEntry`, create the socketed item from its snapshot
   (deterministic seeds) and place it into the parent's socket
   `socketIndex`: use `requestItemMove` with a target `ItemPlace`
   (`container = ItemContainer::Socket`, `owner` = the parent item's
   unit handle, `x` = the socket index), or an
   `ExistingItemOperation` with `kind = Place` in an
   `executeExistingItemTransaction`. Insert in socket index order
   (the SDK notes that "Exact can name only the next empty socket").
3. Runewords: a socketed runeword item is created like any other
   socketed item; its runeword identity (record id, name id, stat list)
   is restored from the snapshot data. If a runeword is attached to
   the parent rather than being a socket item, verify how the game
   materializes it from the captured runeword data (no
   `ItemCreateSpec` runeword field exists).
4. Fidelity verification must compare the socket entries and the
   runeword data after recreation, not only the base fields.

Destroy policies:

- Escrow items that are listed and destroyed after the listing POST
  should be destroyed with `SocketedItemPolicy::DestroyContents`
  (ah_commands.cpp:837 and the other destroy sites) so socketed
  children are destroyed with them.
- Claim payment inputs (and the payout gold-carrier input) should keep
  `RejectIfNotEmpty` unless the gold investigation allows gold
  inputs; the payment-input pre-check at `plugin/src/ah_tasks.cpp:367-372`
  stays for socketed *payment* items.

## 6. Open questions to verify in a live 1.4.2 session

- Exact semantics of `ItemCreateSpec.socketCount` for a parent with
  occupied sockets: request the total socket count or the number of
  empty sockets?
- Insertion order constraints for socket indices.
- Rune count vs socket count for runewords (Runes table row).
- Whether `createItem` destinations with `container = Socket` are
  supported for direct socket creation, or placement must go through
  move/place operations.
- Whether `executeTransaction` outputs may carry socketed contents
  (creation of socketed items as transaction outputs), or whether the
  base item and the socketed items must be created separately and
  then placed.
- Behavior of `getItemDetails` on socket child items (stats, runeword
  fields for rune socket items).

## 7. Out of scope

- Gold: the next investigation covers whether gold can be used as a
  listing/claim currency now that a player gold query exists, and
  whether gold can be consumed, destroyed, dropped, or created as a
  gold pile from the 'claimed gold' inventory.

## 8. Implementation notes (2026-12-22)

Built against PluginSDK 0.6.0 / D2RLoader 1.4.2. Plugin and server must be
deployed together for listings that use socketed contents (older pairs
reject or skip such items safely: the plugin refuses to list when capture
is impossible, the server rejects unknown shapes).

### Snapshot format (as shipped)

- `sockets`: array of `{"item": {child snapshot}, "socket_index": 0..5}`
  (nested-item shape from section 3). Stored sorted by `socket_index` on
  BOTH sides (the server sorts during validation; the plugin sorts at
  capture, at parse and defensively at emit), so the client's enumeration
  order cannot change the fingerprint. Children are depth-1: the server
  refuses `sockets`/`runeword` keys inside a child (D2 socket contents
  cannot be socketed; also bounds recursion).
- `runeword`: `{"name_id": N, "record_id": N}` — no separate stat list.
  The runeword's stats ride in the top-level `stats` field: getItemDetails
  exposes ONE item-owned stat list, and a runeword base (Normal/Superior)
  has no magic affixes, so that list IS the runeword list. Both keys are
  optional; snapshots without them keep byte-identical canonical forms and
  fingerprints (verified by tests).
- The snapshot core (struct, canonical JSON, fingerprint, parser, deep
  equality) moved to `plugin/src/ah_snapshot.h`, free of SDK/Windows
  includes, so `plugin/tests/snapshot_dump.cpp` + `snapshot_check.py` run
  the REAL plugin canonicalization against the REAL server
  `validate_snapshot`/`canonical_snapshot` natively (byte + fingerprint
  equality). Server tests: `test_socketed_and_runeword_snapshots`,
  `test_socketed_validation_failures`, `test_socketed_cancel_roundtrip`.

### Capture (plugin)

`CaptureSnapshotContents` (ah_core.cpp) = base fields + one getItemDetails
call (stats AND runeword identity) + forEachSocketedItem for the children
(each child's stats via UnitService::toItemHandle + getItemDetails). It
returns false only when socketed contents could NOT be captured (services
missing/too old, details read failed on a ItemFlagRuneword item, child
count mismatch); every capture site refuses then:

- escrow collect skips + counts such items; DoListGrid refuses the listing
  (the old socketedCount skip/refusal is gone),
- fingerprint scan / extraction skip the item (no false match),
- claim delivery flags `mismatch` (cannot prove fidelity).

### Recreation (plugin)

- `MakeItemSpecFromSnapshot` zeroes the affix slots for a runeword snapshot
  (ItemInfo.prefixIds[0] holds the runeword name string ID, not a forcible
  prefix) and keeps `socketCount` as the TOTAL socket count (for a fresh
  create every socket is empty, so total == empty).
- `InsertSocketChildren` (ah_core.cpp) creates each child (deterministic
  seeds) and inserts it with `executeExistingItemTransaction`, one Place
  operation per transaction, `placement = Exact`, `x = recorded index`,
  `owner = parent's ItemInfo.unit`, ascending socket order ("Exact can name
  only the next empty socket"). Filling the last socket lets the loader's
  socket command re-form the runeword. On failure the caller destroys the
  parent with `SocketedItemPolicy::DestroyContents`.
- Claim: main transaction path inserts the children after the commit and
  then fingerprints the full capture; insertion failure destroys the
  recreation and re-offers the claim (nothing acked). The InvalidArgument
  fallback ladder inserts before verification and drift-destroys with
  DestroyContents. Payout ladder: same insertion; the bare tier is skipped
  for socketed snapshots (the minimal spec drops sockets, so it could never
  match); `plain` requires empty sockets.
- Destroy policies: escrow remove + extraction destroy now use
  DestroyContents (the server holds the full snapshot). Payment inputs
  (transaction inputs and the pre-check) keep RejectIfNotEmpty — currency
  never has sockets. Payment-input destroys and the gold-carrier input keep
  RejectIfNotEmpty.
- `PayoutTask.snapshot` grew to 8192 bytes (a socketed canonical snapshot
  can exceed the old 1024).

### Server

`validate_snapshot` gained the `sockets`/`runeword` validation (bounds,
unique indices < socket_count, sorted storage, nested-child refusal) with
the same optional-key defaults; `canonical_snapshot` needed no change
(json.dumps sorts recursively). Tests updated/added (11 passing).

### Still to verify in a live 1.4.2 session (from section 6)

1. `ItemCreateSpec.socketCount` semantics on the recreate path (total vs
   empty is moot for a fresh create, but confirm the create commits).
2. Exact-index socket inserts with GAPS (occupied indices 0 and 2, socket 1
   empty): whether "next empty socket" refuses or re-targets. The plugin
   inserts in ascending order and logs refusals; a refusal fails the
   recreation safely (destroy + re-offer), never silently misplaces.
3. Whether the runeword actually re-forms on plugin-driven inserts (the
   loader's Place doc says the socket command selects the recipe when the
   last socket fills; the fidelity check reports drift honestly if not).
4. Whether `executeTransaction` outputs accept `socketCount > 0` (the claim
   main path) or refuse with InvalidArgument (then the createItem fallback
   ladder handles it — proven path).
5. `getItemDetails` on socket children (runes: runeword fields absent;
   jewels: stat list present) — captured but not yet field-proven.
