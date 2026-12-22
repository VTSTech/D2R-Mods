# Gold transaction implementation plan

Status: investigation done; plan for the plugin work. Several items are
blocked on missing SDK capabilities; they are listed under "Open
questions".

This plan covers gold as a listing/claim/payout currency in the
auction-house. It supersedes the earlier notes in
`d2r-drop-gold-flow` memory; where the old notes disagreed with the
current SDK, this plan follows the current SDK (0.6.0, D2RLoader
1.4.2-beta+candidate.2).

## 1. Verified facts (current SDK 0.6.0 + D2RLoader wiki)

1.1 Carried gold is a player STAT, not an inventory item. Inventory
scans find no gold items; `pickUpGroundItem` absorbs gold into the
picker's carried gold ("If it was absorbed, for example gold or a
scroll added to a tome").

1.2 `InventoryService.getGoldLimits` returns only the limits (max
carried gold, max personal-stash gold, max one shared-stash tab).
There is no SDK read of the player's current carried gold.

1.3 Gold piles on the ground are real ground items (the auction
house's currency code for gold is `gold`, per server `rates.json`
and the claim-payment code matching). They can be enumerated via
`InventoryService::forEachGroundItem`, destroyed via
`ItemService::destroyItem` (which accepts ground items), or picked
up via `ItemService::pickUpGroundItem` (absorbed into the picker's
carried gold).

1.4 `ClientCommands::DropGoldCommand` (opcode 0x47) drops part or
all of the player's carried gold on the ground (creates a gold
pile). `claimedGold` must match the host's current carried gold;
`amount` is the gold to drop (min 1, max `min(claimedGold,
2,147,483,647)`). It can be sent by a plugin via
`NetworkService::sendClientCommand` (network.h:1401).

1.5 `ClientCommands::BankGoldCommand` (opcode 0x27) moves gold
between carried and a stash (personal stash via the player's unit
id; a shared stash tab via a proxy id). It requires `bankGold`
and `carriedGold` to match the current values; `amount` encodes
the direction (withdrawal: amount minus one; deposit: complement).

1.6 Transaction gold semantics: `ItemEdit::quantity` and
`TransactionInput` treat gold with a stack quantity/amount ("The
stack quantity or amount of gold"); a whole debit destroys the
item.

## 2. Plugin source inaccuracies (do not rely on these comments)

- `ah_tasks.cpp:733` and `:896` create carrier gold with item code
  `"gld"`. The auction house's own convention (server `rates.json`,
  claim-payment code matching) is `"gold"`. Neither code is
  documented in the current SDK.
- `ah_tasks.cpp:258` comment "pay exactly what is needed from the
  gold pile" is wrong: there is no gold pile in the inventory to
  debit from (carried gold is a stat), so gold can never be a
  claim-payment candidate via inventory scan.

## 3. Open questions (blockers)

Q1: Is `"gold"` a valid item code for `createItem`? (Determines
whether synthetic gold carrier items can be created for seller
payouts in gold.)
Q2: Can the plugin read a player's current carried gold? (Needed
for `DropGoldCommand` and for claim-payment validation.)
Q3: Does a `createItem` gold item behave as new gold (not drawn
from the player's carried gold)?

## 4. Design options per flow

Flow A: seller payout in gold.
- Option A1 (if Q1 is answered yes): create synthetic gold items
  (code `"gold"`, quantity = amount) via `createItem` and consume
  them in the payout transaction (whole-debit), net-zero cost to
  the player.
- Option A2 (if Q1 is no): the payout in gold cannot be
  materialized as a synthetic item; the payout would have to be
  refused or handled another way.

Flow B: buyer claim paid in gold.
- Currently impossible: no gold candidate exists in the inventory
  (carried gold is not an inventory item), and the plugin cannot
  read the buyer's carried gold to issue a `DropGoldCommand`.
- Blocked on Q2.

Flow C: spend/destroy gold (e.g., to remove a gold pile).
- Possible via `DropGoldCommand` (drop to ground) then
  `destroyItem` on the resulting ground pile handle (from
  `forEachGroundItem`). Requires knowing the current carried gold
  for the drop.

Flow D: increase a player's carried gold.
- Possible via `BankGoldCommand` (deposit from the stash) or by
  picking up a gold pile (absorbed into carried gold). Requires
  knowing current values for the bank command.

## 5. Recommended next steps

1. Resolve Q1 (verify the gold item code in a live 1.4.2 session;
   if invalid, the synthetic carrier approach for gold payouts is
   dead).
2. Add an SDK read for the current carried gold (new SDK feature)
   before any `DropGoldCommand`/`BankGoldCommand` use.
3. Decide Flow C semantics (destroy the pile vs pick it up).
