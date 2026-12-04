#pragma once
// Improv Wi-Fi over serial (https://www.improv-wifi.com/serial/), so the web
// installer can hand the panel your Wi-Fi details right after flashing, and
// then offer a "Visit device" link to the panel's setup page.
//
// A packet is "IMPROV", version 1, type, length, data, then a checksum (the low
// byte of the sum of everything before it). Log lines on the same serial port
// are fine: the installer looks for the "IMPROV" header.
#include <Arduino.h>
#include <WiFi.h>

namespace improv {

enum : uint8_t { CURRENT_STATE = 0x01, ERROR_STATE = 0x02, RPC = 0x03, RPC_RESULT = 0x04 };
enum : uint8_t { STATE_READY = 0x02, STATE_PROVISIONING = 0x03, STATE_PROVISIONED = 0x04 };
enum : uint8_t { ERR_NONE = 0x00, ERR_INVALID = 0x01, ERR_UNKNOWN_RPC = 0x02, ERR_CANT_CONNECT = 0x03 };
enum : uint8_t { CMD_WIFI = 0x01, CMD_STATE = 0x02, CMD_INFO = 0x03, CMD_SCAN = 0x04 };

struct Device {
  const char *firmware, *version, *chip, *name;
};

// Called with the SSID and password the installer sent; returns true once the
// panel is on that network.
typedef bool (*ConnectFn)(const String &ssid, const String &pass);

static Device device;
static ConnectFn connectFn = nullptr;
static uint8_t buf[256];
static size_t got = 0;

static void send(uint8_t type, const uint8_t *data, uint8_t len) {
  uint8_t head[9] = {'I', 'M', 'P', 'R', 'O', 'V', 1, type, len};
  uint8_t sum = 0;
  for (uint8_t b : head) sum += b;
  for (int i = 0; i < len; i++) sum += data[i];
  Serial.write(head, sizeof(head));
  if (len) Serial.write(data, len);
  Serial.write(sum);
  Serial.write('\n');
  Serial.flush();
}

static void sendState(uint8_t state) { send(CURRENT_STATE, &state, 1); }
static void sendError(uint8_t err) { send(ERROR_STATE, &err, 1); }

// An RPC result: the command, the length of what follows, then each string
// with its own length byte.
static void sendResult(uint8_t cmd, std::initializer_list<String> strings) {
  uint8_t out[250];
  size_t n = 2;
  for (const String &s : strings) {
    size_t len = s.length() > 64 ? 64 : s.length();
    if (n + 1 + len > sizeof(out)) break;
    out[n++] = (uint8_t)len;
    memcpy(out + n, s.c_str(), len);
    n += len;
  }
  out[0] = cmd;
  out[1] = (uint8_t)(n - 2);
  send(RPC_RESULT, out, (uint8_t)n);
}

static String panelUrl() { return "http://" + WiFi.localIP().toString() + "/"; }

static bool online() { return WiFi.status() == WL_CONNECTED; }

static void handleRpc(const uint8_t *data, size_t len) {
  if (len < 2 || data[1] != len - 2) {
    sendError(ERR_INVALID);
    return;
  }
  uint8_t cmd = data[0];
  switch (cmd) {
    case CMD_WIFI: {
      // ssid length, ssid, password length, password
      if (len < 3) return sendError(ERR_INVALID);
      uint8_t sl = data[2];
      if (3 + sl >= len) return sendError(ERR_INVALID);
      uint8_t pl = data[3 + sl];
      if (4 + sl + pl > len) return sendError(ERR_INVALID);
      String ssid, pass;
      for (int i = 0; i < sl; i++) ssid += (char)data[3 + i];
      for (int i = 0; i < pl; i++) pass += (char)data[4 + sl + i];
      sendError(ERR_NONE);
      sendState(STATE_PROVISIONING);
      if (connectFn && connectFn(ssid, pass)) {
        sendState(STATE_PROVISIONED);
        sendResult(CMD_WIFI, {panelUrl()});
      } else {
        sendState(STATE_READY);
        sendError(ERR_CANT_CONNECT);
      }
      break;
    }
    case CMD_STATE:
      sendError(ERR_NONE);
      if (online()) {
        sendState(STATE_PROVISIONED);
        sendResult(CMD_STATE, {panelUrl()});
      } else {
        sendState(STATE_READY);
      }
      break;
    case CMD_INFO:
      sendError(ERR_NONE);
      sendResult(CMD_INFO, {device.firmware, device.version, device.chip, device.name});
      break;
    case CMD_SCAN: {
      sendError(ERR_NONE);
      int n = WiFi.scanNetworks();
      for (int i = 0; i < n; i++) {
        bool dup = false;  // one row per network name
        for (int j = 0; j < i && !dup; j++) dup = WiFi.SSID(j) == WiFi.SSID(i);
        if (dup || WiFi.SSID(i).isEmpty()) continue;
        sendResult(CMD_SCAN, {WiFi.SSID(i), String(WiFi.RSSI(i)),
                              WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "NO" : "YES"});
      }
      WiFi.scanDelete();
      sendResult(CMD_SCAN, {});  // an empty result ends the list
      break;
    }
    default:
      sendError(ERR_UNKNOWN_RPC);
  }
}

// Feed it every byte that arrives; returns false when the byte doesn't fit a packet.
static bool take(uint8_t b) {
  static const char HEAD[] = "IMPROV";
  size_t at = got;
  if (at < 6) {
    if (b != (uint8_t)HEAD[at]) return false;
  } else if (at == 6) {
    if (b != 1) return false;
  }
  buf[got++] = b;
  if (got < 9) return true;
  size_t len = buf[8];
  if (got < 9 + len + 1) return got < sizeof(buf);
  uint8_t sum = 0;
  for (size_t i = 0; i < 9 + len; i++) sum += buf[i];
  if (sum == buf[9 + len]) {
    if (buf[7] == RPC) handleRpc(buf + 9, len);
  } else {
    sendError(ERR_INVALID);
  }
  got = 0;
  return true;
}

static void begin(const Device &d, ConnectFn fn) {
  device = d;
  connectFn = fn;
}

// Call often, from setup's waits and from loop().
static void loop() {
  while (Serial.available()) {
    uint8_t b = Serial.read();
    if (!take(b)) {
      got = 0;
      if (b == 'I') take(b);  // it may be the start of the next packet
    }
  }
}

}  // namespace improv
