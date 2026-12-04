// The words on the three poster designs, and the tap-for-controls screen.
// Plain C++, like text.h and render.h.
#pragma once
#include <stdio.h>

#include <string>
#include <vector>

#include "config.h"
#include "render.h"
#include "screen.h"

// The names printed for the player that's showing. They start as the ones in
// config.h; picking another player on the panel replaces them with its Home
// Assistant name and area.
static std::string playerName = PLAYER_NAME, roomName = ROOM_NAME;

struct View {
  std::string title, artist, app;
  float position = 0, duration = 0;
  bool playing = false, power = true;
};

struct Rect {
  int x, y, w, h;
};

static const Font *BEBAS[] = {&bebas56Font, &bebas48Font, &bebas40Font, &bebas32Font, &bebas26Font};
static const int BEBAS_PX[] = {56, 48, 40, 32, 26};
static const Font *ANTON[] = {&anton40Font, &anton34Font, &anton28Font, &anton22Font};
static const int ANTON_PX[] = {40, 34, 28, 22};
static const Font *LEAGUE[] = {&league44Font, &league38Font, &league32Font, &league26Font};
static const int LEAGUE_PX[] = {44, 38, 32, 26};

static inline uint16_t c565(const uint8_t *c) { return rgb565(c[0], c[1], c[2]); }
static inline uint16_t grey(int v) { return rgb565(v, v, v); }

// Capitals for the poster fonts, including accented Latin letters.
static std::string upper(const std::string &s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    uint8_t c = s[i];
    if (c >= 'a' && c <= 'z') out += (char)(c - 32);
    else if (c == 0xC3 && i + 1 < s.size()) {
      uint8_t d = s[i + 1];
      if (d == 0x9F) out += "SS";                            // ß
      else if (d >= 0xA0 && d <= 0xBE && d != 0xB7) out += (char)0xC3, out += (char)(d - 0x20);
      else out += (char)0xC3, out += (char)d;
      i++;
    } else out += (char)c;
  }
  return out;
}

// "Harbour Lights: The Night Ferry" -> kicker "HARBOUR LIGHTS", main "THE NIGHT FERRY".
static void splitTitle(const std::string &t, std::string &kicker, std::string &main) {
  size_t c = t.find(": ");
  if (c != std::string::npos && c > 0 && c + 2 < t.size() && c <= 24) {
    kicker = upper(t.substr(0, c));
    main = upper(t.substr(c + 2));
  } else {
    kicker = "";
    main = upper(t);
  }
}

// Breaks words into lines no wider than maxW. False if a word alone is wider.
static bool wrap(const Font &f, const std::string &text, int maxW, int track, std::vector<std::string> &lines) {
  lines.clear();
  std::string cur;
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t sp = text.find(' ', pos);
    if (sp == std::string::npos) sp = text.size();
    std::string word = text.substr(pos, sp - pos);
    pos = sp + 1;
    if (word.empty()) continue;
    std::string tryLine = cur.empty() ? word : cur + " " + word;
    if (textWidth(f, tryLine.c_str(), track) <= maxW) cur = tryLine;
    else {
      if (!cur.empty()) lines.push_back(cur);
      cur = word;
      if (textWidth(f, word.c_str(), track) > maxW) {
        lines.push_back(cur);
        return false;
      }
    }
  }
  if (!cur.empty()) lines.push_back(cur);
  return true;
}

// The biggest size of a poster font at which the text fits the box. Returns
// the font index; lines and lineHeight are filled in.
static int fitBox(const Font *const *fonts, const int *px, int n, const std::string &text, int maxW, int maxH,
                  int leadPct, int track, std::vector<std::string> &lines, int &lineHeight) {
  for (int i = 0; i < n; i++) {
    lineHeight = px[i] * leadPct / 100;
    if (wrap(*fonts[i], text, maxW, track, lines) && (int)lines.size() * lineHeight <= maxH) return i;
  }
  int i = n - 1;  // too long even at the smallest size: cut it with an ellipsis
  lineHeight = px[i] * leadPct / 100;
  int maxLines = maxH / lineHeight > 0 ? maxH / lineHeight : 1;
  wrap(*fonts[i], text, maxW, track, lines);
  if ((int)lines.size() > maxLines) lines.resize(maxLines);
  for (std::string &l : lines)
    if (textWidth(*fonts[i], l.c_str(), track) > maxW || &l == &lines.back()) {
      bool cut = textWidth(*fonts[i], l.c_str(), track) > maxW || (int)lines.size() == maxLines;
      if (!cut) continue;
      while (l.size() && textWidth(*fonts[i], (l + "\xE2\x80\xA6").c_str(), track) > maxW) {
        while (l.size() && ((uint8_t)l.back() & 0xC0) == 0x80) l.pop_back();
        if (l.size()) l.pop_back();
      }
      while (l.size() && l.back() == ' ') l.pop_back();
      l += "\xE2\x80\xA6";
    }
  return i;
}

// One line, cut with an ellipsis to fit.
static std::string fitLine(const Font &f, std::string s, int maxW, int track) {
  if (textWidth(f, s.c_str(), track) <= maxW) return s;
  while (s.size() && textWidth(f, (s + "\xE2\x80\xA6").c_str(), track) > maxW) {
    while (s.size() && ((uint8_t)s.back() & 0xC0) == 0x80) s.pop_back();
    if (s.size()) s.pop_back();
  }
  while (s.size() && s.back() == ' ') s.pop_back();
  return s + "\xE2\x80\xA6";
}

static std::string clockStr(float seconds) {
  int s = seconds > 0 ? (int)seconds : 0;
  char b[16];
  if (s >= 3600) snprintf(b, sizeof(b), "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
  else snprintf(b, sizeof(b), "%d:%02d", s / 60, s % 60);
  return b;
}

static std::string timeLeft(float seconds) {
  int m = seconds > 0 ? ((int)seconds + 59) / 60 : 0;
  char b[24];
  if (m >= 60) snprintf(b, sizeof(b), "%dH %02dM LEFT", m / 60, m % 60);
  else snprintf(b, sizeof(b), "%d MIN LEFT", m);
  return b;
}

static std::string appLabel(const View &v) {
  return v.app.empty() ? upper(playerName) : upper(v.app) + " \xC2\xB7 " + upper(roomName);
}

// ---------- the three designs ----------
// Each fills the items and says where its progress area is, so the clock can
// be redrawn every second without decoding the picture again.

static Rect progressArea;
// Solid lines (progress bars), drawn over the background, under the text.
struct Bar {
  int x0, x1, y, thick;
  uint16_t color;
};
static std::vector<Bar> lines_;

// A thin progress line: grey track and a thicker coloured fill.
static void addBar(int x0, int x1, int y, float frac, uint16_t track, uint16_t fill, int thick) {
  if (frac < 0) frac = 0;
  if (frac > 1) frac = 1;
  int mid = x0 + (int)((x1 - x0) * frac + 0.5f);
  lines_.push_back({x0, x1, y, 1, track});
  if (mid > x0) lines_.push_back({x0, mid, y, thick, fill});
}

// Colour of a solid line at (x, y), or false if none is there.
static inline bool barAt(int x, int y, uint16_t &c) {
  bool hit = false;
  for (const Bar &b : lines_)
    if (x >= b.x0 && x < b.x1 && y >= b.y && y < b.y + b.thick) c = b.color, hit = true;
  return hit;
}

static void layoutTheatrical(const View &v, bool tall, bool haveArt) {
  uint16_t acc = c565(accentRGB);
  int tx = 16, tw = tall ? 136 : 200;
  addTextAt(barlowSemi11Font, "NOW PLAYING", tx, 22, acc, 141, AL_LEFT);
  addTextAt(barlowLight11Font, appLabel(v).c_str(), tx, 36, grey(200), 102, AL_LEFT);
  std::string kicker, main;
  splitTitle(v.title, kicker, main);
  int top = 58, bottom = 184;
  std::vector<std::string> lines;
  int lh;
  int i = fitBox(BEBAS, BEBAS_PX, 5, main, tw, bottom - top - (kicker.empty() ? 0 : 18), 92, 0, lines, lh);
  int y = bottom - lh * (int)lines.size() + lh;
  if (!kicker.empty())
    addTextAt(barlowSemi13Font, fitLine(barlowSemi13Font, kicker, tw, 192).c_str(), tx, y - lh - 6 + (lh - BEBAS_PX[i] * 70 / 100), acc, 192, AL_LEFT);
  for (const std::string &l : lines) {
    addText(*BEBAS[i], l.c_str(), tx, y, 0xFFFF);
    y += lh;
  }
  if (!v.artist.empty())
    addTextAt(barlowMed12Font, fitLine(barlowMed12Font, upper(v.artist), tw, 77).c_str(), tx, 198, grey(205), 77, AL_LEFT);
  int bx1 = tx + tw - 6;
  progressArea = {tx - 2, 202, bx1 - tx + 6, 30};
  if (v.duration > 0) {
    addBar(tx, bx1, 212, v.position / v.duration, grey(90), acc, 2);
    addTextAt(barlowMed12Font, clockStr(v.position).c_str(), tx, 228, grey(230), 51, AL_LEFT);
    addTextAt(barlowLight12Font, timeLeft(v.duration - v.position).c_str(), bx1, 228, grey(190), 77, AL_RIGHT);
  }
}

static void layoutMarquee(const View &v) {
  uint16_t acc = c565(accentRGB);
  std::string head = "NOW SHOWING" + (v.app.empty() ? std::string() : "  \xC2\xB7  " + upper(v.app));
  addTextAt(barlowSemi11Font, head.c_str(), 160, 18, grey(235), 166, AL_CENTER);
  std::string kicker, main;
  splitTitle(v.title, kicker, main);
  std::vector<std::string> lines;
  int lh;
  int i = fitBox(ANTON, ANTON_PX, 4, main, 284, 74, 106, 64, lines, lh);
  int y = 204 - lh * ((int)lines.size() - 1);
  if (!kicker.empty())
    addTextAt(barlowSemi12Font, fitLine(barlowSemi12Font, kicker, 284, 256).c_str(), 160,
              y - ANTON_PX[i] * 74 / 100 - 8, acc, 256, AL_CENTER);
  for (const std::string &l : lines) {
    addTextAt(*ANTON[i], l.c_str(), 160, y, 0xFFFF, 64, AL_CENTER);
    y += lh;
  }
  progressArea = {0, 208, 320, 32};
  std::string bill = v.artist.empty() ? "" : upper(v.artist) + "   ";
  if (v.duration > 0) bill += clockStr(v.position) + " / " + clockStr(v.duration);
  if (!bill.empty())
    addTextAt(barlowLight11Font, fitLine(barlowLight11Font, bill, 290, 115).c_str(), 160, 224, grey(200), 115, AL_CENTER);
  if (v.duration > 0) lines_.push_back({0, (int)(320 * v.position / v.duration), 238, 2, acc});
}

static void layoutEditorial(const View &v, bool tall, bool haveArt) {
  uint16_t acc = c565(accentRGB);
  int tx = haveArt ? 150 : 16, tw = 320 - tx - 14;
  int ty = haveArt && !tall ? 34 : 40;
  addText(playfair15Font, "Now playing", tx, ty, acc);
  std::string kicker, main;
  splitTitle(v.title, kicker, main);
  if (!kicker.empty())
    addTextAt(barlowSemi11Font, fitLine(barlowSemi11Font, kicker, tw, 166).c_str(), tx, ty + 18, grey(220), 166, AL_LEFT);
  std::vector<std::string> lines;
  int lh;
  int top = ty + 24, bottom = 240 - 60;
  int i = fitBox(LEAGUE, LEAGUE_PX, 4, main, tw, bottom - top, 88, 0, lines, lh);
  int y = top + lh;
  for (const std::string &l : lines) {
    addText(*LEAGUE[i], l.c_str(), tx, y, 0xFFFF);
    y += lh;
  }
  if (!v.artist.empty()) addText(playfair15Font, fitLine(playfair15Font, v.artist, tw, 0).c_str(), tx, y - lh + 20, grey(220));
  progressArea = {tx - 2, 192, 320 - tx, 40};
  if (v.duration > 0) {
    addTextAt(barlowSemi13Font, timeLeft(v.duration - v.position).c_str(), tx, 204, 0xFFFF, 96, AL_LEFT);
    addBar(tx, 306, 212, v.position / v.duration, grey(110), acc, 2);
  }
  addTextAt(barlowLight10Font, fitLine(barlowLight10Font, (v.app.empty() ? upper(playerName)
                                                                         : upper(v.app) + "  \xC2\xB7  " + upper(playerName)),
                                       tw, 102).c_str(),
            tx, 226, grey(190), 102, AL_LEFT);
}

static void layoutDesign(int design, const View &v, bool haveArt, int artW, int artH) {
  itemCount = 0;
  playItem = -1;
  lines_.clear();
  bool tall = haveArt && artH > artW * 11 / 10;
  if (design == THEATRICAL) layoutTheatrical(v, tall, haveArt);
  else if (design == MARQUEE) layoutMarquee(v);
  else layoutEditorial(v, tall, haveArt);
}

// ---------- tap for controls ----------

static const int C_Y = 120, C_PREV = 84, C_PLAY = 160, C_NEXT = 236, C_BAR = 200;
static const int C_BAR_X0 = 20, C_BAR_X1 = 300;

static void layoutControls(const View &v, int design) {
  itemCount = 0;
  lines_.clear();
  if (v.power) addIcon(ICON_POWER, POWER_X, POWER_Y);
  // Which player this is; a tap here opens the player picker.
  addTextAt(barlowMed12Font, fitLine(barlowMed12Font, upper(playerName) + "  \xC2\xBB", 230, 51).c_str(),
            16, 27, grey(225), 51, AL_LEFT);
  addIcon(ICON_PREVIOUS, C_PREV, C_Y);
  addIcon(ICON_BIG_RING, C_PLAY, C_Y);
  playItem = itemCount;
  addIcon(v.playing ? ICON_PAUSE : ICON_PLAY, C_PLAY, C_Y);
  addIcon(ICON_NEXT, C_NEXT, C_Y);
  progressArea = {0, 188, 320, 38};
  if (v.duration > 0) {
    float f = v.position / v.duration;
    addBar(C_BAR_X0, C_BAR_X1, C_BAR, f, grey(120), 0xFFFF, 3);
    lines_[0].thick = 2;
    if (itemCount < MAX_ITEMS)
      items[itemCount++] = makeIcon(iconGlyphs[ICON_KNOB], iconBits, C_BAR_X0 + (int)((C_BAR_X1 - C_BAR_X0) * f), C_BAR + 1, 0xFFFF);
    addTextAt(barlowMed12Font, clockStr(v.position).c_str(), C_BAR_X0, 218, 0xFFFF, 51, AL_LEFT);
    addTextAt(barlowMed12Font, clockStr(v.duration).c_str(), C_BAR_X1, 218, 0xFFFF, 51, AL_RIGHT);
  }
  // Which design is showing: swipe left or right to change it.
  for (int d = 0; d < DESIGNS; d++)
    if (itemCount < MAX_ITEMS)
      items[itemCount++] = makeIcon(iconGlyphs[ICON_DOT], iconBits, 148 + d * 12, 234, d == design ? 0xFFFF : grey(100));
}
