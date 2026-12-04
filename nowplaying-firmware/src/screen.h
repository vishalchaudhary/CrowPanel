// What goes where on the now-playing screen. Plain C++, like text.h.
#pragma once
#include <string>

#include "font_data.h"

static const int W = 320, H = 240;
static const int TEXT_X = 14, TEXT_W = 224;
static const int NAME_BASE = 28, TITLE_BASE = 106, TITLE_LINE = 28, SUB_GAP = 26;
static const int CTRL_Y = 200;  // centre line of the buttons
static const int CTRL_TOP = 168, CTRL_RIGHT = 140;
static const int PREV_X = 30, PLAY_X = 70, NEXT_X = 112;
static const int POWER_X = 298, POWER_Y = 22;
static const uint16_t WHITE = 0xFFFF, SOFT_WHITE = 0xDEFB;

enum Buttons { NO_BUTTONS, PLAY_ONLY, ALL_PAUSED, ALL_PLAYING };
static int playItem = -1;  // the play/pause icon, which changes on its own

static void addIcon(Icon i, int cx, int cy) {
  if (itemCount < MAX_ITEMS) items[itemCount++] = makeIcon(iconGlyphs[i], iconBits, cx, cy, WHITE);
}

static void setPlaying(bool playing) {
  if (playItem >= 0)
    items[playItem] = makeIcon(iconGlyphs[playing ? ICON_PAUSE : ICON_PLAY], iconBits, PLAY_X, CTRL_Y, WHITE);
}

// Places text on up to maxLines lines, breaking between words and ending with
// an ellipsis if it doesn't fit. Returns the number of lines.
static int addWrapped(const Font &f, const std::string &text, int x, int baseline, int width,
                      int lineHeight, int maxLines, uint16_t color) {
  size_t pos = 0;
  int n = 0;
  while (n < maxLines && pos < text.size()) {
    std::string line = text.substr(pos);
    size_t next = text.size();
    if (textWidth(f, line.c_str()) > width) {
      size_t fit = 0;  // end of the last word that fits
      for (size_t sp = text.find(' ', pos); sp != std::string::npos; sp = text.find(' ', sp + 1)) {
        if (textWidth(f, text.substr(pos, sp - pos).c_str()) > width) break;
        fit = sp;
      }
      if (fit > pos && n + 1 < maxLines) {
        line = text.substr(pos, fit - pos);
        next = fit + 1;
      } else {
        while (line.size() && textWidth(f, (line + "…").c_str()) > width) {
          while (line.size() && ((uint8_t)line.back() & 0xC0) == 0x80) line.pop_back();
          if (line.size()) line.pop_back();
        }
        while (line.size() && line.back() == ' ') line.pop_back();
        line += "…";
        // A single word too long for its line: the rest of the text is dropped.
      }
    }
    addText(f, line.c_str(), x, baseline + n * lineHeight, color);
    pos = next;
    n++;
  }
  return n;
}

static void layoutScreen(const std::string &name, const std::string &title, const std::string &sub,
                         Buttons buttons, bool power) {
  itemCount = 0;
  playItem = -1;
  addIcon(ICON_RING, 22, 22);
  addText(bodyFont, name.c_str(), 38, NAME_BASE, WHITE);
  if (power) addIcon(ICON_POWER, POWER_X, POWER_Y);
  // Up to three lines; a title that needs the third starts one line higher.
  int before = itemCount, base = TITLE_BASE;
  int lines = addWrapped(titleFont, title, TEXT_X, base, TEXT_W, TITLE_LINE, 3, WHITE);
  if (lines == 3) {
    itemCount = before;
    base -= TITLE_LINE;
    addWrapped(titleFont, title, TEXT_X, base, TEXT_W, TITLE_LINE, 3, WHITE);
  }
  addWrapped(bodyFont, sub, TEXT_X, base + (lines - 1) * TITLE_LINE + SUB_GAP, TEXT_W, 22, 1, SOFT_WHITE);
  if (buttons == NO_BUTTONS) return;
  playItem = itemCount;
  addIcon(ICON_PLAY, PLAY_X, CTRL_Y);
  setPlaying(buttons == ALL_PLAYING);
  if (buttons == PLAY_ONLY) return;
  addIcon(ICON_PREVIOUS, PREV_X, CTRL_Y);
  addIcon(ICON_NEXT, NEXT_X, CTRL_Y);
}
