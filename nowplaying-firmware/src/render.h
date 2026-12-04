// How each poster design paints its background and artwork, pixel by pixel.
// Plain C++ (no Arduino), so tools/preview.cpp can draw the same screens on a
// computer.
//
// The artwork itself is never kept as pixels: the board has no memory for a
// frame. Instead it keeps a 40x30 grid of average colours (for the blurred
// backgrounds and the accent colour) and decodes the picture again, straight
// to the screen, whenever the whole screen is drawn.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

static const int GW = 40, GH = 30;  // the colour grid, one cell per 8x8 pixels

static inline uint16_t rgb565(int r, int g, int b) {
  return (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
}
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// ---------- the colour grid ----------

static uint8_t grid[GH][GW][3];
static uint8_t avgRGB[3] = {40, 44, 60};
static uint8_t accentRGB[3] = {255, 255, 255};

// Cover mapping of a picture of sw x sh onto a w x h area; focus 0 keeps the
// top of the picture, 0.5 the middle.
struct Cover {
  float k = 1, ox = 0, oy = 0;
  void set(int sw, int sh, int w, int h, float focus) {
    k = fmaxf((float)w / sw, (float)h / sh);
    ox = (sw - w / k) / 2;
    oy = (sh - h / k) * focus;
  }
  // Area pixels whose centres fall in source pixels [a, b].
  void range(int a, int b, float o, int limit, int &d0, int &d1) const {
    d0 = clampi((int)ceilf((a - o) * k - 0.5f), 0, limit);
    d1 = clampi((int)ceilf((b + 1 - o) * k - 0.5f), 0, limit);
  }
  int srcX(int d) const { return (int)(ox + (d + 0.5f) / k); }
  int srcY(int d) const { return (int)(oy + (d + 0.5f) / k); }
};

static Cover gridCover;
static uint32_t gsum[GH * GW][3];
static uint16_t gcount[GH * GW];

static void gridBegin(int sw, int sh) {
  gridCover.set(sw, sh, GW, GH, 0.3f);
  memset(gsum, 0, sizeof(gsum));
  memset(gcount, 0, sizeof(gcount));
}

// One source pixel of the picture, at the size gridBegin was given.
static inline void gridAdd(int sx, int sy, const uint8_t *rgb) {
  int cx = (int)((sx + 0.5f - gridCover.ox) * gridCover.k);
  int cy = (int)((sy + 0.5f - gridCover.oy) * gridCover.k);
  if (cx < 0 || cy < 0 || cx >= GW || cy >= GH) return;
  int i = cy * GW + cx;
  if (gcount[i] == 0xFFFF) return;
  gsum[i][0] += rgb[0];
  gsum[i][1] += rgb[1];
  gsum[i][2] += rgb[2];
  gcount[i]++;
}

// Picks a lively colour from the grid for labels and progress bars.
static void pickAccent() {
  int best = -1;
  float bestScore = -1;
  for (int i = 0; i < GW * GH; i++) {
    const uint8_t *c = grid[i / GW][i % GW];
    int mx = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
    int mn = c[0] < c[1] ? (c[0] < c[2] ? c[0] : c[2]) : (c[1] < c[2] ? c[1] : c[2]);
    float sat = (float)(mx - mn) / (mx + 1);
    float score = sat * sat * mx;
    if (score > bestScore) bestScore = score, best = i;
  }
  const uint8_t *c = grid[best / GW][best % GW];
  int mx = c[0] > c[1] ? (c[0] > c[2] ? c[0] : c[2]) : (c[1] > c[2] ? c[1] : c[2]);
  int mn = c[0] < c[1] ? (c[0] < c[2] ? c[0] : c[2]) : (c[1] < c[2] ? c[1] : c[2]);
  if (mx < 20 || (float)(mx - mn) / (mx + 1) < 0.18f) {  // a grey picture: soft white
    accentRGB[0] = accentRGB[1] = accentRGB[2] = 235;
    return;
  }
  for (int k = 0; k < 3; k++) accentRGB[k] = (uint8_t)(c[k] * 235 / mx);
}

// Turns the sums into the grid: fills cells the picture didn't reach, blurs
// it a little, and works out the average and accent colours.
static bool gridFinish() {
  uint32_t total[3] = {0, 0, 0}, n = 0;
  for (int i = 0; i < GW * GH; i++)
    if (gcount[i]) {
      for (int k = 0; k < 3; k++) {
        gsum[i][k] /= gcount[i];
        total[k] += gsum[i][k];
      }
      gcount[i] = 1;
      n++;
    }
  if (!n) return false;
  // Empty cells (a picture smaller than the grid) take a neighbour's colour.
  for (int pass = 0; pass < GW + GH; pass++) {
    bool more = false;
    for (int i = 0; i < GW * GH; i++) {
      if (gcount[i]) continue;
      int x = i % GW, y = i / GW;
      int j = x > 0 && gcount[i - 1]         ? i - 1
              : x < GW - 1 && gcount[i + 1]  ? i + 1
              : y > 0 && gcount[i - GW]      ? i - GW
              : y < GH - 1 && gcount[i + GW] ? i + GW
                                             : -1;
      if (j < 0) {
        more = true;
        continue;
      }
      for (int k = 0; k < 3; k++) gsum[i][k] = gsum[j][k];
      gcount[i] = 2;  // filled this pass; becomes a source next pass
    }
    for (int i = 0; i < GW * GH; i++)
      if (gcount[i] == 2) gcount[i] = 1;
    if (!more) break;
  }
  // 3x3 box blur into the grid.
  for (int y = 0; y < GH; y++)
    for (int x = 0; x < GW; x++)
      for (int k = 0; k < 3; k++) {
        uint32_t s = 0, c = 0;
        for (int dy = -1; dy <= 1; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            int xx = x + dx, yy = y + dy;
            if (xx < 0 || yy < 0 || xx >= GW || yy >= GH) continue;
            s += gsum[yy * GW + xx][k];
            c++;
          }
        grid[y][x][k] = (uint8_t)(s / c);
      }
  for (int k = 0; k < 3; k++) avgRGB[k] = (uint8_t)(total[k] / n);
  pickAccent();
  return true;
}

// Without artwork: a diagonal gradient in a colour that suits the app.
static void gridFallback(int r, int g, int b) {
  for (int y = 0; y < GH; y++)
    for (int x = 0; x < GW; x++) {
      float t = (float)(x + y) / (GW + GH - 2);
      float f = 0.42f - 0.30f * t;
      grid[y][x][0] = (uint8_t)(r * f);
      grid[y][x][1] = (uint8_t)(g * f);
      grid[y][x][2] = (uint8_t)(b * f);
    }
  avgRGB[0] = r * 3 / 10, avgRGB[1] = g * 3 / 10, avgRGB[2] = b * 3 / 10;
  int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
  if (mx < 1) mx = 1;
  accentRGB[0] = r * 235 / mx, accentRGB[1] = g * 235 / mx, accentRGB[2] = b * 235 / mx;
}

// Smoothly interpolated grid colour at a screen pixel, times dark/256.
static inline uint16_t gridPixel(int x, int y, int dark) {
  int fx = (x * 32 + 16) - 128, fy = (y * 32 + 16) - 128;  // 1/256 cell units
  int x0 = fx >> 8, y0 = fy >> 8, ax = fx & 255, ay = fy & 255;
  int x1 = clampi(x0 + 1, 0, GW - 1), y1 = clampi(y0 + 1, 0, GH - 1);
  x0 = clampi(x0, 0, GW - 1), y0 = clampi(y0, 0, GH - 1);
  int c[3];
  for (int k = 0; k < 3; k++) {
    int top = grid[y0][x0][k] * (256 - ax) + grid[y0][x1][k] * ax;
    int bot = grid[y1][x0][k] * (256 - ax) + grid[y1][x1][k] * ax;
    c[k] = (int)(((int64_t)top * (256 - ay) + (int64_t)bot * ay) >> 16) * dark >> 8;
  }
  return rgb565(clampi(c[0], 0, 255), clampi(c[1], 0, 255), clampi(c[2], 0, 255));
}

// ---------- the look of one design ----------

struct Look {
  bool art;                 // the picture is drawn in the art area
  int ax, ay, aw, ah;       // art area
  float focus;              // which part of a tall picture stays in view
  uint8_t alphaX[320];      // fade the art towards the base colour, by column...
  uint8_t alphaY[240];      // ...and by row (the larger wins)
  uint8_t base[3];          // colour outside the art and under the fades
  bool gridBg;              // background is the blurred grid instead of base
  int gridDark;             // its brightness, /256
  bool shadow;              // soft shadow under the art area
};
static Look look;

static inline uint16_t bgPixel(int x, int y) {
  if (!look.gridBg) return rgb565(look.base[0], look.base[1], look.base[2]);
  uint16_t c = gridPixel(x, y, look.gridDark);
  if (look.shadow) {
    // Distance outside the art area moved down and right a little.
    int sx0 = look.ax + 3, sy0 = look.ay + 6, sx1 = sx0 + look.aw, sy1 = sy0 + look.ah;
    int dx = x < sx0 ? sx0 - x : x >= sx1 ? x - sx1 + 1 : 0;
    int dy = y < sy0 ? sy0 - y : y >= sy1 ? y - sy1 + 1 : 0;
    int d2 = dx * dx + dy * dy;
    if (d2 < 100) {
      int a = d2 == 0 ? 170 : 170 * (100 - d2) / 100;  // 0..170 of 255
      int r = (c >> 11) * (255 - a) / 255, g = ((c >> 5) & 63) * (255 - a) / 255,
          b = (c & 31) * (255 - a) / 255;
      c = r << 11 | g << 5 | b;
    }
  }
  return c;
}

// A picture pixel at screen (x, y), faded as the design asks.
static inline uint16_t artPixel(int x, int y, const uint8_t *rgb) {
  int a = look.alphaX[x] > look.alphaY[y] ? look.alphaX[x] : look.alphaY[y];
  if (!a) return rgb565(rgb[0], rgb[1], rgb[2]);
  int ia = 255 - a;
  return rgb565((rgb[0] * ia + look.base[0] * a) / 255, (rgb[1] * ia + look.base[1] * a) / 255,
                (rgb[2] * ia + look.base[2] * a) / 255);
}

// Fills table[from..to) by interpolating (position 0..1, alpha) stops.
static void ramp(uint8_t *table, int n, const float (*stops)[2], int count) {
  for (int i = 0; i < n; i++) {
    float t = (float)i / (n - 1), a = stops[count - 1][1];
    for (int s = 0; s + 1 < count; s++)
      if (t >= stops[s][0] && t <= stops[s + 1][0]) {
        float span = stops[s + 1][0] - stops[s][0];
        float u = span > 0 ? (t - stops[s][0]) / span : 0;
        a = stops[s][1] + (stops[s + 1][1] - stops[s][1]) * u;
        break;
      }
    table[i] = (uint8_t)clampi((int)(a + 0.5f), 0, 255);
  }
}

enum Design { THEATRICAL, MARQUEE, EDITORIAL, DESIGNS };

// Sets up the background for a design. artW/artH: the picture's size, or 0.
static void setupLook(int design, bool haveArt, int artW, int artH) {
  bool tall = haveArt && artH > artW * 11 / 10;
  memset(&look, 0, sizeof(look));
  look.art = haveArt;
  look.ax = 0, look.ay = 0, look.aw = 320, look.ah = 240;
  look.focus = tall ? 0.0f : 0.4f;
  if (!haveArt) {
    look.gridBg = true;
    look.gridDark = 256;
    return;
  }
  if (design == THEATRICAL) {
    for (int k = 0; k < 3; k++) look.base[k] = avgRGB[k] * 22 / 100;
    if (tall) {  // the poster on the right half, fading into a panel on the left
      look.ax = 160, look.aw = 160, look.focus = 0.2f;
      for (int x = 160; x < 208; x++) look.alphaX[x] = (uint8_t)(255 * (208 - x) / 48);
    } else {  // wide art under a dark scrim, and a solid band for the progress line
      const float sx[][2] = {{0, 255}, {0.5f, 215}, {1, 40}};
      ramp(look.alphaX, 320, sx, 3);
      const float sy[][2] = {{0, 0}, {0.66f, 0}, {0.81f, 255}, {1, 255}};
      ramp(look.alphaY, 240, sy, 4);
    }
  } else if (design == MARQUEE) {
    look.base[0] = 6, look.base[1] = 6, look.base[2] = 10;
    look.focus = tall ? 0.0f : 0.4f;
    const float sy[][2] = {{0, 150}, {0.16f, 0}, {0.38f, 0}, {0.62f, 215}, {0.8f, 250}, {0.85f, 255}, {1, 255}};
    ramp(look.alphaY, 240, sy, 7);
  } else {  // EDITORIAL: a sharp card on the blurred picture
    look.gridBg = true;
    look.gridDark = 97;  // 0.38
    look.shadow = true;
    look.focus = 0.2f;
    if (tall) look.ax = 16, look.ay = 23, look.aw = 118, look.ah = 177;
    else look.ax = 16, look.ay = 18, look.aw = 120, look.ah = 68;
  }
}

// The tap-for-controls screen: the blurred picture, quite dark.
static void setupControlsLook() {
  memset(&look, 0, sizeof(look));
  look.gridBg = true;
  look.gridDark = 77;  // 0.3
}
