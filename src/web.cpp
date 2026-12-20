// web.cpp - web server: configuration page and JSON API.
//
//   GET  /             configuration page (embedded in the firmware)
//   GET  /api/status   device state
//   GET  /api/config   configuration (passwords excluded)
//   POST /api/config   validate + save the configuration, then restart
//   POST /api/restart  restart the device (?mode=ap: in access point mode)
//   POST /api/reset    erase the configuration, then restart
//   GET  /api/scan     WiFi networks in range (?refresh=1 starts a new scan)
//   GET  /api/ir       infrared slots and learning state
//   POST /api/ir/learn  start learning (listen for a remote button)
//   GET  /api/ir/learn  learning state and captured code
//   POST /api/ir/cancel stop learning, discard the captured code
//   POST /api/ir/save   save the captured code: {"slot":n,"name":"...","khz":38}
//   POST /api/ir/send   send a slot (?slot=n); diagnostic options for this send:
//                       &excess=us (receiver correction), &duty=10..90 (carrier
//                       duty cycle, ESP32), &loopback=1 (receiver kept on)
//   GET  /api/ir/raw    raw timings of a slot (?slot=n), for diagnosis
//   POST /api/ir/clear  empty a slot (?slot=n)
//   POST /api/update    new firmware (multipart file upload of firmware.bin),
//                       then restart; the configuration and the infrared
//                       codes on LittleFS are kept
//
// Every request requires HTTP basic authentication
// (user WEB_USER, password config.web_pwd).
#include "web.h"

#include <ArduinoJson.h>

#include "config.h"
#include "defaults.h"
#include "devices.h"
#include "ir.h"
#include "log.h"
#include "mqttlink.h"
#include "net.h"
#include "platform.h"
#include "web_assets.h"

#if defined(ESP32)
  #include <Update.h>
#else
  #include <Updater.h>
#endif

static WebServerClass s_server(80);
static uint32_t s_restartAt = 0;          // millis() of a scheduled restart, 0 = none

static const uint32_t RESTART_DELAY_MS = 1500;   // time to deliver the response

static bool authenticate() {
  if (s_server.authenticate(WEB_USER, config.web_pwd)) return true;
  s_server.requestAuthentication(BASIC_AUTH, FW_NAME);
  return false;
}

static void scheduleRestart() {
  s_restartAt = millis() + RESTART_DELAY_MS;
  if (s_restartAt == 0) s_restartAt = 1;
}

static void sendJson(int code, const JsonDocument &doc) {
  String body;
  serializeJson(doc, body);
  s_server.sendHeader("Cache-Control", "no-store");
  s_server.send(code, "application/json", body);
}

static void sendResult(int code, const char *error = nullptr, const String &field = String()) {
  JsonDocument doc;
  doc["ok"] = (error == nullptr);
  if (error) doc["error"] = error;
  if (field.length()) doc["field"] = field;
  sendJson(code, doc);
}

// ---------------------------------------------------------------------------
// Handlers
// ---------------------------------------------------------------------------
static void handleIndex() {
  if (!authenticate()) return;
  s_server.sendHeader("Content-Encoding", "gzip");
  s_server.sendHeader("Cache-Control", "no-cache");
  s_server.send_P(200, "text/html", (PGM_P)INDEX_HTML_GZ, INDEX_HTML_GZ_LEN);
}

static void handleStatus() {
  if (!authenticate()) return;
  JsonDocument doc;
  char chip[9];
  snprintf(chip, sizeof(chip), "%06X", (unsigned)platform::chipId());

  doc["name"]     = FW_NAME;
  doc["firmware"] = FW_VERSION;
  doc["platform"] = PLATFORM_NAME;
  doc["chip"]     = chip;
  doc["mac"]      = WiFi.macAddress();
  doc["uptime"]   = millis() / 1000;
  doc["heap"]     = platform::freeHeap();
  doc["uid"]      = config.device_uid;
  doc["hostname"] = netHostname();
  doc["mode"]     = netMode() == NetMode::ConfigAP ? "config" : "station";
  doc["ip"]       = netIp();
  doc["output"]   = devicesOutputState();

  JsonObject wifi = doc["wifi"].to<JsonObject>();
  wifi["ssid"]      = configHasWifi() ? config.wifi_ssid : "";
  wifi["connected"] = netWifiConnected();
  if (netWifiConnected()) wifi["rssi"] = WiFi.RSSI();

  JsonObject ap = doc["ap"].to<JsonObject>();
  ap["ssid"]    = netApSsid();
  char resetSsid[33];   // name after a factory reset (no WiFi configured)
  snprintf(resetSsid, sizeof(resetSsid), "%s%06X", AP_SSID_PREFIX, (unsigned)(platform::chipId() & 0xFFFFFF));
  ap["reset_ssid"] = resetSsid;
  ap["active"]  = netApActive();
  ap["clients"] = netApClients();

  JsonObject mqtt = doc["mqtt"].to<JsonObject>();
  mqtt["server"]    = config.mqtt_server;
  mqtt["port"]      = config.mqtt_port;
  mqtt["connected"] = mqttConnected();

  JsonObject fn = doc["functions"].to<JsonObject>();
  fn["switch"]   = config.fn_switch;
  fn["button"]   = config.fn_button;
  fn["sensor"]   = config.fn_sensor;
  fn["contact"]  = config.fn_contact;
  fn["infrared"] = config.fn_infrared;
  if (config.fn_sensor) doc["sensor"] = devicesSensorModel();

  sendJson(200, doc);
}

static void handleGetConfig() {
  if (!authenticate()) return;
  JsonDocument doc;
  configToJson(doc.to<JsonObject>());
  sendJson(200, doc);
}

static void handlePostConfig() {
  if (!authenticate()) return;

  JsonDocument in;
  DeserializationError err = deserializeJson(in, s_server.arg("plain"));
  if (err || !in.is<JsonObject>()) {
    sendResult(400, "The request is not valid JSON.");
    return;
  }

  String field, error;
  if (!configFromJson(in.as<JsonObjectConst>(), field, error)) {
    sendResult(400, error.c_str(), field);
    return;
  }
  if (!configSave()) {
    sendResult(500, "The configuration could not be written to the flash memory.");
    return;
  }
  sendResult(200);
  LOG("Configuration changed from the web page: restarting");
  scheduleRestart();
}

static void handleRestart() {
  if (!authenticate()) return;
  const bool apMode = s_server.arg("mode") == "ap";
  if (apMode && !configRequestApBoot()) {
    sendResult(500, "The request could not be written to the flash memory.");
    return;
  }
  sendResult(200);
  LOG("Restart%s requested from the web page", apMode ? " in access point mode" : "");
  scheduleRestart();
}

static void handleReset() {
  if (!authenticate()) return;
  if (!configErase()) {
    sendResult(500, "The configuration could not be erased.");
    return;
  }
  sendResult(200);
  LOG("Factory reset requested from the web page");
  scheduleRestart();
}

// Results older than this are refreshed automatically.
static const uint32_t SCAN_MAX_AGE_MS = 60000;

static void handleScan() {
  if (!authenticate()) return;

  const bool refresh = s_server.arg("refresh") == "1";
  if (!netScanRunning() && (refresh || netScanAge() > SCAN_MAX_AGE_MS)) netScanStart();

  JsonDocument doc;
  doc["scanning"] = netScanRunning();
  doc["failed"]   = netScanFailed();
  uint32_t age = netScanAge();
  if (age != UINT32_MAX) doc["age"] = age / 1000;
  JsonArray list = doc["networks"].to<JsonArray>();
  for (uint8_t i = 0; i < netScanCount(); i++) {
    const NetScanResult &r = netScanResult(i);
    JsonObject n = list.add<JsonObject>();
    n["ssid"]    = r.ssid;
    n["rssi"]    = r.rssi;
    n["channel"] = r.channel;
    n["secure"]  = r.secure;
  }
  sendJson(200, doc);
}

// ---- Infrared --------------------------------------------------------------
// Common checks: login and infrared enabled on this device.
static bool irRequest() {
  if (!authenticate()) return false;
  if (!irEnabled()) {
    sendResult(404, "Infrared is not enabled on this device.");
    return false;
  }
  return true;
}

static void sendIrLearn() {
  JsonDocument doc;
  irLearnToJson(doc.to<JsonObject>());
  sendJson(200, doc);
}

static void handleIrList() {
  if (!irRequest()) return;
  JsonDocument doc;
  irSlotsToJson(doc["slots"].to<JsonArray>());
  irLearnToJson(doc["learn"].to<JsonObject>());
  sendJson(200, doc);
}

static void handleIrLearnStart() {
  if (!irRequest()) return;
  irLearnStart();
  sendIrLearn();
}

static void handleIrLearnState() {
  if (!irRequest()) return;
  sendIrLearn();
}

static void handleIrCancel() {
  if (!irRequest()) return;
  irLearnCancel();
  sendResult(200);
}

static void handleIrSave() {
  if (!irRequest()) return;
  JsonDocument in;
  DeserializationError err = deserializeJson(in, s_server.arg("plain"));
  if (err || !in.is<JsonObject>()) {
    sendResult(400, "The request is not valid JSON.");
    return;
  }
  const char *error = nullptr;
  const int code = irSave(in["slot"] | 0, in["name"] | "", in["khz"] | (int)IR_CARRIER_KHZ, &error);
  sendResult(code, code == 200 ? nullptr : error);
}

static void handleIrSend() {
  if (!irRequest()) return;
  const char *error = nullptr;
  const int slot = s_server.arg("slot").toInt();
  IrSendOptions opt = irDefaultSendOptions();
  if (s_server.hasArg("excess"))   opt.markExcessUs = s_server.arg("excess").toInt();
  if (s_server.hasArg("duty"))     opt.dutyPercent  = s_server.arg("duty").toInt();
  if (s_server.hasArg("loopback")) opt.loopback     = s_server.arg("loopback") == "1";
  const int code = irSendWith(slot, opt, &error);
  sendResult(code, code == 200 ? nullptr : error);
}

static void handleIrRaw() {
  if (!irRequest()) return;
  const char *error = nullptr;
  JsonDocument doc;
  const int code = irRawToJson(s_server.arg("slot").toInt(), doc.to<JsonObject>(), &error);
  if (code != 200) {
    sendResult(code, error);
    return;
  }
  sendJson(200, doc);
}

static void handleIrClear() {
  if (!irRequest()) return;
  const char *error = nullptr;
  const int code = irClear(s_server.arg("slot").toInt(), &error);
  sendResult(code, code == 200 ? nullptr : error);
}

// ---- Firmware update ------------------------------------------------------
// The new firmware is written to the free application area while it is
// received; the device switches to it at the next restart only if the image
// is complete and verified, otherwise it keeps the current firmware.
static bool   s_updAuthorized = false;
static bool   s_updStarted    = false;   // Update.begin() succeeded
static bool   s_updHeaderSeen = false;
static String s_updError;                // empty = no error so far

static String updateErrorText() {
#if defined(ESP32)
  return String(Update.errorString());
#else
  return Update.getErrorString();
#endif
}

static void updateAbort() {
  if (!s_updStarted) return;
#if defined(ESP32)
  Update.abort();
#else
  Update.end(false);
#endif
  s_updStarted = false;
}

// The first bytes of the file must be an application image for this chip.
// ESP8266: magic 0xE9, entry point in the IRAM (0x4010xxxx).
// ESP32 family: magic 0xE9, chip id (bytes 12-13) of this chip.
static bool imageForThisChip(const uint8_t *b, size_t len) {
  if (len < 16 || b[0] != 0xE9) return false;
#if defined(ESP32)
  #if defined(CONFIG_IDF_FIRMWARE_CHIP_ID)
  const uint16_t chip = (uint16_t)(b[12] | (b[13] << 8));
  return chip == CONFIG_IDF_FIRMWARE_CHIP_ID;
  #else
  return true;
  #endif
#else
  return b[7] == 0x40 && b[6] == 0x10;
#endif
}

static void handleUpdateUpload() {
  HTTPUpload &up = s_server.upload();

  if (up.status == UPLOAD_FILE_START) {
    s_updAuthorized = s_server.authenticate(WEB_USER, config.web_pwd);
    s_updStarted = false;
    s_updHeaderSeen = false;
    s_updError = "";
    if (!s_updAuthorized) return;
    LOG("Firmware update: receiving %s", up.filename.c_str());
#if defined(ESP32)
    const size_t space = UPDATE_SIZE_UNKNOWN;
#else
    const size_t space = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
#endif
    if (!Update.begin(space, U_FLASH)) {
      s_updError = "The update cannot start: " + updateErrorText();
      return;
    }
    s_updStarted = true;

  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!s_updStarted || s_updError.length()) return;
    if (!s_updHeaderSeen) {
      s_updHeaderSeen = true;
      if (!imageForThisChip(up.buf, up.currentSize)) {
        s_updError = "This file is not a firmware for this device (" PLATFORM_NAME
                     "). Choose the firmware.bin built for its environment.";
        updateAbort();
        return;
      }
    }
    if (Update.write(up.buf, up.currentSize) != up.currentSize) {
      s_updError = "Writing failed: " + updateErrorText() +
                   ". The firmware may be too large for this device.";
      updateAbort();
    }

  } else if (up.status == UPLOAD_FILE_END) {
    if (!s_updStarted || s_updError.length()) return;
    if (!s_updHeaderSeen) {
      s_updError = "The file is empty.";
      updateAbort();
    } else if (!Update.end(true)) {
      s_updError = "The firmware is not valid: " + updateErrorText();
      s_updStarted = false;
    } else {
      LOG("Firmware update: %u bytes written", (unsigned)up.totalSize);
    }

  } else if (up.status == UPLOAD_FILE_ABORTED) {
    s_updError = "The transfer was interrupted.";
    updateAbort();
  }
}

static void handleUpdateDone() {
  if (!s_updAuthorized && !authenticate()) return;
  if (!s_updStarted && s_updError.length() == 0) s_updError = "No firmware file received.";
  if (s_updError.length()) {
    LOG("Firmware update failed: %s", s_updError.c_str());
    sendResult(400, s_updError.c_str());
    return;
  }
  sendResult(200);
  LOG("Firmware updated from the web page: restarting");
  scheduleRestart();
}

static void handleFavicon() {
  s_server.send(204, "image/x-icon", "");
}

static void handleNotFound() {
  if (s_server.uri().startsWith("/api/")) {
    sendResult(404, "Unknown API.");
    return;
  }
  // Any other address leads to the configuration page.
  s_server.sendHeader("Location", "/");
  s_server.send(302, "text/plain", "");
}

// ---------------------------------------------------------------------------
void webBegin() {
  s_server.on("/",            HTTP_GET,  handleIndex);
  s_server.on("/index.html",  HTTP_GET,  handleIndex);
  s_server.on("/api/status",  HTTP_GET,  handleStatus);
  s_server.on("/api/config",  HTTP_GET,  handleGetConfig);
  s_server.on("/api/config",  HTTP_POST, handlePostConfig);
  s_server.on("/api/restart", HTTP_POST, handleRestart);
  s_server.on("/api/reset",   HTTP_POST, handleReset);
  s_server.on("/api/scan",    HTTP_GET,  handleScan);
  s_server.on("/api/ir",        HTTP_GET,  handleIrList);
  s_server.on("/api/ir/learn",  HTTP_POST, handleIrLearnStart);
  s_server.on("/api/ir/learn",  HTTP_GET,  handleIrLearnState);
  s_server.on("/api/ir/cancel", HTTP_POST, handleIrCancel);
  s_server.on("/api/ir/save",   HTTP_POST, handleIrSave);
  s_server.on("/api/ir/send",   HTTP_POST, handleIrSend);
  s_server.on("/api/ir/raw",    HTTP_GET,  handleIrRaw);
  s_server.on("/api/ir/clear",  HTTP_POST, handleIrClear);
  s_server.on("/api/update",  HTTP_POST, handleUpdateDone, handleUpdateUpload);
  s_server.on("/favicon.ico", HTTP_GET,  handleFavicon);
  s_server.onNotFound(handleNotFound);
  s_server.begin();
  LOG("Web server started (user '%s')", WEB_USER);
}

void webLoop() {
  s_server.handleClient();
  if (s_restartAt && (int32_t)(millis() - s_restartAt) >= 0) {
    LOG("Restarting...");
    mqttGoOffline();
    delay(100);
    ESP.restart();
  }
}
