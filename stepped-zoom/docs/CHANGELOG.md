# Changelog

All notable changes to the Stepped Zoom plugin are documented here.

Versions before 0.2.1 are not recorded in this file.

## 0.2.1

### Fixed

- Mouse wheel zoom is no longer hijacked while a game UI panel is open.
  The wheel hook now reads the client UI state through the Panels service
  `getUiState` and, while the pause menu, an options panel, an NPC dialog,
  chat, text entry, the game's own world-action block, or any open stock
  panel is open, the wheel event passes through to the panel instead of
  being consumed and turning into a camera zoom step (which made the
  wheel controls of menus unusable). Without the Panels service the
  plugin fails open and keeps the previous behavior.
