// Apple TV now playing on a CrowPanel 2.8", styled like Home Assistant's
// media control card: the artwork fills the screen and fades into a solid
// colour taken from it on the left, with the name, title, artist, controls
// and a progress bar on top. The panel reads the media player straight from
// Home Assistant's REST API and sends play/pause/skip back to it on touch.
//
// The board has no PSRAM, so the artwork is decoded in small blocks and
// drawn straight to the screen instead of into a full frame buffer.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <pngle.h>
#include <time.h>

#include "esp32/rom/tjpgd.h"
#include "screen.h"
#include "secrets.h"  // HA_BASE, HA_TOKEN

static const char *ENTITY = "media_player.living_room";
static const char *NAME = "Living room Apple TV";

static const uint32_t POLL_MS = 2000;
static const uint32_t SCREEN_OFF_MS = 2 * 60 * 1000;  // after the Apple TV turns off
static const size_t MAX_ART = 160 * 1024;

static const int BAR_H = 5;

TFT_eSPI tft;
Preferences prefs;

struct Media {
  String state, title, artist, app, picture;
  float duration = 0, position = 0;
  time_t positionAt = 0;
};

static Media now;
static String shownKey;
static bool shownPlaying = false;
static int shownBar = -1;
static uint8_t baseR = 35, baseG = 40, baseB = 55;  // solid colour on the left
static uint16_t accent = TFT_WHITE;
static uint8_t alphaLut[W];  // 255 = all base colour, 0 = all artwork
static uint16_t line[W];
static int failures = 0;
static int lastCode = 0;
static uint32_t lastPoll = 0, lastTick = 0, lastTouch = 0, inactiveSince = 0;
static bool pollSoon = true, backlight = true;

// ---------- small helpers ----------

static void setBacklight(bool on) {
  if (on == backlight) return;
  backlight = on;
  digitalWrite(TFT_BL, on ? TFT_BACKLIGHT_ON : !TFT_BACKLIGHT_ON);
}

static uint16_t base565() { return tft.color565(baseR, baseG, baseB); }

static uint16_t mix(int x, uint8_t r, uint8_t g, uint8_t b) {
  uint16_t a = alphaLut[x], ia = 255 - a;
  return tft.color565((r * ia + baseR * a) / 255, (g * ia + baseG * a) / 255,
                      (b * ia + baseB * a) / 255);
}

static void setBase(uint32_t r, uint32_t g, uint32_t b) {
  // Darken the average colour so white text stays readable on it.
  baseR = r * 45 / 100;
  baseG = g * 45 / 100;
  baseB = b * 45 / 100;
  // Progress bar colour: the same hue, brightened.
  uint32_t m = max(max(r, g), max(b, (uint32_t)1));
  uint32_t ar = r * 255 / m, ag = g * 255 / m, ab = b * 255 / m;
  accent = tft.color565((ar * 7 + 255 * 3) / 10, (ag * 7 + 255 * 3) / 10, (ab * 7 + 255 * 3) / 10);
}

// Keep the characters the fonts have and drop the rest, such as emoji.
static String clean(const char *in) {
  String out;
  while (*in) {
    const char *start = in;
    uint32_t cp = nextChar(in);
    if (cp == 0xA0 || cp == '\n' || cp == '\t') out += ' ';
    else if (findGlyph(bodyFont, cp)) out.concat(start, in - start);
  }
  out.trim();
  while (out.indexOf("  ") >= 0) out.replace("  ", " ");
  return out;
}

static bool active(const Media &m) {
  return m.state == "playing" || m.state == "paused" || m.state == "buffering";
}

// On in the media control card's sense: power then means "turn off".
static bool poweredOn(const Media &m) {
  return m.state != "off" && m.state != "standby" && m.state != "unavailable" && m.state != "unknown";
}

// ---------- Home Assistant ----------

static time_t parseIso(const char *s) {
  struct tm t = {};
  int Y, M, D, h, mi, se;
  if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &mi, &se) != 6) return 0;
  t.tm_year = Y - 1900;
  t.tm_mon = M - 1;
  t.tm_mday = D;
  t.tm_hour = h;
  t.tm_min = mi;
  t.tm_sec = se;
  return mktime(&t);  // TZ is UTC, as are Home Assistant's timestamps
}

static bool beginHa(HTTPClient &http, const String &path) {
  http.setConnectTimeout(4000);
  http.setTimeout(8000);
  http.useHTTP10(true);
  if (!http.begin(String(HA_BASE) + path)) return false;
  http.addHeader("Authorization", String("Bearer ") + HA_TOKEN);
  return true;
}

static bool fetchState(Media &m) {
  HTTPClient http;
  if (!beginHa(http, String("/api/states/") + ENTITY)) return false;
  lastCode = http.GET();
  if (lastCode != HTTP_CODE_OK) {
    Serial.printf("state fetch failed: %d\n", lastCode);
    http.end();
    return false;
  }
  JsonDocument filter;
  filter["state"] = true;
  for (const char *k : {"media_title", "media_artist", "app_name", "entity_picture",
                        "media_duration", "media_position", "media_position_updated_at"})
    filter["attributes"][k] = true;
  JsonDocument doc;
  DeserializationError err =
      deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  if (err) {
    Serial.printf("bad JSON: %s\n", err.c_str());
    return false;
  }
  JsonObject a = doc["attributes"];
  m.state = doc["state"] | "unknown";
  m.title = clean(a["media_title"] | "");
  m.artist = clean(a["media_artist"] | "");
  m.app = clean(a["app_name"] | "");
  m.picture = a["entity_picture"] | "";
  m.duration = a["media_duration"] | 0.0f;
  m.position = a["media_position"] | 0.0f;
  m.positionAt = parseIso(a["media_position_updated_at"] | "");
  return true;
}

static void callService(const char *service, const String &extra = "") {
  HTTPClient http;
  if (!beginHa(http, String("/api/services/media_player/") + service)) return;
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(String("{\"entity_id\":\"") + ENTITY + "\"" + extra + "}");
  Serial.printf("%s: %d\n", service, code);
  http.end();
}

// The picture link carries an access token that Home Assistant rotates, so
// compare only the part that names the artwork.
static String artKey(const String &picture) {
  int c = picture.indexOf("cache=");
  if (c >= 0) return picture.substring(c);
  int t = picture.indexOf("token=");
  return t >= 0 ? picture.substring(0, t) : picture;
}

static String screenKey(const Media &m) {
  if (!active(m)) return "off:" + m.state;
  return m.title + "|" + m.artist + "|" + m.app + "|" + artKey(m.picture);
}

static float positionNow(const Media &m) {
  float p = m.position;
  time_t t = time(nullptr);
  if (m.state == "playing" && m.positionAt && t > 1700000000) p += t - m.positionAt;
  if (m.duration > 0) p = constrain(p, 0.0f, m.duration);
  return max(p, 0.0f);
}

// ---------- artwork ----------

// Kept in pieces: the ESP32's free memory is split up, and its largest single
// block (about 110 KB) is smaller than some posters.
static const size_t ART_PIECE = 16 * 1024;
static uint8_t *art[(MAX_ART + ART_PIECE - 1) / ART_PIECE];
static size_t artLen = 0;

static void freeArt() {
  for (uint8_t *&piece : art) {
    free(piece);
    piece = nullptr;
  }
  artLen = 0;
}

static bool downloadArt(const String &path) {
  HTTPClient http;
  if (!beginHa(http, path)) return false;
  int code = http.GET();
  int len = http.getSize();
  if (code != HTTP_CODE_OK || len <= 0 || (size_t)len > MAX_ART) {
    Serial.printf("artwork: code %d, %d bytes\n", code, len);
    http.end();
    return false;
  }
  for (size_t at = 0; at < (size_t)len; at += ART_PIECE) {
    uint8_t *piece = (uint8_t *)malloc(min(ART_PIECE, (size_t)len - at));
    if (!piece) {
      Serial.printf("artwork: no memory for %d bytes (%u free)\n", len, ESP.getFreeHeap());
      http.end();
      return false;  // the caller frees the pieces
    }
    art[at / ART_PIECE] = piece;
  }
  WiFiClient *in = http.getStreamPtr();
  size_t got = 0;
  uint32_t last = millis();
  while (got < (size_t)len && millis() - last < 10000) {
    size_t off = got % ART_PIECE;
    int n = in->read(art[got / ART_PIECE] + off, min(ART_PIECE - off, (size_t)len - got));
    if (n > 0) {
      got += n;
      last = millis();
    } else {
      delay(2);
    }
  }
  http.end();
  artLen = got;
  return got == (size_t)len;
}

// Cover mapping from a source picture of sw x sh to the 320x240 screen.
struct Cover {
  float k, ox, oy;  // scale, and source offset of the visible area
  void set(int sw, int sh) {
    k = max((float)W / sw, (float)H / sh);
    ox = (sw - W / k) / 2;
    oy = (sh - H / k) / 2;
  }
  // Screen pixels whose centres fall in source pixels [a, b].
  void range(int a, int b, float o, int limit, int &d0, int &d1) const {
    d0 = max(0, (int)ceilf((a - o) * k - 0.5f));
    d1 = min(limit, (int)ceilf((b + 1 - o) * k - 0.5f));
  }
};
static Cover cover;
static uint32_t sumR, sumG, sumB, sumN;

// JPEG (ESP32 ROM TJpgDec) ---------------------------------------------
struct JpgIn {
  size_t pos;
};

static UINT jpgRead(JDEC *jd, BYTE *buf, UINT n) {
  JpgIn *in = (JpgIn *)jd->device;
  n = min((size_t)n, artLen - in->pos);
  for (size_t done = 0; buf && done < n;) {
    size_t at = in->pos + done, off = at % ART_PIECE;
    size_t k = min((size_t)n - done, ART_PIECE - off);
    memcpy(buf + done, art[at / ART_PIECE] + off, k);
    done += k;
  }
  in->pos += n;
  return n;
}

static UINT jpgSum(JDEC *, void *bitmap, JRECT *r) {
  const uint8_t *p = (const uint8_t *)bitmap;
  int n = (r->right - r->left + 1) * (r->bottom - r->top + 1);
  for (int i = 0; i < n; i++, p += 3) {
    sumR += p[0];
    sumG += p[1];
    sumB += p[2];
  }
  sumN += n;
  return 1;
}

static UINT jpgDraw(JDEC *, void *bitmap, JRECT *r) {
  const uint8_t *p = (const uint8_t *)bitmap;
  int bw = r->right - r->left + 1;
  int x0, x1, y0, y1;
  cover.range(r->left, r->right, cover.ox, W, x0, x1);
  cover.range(r->top, r->bottom, cover.oy, H, y0, y1);
  if (x0 >= x1 || y0 >= y1) return 1;
  for (int y = y0; y < y1; y++) {
    int sy = constrain((int)(cover.oy + (y + 0.5f) / cover.k), (int)r->top, (int)r->bottom) - r->top;
    for (int x = x0; x < x1; x++) {
      int sx = constrain((int)(cover.ox + (x + 0.5f) / cover.k), (int)r->left, (int)r->right) - r->left;
      const uint8_t *c = p + (sy * bw + sx) * 3;
      line[x - x0] = mix(x, c[0], c[1], c[2]);
    }
    overlay(line, x0, y, x1 - x0);
    tft.pushImage(x0, y, x1 - x0, 1, line);
  }
  return 1;
}

static bool drawJpeg() {
  static uint8_t work[3100];
  JDEC jd;
  JpgIn in = {0};
  if (jd_prepare(&jd, jpgRead, work, sizeof(work), &in) != JDR_OK) return false;
  sumR = sumG = sumB = sumN = 0;
  if (jd_decomp(&jd, jpgSum, 3) != JDR_OK || !sumN) return false;  // 1/8 size: average colour
  setBase(sumR / sumN, sumG / sumN, sumB / sumN);

  in.pos = 0;
  if (jd_prepare(&jd, jpgRead, work, sizeof(work), &in) != JDR_OK) return false;
  int scale = 0;  // the smallest decode that still covers the screen
  while (scale < 3 && (jd.width >> (scale + 1)) >= W && (jd.height >> (scale + 1)) >= H) scale++;
  cover.set(jd.width >> scale, jd.height >> scale);
  tft.startWrite();
  JRESULT res = jd_decomp(&jd, jpgDraw, scale);
  tft.endWrite();
  Serial.printf("jpeg %ux%u, scale 1/%d: %d\n", jd.width, jd.height, 1 << scale, res);
  return res == JDR_OK;
}

// PNG (pngle) --------------------------------------------------------------
static void pngSum(pngle_t *png, uint32_t x, uint32_t y, uint32_t, uint32_t, const uint8_t c[4]) {
  if ((x | y) & 3) return;  // every 4th pixel is plenty for an average
  sumR += c[0];
  sumG += c[1];
  sumB += c[2];
  sumN++;
}

static void pngDraw(pngle_t *png, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t c[4]) {
  if (y == 0 && x == 0) cover.set(pngle_get_width(png), pngle_get_height(png));
  int x0, x1, y0, y1;
  cover.range(x, x + w - 1, cover.ox, W, x0, x1);
  cover.range(y, y + h - 1, cover.oy, H, y0, y1);
  for (int dy = y0; dy < y1; dy++) {
    for (int dx = x0; dx < x1; dx++) line[dx - x0] = mix(dx, c[0], c[1], c[2]);
    overlay(line, x0, dy, x1 - x0);
    tft.pushImage(x0, dy, x1 - x0, 1, line);
  }
}

static bool feedPng(pngle_draw_callback_t cb) {
  pngle_t *png = pngle_new();
  if (!png) return false;
  pngle_set_draw_callback(png, cb);
  // pngle may leave a few bytes unused; they go in front of the next ones.
  uint8_t buf[1024];
  size_t pos = 0, held = 0;
  bool ok = true;
  while (pos < artLen) {
    size_t off = pos % ART_PIECE;
    size_t k = min(min(sizeof(buf) - held, artLen - pos), ART_PIECE - off);
    memcpy(buf + held, art[pos / ART_PIECE] + off, k);
    pos += k;
    held += k;
    int used = pngle_feed(png, buf, held);
    if (used < 0 || (used == 0 && held == sizeof(buf))) {
      Serial.printf("PNG error: %s\n", pngle_error(png));
      ok = false;
      break;
    }
    held -= used;
    memmove(buf, buf + used, held);
  }
  pngle_destroy(png);
  return ok;
}

static bool drawPng() {
  sumR = sumG = sumB = sumN = 0;
  if (!feedPng(pngSum) || !sumN) return false;
  setBase(sumR / sumN, sumG / sumN, sumB / sumN);
  tft.startWrite();
  bool ok = feedPng(pngDraw);
  tft.endWrite();
  return ok;
}

static bool drawArtwork(const String &path) {
  if (!path.length() || !downloadArt(path)) {
    freeArt();
    return false;
  }
  bool ok = false;
  if (artLen > 4 && art[0][0] == 0xFF && art[0][1] == 0xD8) ok = drawJpeg();
  else if (artLen > 8 && art[0][0] == 0x89 && art[0][1] == 'P') ok = drawPng();
  else Serial.println("artwork: not a JPEG or PNG");
  freeArt();
  return ok;
}

// Without artwork: a gradient in a colour that suits the app.
static void drawFallback(const String &app) {
  uint32_t r = 70, g = 80, b = 110;
  if (app == "YouTube") r = 200, g = 30, b = 30;
  else if (app == "Netflix") r = 190, g = 15, b = 25;
  else if (app == "Music") r = 220, g = 50, b = 90;
  else if (app == "Prime Video") r = 30, g = 120, b = 200;
  setBase(r, g, b);
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) line[x] = mix(x, r * 8 / 10, g * 8 / 10, b * 8 / 10);
    overlay(line, 0, y, W);
    tft.pushImage(0, y, W, 1, line);
  }
}

// ---------- screen parts ----------

// A plain area with the text and icons that are on it.
static void drawPlain(int x0, int y0, int w, int h, uint16_t color) {
  for (int y = y0; y < y0 + h; y++) {
    for (int x = 0; x < w; x++) line[x] = color;
    overlay(line, x0, y, w);
    tft.pushImage(x0, y, w, 1, line);
  }
}

// The play/pause button sits on the solid colour, so it can be redrawn alone.
static void drawControls(bool playing) {
  setPlaying(playing);
  drawPlain(PLAY_X - 18, CTRL_Y - 18, 36, 36, base565());
  shownPlaying = playing;
}

static void drawBar(const Media &m, bool force) {
  int fill = 0;
  if (m.duration > 0) fill = (int)(W * positionNow(m) / m.duration);
  if (!force && fill == shownBar) return;
  uint16_t track = tft.color565(70, 70, 70);
  if (force || shownBar < 0 || fill < shownBar) {
    tft.fillRect(0, H - BAR_H, W, BAR_H, track);
    tft.fillRect(0, H - BAR_H, fill, BAR_H, accent);
  } else {
    tft.fillRect(shownBar, H - BAR_H, fill - shownBar, BAR_H, accent);
  }
  shownBar = fill;
}

static void drawAll(const Media &m) {
  bool power = m.state != "unavailable";
  if (!active(m)) {
    // The card offers only play (and power) when idle.
    layoutScreen(NAME, power ? "Nothing playing" : "Unavailable", "",
                 m.state == "idle" ? PLAY_ONLY : NO_BUTTONS, power);
    setBase(60, 66, 80);
    drawPlain(0, 0, W, H, base565());
    shownBar = -1;
    return;
  }
  String title = m.title.length() ? m.title : (m.app.length() ? m.app : String("Playing"));
  String sub = m.artist.length() ? m.artist : (m.title.length() ? m.app : String(""));
  shownPlaying = m.state == "playing";
  layoutScreen(NAME, title.c_str(), sub.c_str(), shownPlaying ? ALL_PLAYING : ALL_PAUSED, power);
  if (!drawArtwork(m.picture)) drawFallback(m.app);
  drawBar(m, true);
}

static void message(const String &title, const String &body) {
  itemCount = 0;
  playItem = -1;
  addText(titleFont, title.c_str(), 12, 36, TFT_ORANGE);
  int y = 74, from = 0;
  while (from <= (int)body.length()) {
    int nl = body.indexOf('\n', from);
    if (nl < 0) nl = body.length();
    addText(bodyFont, body.substring(from, nl).c_str(), 12, y, WHITE);
    y += 25;
    from = nl + 1;
  }
  drawPlain(0, 0, W, H, TFT_BLACK);
  shownKey = "";
}

// ---------- touch ----------

static void calibrateTouch() {
  uint16_t cal[5];
  message("Touch setup", "Tap the arrow in each corner\nas it appears.");
  delay(1500);
  tft.fillScreen(TFT_BLACK);
  tft.calibrateTouch(cal, TFT_MAGENTA, TFT_BLACK, 15);
  prefs.putBytes("cal", cal, sizeof(cal));
  tft.setTouch(cal);
}

static void setupTouch() {
  prefs.begin("nowplaying", false);
  uint16_t cal[5];
  // Hold a finger on the screen while it starts to calibrate again.
  bool held = tft.getTouchRawZ() > 400;
  if (!held && prefs.getBytes("cal", cal, sizeof(cal)) == sizeof(cal)) tft.setTouch(cal);
  else calibrateTouch();
}

static void handleTouch() {
  uint16_t x, y;
  if (!tft.getTouch(&x, &y)) return;
  if (millis() - lastTouch < 400) return;
  lastTouch = millis();
  inactiveSince = millis();
  if (!backlight) {  // first tap only wakes the screen
    setBacklight(true);
    return;
  }
  if (!shownKey.length()) return;  // a message is showing, not the buttons
  if (x > 260 && y < 52) {  // power, like the card: off when on, on when off
    if (now.state == "unavailable") return;  // no button shown
    callService(poweredOn(now) ? "turn_off" : "turn_on");
    lastPoll = millis() - POLL_MS + 800;
    return;
  }
  if (now.state == "idle" && x >= 48 && x < 92 && y >= CTRL_TOP && y < H - 22) {
    callService("media_play");
    lastPoll = millis() - POLL_MS + 400;
    return;
  }
  if (!active(now)) return;
  if (y >= H - 22 && now.duration > 0) {  // tap the progress bar to jump there
    float to = now.duration * x / (float)W;
    callService("media_seek", ",\"seek_position\":" + String(to, 0));
    now.position = to;
    now.positionAt = time(nullptr);
    drawBar(now, true);
    lastPoll = millis() - POLL_MS + 800;
    return;
  }
  if (y < CTRL_TOP || y >= H - 22 || x > CTRL_RIGHT) return;
  const char *service = x < 48 ? "media_previous_track" : x < 92 ? "media_play_pause" : "media_next_track";
  if (x >= 48 && x < 92) drawControls(!shownPlaying);  // answer the tap right away
  callService(service);
  lastPoll = millis() - POLL_MS + 400;  // re-read the state shortly
}

// ---------- main ----------

static void connectWifi() {
  char pass[9];
  snprintf(pass, sizeof(pass), "%08u", (unsigned)(esp_random() % 100000000UL));
  static const char *ap = "CrowPanel-Setup";
  WiFiManager wm;
  wm.setConnectTimeout(30);
  wm.setConfigPortalTimeout(600);
  wm.setAPCallback([&pass](WiFiManager *) {
    message("Wi-Fi setup", String("1. On your phone, join this Wi-Fi:\n     ") + ap +
                               "\n     password: " + pass +
                               "\n2. Open http://192.168.4.1\n3. Pick your 2.4 GHz network");
  });
  message("Now playing", "Connecting to Wi-Fi...");
  if (!wm.autoConnect(ap, pass)) ESP.restart();
  Serial.printf("wifi ok, ip %s\n", WiFi.localIP().toString().c_str());
}

static void poll() {
  lastPoll = millis();
  Media m;
  if (WiFi.status() != WL_CONNECTED || !fetchState(m)) {
    failures++;
    if (failures == 3) {
      String why = lastCode == 401 ? String("Home Assistant refused the token.\nMake a new one and flash again.")
                   : lastCode > 0  ? "Home Assistant answered " + String(lastCode) + "."
                                   : String("Can't reach ") + HA_BASE + ".";
      setBacklight(true);
      message("No connection", why + "\nRetrying...");
    }
    if (failures >= 60) ESP.restart();
    if (WiFi.status() != WL_CONNECTED) WiFi.reconnect();
    return;
  }
  failures = 0;
  now = m;
  String key = screenKey(m);
  if (key != shownKey) {
    setBacklight(true);
    inactiveSince = millis();
    drawAll(m);
    shownKey = key;
    Serial.printf("showing %s, heap %u\n", key.c_str(), ESP.getFreeHeap());
  } else if (active(m)) {
    bool playing = m.state == "playing";
    if (playing != shownPlaying) drawControls(playing);
    drawBar(m, false);
  }
  if (active(m)) inactiveSince = millis();
  else if (millis() - inactiveSince > SCREEN_OFF_MS) setBacklight(false);
}

void setup() {
  Serial.begin(115200);
  Serial.println("\nCrowPanel now playing");
  for (int x = 0; x < W; x++) {
    float t = constrain((x - 120) / 170.0f, 0.0f, 1.0f);
    alphaLut[x] = (uint8_t)(255 * (1 - 0.75f * t));
  }
  tft.init();
  tft.setRotation(1);
  tft.setSwapBytes(true);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, TFT_BACKLIGHT_ON);
  setupTouch();
  WiFi.mode(WIFI_STA);
  connectWifi();
  setenv("TZ", "UTC0", 1);
  tzset();
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  message("Now playing", String("Reading ") + NAME + "...");
}

void loop() {
  handleTouch();
  if (millis() - lastPoll >= POLL_MS) poll();
  if (millis() - lastTick >= 1000) {
    lastTick = millis();
    if (active(now) && shownKey.length() && backlight) drawBar(now, false);
  }
  delay(15);
}
