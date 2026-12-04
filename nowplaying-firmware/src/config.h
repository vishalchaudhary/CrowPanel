#pragma once
// Which Home Assistant media player the panel shows, and the names it prints.
// Set any of these in secrets.h to override the defaults below.
#if __has_include("secrets.h")
#include "secrets.h"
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
