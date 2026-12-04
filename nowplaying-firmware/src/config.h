#pragma once
// Defaults for the Home Assistant connection and the names printed on screen.
//
// On the panel these are only starting values: the setup page the panel serves
// on your network (http://<panel address>/) stores the real ones in flash, so a
// browser-installed panel needs no secrets.h. A developer build can still set
// any of them in secrets.h (gitignored) to skip the setup page.
#if __has_include("secrets.h")
#include "secrets.h"
#endif

#ifndef HA_BASE
#define HA_BASE ""
#endif
#ifndef HA_TOKEN
#define HA_TOKEN ""
#endif
#ifndef HA_ENTITY
#define HA_ENTITY "media_player.living_room"
#endif
#ifndef ROOM_NAME
#define ROOM_NAME "Living room"
#endif
#ifndef PLAYER_NAME
#define PLAYER_NAME "Living room Apple TV"
#endif
#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

// The names the designs print. The firmware reads them from its stored
// settings; the desktop preview (tools/preview.cpp) uses the defaults above.
#ifdef ARDUINO
const char *roomName();
const char *playerName();
#else
static inline const char *roomName() { return ROOM_NAME; }
static inline const char *playerName() { return PLAYER_NAME; }
#endif
