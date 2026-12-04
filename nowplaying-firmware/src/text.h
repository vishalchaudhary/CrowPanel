// Smooth text and icons, blended into each row of pixels on its way to the
// screen. That gives clean edges on top of artwork without a frame buffer.
// Plain C++ so it can also be compiled on a computer to preview the screen.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct Glyph {
  uint16_t cp;
  uint8_t w, h;
  int8_t x, y;       // left edge, and top edge above the baseline
  uint16_t advance;  // 1/64 pixel
  uint32_t offset;   // into the 4-bit coverage data
};
struct Kern {
  uint16_t pair;
  int8_t dx;  // 1/64 pixel
};
struct Font {
  const Glyph *glyphs;
  uint16_t count;
  const uint8_t *bits;
  const Kern *kerns;
  uint16_t kernCount;
};

// One glyph or icon placed on the screen.
struct Item {
  const uint8_t *bits;
  int16_t x, y;
  uint8_t w, h;
  uint16_t color;
};
static const int MAX_ITEMS = 260;
static Item items[MAX_ITEMS];
static int itemCount = 0;

// Reads one UTF-8 character and moves s past it. 0 at the end.
static uint32_t nextChar(const char *&s) {
  uint8_t c = *s;
  if (!c) return 0;
  s++;
  if (c < 0x80) return c;
  int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
  if (!more) return 0xFFFD;
  uint32_t cp = c & (0x3F >> more);
  while (more--) {
    if (((uint8_t)*s & 0xC0) != 0x80) return 0xFFFD;
    cp = cp << 6 | (*s++ & 0x3F);
  }
  return cp;
}

static const Glyph *findGlyph(const Font &f, uint32_t cp) {
  int lo = 0, hi = f.count - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (f.glyphs[mid].cp == cp) return &f.glyphs[mid];
    if (f.glyphs[mid].cp < cp) lo = mid + 1;
    else hi = mid - 1;
  }
  return nullptr;
}

static int kerning(const Font &f, uint32_t a, uint32_t b) {
  if (a >= 0x80 || b >= 0x80) return 0;
  uint16_t pair = a << 8 | b;
  int lo = 0, hi = (int)f.kernCount - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    if (f.kerns[mid].pair == pair) return f.kerns[mid].dx;
    if (f.kerns[mid].pair < pair) lo = mid + 1;
    else hi = mid - 1;
  }
  return 0;
}

// Width in pixels; with place set, also puts the text on the screen.
// track64 adds letter spacing between characters, in 1/64 pixel.
static int layoutText(const Font &f, const char *s, int x, int baseline, uint16_t color, bool place,
                      int track64 = 0) {
  int pen = 0;
  uint32_t prev = 0;
  while (uint32_t cp = nextChar(s)) {
    const Glyph *g = findGlyph(f, cp);
    if (!g) continue;
    if (prev) pen += kerning(f, prev, cp) + track64;
    if (place && g->w && itemCount < MAX_ITEMS)
      items[itemCount++] = {f.bits + g->offset, (int16_t)(x + ((pen + 32) >> 6) + g->x),
                            (int16_t)(baseline - g->y), g->w, g->h, color};
    pen += g->advance;
    prev = cp;
  }
  return (pen + 63) >> 6;
}

static int textWidth(const Font &f, const char *s, int track64 = 0) {
  return layoutText(f, s, 0, 0, 0, false, track64);
}
static void addText(const Font &f, const char *s, int x, int baseline, uint16_t color, int track64 = 0) {
  layoutText(f, s, x, baseline, color, true, track64);
}

enum Align { AL_LEFT, AL_CENTER, AL_RIGHT };
static void addTextAt(const Font &f, const char *s, int x, int baseline, uint16_t color, int track64,
                      Align align) {
  int w = align == AL_LEFT ? 0 : textWidth(f, s, track64);
  addText(f, s, align == AL_CENTER ? x - w / 2 : align == AL_RIGHT ? x - w : x, baseline, color, track64);
}

static Item makeIcon(const Glyph &g, const uint8_t *bits, int cx, int cy, uint16_t color) {
  return {bits + g.offset, (int16_t)(cx + g.x), (int16_t)(cy - g.y), g.w, g.h, color};
}

static uint16_t blend565(uint16_t bg, uint16_t fg, uint32_t a /* 0..15 */) {
  if (a == 0) return bg;
  if (a == 15) return fg;
  uint32_t i = 15 - a;
  uint32_t r = ((fg >> 11) * a + (bg >> 11) * i + 7) / 15;
  uint32_t g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * i + 7) / 15;
  uint32_t b = ((fg & 31) * a + (bg & 31) * i + 7) / 15;
  return r << 11 | g << 5 | b;
}

// Blends everything placed on row y into pixels x0 .. x0 + n - 1.
static void overlay(uint16_t *px, int x0, int y, int n) {
  for (int k = 0; k < itemCount; k++) {
    const Item &it = items[k];
    int row = y - it.y;
    if (row < 0 || row >= it.h || it.x >= x0 + n || it.x + it.w <= x0) continue;
    const uint8_t *bits = it.bits + row * ((it.w + 1) / 2);
    int from = it.x < x0 ? x0 - it.x : 0;
    int to = it.x + it.w > x0 + n ? x0 + n - it.x : it.w;
    for (int c = from; c < to; c++) {
      uint8_t a = c & 1 ? bits[c / 2] & 15 : bits[c / 2] >> 4;
      uint16_t &p = px[it.x + c - x0];
      p = blend565(p, it.color, a);
    }
  }
}
