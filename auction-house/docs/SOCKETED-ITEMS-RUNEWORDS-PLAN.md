# Socketed items and runewords support — implementation plan

Status: investigation done; plan for the plugin work. No game function
patching is needed: the 1.4.2 game already provides the socket/runeword
functions, and the updated PluginSDK (0.6.0, for D2RLoader
1.4.2-beta+candidate.2) exposes the read and create/edit bindings for them.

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
