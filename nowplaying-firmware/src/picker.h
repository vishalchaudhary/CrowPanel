// The player picker: a list of Home Assistant's media players, with "Auto"
// first, which follows whichever one is playing. Plain C++, like design.h, so
// tools/preview.cpp can draw it too.
#pragma once
#include <algorithm>
#include <string>
#include <vector>

#include "design.h"

struct Player {
  std::string id, name, state, app, area;
};

// The choice kept in NVS: "" is the player in config.h, AUTO follows whichever
// is playing, anything else is an entity ID.
static const char *AUTO = "auto";

static std::vector<Player> players;  // filled when the picker opens
static int pickerPage = 0;

static const int PK_TOP = 46, PK_ROW = 44, PK_ROWS = 4;

static int pickerRows() { return (int)players.size() + 1; }  // + Auto
static int pickerPages() { return (pickerRows() + PK_ROWS - 1) / PK_ROWS; }

static bool activeState(const std::string &s) {
  return s == "playing" || s == "paused" || s == "buffering";
}

// Auto's pick: the one showing now if it's still playing, else the first that
// is playing, else paused, else stay put. Sticking to the current one keeps
// two players that both play from taking turns on the screen.
static std::string autoPick(const std::string &current) {
  const Player *cur = nullptr, *playing = nullptr, *paused = nullptr;
  for (const Player &p : players) {
    if (p.id == current) cur = &p;
    if (!playing && p.state == "playing") playing = &p;
    if (!paused && activeState(p.state)) paused = &p;
  }
  if (cur && cur->state == "playing") return cur->id;
  if (playing) return playing->id;
  if (cur && activeState(cur->state)) return cur->id;
  if (paused) return paused->id;
  return current;
}

static std::string stateLabel(const Player &p) {
  std::string s = p.state == "playing" ? "PLAYING"
                  : p.state == "paused" ? "PAUSED"
                  : p.state == "idle" ? "IDLE"
                  : p.state == "buffering" ? "BUFFERING"
                  : p.state == "on" ? "ON"
                  : p.state == "unavailable" ? "UNAVAILABLE"
                                             : "OFF";
  if (!p.app.empty() && activeState(p.state)) s += "  \xC2\xB7  " + upper(p.app);
  if (!p.area.empty()) s += "  \xC2\xB7  " + upper(p.area);
  return s;
}

// The row (0 = Auto) under a tap, or -1.
static int pickerRowAt(int x, int y) {
  if (y < PK_TOP || y >= PK_TOP + PK_ROWS * PK_ROW) return -1;
  int r = pickerPage * PK_ROWS + (y - PK_TOP) / PK_ROW;
  return r < pickerRows() ? r : -1;
}

// chosen is the NVS value ("", AUTO or an ID); shown is the entity on screen.
static void layoutPicker(const std::string &chosen, const std::string &shown) {
  itemCount = 0;
  playItem = -1;
  lines_.clear();
  uint16_t acc = c565(accentRGB);
  addTextAt(barlowSemi13Font, "CHOOSE PLAYER", 16, 28, 0xFFFF, 141, AL_LEFT);
  addTextAt(barlowMed12Font, "CLOSE", 304, 28, grey(200), 102, AL_RIGHT);
  int first = pickerPage * PK_ROWS;
  for (int r = first; r < pickerRows() && r < first + PK_ROWS; r++) {
    int y0 = PK_TOP + (r - first) * PK_ROW, cy = y0 + PK_ROW / 2;
    bool sel;
    std::string name, sub;
    if (r == 0) {
      sel = chosen == AUTO;
      name = "Auto";
      sub = "FOLLOWS WHATEVER IS PLAYING";
      if (sel && !shown.empty())
        for (const Player &p : players)
          if (p.id == shown) sub = "NOW " + upper(p.name);
    } else {
      const Player &p = players[r - 1];
      sel = chosen != AUTO && p.id == shown;
      name = p.name;
      sub = stateLabel(p);
    }
    lines_.push_back({16, 304, y0, 1, grey(70)});
    if (itemCount < MAX_ITEMS) items[itemCount++] = makeIcon(iconGlyphs[ICON_RING], iconBits, 30, cy, sel ? 0xFFFF : grey(130));
    if (sel && itemCount < MAX_ITEMS) items[itemCount++] = makeIcon(iconGlyphs[ICON_KNOB], iconBits, 30, cy, acc);
    addText(bodyFont, fitLine(bodyFont, name, 246, 0).c_str(), 52, y0 + 21, sel ? 0xFFFF : grey(225));
    addTextAt(barlowLight11Font, fitLine(barlowLight11Font, sub, 246, 51).c_str(), 52, y0 + 36,
              sel ? acc : grey(160), 51, AL_LEFT);
  }
  // More than one page: dots, and swipe up or down (or tap a side) to turn.
  int pages = pickerPages();
  if (pages > 1)
    for (int d = 0; d < pages; d++)
      if (itemCount < MAX_ITEMS)
        items[itemCount++] = makeIcon(iconGlyphs[ICON_DOT], iconBits, 160 - (pages - 1) * 6 + d * 12, 230,
                                      d == pickerPage ? 0xFFFF : grey(100));
}
