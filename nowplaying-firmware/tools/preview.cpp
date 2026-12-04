// Draws the panel's screens on a computer, with the same code as the firmware.
//   g++ -O2 -std=c++17 -Isrc tools/preview.cpp -o /tmp/preview
//   /tmp/preview art.rgb 400 600 "Harbour Lights: The Night Ferry" "" Plex 1723 8475 out
// art.rgb is raw 8-bit RGB (or "-" for none). Writes out-0.ppm .. out-3.ppm,
// and out-4.ppm / out-5.ppm: the player picker's two pages, with demo players.
#include <stdio.h>
#include <stdlib.h>

#include <vector>

#include "picker.h"

static uint16_t frame[240][320];

static void putRow(int y, int x0, uint16_t *px, int n) {
  for (int i = 0; i < n; i++) frame[y][x0 + i] = px[i];
}

static void paint(const std::vector<uint8_t> &art, int aw, int ah) {
  uint16_t row[320];
  for (int y = 0; y < 240; y++) {
    for (int x = 0; x < 320; x++) {
      row[x] = bgPixel(x, y);
      uint16_t c;
      if (barAt(x, y, c)) row[x] = c;
    }
    overlay(row, 0, y, 320);
    putRow(y, 0, row, 320);
  }
  if (!look.art || art.empty()) return;
  Cover cv;
  cv.set(aw, ah, look.aw, look.ah, look.focus);
  for (int y = look.ay; y < look.ay + look.ah; y++) {
    int n = 0;
    for (int x = look.ax; x < look.ax + look.aw; x++) {
      int sx = clampi(cv.srcX(x - look.ax), 0, aw - 1), sy = clampi(cv.srcY(y - look.ay), 0, ah - 1);
      row[n] = artPixel(x, y, &art[(sy * aw + sx) * 3]);
      uint16_t c;
      if (barAt(x, y, c)) row[n] = c;
      n++;
    }
    overlay(row, look.ax, y, n);
    putRow(y, look.ax, row, n);
  }
}

static void save(const char *path) {
  FILE *f = fopen(path, "wb");
  fprintf(f, "P6 320 240 255\n");
  for (int y = 0; y < 240; y++)
    for (int x = 0; x < 320; x++) {
      uint16_t c = frame[y][x];
      uint8_t rgb[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
      fwrite(rgb, 1, 3, f);
    }
  fclose(f);
}

int main(int argc, char **argv) {
  if (argc < 10) return 1;
  int aw = atoi(argv[2]), ah = atoi(argv[3]);
  std::vector<uint8_t> art;
  if (std::string(argv[1]) != "-") {
    art.resize((size_t)aw * ah * 3);
    FILE *f = fopen(argv[1], "rb");
    fread(art.data(), 1, art.size(), f);
    fclose(f);
    gridBegin(aw, ah);
    for (int y = 0; y < ah; y++)
      for (int x = 0; x < aw; x++) gridAdd(x, y, &art[(y * aw + x) * 3]);
    gridFinish();
  } else {
    gridFallback(200, 30, 30);
    aw = ah = 0;
  }
  View v;
  v.title = argv[4];
  v.artist = argv[5];
  v.app = argv[6];
  v.position = atof(argv[7]);
  v.duration = atof(argv[8]);
  v.playing = true;
  bool have = !art.empty();
  char path[256];
  for (int d = 0; d < DESIGNS; d++) {
    setupLook(d, have, aw, ah);
    layoutDesign(d, v, have, aw, ah);
    paint(art, aw, ah);
    snprintf(path, sizeof(path), "%s-%d.ppm", argv[9], d);
    save(path);
  }
  setupControlsLook();
  layoutControls(v, 0);
  paint(art, aw, ah);
  snprintf(path, sizeof(path), "%s-3.ppm", argv[9]);
  save(path);
  players = {{"media_player.living_room", "Living room Apple TV", "playing", v.app, "Living room"},
             {"media_player.bedroom", "Bedroom speaker", "paused", "Music", "Bedroom"},
             {"media_player.kitchen", "Kitchen display", "idle", "", "Kitchen"},
             {"media_player.study_tv", "Study TV", "off", "", "Study"},
             {"media_player.web_browser", "Web browser", "unavailable", "", ""}};
  for (int p = 0; p < 2; p++) {
    pickerPage = p;
    setupControlsLook();
    layoutPicker(p ? "media_player.web_browser" : AUTO, p ? "media_player.web_browser" : "media_player.living_room");
    paint(art, aw, ah);
    snprintf(path, sizeof(path), "%s-%d.ppm", argv[9], 4 + p);
    save(path);
  }
  return 0;
}
