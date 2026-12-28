# Changelog

All notable changes to the better-sort plugin. Released versions
increment modestly (0.1.0 -> 0.1.1).

## [0.1.1] - 2026-12-28

`inverse_sort` + player-inventory utility pinning; dead code removed.

### Added

- `inverse_sort` config (default false): reverses the natural order of
  every domain key — gems perfect -> chipped (instead of chipped ->
  perfect), runes Zod -> El (instead of El -> Zod), other items highest
  ilvl first (instead of lowest -> highest ilvl first). "Other" items
  order by ilvl first, then base item type as tiebreak.
- Player-inventory utility pinning: Horadric Cube (2x2) at (0,0);
  Tome of Identify and Tome of Town Portal (1x2 each) side by side in
  the row underneath (0,2)/(1,2). Player inventory only.

### Removed

- `apply_layout` key (definition, parse branch, status line and config
  read were all unreferenced).
- Packet-sender pin (`RvaSendAutoSortPacket` /
  `ExpectedSendAutoSortPacket` at 0xECC70) and its
  `tests/check_bytes.py` entry (unreferenced; the packet rewrite was
  field-refuted in v0.5.0).

### Fixed

- "Other" items were ordered by base code then ilvl; corrected to
  ilvl first, base item type as tiebreak.
- `inverse_sort` parse (key length is 12, not 13).
