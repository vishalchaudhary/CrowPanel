// Apple TV now playing on a CrowPanel 2.8", as a movie poster. Three designs
// (Theatrical, Marquee, Editorial); swipe left or right to change, and the
// panel remembers the choice. Tap to show the media card's controls for a few
// seconds. The panel reads the media player straight from Home Assistant's
// REST API and sends play/pause/skip/seek/power back to it. Hold a finger
// down (or tap the player's name) to pick which media player to show, or
// "Auto" to follow whichever one is playing.
//
// Setup needs no code changes: the web installer flashes it and hands over the
// Wi-Fi details (Improv serial), and the panel's own setup page at
// http://<panel address>/ stores the Home Assistant address, token and player
// in flash.
//
// The board has no PSRAM, so the artwork is decoded in small blocks and
// drawn straight to the screen instead of into a full frame buffer. The
// picture file itself is kept in the unused second app slot in flash (only the
// current one), so a swipe redraws without a download.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_random.h>
#include <pngle.h>
#include <time.h>

#include "esp32/rom/tjpgd.h"
#include "design.h"
#include "config.h"  // defaults; the setup page stores the real settings
#include "improv.h"
#include "picker.h"

// The Home Assistant connection, the default player and its names, kept in
// NVS ("nowplaying": ha_url, ha_token, entity, room_name, player_name). The
// setup page writes them; config.h (and a developer's secrets.h) gives the
// defaults.
struct Settings {
  String haBase, haToken, entity, room, player;
};
static Settings cfg;

// The setup page runs in its own task, so a slow Home Assistant call or an
// artwork download in loop() never leaves a browser waiting. The main loop is
// the only writer of cfg and chosen; the page reads them under this lock and
// hands a save over through pendingCfg for loop() to apply.
static SemaphoreHandle_t cfgLock;  // made at the start of setup()
struct Locked {
  Locked() { xSemaphoreTake(cfgLock, portMAX_DELAY); }
  ~Locked() { xSemaphoreGive(cfgLock); }
};
static bool configured() { return cfg.haBase.length() && cfg.haToken.length() && cfg.entity.length(); }

// The player picked on the panel, kept in NVS as "player": "" means cfg.entity,
// AUTO follows whichever player is playing. selectPlayer is the one place that
// changes it, so a later Home Assistant integration can set the player the
// same way.
static String chosen;
static String entity;  // the player shown now

static const uint32_t POLL_MS = 2000;
static const uint32_t SCREEN_OFF_MS = 2 * 60 * 1000;  // after the Apple TV turns off
static const size_t MAX_ART = 448 * 1024;  // the "art" partition in partitions.csv

TFT_eSPI tft;
Preferences prefs;

struct Media {
  String state, title, artist, app, picture, name;
  float duration = 0, position = 0;
  time_t positionAt = 0;
};

static Media now;
static String shownKey;
static bool shownPlaying = false;
static uint8_t baseR = 35, baseG = 40, baseB = 55;  // the idle screen's colour
static uint16_t line[W];

static uint8_t design = THEATRICAL;     // which poster design, kept in NVS
static bool controlsUp = false;         // the tap-for-controls screen is showing
static uint32_t controlsAt = 0;         // last touch on it; it hides after a while
static const uint32_t CONTROLS_MS = 5000;
static bool pickerUp = false;           // the player picker is showing
static uint32_t pickerAt = 0;           // last touch on it
static const uint32_t PICKER_MS = 30000;
static const uint32_t HOLD_MS = 700;    // a finger held this long opens the picker
static bool integrationOk = true;       // the CrowPanel integration serves the player list
static uint32_t integrationTried = 0;   // when it last refused; asked again after INTEGRATION_RETRY_MS
static const uint32_t INTEGRATION_RETRY_MS = 5 * 60 * 1000;
static bool templateOk = true;          // Home Assistant renders templates for this token
static uint32_t lastList = 0;           // when the player list was last read
static String shownClock;               // what the progress area last showed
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

static void setBase(uint32_t r, uint32_t g, uint32_t b) {
  baseR = r * 45 / 100;
  baseG = g * 45 / 100;
  baseB = b * 45 / 100;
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
  if (!http.begin(cfg.haBase + path)) return false;
  http.addHeader("Authorization", "Bearer " + cfg.haToken);
  return true;
}

static bool fetchState(Media &m) {
  HTTPClient http;
  if (!beginHa(http, String("/api/states/") + entity)) return false;
  lastCode = http.GET();
  if (lastCode != HTTP_CODE_OK) {
    Serial.printf("state fetch failed: %d\n", lastCode);
    http.end();
    return false;
  }
  JsonDocument filter;
  filter["state"] = true;
  for (const char *k : {"media_title", "media_artist", "app_name", "entity_picture", "friendly_name",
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
  m.name = clean(a["friendly_name"] | "");
  m.duration = a["media_duration"] | 0.0f;
  m.position = a["media_position"] | 0.0f;
  m.positionAt = parseIso(a["media_position_updated_at"] | "");
  return true;
}

static void callService(const char *service, const String &extra = "") {
  HTTPClient http;
  if (!beginHa(http, String("/api/services/media_player/") + service)) return;
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(String("{\"entity_id\":\"") + entity + "\"" + extra + "}");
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
  if (!active(m)) return "off:" + entity + ":" + m.state;
  return m.title + "|" + m.artist + "|" + m.app + "|" + artKey(m.picture);
}

static float positionNow(const Media &m) {
  float p = m.position;
  time_t t = time(nullptr);
  if (m.state == "playing" && m.positionAt && t > 1700000000) p += t - m.positionAt;
  if (m.duration > 0) p = constrain(p, 0.0f, m.duration);
  return max(p, 0.0f);
}

// ---------- which player ----------

static void poll();

static int stateRank(const std::string &s) {
  return s == "playing" ? 0 : s == "paused" || s == "buffering" ? 1 : s == "idle" || s == "on" ? 2
         : s == "unavailable" ? 4 : 3;
}

static void addPlayer(const char *id, const char *name, const char *state, const char *app, const char *area) {
  if (players.size() >= 40 || strncmp(id, "media_player.", 13)) return;
  Player p;
  p.id = id;
  p.name = clean(*name ? name : id).c_str();
  p.state = state;
  p.app = clean(app).c_str();
  p.area = clean(area).c_str();
  players.push_back(p);
}

// One player per line: entity_id|name|state|app|area.
static void parsePlayers(const String &text) {
  players.clear();
  int from = 0;
  while (from < (int)text.length()) {
    int nl = text.indexOf('\n', from);
    if (nl < 0) nl = text.length();
    String f[5];
    int at = from;
    for (int i = 0; i < 5; i++) {
      int bar = i < 4 ? text.indexOf('|', at) : -1;
      if (bar < 0 || bar > nl) bar = nl;
      f[i] = text.substring(at, bar);
      at = min(bar + 1, nl);
    }
    f[0].trim();
    addPlayer(f[0].c_str(), f[1].c_str(), f[2].c_str(), f[3].c_str(), f[4].c_str());
    from = nl + 1;
  }
}

// Fastest: the CrowPanel integration lists the players for a paired panel's
// own (non-admin) token, in the same format as the template below.
static bool listByIntegration() {
  HTTPClient http;
  if (!beginHa(http, "/api/crowpanel/players")) return false;
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("player list: %d\n", code);
    // Missing (no integration, or Home Assistant still starting): use the slower
    // ways for now and ask again in a few minutes.
    if (code == 404 || code == 401 || code == 403) {
      integrationOk = false;
      integrationTried = millis();
    }
    http.end();
    return false;
  }
  String text = http.getString();
  http.end();
  parsePlayers(text);
  return true;
}

// Fast way without the integration: Home Assistant renders a short list (needs an admin's token).
static bool listByTemplate() {
  HTTPClient http;
  if (!beginHa(http, "/api/template")) return false;
  http.addHeader("Content-Type", "application/json");
  JsonDocument req;
  req["template"] =
      "{% for s in states.media_player %}{{ s.entity_id }}|{{ s.name|replace('|','/') }}|{{ s.state }}|"
      "{{ (s.attributes.app_name or '')|replace('|','/') }}|{{ (area_name(s.entity_id) or '')|replace('|','/') }}\n"
      "{% endfor %}";
  String body;
  serializeJson(req, body);
  int code = http.POST(body);
  if (code != HTTP_CODE_OK) {
    Serial.printf("template: %d\n", code);
    if (code == 401 || code == 403) templateOk = false;
    http.end();
    return false;
  }
  String text = http.getString();
  http.end();
  parsePlayers(text);
  return true;
}

// Any token: read every entity's state, one at a time, keeping media players.
static bool listByStates() {
  HTTPClient http;
  if (!beginHa(http, "/api/states")) return false;
  http.setTimeout(15000);
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    return false;
  }
  JsonDocument filter;
  filter["entity_id"] = true;
  filter["state"] = true;
  filter["attributes"]["friendly_name"] = true;
  filter["attributes"]["app_name"] = true;
  Stream &in = http.getStream();
  players.clear();
  bool ok = in.find("[");
  while (ok) {
    JsonDocument d;
    if (deserializeJson(d, in, DeserializationOption::Filter(filter))) break;
    addPlayer(d["entity_id"] | "", d["attributes"]["friendly_name"] | "", d["state"] | "",
              d["attributes"]["app_name"] | "", "");
    ok = in.findUntil(",", "]");
  }
  http.end();
  return true;
}

static bool listPlayers() {
  uint32_t started = millis();
  if (!integrationOk && millis() - integrationTried > INTEGRATION_RETRY_MS) integrationOk = true;
  bool ok = (integrationOk && listByIntegration()) || (templateOk && listByTemplate()) || listByStates();
  lastList = millis();
  std::stable_sort(players.begin(), players.end(), [](const Player &a, const Player &b) {
    return stateRank(a.state) < stateRank(b.state);
  });
  Serial.printf("players: %d in %lu ms (%s)\n", (int)players.size(), millis() - started,
                integrationOk ? "integration" : templateOk ? "template" : "states");
  return ok;
}

// The names on screen: the setup page's for the default player, otherwise Home
// Assistant's name and area.
static void setNames(const String &friendly) {
  if (entity == cfg.entity) {
    playerName = cfg.player.c_str();
    roomName = cfg.room.c_str();
    return;
  }
  playerName = friendly.length() ? friendly.c_str() : entity.c_str();
  roomName = playerName;
  for (const Player &p : players)
    if (p.id == entity.c_str()) {
      if (!friendly.length()) playerName = p.name;
      if (!p.area.empty()) roomName = p.area;
    }
}

static void showEntity(const String &id) {
  if (id == entity) return;
  entity = id;
  setNames("");
  shownKey = "";  // redraw for the new player
  Serial.printf("player %s\n", entity.c_str());
}

// Picks what the panel shows: "" (the default player), AUTO, or an entity ID.
static void selectPlayer(const String &choice) {
  {
    Locked l;
    chosen = choice == cfg.entity ? String("") : choice;
  }
  prefs.putString("player", chosen);
  if (chosen == AUTO) showEntity(autoPick(entity.c_str()).c_str());
  else showEntity(chosen.length() ? chosen : cfg.entity);
}

// Auto: look again for a player that's playing. Every poll while this one
// isn't playing, every 10 s while it is.
static void followPlaying() {
  if (chosen != AUTO) return;
  uint32_t every = !integrationOk && !templateOk ? 15000 : (now.state == "playing" ? 10000 : 0);
  if (lastList && millis() - lastList < every) return;
  if (listPlayers()) showEntity(autoPick(entity.c_str()).c_str());
}

// ---------- artwork ----------

// The picture file lives in flash, in the "art" partition (partitions.csv),
// apart from the two app slots that updates use. There is only ever one:
// each download overwrites the last. Its length is kept in RAM alone, so a
// half-written picture is never read.
static const size_t SECTOR = 4096;
static const uint8_t *art = nullptr;  // the picture, mapped from flash
static size_t artLen = 0;
static spi_flash_mmap_handle_t artMap;

static void freeArt() {
  if (art) spi_flash_munmap(artMap);
  art = nullptr;
  artLen = 0;
}

// The cover picture lives in its own flash partition ("art" in partitions.csv),
// not in RAM: the panel has no PSRAM and big posters didn't fit.
static const esp_partition_t *artSlot() {
  return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "art");
}

// Copies the response body to flash. The caller has freed the old picture.
static bool saveArt(WiFiClient *in, const esp_partition_t *slot, size_t len) {
  static uint8_t buf[SECTOR];
  if (esp_partition_erase_range(slot, 0, (len + SECTOR - 1) / SECTOR * SECTOR) != ESP_OK) {
    Serial.println("artwork: flash erase failed");
    return false;
  }
  size_t got = 0, held = 0;
  uint32_t last = millis();
  while (got < len && millis() - last < 10000) {
    int n = in->read(buf + held, min(SECTOR - held, len - got));
    if (n <= 0) {
      delay(2);
      continue;
    }
    last = millis();
    got += n;
    held += n;
    if (held < SECTOR && got < len) continue;
    if (esp_partition_write(slot, got - held, buf, held) != ESP_OK) {
      Serial.println("artwork: flash write failed");
      return false;
    }
    held = 0;
  }
  if (got < len) Serial.printf("artwork: stopped at %u of %u bytes\n", got, len);
  return got == len;
}

static bool downloadArt(const String &path) {
  const esp_partition_t *slot = artSlot();
  if (!slot) {
    Serial.println("artwork: no free app slot");
    return false;
  }
  uint32_t started = millis();
  HTTPClient http;
  if (!beginHa(http, path)) return false;
  int code = http.GET();
  int len = http.getSize();
  if (code != HTTP_CODE_OK || len <= 0 || (size_t)len > min(MAX_ART, (size_t)slot->size)) {
    Serial.printf("artwork: code %d, %d bytes\n", code, len);
    http.end();
    return false;
  }
  bool ok = saveArt(http.getStreamPtr(), slot, len);
  http.end();
  if (!ok) return false;
  const void *map;
  if (esp_partition_mmap(slot, 0, len, SPI_FLASH_MMAP_DATA, &map, &artMap) != ESP_OK) {
    Serial.println("artwork: can't map the flash");
    return false;
  }
  art = (const uint8_t *)map;
  artLen = len;
  Serial.printf("artwork: downloaded %d bytes in %lu ms\n", len, millis() - started);
  return true;
}

static String artShown;  // artKey of the picture held in flash
static bool haveArt = false;
static bool artRetry = false;  // the download failed once; try again at the next poll
static int artW = 0, artH = 0;
static Cover cover;  // source -> art area, for the decode in progress

// JPEG (ESP32 ROM TJpgDec) ---------------------------------------------
struct JpgIn {
  size_t pos;
};

static UINT jpgRead(JDEC *jd, BYTE *buf, UINT n) {
  JpgIn *in = (JpgIn *)jd->device;
  n = min((size_t)n, artLen - in->pos);
  if (buf) memcpy(buf, art + in->pos, n);
  in->pos += n;
  return n;
}

static UINT jpgGrid(JDEC *, void *bitmap, JRECT *r) {
  const uint8_t *p = (const uint8_t *)bitmap;
  for (int y = r->top; y <= r->bottom; y++)
    for (int x = r->left; x <= r->right; x++, p += 3) gridAdd(x, y, p);
  return 1;
}

// One decoded block, placed in the art area, faded, with the bars and text.
static UINT jpgDraw(JDEC *, void *bitmap, JRECT *r) {
  const uint8_t *p = (const uint8_t *)bitmap;
  int bw = r->right - r->left + 1;
  int x0, x1, y0, y1;
  cover.range(r->left, r->right, cover.ox, look.aw, x0, x1);
  cover.range(r->top, r->bottom, cover.oy, look.ah, y0, y1);
  if (x0 >= x1 || y0 >= y1) return 1;
  for (int y = y0; y < y1; y++) {
    int sy = constrain(cover.srcY(y), (int)r->top, (int)r->bottom) - r->top;
    int py = look.ay + y;
    for (int x = x0; x < x1; x++) {
      int sx = constrain(cover.srcX(x), (int)r->left, (int)r->right) - r->left;
      int px = look.ax + x;
      uint16_t c = artPixel(px, py, p + (sy * bw + sx) * 3);
      barAt(px, py, c);
      line[x - x0] = c;
    }
    overlay(line, look.ax + x0, py, x1 - x0);
    tft.pushImage(look.ax + x0, py, x1 - x0, 1, line);
  }
  return 1;
}

static bool isJpeg() { return artLen > 4 && art[0] == 0xFF && art[1] == 0xD8; }
static bool isPng() { return artLen > 8 && art[0] == 0x89 && art[1] == 'P'; }

// PNG (pngle) --------------------------------------------------------------
static void pngGrid(pngle_t *png, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t c[4]) {
  if (x == 0 && y == 0) {
    artW = pngle_get_width(png);
    artH = pngle_get_height(png);
    gridBegin(artW, artH);
  }
  if ((x | y) & 1) return;  // every other pixel is plenty for averages
  gridAdd(x, y, c);
}

static void pngDraw(pngle_t *png, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t c[4]) {
  int x0, x1, y0, y1;
  cover.range(x, x + w - 1, cover.ox, look.aw, x0, x1);
  cover.range(y, y + h - 1, cover.oy, look.ah, y0, y1);
  for (int dy = y0; dy < y1; dy++) {
    int py = look.ay + dy;
    for (int dx = x0; dx < x1; dx++) {
      uint16_t col = artPixel(look.ax + dx, py, c);
      barAt(look.ax + dx, py, col);
      line[dx - x0] = col;
    }
    overlay(line, look.ax + x0, py, x1 - x0);
    tft.pushImage(look.ax + x0, py, x1 - x0, 1, line);
  }
}

static bool feedPng(pngle_draw_callback_t cb) {
  pngle_t *png = pngle_new();
  if (!png) return false;
  pngle_set_draw_callback(png, cb);
  size_t pos = 0;
  bool ok = true;
  while (pos < artLen) {
    int used = pngle_feed(png, art + pos, artLen - pos);
    if (used < 0) {
      Serial.printf("PNG error: %s\n", pngle_error(png));
      ok = false;
    }
    if (used <= 0) break;
    pos += used;
  }
  pngle_destroy(png);
  return ok;
}

// Reads the picture once at a small size for the colour grid and its shape.
static bool analyzeArt() {
  static uint8_t work[3100];
  gridBegin(1, 1);  // clear the sums, in case the picture fails early
  if (isJpeg()) {
    JDEC jd;
    JpgIn in = {0};
    if (jd_prepare(&jd, jpgRead, work, sizeof(work), &in) != JDR_OK) return false;
    artW = jd.width;
    artH = jd.height;
    int scale = 0;  // the smallest decode still bigger than the grid
    while (scale < 3 && (jd.width >> (scale + 1)) >= GW * 2 && (jd.height >> (scale + 1)) >= GH * 2) scale++;
    gridBegin(jd.width >> scale, jd.height >> scale);
    if (jd_decomp(&jd, jpgGrid, scale) != JDR_OK) return false;
    return gridFinish();
  }
  if (isPng()) return feedPng(pngGrid) && gridFinish();
  Serial.println("artwork: not a JPEG or PNG");
  return false;
}

// Draws the picture into the design's art area.
static bool drawArt() {
  static uint8_t work[3100];
  if (isJpeg()) {
    JDEC jd;
    JpgIn in = {0};
    if (jd_prepare(&jd, jpgRead, work, sizeof(work), &in) != JDR_OK) return false;
    int scale = 0;  // the smallest decode that still covers the art area
    while (scale < 3 && (jd.width >> (scale + 1)) >= look.aw && (jd.height >> (scale + 1)) >= look.ah) scale++;
    cover.set(jd.width >> scale, jd.height >> scale, look.aw, look.ah, look.focus);
    tft.startWrite();
    JRESULT res = jd_decomp(&jd, jpgDraw, scale);
    tft.endWrite();
    return res == JDR_OK;
  }
  cover.set(artW, artH, look.aw, look.ah, look.focus);
  tft.startWrite();
  bool ok = feedPng(pngDraw);
  tft.endWrite();
  return ok;
}

// Makes sure the picture for m is in flash and analysed.
static void loadArt(const Media &m) {
  String key = artKey(m.picture);
  if (key == artShown && (haveArt || !m.picture.length())) return;
  freeArt();
  haveArt = false;
  bool firstTry = key != artShown;
  artShown = key;
  artRetry = false;
  if (m.picture.length()) {
    if (downloadArt(m.picture)) {
      uint32_t started = millis();
      haveArt = analyzeArt();
      Serial.printf("artwork: analysed in %lu ms\n", millis() - started);
    } else {
      artRetry = firstTry;
    }
  }
  if (!haveArt) {
    freeArt();
    artW = artH = 0;
    uint32_t r = 70, g = 80, b = 110;  // a colour that suits the app
    if (m.app == "YouTube") r = 200, g = 30, b = 30;
    else if (m.app == "Netflix") r = 190, g = 15, b = 25;
    else if (m.app == "Music") r = 220, g = 50, b = 90;
    else if (m.app == "Prime Video") r = 30, g = 120, b = 200;
    else if (m.app == "Plex") r = 229, g = 160, b = 13;
    gridFallback(r, g, b);
  }
  Serial.printf("artwork %s: %dx%d, heap %u\n", haveArt ? "ok" : "none", artW, artH, ESP.getFreeHeap());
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

static View viewOf(const Media &m) {
  View v;
  v.title = (m.title.length() ? m.title : (m.app.length() ? m.app : String("Playing"))).c_str();
  v.artist = m.artist.c_str();
  v.app = m.app.c_str();
  v.position = positionNow(m);
  v.duration = m.duration;
  v.playing = m.state == "playing";
  v.power = m.state != "unavailable";
  return v;
}

// Paints an area from the design's background, with the bars and text on it.
static void paintArea(int x0, int y0, int w, int h) {
  x0 = constrain(x0, 0, W);
  y0 = constrain(y0, 0, H);
  w = min(w, W - x0);
  h = min(h, H - y0);
  if (w <= 0 || h <= 0) return;
  tft.startWrite();
  for (int y = y0; y < y0 + h; y++) {
    for (int x = 0; x < w; x++) {
      uint16_t c = bgPixel(x0 + x, y);
      barAt(x0 + x, y, c);
      line[x] = c;
    }
    overlay(line, x0, y, w);
    tft.pushImage(x0, y, w, 1, line);
  }
  tft.endWrite();
}

static String clockText(const Media &m) {
  return m.duration > 0 ? String((int)positionNow(m)) : String("");
}

// The whole poster, or the controls if they're up.
static void drawPoster(const Media &m) {
  View v = viewOf(m);
  if (controlsUp) {
    setupControlsLook();
    layoutControls(v, design);
    paintArea(0, 0, W, H);
  } else {
    setupLook(design, haveArt, artW, artH);
    layoutDesign(design, v, haveArt, artW, artH);
    paintArea(0, 0, W, H);
    if (haveArt) {
      uint32_t started = millis();
      bool ok = drawArt();
      Serial.printf("artwork: %s in %lu ms\n", ok ? "drawn" : "decode failed", millis() - started);
    }
  }
  shownPlaying = v.playing;
  shownClock = clockText(m);
}

// Once a second: the progress line and clock, without decoding the picture.
static void drawProgress(const Media &m) {
  String c = clockText(m);
  if (c == shownClock) return;
  shownClock = c;
  View v = viewOf(m);
  if (controlsUp) layoutControls(v, design);
  else layoutDesign(design, v, haveArt, artW, artH);
  paintArea(progressArea.x, progressArea.y, progressArea.w, progressArea.h);
}

// Play/pause changed: only the controls screen shows it.
static void drawPlayState(const Media &m) {
  shownPlaying = m.state == "playing";
  if (!controlsUp) return;
  layoutControls(viewOf(m), design);
  paintArea(C_PLAY - 34, C_Y - 34, 68, 68);
}

static void drawAll(const Media &m) {
  bool power = m.state != "unavailable";
  if (!active(m)) {
    controlsUp = false;
    // The card offers only play (and power) when idle.
    layoutScreen(playerName, power ? "Nothing playing" : "Unavailable", "",
                 m.state == "idle" ? PLAY_ONLY : NO_BUTTONS, power);
    setBase(60, 66, 80);
    drawPlain(0, 0, W, H, tft.color565(baseR, baseG, baseB));
    return;
  }
  loadArt(m);
  drawPoster(m);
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
  uint16_t cal[5];
  // Hold a finger on the screen while it starts to calibrate again.
  bool held = tft.getTouchRawZ() > 400;
  if (!held && prefs.getBytes("cal", cal, sizeof(cal)) == sizeof(cal)) tft.setTouch(cal);
  else calibrateTouch();
}

static void soon(uint32_t ms) { lastPoll = millis() - POLL_MS + ms; }

static void setDesign(int d) {
  design = (uint8_t)((d + DESIGNS) % DESIGNS);
  prefs.putUChar("design", design);
  controlsUp = false;
  drawPoster(now);
  Serial.printf("design %d\n", design);
}

// ---------- player picker ----------

static void drawPicker() {
  setupControlsLook();
  layoutPicker(chosen.c_str(), entity.c_str());
  paintArea(0, 0, W, H);
}

static void openPicker() {
  controlsUp = false;
  pickerUp = true;
  pickerAt = millis();
  setBacklight(true);
  if (!integrationOk && !templateOk) message("Players", "Looking for media players...");
  if (!listPlayers() && players.empty()) {
    message("Players", "Couldn't list Home Assistant's\nmedia players.");
    delay(2000);
    pickerUp = false;
    poll();
    return;
  }
  pickerPage = 0;  // start on the page with the current choice
  for (size_t i = 0; i < players.size(); i++)
    if (chosen != AUTO && players[i].id == entity.c_str()) pickerPage = (i + 1) / PK_ROWS;
  drawPicker();
}

static void closePicker() {
  pickerUp = false;
  shownKey = "";
  poll();  // draws the player now chosen
}

static void turnPage(int by) {
  int p = constrain(pickerPage + by, 0, pickerPages() - 1);
  if (p == pickerPage) return;
  pickerPage = p;
  drawPicker();
}

static void tapPicker(int x, int y) {
  pickerAt = millis();
  if (y < PK_TOP && x > 230) return closePicker();
  int r = pickerRowAt(x, y);
  if (r == 0) selectPlayer(AUTO);
  else if (r > 0) selectPlayer(players[r - 1].id.c_str());
  else if (y >= PK_TOP + PK_ROWS * PK_ROW) return turnPage(x < W / 2 ? -1 : 1);
  else return;
  closePicker();
}

// A tap on the idle or off screen: the player's name, power, or play when idle.
static void tapIdle(int x, int y) {
  if (x < 240 && y < 48) {
    openPicker();
  } else if (x > 260 && y < 52) {  // power, like the card: off when on, on when off
    if (now.state == "unavailable") return;  // no button shown
    callService(poweredOn(now) ? "turn_off" : "turn_on");
    soon(800);
  } else if (now.state == "idle" && x >= 48 && x < 92 && y >= CTRL_TOP && y < H - 22) {
    callService("media_play");
    soon(400);
  }
}

// A tap on the controls screen.
static void tapControls(int x, int y) {
  controlsAt = millis();
  if (x < 240 && y < 48) {  // the player's name
    openPicker();
  } else if (x > 260 && y < 56) {
    if (now.state == "unavailable") return;
    callService(poweredOn(now) ? "turn_off" : "turn_on");
    soon(800);
  } else if (abs(y - C_Y) < 44 && abs(x - C_PLAY) < 38) {
    now.state = shownPlaying ? "paused" : "playing";  // answer the tap right away
    drawPlayState(now);
    callService("media_play_pause");
    soon(400);
  } else if (abs(y - C_Y) < 44 && abs(x - C_PREV) < 38) {
    callService("media_previous_track");
    soon(400);
  } else if (abs(y - C_Y) < 44 && abs(x - C_NEXT) < 38) {
    callService("media_next_track");
    soon(400);
  } else if (y > C_BAR - 18 && y < C_BAR + 22 && now.duration > 0) {  // jump to a point
    float f = constrain((x - C_BAR_X0) / (float)(C_BAR_X1 - C_BAR_X0), 0.0f, 1.0f);
    float to = now.duration * f;
    callService("media_seek", ",\"seek_position\":" + String(to, 0));
    now.position = to;
    now.positionAt = time(nullptr);
    drawProgress(now);
    soon(800);
  } else {  // anywhere else: back to the poster
    controlsUp = false;
    drawPoster(now);
  }
}

// Touch: a finger down, moved, and lifted. A short firm drag sideways is a
// swipe; anything else is a tap where the finger came down. Resistive touch
// is noisy, so the finger counts as lifted only after a few empty readings.
static bool fingerDown = false, held = false;
static int16_t downX, downY, lastX, lastY;
static uint32_t downAt = 0;
static uint8_t emptyReads = 0;

static void onRelease() {
  lastTouch = millis();
  inactiveSince = millis();
  if (!backlight) {  // first touch only wakes the screen
    setBacklight(true);
    return;
  }
  if (held) {  // the hold already opened the picker
    held = false;
    return;
  }
  int dx = lastX - downX, dy = lastY - downY;
  if (pickerUp) {
    if (abs(dy) >= 40 && abs(dy) > abs(dx)) turnPage(dy < 0 ? 1 : -1);  // swipe up: next page
    else tapPicker(downX, downY);
    return;
  }
  if (!shownKey.length()) return;  // a message is showing
  if (!active(now)) {
    tapIdle(downX, downY);
    return;
  }
  if (abs(dx) >= 50 && abs(dx) > abs(dy) * 3 / 2) {  // swipe left: next design
    setDesign(design + (dx < 0 ? 1 : -1));
    return;
  }
  if (controlsUp) tapControls(downX, downY);
  else {
    controlsUp = true;
    controlsAt = millis();
    drawPoster(now);
  }
}

static void handleTouch() {
  uint16_t x, y;
  if (tft.getTouch(&x, &y)) {
    if (!fingerDown) {
      fingerDown = true;
      held = false;
      downAt = millis();
      downX = lastX = x;
      downY = lastY = y;
    } else {
      lastX = x;
      lastY = y;
    }
    emptyReads = 0;
    // Held still: open the player picker without waiting for the lift.
    if (!held && !pickerUp && backlight && shownKey.length() && millis() - downAt > HOLD_MS &&
        abs(lastX - downX) < 20 && abs(lastY - downY) < 20) {
      held = true;
      openPicker();
    }
    return;
  }
  if (!fingerDown || ++emptyReads < 3) return;
  fingerDown = false;
  onRelease();
}

// ---------- settings and the setup page ----------

static String stored(const char *key, const char *fallback) {
  return prefs.isKey(key) ? prefs.getString(key) : String(fallback);
}

static void loadSettings() {
  cfg.haBase = stored("ha_url", HA_BASE);
  cfg.haToken = stored("ha_token", HA_TOKEN);
  cfg.entity = stored("entity", HA_ENTITY);
  cfg.room = stored("room_name", ROOM_NAME);
  cfg.player = stored("player_name", PLAYER_NAME);
}

static void saveSettings() {
  prefs.putString("ha_url", cfg.haBase);
  prefs.putString("ha_token", cfg.haToken);
  prefs.putString("entity", cfg.entity);
  prefs.putString("room_name", cfg.room);
  prefs.putString("player_name", cfg.player);
}

static String panelAddress() { return "http://" + WiFi.localIP().toString() + "/"; }

static WebServer server(80);
static bool setupShown = false;  // the "open this address" screen is up

static String esc(const String &in) {
  String out;
  for (char c : in) {
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else if (c == '\'') out += "&#39;";
    else out += c;
  }
  return out;
}

static String setupPage(const String &note, bool bad, const Settings &cfg, const String &chosen, bool isPaired) {
  String h;
  h.reserve(4096);
  h += F("<!doctype html><html lang=en><head><meta charset=utf-8>"
         "<meta name=viewport content='width=device-width,initial-scale=1'><title>CrowPanel setup</title><style>"
         "body{margin:0;font:16px/1.5 system-ui,sans-serif;background:#141b30;color:#e8ebf2}"
         "main{max-width:32rem;margin:0 auto;padding:2rem 1.25rem}h1{margin:0;font-size:1.6rem}"
         ".sub{margin:.2rem 0 1.5rem;color:#9aa3b8}label{display:block;margin:1rem 0 .3rem;font-weight:600}"
         "input{box-sizing:border-box;width:100%;padding:.6rem .7rem;border:1px solid #3a4560;border-radius:.4rem;"
         "background:#0d1222;color:inherit;font:inherit}small{display:block;margin-top:.3rem;color:#9aa3b8}"
         "button{margin-top:1.5rem;padding:.7rem 1.4rem;border:0;border-radius:.4rem;background:#ffb86b;color:#141b30;"
         "font:inherit;font-weight:700;cursor:pointer}.note{padding:.7rem .9rem;border-radius:.4rem;background:#1f3a2a}"
         ".bad{background:#4a1f26}fieldset{margin:1.5rem 0 0;padding:0 1rem 1rem;border:1px solid #3a4560;border-radius:.4rem}"
         "legend{padding:0 .4rem;color:#9aa3b8}a{color:#ffb86b}summary{cursor:pointer;color:#9aa3b8;margin-top:1.5rem}"
         "dl{display:grid;grid-template-columns:auto 1fr;gap:.3rem 1rem}dt{color:#9aa3b8}dd{margin:0;word-break:break-all}"
         "</style></head><body><main>"
         "<h1>CrowPanel</h1><p class=sub>Now Playing &middot; firmware " FW_VERSION "</p>");
  if (note.length()) h += String("<p class='note") + (bad ? " bad" : "") + "'>" + note + "</p>";
  String showing = chosen == AUTO ? String("Whichever player is playing") : chosen.length() ? chosen : cfg.entity;
  if (isPaired) {
    h += F("<p>This panel is managed by Home Assistant. Change its player, design and names on the "
           "<b>CrowPanel</b> page in Home Assistant's sidebar.</p><dl><dt>Home Assistant</dt><dd>");
    h += esc(cfg.haBase);
    h += F("</dd><dt>Showing</dt><dd>");
    h += esc(showing);
    h += F("</dd></dl><p><small>To connect it to another Home Assistant, remove it from this one first "
           "(Settings &gt; Devices &amp; services &gt; CrowPanel).</small></p></main></body></html>");
    return h;
  }
  h += F("<p>To set this panel up, add the <b>CrowPanel</b> integration to Home Assistant (from HACS). Home "
         "Assistant finds the panel on your network and asks for a code that appears on its screen. You then "
         "pick the player, design and names in Home Assistant.</p>");
  if (cfg.haBase.length()) {
    h += F("<dl><dt>Home Assistant</dt><dd>");
    h += esc(cfg.haBase);
    h += F("</dd><dt>Showing</dt><dd>");
    h += esc(showing);
    h += F("</dd></dl>");
  }
  h += note.length() ? F("<details open>") : F("<details>");
  h += F("<summary>Advanced: connect with an access token instead</summary>"
         "<form method=post action=/save>"
         "<label for=ha_url>Home Assistant address</label>"
         "<input id=ha_url name=ha_url required placeholder='http://homeassistant.local:8123' value='");
  h += esc(cfg.haBase);
  h += F("'><small>As the panel sees it on your network, without a trailing slash.</small>"
         "<label for=entity>Media player</label>"
         "<input id=entity name=entity required placeholder='media_player.living_room' value='");
  h += esc(chosen == AUTO ? String(AUTO) : chosen.length() ? chosen : cfg.entity);
  h += F("'><small>The entity ID, from Settings &gt; Entities in Home Assistant, or <b>auto</b> to follow "
         "whichever player is playing. You can also hold a finger on the panel to pick one.</small>"
         "<label for=room>Room name</label><input id=room name=room value='");
  h += esc(cfg.room);
  h += F("'><label for=player>Player name</label><input id=player name=player value='");
  h += esc(cfg.player);
  h += F("'><small>Printed on screen when nothing is playing.</small>"
         "<fieldset><legend>Access token</legend><label for=ha_token>Long-lived access token</label>"
         "<input id=ha_token name=ha_token type=password autocomplete=off placeholder='");
  h += cfg.haToken.length() ? F("Saved. Leave blank to keep it.") : F("Paste the token here");
  h += F("'><small>In Home Assistant open your profile &gt; Security &gt; Long-lived access tokens &gt; "
         "Create token. The panel never shows it again, and changing the address above clears it.</small>"
         "</fieldset><button>Save</button></form></details>"
         "<p><small><a href='https://crowpanel.getmanythings.com/projects/now-playing/'>Help and source</a></small></p>"
         "</main></body></html>");
  return h;
}

static Settings pendingCfg;   // a save from the setup page or Home Assistant, for loop() to apply
static String pendingPlayer;  // the picker choice to apply; "-" leaves it as it is
static int pendingDesign = -1;
static bool savePending = false;

// Pairing with the CrowPanel integration. While a code is on screen, Home
// Assistant sends it back to get the key that every later API call carries.
static String apiKey;          // NVS "api_key"; empty until paired
static bool keyKept = false;   // the key is saved: Home Assistant finished setup with it
static String pairCode;        // the code on screen
static uint32_t pairUntil = 0;
static uint8_t pairMisses = 0;
static bool pairStarted = false, pairEnded = false;  // page task -> loop()
static bool isPaired() {
  Locked l;
  return keyKept;
}

static void handleRoot() {
  Settings now;
  String choice;
  {
    Locked l;
    now = savePending ? pendingCfg : cfg;
    choice = savePending && pendingPlayer != "-" ? pendingPlayer : chosen;
  }
  server.send(200, "text/html", setupPage("", false, now, choice, isPaired()));
}

static void handleSave() {
  if (isPaired()) {
    server.send(403, "text/html", setupPage("Home Assistant manages this panel.", true, cfg, chosen, true));
    return;
  }
  String url = server.arg("ha_url"), token = server.arg("ha_token"), player = server.arg("entity");
  url.trim();
  token.trim();
  player.trim();
  player.toLowerCase();
  while (url.endsWith("/")) url.remove(url.length() - 1);
  Settings next;
  String choice;
  {
    Locked l;
    next = savePending ? pendingCfg : cfg;
    choice = savePending && pendingPlayer != "-" ? pendingPlayer : chosen;
  }
  String why;
  if (!url.startsWith("http://") && !url.startsWith("https://"))
    why = "The address must start with http:// or https://.";
  else if (player != AUTO && (!player.startsWith("media_player.") || player.indexOf(' ') >= 0))
    why = "The media player looks like media_player.living_room, or auto.";
  if (why.length()) {
    server.send(400, "text/html", setupPage(why, true, next, choice, false));
    return;
  }
  // A new address drops the old token, so nobody on the network can point the
  // panel at another server and have it send your token there.
  bool moved = url != next.haBase;
  if (token.length()) next.haToken = token;
  else if (moved) next.haToken = "";
  next.haBase = url;
  if (player != AUTO) next.entity = player;  // auto keeps the default player as it was
  String room = server.arg("room"), name = server.arg("player");
  room.trim();
  name.trim();
  if (room.length()) next.room = room;
  if (name.length()) next.player = name;
  {
    Locked l;
    pendingCfg = next;
    pendingPlayer = player;
    savePending = true;
  }
  String note = next.haToken.length() ? "Saved. The panel is connecting to Home Assistant now."
                                      : "Saved. Now paste an access token to finish.";
  server.send(200, "text/html", setupPage(note, next.haToken.isEmpty(), next, player, false));
}

// Called from loop(): applies a save from the setup page.
static void applySave() {
  String player;
  int d;
  {
    Locked l;
    if (!savePending) return;
    cfg = pendingCfg;
    player = pendingPlayer;
    d = pendingDesign;
    pendingDesign = -1;
    savePending = false;
  }
  saveSettings();
  if (player != "-") selectPlayer(player);  // the same path as the picker on the panel
  setNames("");
  if (d >= 0 && d != design) {
    design = d;
    prefs.putUChar("design", design);
  }
  failures = 0;
  setupShown = false;
  shownKey = "";
  soon(0);
  Serial.println("settings saved");
}


// ---------- the API the CrowPanel integration uses ----------

static String deviceId() {
  String mac = WiFi.macAddress();
  mac.replace(":", "");
  mac.toLowerCase();
  return mac;
}

static void sendJson(int code, const JsonDocument &doc) {
  String out;
  serializeJson(doc, out);
  server.send(code, "application/json", out);
}

static void sendError(int code, const char *error) {
  JsonDocument doc;
  doc["error"] = error;
  sendJson(code, doc);
}

static bool authorized() {
  String given = server.header("Authorization");
  Locked l;
  if (!apiKey.length() || given.length() != apiKey.length() + 7 || !given.startsWith("Bearer ")) return false;
  uint8_t diff = 0;  // compare every byte, so timing says nothing about the key
  for (size_t i = 0; i < apiKey.length(); i++) diff |= given[i + 7] ^ apiKey[i];
  return diff == 0;
}

static bool readBody(JsonDocument &doc) {
  if (deserializeJson(doc, server.arg("plain")) || !doc.is<JsonObject>()) {
    sendError(400, "bad_json");
    return false;
  }
  return true;
}

static void handleInfo() {
  JsonDocument doc;
  doc["id"] = deviceId();
  doc["model"] = "CrowPanel 2.8\"";
  doc["project"] = PROJECT;
  doc["version"] = FW_VERSION;
  doc["paired"] = isPaired();
  doc["ota"] = true;  // takes firmware from Home Assistant at POST /api/ota
  sendJson(200, doc);
}

static void handlePairStart() {
  {
    Locked l;
    // A key Home Assistant never finished setting up with (the person closed
    // the dialog) doesn't lock the panel: pairing can start again.
    if (keyKept) return sendError(409, "already_paired");
    char code[7];
    snprintf(code, sizeof(code), "%06u", (unsigned)(esp_random() % 1000000UL));
    pairCode = code;
    pairUntil = millis() + 120000;
    pairMisses = 0;
    pairStarted = true;
  }
  JsonDocument doc;
  doc["expires_in"] = 120;
  sendJson(200, doc);
}

static void handlePairFinish() {
  JsonDocument body;
  if (!readBody(body)) return;
  String code = body["code"] | "";
  code.replace(" ", "");
  String key;
  {
    Locked l;
    if (keyKept) return sendError(409, "already_paired");
    if (!pairCode.length() || (int32_t)(millis() - pairUntil) > 0) return sendError(410, "no_code");
    if (code != pairCode) {
      if (++pairMisses >= 5) {
        pairCode = "";
        pairEnded = true;
      }
      return sendError(403, "wrong_code");
    }
    char hex[33];
    for (int i = 0; i < 4; i++) snprintf(hex + i * 8, 9, "%08x", (unsigned)esp_random());
    apiKey = key = hex;
    pairCode = "";
    pairEnded = true;
  }
  JsonDocument doc;
  doc["key"] = key;
  doc["id"] = deviceId();
  sendJson(200, doc);
  Serial.println("paired with Home Assistant");
}

static void handleGetSettings() {
  if (!authorized()) return sendError(401, "unauthorized");
  JsonDocument doc;
  {
    Locked l;
    const Settings &c = savePending ? pendingCfg : cfg;
    doc["ha_url"] = c.haBase;
    doc["token_set"] = c.haToken.length() > 0;
    doc["entity"] = c.entity;
    doc["player"] = savePending && pendingPlayer != "-" ? pendingPlayer : chosen;
    doc["room_name"] = c.room;
    doc["player_name"] = c.player;
    doc["design"] = savePending && pendingDesign >= 0 ? pendingDesign : design;
    doc["showing"] = entity;
  }
  sendJson(200, doc);
}

// Any of: ha_url, ha_token, entity, player ("" = entity, "auto", or an
// entity ID), room_name, player_name, design (0 Theatrical, 1 Marquee, 2 Editorial).
static void handlePostSettings() {
  if (!authorized()) return sendError(401, "unauthorized");
  JsonDocument body;
  if (!readBody(body)) return;
  Locked l;
  Settings next = savePending ? pendingCfg : cfg;
  String player = savePending ? pendingPlayer : String("-");
  int d = savePending ? pendingDesign : -1;
  if (body["ha_url"].is<const char *>()) {
    String url = body["ha_url"].as<String>();
    while (url.endsWith("/")) url.remove(url.length() - 1);
    if (!url.startsWith("http://") && !url.startsWith("https://")) return sendError(400, "bad_ha_url");
    if (url != next.haBase) next.haToken = "";  // the same rule as the setup page
    next.haBase = url;
  }
  if (body["ha_token"].is<const char *>()) next.haToken = body["ha_token"].as<String>();
  if (body["entity"].is<const char *>()) {
    String e = body["entity"].as<String>();
    if (!e.startsWith("media_player.")) return sendError(400, "bad_entity");
    next.entity = e;
  }
  if (body["player"].is<const char *>()) {
    player = body["player"].as<String>();
    if (player.length() && player != AUTO && !player.startsWith("media_player.")) return sendError(400, "bad_player");
  }
  if (body["room_name"].is<const char *>()) next.room = body["room_name"].as<String>();
  if (body["player_name"].is<const char *>()) next.player = body["player_name"].as<String>();
  if (body["design"].is<int>()) {
    d = body["design"].as<int>();
    if (d < 0 || d >= DESIGNS) return sendError(400, "bad_design");
  }
  pendingCfg = next;
  pendingPlayer = player;
  pendingDesign = d;
  savePending = true;
  if (!keyKept) {  // the first settings from Home Assistant: pairing is complete
    keyKept = true;
    prefs.putString("api_key", apiKey);
  }
  server.send(200, "application/json", "{}");
}

// Home Assistant removed the panel: forget the key and the token it gave us.
static void handleUnpair() {
  if (!authorized()) return sendError(401, "unauthorized");
  {
    Locked l;
    apiKey = "";
    keyKept = false;
    pendingCfg = savePending ? pendingCfg : cfg;
    pendingCfg.haToken = "";
    if (!savePending) {
      pendingPlayer = "-";
      pendingDesign = -1;
    }
    savePending = true;
  }
  prefs.remove("api_key");
  server.send(200, "application/json", "{}");
  Serial.println("unpaired");
}

// Firmware updates and project switches from Home Assistant: a multipart
// upload of an app image to POST /api/ota, like Arduino's HTTPUpdateServer and
// WLED's /update, but only with the paired key. An X-MD5 header is checked
// before the new image is marked bootable. The page task runs this; loop()
// shows the "Updating" screen and restarts.
static volatile bool otaActive = false, otaRestart = false;
static bool otaShown = false, otaAllowed = false, otaStarted = false;
static String otaError;

static void handleOtaUpload() {
  // WebServer calls this for any POST body, but server.upload() only exists
  // for form uploads: anything else would dereference nothing.
  if (!server.header("Content-Type").startsWith("multipart/form-data")) return;
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    otaStarted = true;
    otaError = "";
    otaAllowed = authorized();
    if (!otaAllowed) return;
    otaActive = true;
    Serial.printf("update: receiving %s\n", up.filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
      otaError = Update.errorString();
      return;
    }
    String md5 = server.header("X-MD5");
    if (md5.length() == 32) Update.setMD5(md5.c_str());
  } else if (!otaAllowed || otaError.length()) {
    return;  // not ours, or already failed: let the rest of the upload drain
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (Update.write(up.buf, up.currentSize) != up.currentSize) otaError = Update.errorString();
  } else if (up.status == UPLOAD_FILE_END) {
    if (!Update.end(true)) otaError = Update.errorString();
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    otaError = "upload aborted";
    otaActive = false;
  }
}

static void handleOtaDone() {
  bool started = otaStarted;
  otaStarted = false;
  if (!started) return authorized() ? sendError(400, "no_firmware") : sendError(401, "unauthorized");
  if (!otaAllowed) return sendError(401, "unauthorized");
  if (otaError.length() || !Update.isFinished()) {
    if (Update.isRunning()) Update.abort();
    Serial.printf("update: failed: %s\n", otaError.c_str());
    JsonDocument doc;
    doc["error"] = "update_failed";
    doc["detail"] = otaError.length() ? otaError : String("no firmware in the upload");
    sendJson(500, doc);
    otaActive = false;
    return;
  }
  Serial.println("update: done, restarting");
  server.send(200, "application/json", "{\"restarting\":true}");
  otaRestart = true;
}

// Called from loop(): true while an update is coming in, so nothing else draws.
static bool showUpdate() {
  if (otaRestart) {
    delay(500);  // let the answer reach Home Assistant
    ESP.restart();
  }
  if (otaActive && !otaShown) {
    otaShown = true;
    setBacklight(true);
    controlsUp = false;
    message("Updating", "Home Assistant is installing new\nfirmware. Don't unplug the panel.\nIt restarts when it's done.");
  } else if (!otaActive && otaShown) {
    otaShown = false;
    shownKey = "";
    soon(0);
  }
  return otaActive;
}

// Called from loop(): shows the pairing code while Home Assistant waits for it.
static bool pairingUp = false;
static void showPairing() {
  String code;
  bool start, end;
  uint32_t until;
  {
    Locked l;
    start = pairStarted;
    end = pairEnded;
    pairStarted = pairEnded = false;
    code = pairCode;
    until = pairUntil;
  }
  if (start && code.length()) {
    pairingUp = true;
    setBacklight(true);
    controlsUp = false;
    message("Pair with Home Assistant",
            "Enter this code in Home Assistant:\n\n          " + code.substring(0, 3) + " " + code.substring(3) +
                "\n\nIt works for 2 minutes.");
  }
  if (pairingUp && (end || (int32_t)(millis() - until) > 0)) {
    pairingUp = false;
    setupShown = false;
    shownKey = "";
    soon(0);
  }
}

static void serveSetupPage(void *) {
  for (;;) {
    server.handleClient();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

static void startServices() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/api/info", HTTP_GET, handleInfo);
  server.on("/api/pair/start", HTTP_POST, handlePairStart);
  server.on("/api/pair/finish", HTTP_POST, handlePairFinish);
  server.on("/api/settings", HTTP_GET, handleGetSettings);
  server.on("/api/settings", HTTP_POST, handlePostSettings);
  server.on("/api/unpair", HTTP_POST, handleUnpair);
  server.on("/api/ota", HTTP_POST, handleOtaDone, handleOtaUpload);
  const char *headers[] = {"Authorization", "X-MD5", "Content-Type"};
  server.collectHeaders(headers, 3);
  server.onNotFound([] { server.sendHeader("Location", "/"); server.send(302, "text/plain", ""); });
  server.begin();
  // WebServer reads a slow or short request body in a loop that doesn't yield
  // (up to its 5 s timeout), which starves core 0's idle task and trips the
  // task watchdog: any malformed POST could reboot the panel. The page task
  // has core 0 to itself, so its idle watchdog goes; Wi-Fi keeps its own.
  disableCore0WDT();
  xTaskCreatePinnedToCore(serveSetupPage, "setup-page", 8192, nullptr, 1, nullptr, 0);
  if (MDNS.begin("crowpanel")) {
    MDNS.addService("http", "tcp", 80);
    // The CrowPanel integration in Home Assistant discovers panels by this.
    MDNS.addService("crowpanel", "tcp", 80);
    MDNS.addServiceTxt("crowpanel", "tcp", "id", deviceId());
    MDNS.addServiceTxt("crowpanel", "tcp", "version", FW_VERSION);
    MDNS.addServiceTxt("crowpanel", "tcp", "project", PROJECT);
  }
}

// ---------- main ----------

static WiFiManager wm;

// Improv: the web installer sent Wi-Fi details over USB.
static bool joinWifi(const String &ssid, const String &pass) {
  message("Wi-Fi setup", "Joining " + ssid + "...");
  WiFi.begin(ssid.c_str(), pass.c_str());  // remembered for the next start
  uint32_t t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 20000) delay(100);
  bool ok = WiFi.status() == WL_CONNECTED;
  if (!ok) message("Wi-Fi setup", "Couldn't join " + ssid + ".\nCheck the password and try again.");
  return ok;
}

static void connectWifi() {
  char pass[9];
  snprintf(pass, sizeof(pass), "%08u", (unsigned)(esp_random() % 100000000UL));
  static const char *ap = "CrowPanel-Setup";
  wm.setConnectTimeout(20);
  wm.setConfigPortalBlocking(false);
  wm.setAPCallback([pass](WiFiManager *) {
    message("Wi-Fi setup", String("Set up from the web installer, or:\n1. Join this Wi-Fi: ") + ap +
                               "\n     password: " + pass +
                               "\n2. Open http://192.168.4.1\n3. Pick your 2.4 GHz network");
  });
  message("Now playing", "Connecting to Wi-Fi...");
  if (!wm.autoConnect(ap, pass)) {
    // The portal stays open while we also listen for the installer over USB.
    uint32_t t = millis();
    while (WiFi.status() != WL_CONNECTED) {
      wm.process();
      improv::loop();
      if (millis() - t > 600000) ESP.restart();
      delay(10);
    }
    wm.stopConfigPortal();
    WiFi.mode(WIFI_STA);
  }
  // Modem sleep delays mDNS answers and incoming connections by seconds; a
  // wall panel on USB power can afford to stay awake.
  WiFi.setSleep(false);
  Serial.printf("wifi ok, ip %s\n", WiFi.localIP().toString().c_str());
}

static void poll() {
  lastPoll = millis();
  if (pairingUp) return;  // the pairing code stays up until it's used or expires
  if (!configured()) {
    if (!setupShown && WiFi.status() == WL_CONNECTED) {
      setBacklight(true);
      message("Almost there", "Add this panel in Home Assistant\n(the CrowPanel integration), or open\n" +
                                  panelAddress() + "\nfor other ways to connect.");
      setupShown = true;
    }
    return;
  }
  if (WiFi.status() == WL_CONNECTED && !pickerUp) followPlaying();
  Media m;
  if (WiFi.status() != WL_CONNECTED || !fetchState(m)) {
    failures++;
    if (failures == 3) {
      String why = lastCode == 401 ? "Home Assistant refused the token.\nPaste a new one at\n" + panelAddress()
                   : lastCode > 0  ? "Home Assistant answered " + String(lastCode) + ".\nCheck the player at\n" +
                                        panelAddress()
                                   : "Can't reach " + cfg.haBase + ".";
      setBacklight(true);
      message("No connection", why + "\nRetrying...");
    }
    if (failures >= 60 && lastCode != 401) ESP.restart();
    if (WiFi.status() != WL_CONNECTED) WiFi.reconnect();
    return;
  }
  failures = 0;
  now = m;
  if (entity != cfg.entity && m.name.length() && playerName != m.name.c_str()) setNames(m.name);
  if (pickerUp) return;  // the picker stays until a choice or Close
  String key = screenKey(m);
  if (key != shownKey) {
    setBacklight(true);
    inactiveSince = millis();
    drawAll(m);
    shownKey = key;
    Serial.printf("showing %s, heap %u\n", key.c_str(), ESP.getFreeHeap());
  } else if (active(m)) {
    if (artRetry) {
      loadArt(m);
      if (haveArt) drawPoster(m);
    }
    if ((m.state == "playing") != shownPlaying) drawPlayState(m);
    drawProgress(m);
  }
  if (active(m)) inactiveSince = millis();
  else if (millis() - inactiveSince > SCREEN_OFF_MS) setBacklight(false);
}

void setup() {
  Serial.begin(115200);
  Serial.println("\nCrowPanel now playing " FW_VERSION);
  tft.init();
  tft.setRotation(1);
  tft.setSwapBytes(true);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, TFT_BACKLIGHT_ON);
  cfgLock = xSemaphoreCreateMutex();
  prefs.begin("nowplaying", false);
  loadSettings();
  apiKey = stored("api_key", "");
  keyKept = apiKey.length() > 0;
  design = prefs.getUChar("design", THEATRICAL) % DESIGNS;
  chosen = prefs.getString("player", "");
  entity = chosen.length() && chosen != AUTO ? chosen : cfg.entity;
  setNames("");
  improv::begin({"CrowPanel Now Playing", FW_VERSION, "ESP32", "CrowPanel"}, joinWifi);
  // Wi-Fi comes before touch setup, so the web installer can hand over Wi-Fi
  // right after flashing, before anyone has tapped the screen.
  WiFi.mode(WIFI_STA);
  connectWifi();
  setupTouch();
  startServices();
  setenv("TZ", "UTC0", 1);
  tzset();
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  if (configured()) message("Now playing", String("Reading ") + playerName.c_str() + "...");
}

void loop() {
  improv::loop();
  if (showUpdate()) {
    delay(15);
    return;
  }
  applySave();
  showPairing();
  handleTouch();
  if (controlsUp && !fingerDown && millis() - controlsAt > CONTROLS_MS) {
    controlsUp = false;
    drawPoster(now);
  }
  if (pickerUp && !fingerDown && millis() - pickerAt > PICKER_MS) closePicker();
  if (millis() - lastPoll >= POLL_MS && !fingerDown) poll();
  if (millis() - lastTick >= 1000) {
    lastTick = millis();
    if (active(now) && shownKey.length() && backlight && !fingerDown && !pickerUp) drawProgress(now);
  }
  delay(15);
}
