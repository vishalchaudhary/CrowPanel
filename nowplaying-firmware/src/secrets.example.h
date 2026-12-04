#pragma once
// Optional. The panel's setup page (http://<panel address>/) stores these, so
// browser-installed panels need no secrets.h. For your own builds you can copy
// this file to secrets.h (gitignored) to set defaults. Treat secrets.h like a password.

// Home Assistant address as the panel sees it (no trailing slash).
#define HA_BASE "http://homeassistant.local:8123"
// Long-lived access token: Home Assistant > your profile > Security >
// Long-lived access tokens > Create token.
#define HA_TOKEN "paste-token-here"

// The media player to show and the names printed on screen.
#define HA_ENTITY "media_player.living_room"
#define ROOM_NAME "Living room"
#define PLAYER_NAME "Living room Apple TV"
