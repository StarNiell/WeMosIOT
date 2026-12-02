// ir.cpp - infrared receiver (code learning) and transmitter,
// based on the IRremoteESP8266 library.
//
// Hardware (pins in defaults.h):
//   receiver     demodulating module (VS1838B, TSOP382xx, KY-022...) powered
//                at 3.3 V, output on PIN_IR_RECV
//   transmitter  infrared LED on PIN_IR_SEND, through an NPN transistor (or
//                directly with a series resistor for short-range tests)
//
// Every frame received is described on the serial monitor (protocol when
// recognised, bits, raw timings, code fingerprint). While learning, the
// first frame is kept so that the web page can show it and save it in a
// slot. Stored codes are always sent as raw timings.
#include "ir.h"

#include "defaults.h"
#include "log.h"
#include "platform.h"

#if CFG_INFRARED_ENABLED

#include <IRremoteESP8266.h>
#include <IRrecv.h>
#include <IRsend.h>
#include <IRutils.h>

// Shorter frames are treated as noise.
static const uint16_t MIN_FRAME_TIMINGS = 12;
static const size_t   NAME_MAX_CHARS    = 20;   // characters, not bytes

static const char *const SLOTS_FILE = "/store/ir-slots.json";

// save_buffer = true: each frame is copied as soon as it is complete and
// the receiver is re-armed at once, so a long frame is not overwritten
// while it is being decoded.
static IRrecv s_recv(PIN_IR_RECV, IR_CAPTURE_BUFFER, IR_CAPTURE_TIMEOUT_MS, true);
static IRsend s_send(PIN_IR_SEND);
static decode_results s_results;

// ---------------------------------------------------------------------------
// Captured frame (learning)
// ---------------------------------------------------------------------------
struct IrCode {
  String   protocol;       // "ELECTRA_AC", "NEC", "UNKNOWN"...
  uint16_t bits = 0;
  uint16_t timings = 0;    // number of raw timings
  String   code;           // fingerprint: decoded value / state, or a hash
};

enum class LearnState : uint8_t { Idle, Listening, Captured, Timeout };

static LearnState s_learn       = LearnState::Idle;
static uint32_t   s_learnUntil  = 0;
static IrCode     s_capture;
static uint16_t  *s_captureRaw  = nullptr;   // microseconds
static bool       s_captureTruncated = false;

static void freeCapture() {
  delete[] s_captureRaw;
  s_captureRaw = nullptr;
  s_capture = IrCode();
  s_captureTruncated = false;
}

// ---------------------------------------------------------------------------
// Slots
// ---------------------------------------------------------------------------
struct IrSlot {
  String  name;
  uint8_t khz = IR_CARRIER_KHZ;
  IrCode  info;            // info.timings == 0: empty slot
};

static IrSlot s_slots[IR_SLOTS];

static int  s_lastSent = 0;     // last slot sent, 0 = none since start-up
static bool s_changed  = false; // slots or last slot changed: status to publish

static String rawPath(int slot) { return String("/store/ir-") + slot + ".bin"; }
static String defaultName(int slot) { return String("Slot ") + slot; }
static bool validSlot(int slot) { return slot >= 1 && slot <= IR_SLOTS; }
static bool validKhz(int khz) { return khz == 36 || khz == 38 || khz == 40; }

// Number of characters of a UTF-8 string.
static size_t utf8Length(const char *s) {
  size_t n = 0;
  for (; *s; s++) if ((*s & 0xC0) != 0x80) n++;
  return n;
}

// Write a file through a temporary copy, so that a power loss never leaves
// a half-written file in place.
static bool writeFile(const String &path, const uint8_t *data, size_t len) {
  const String tmp = path + ".tmp";
  File f = LittleFS.open(tmp, "w");
  if (!f) return false;
  const size_t written = f.write(data, len);
  f.close();
  if (written != len) {
    LittleFS.remove(tmp);
    return false;
  }
  LittleFS.remove(path);
  return LittleFS.rename(tmp, path);
}

static bool saveSlotsFile() {
  JsonDocument doc;
  doc["version"] = 1;
  JsonArray list = doc["slots"].to<JsonArray>();
  for (int i = 0; i < IR_SLOTS; i++) {
    const IrSlot &s = s_slots[i];
    JsonObject o = list.add<JsonObject>();
    o["name"] = s.name;
    o["khz"]  = s.khz;
    if (s.info.timings) {
      o["protocol"] = s.info.protocol;
      o["bits"]     = s.info.bits;
      o["timings"]  = s.info.timings;
      o["code"]     = s.info.code;
    }
  }
  String body;
  serializeJson(doc, body);
  return writeFile(SLOTS_FILE, (const uint8_t *)body.c_str(), body.length());
}

static void loadSlots() {
  for (int i = 0; i < IR_SLOTS; i++) s_slots[i].name = defaultName(i + 1);

  File f = LittleFS.open(SLOTS_FILE, "r");
  if (!f) {
    LOG("Infrared: no stored codes");
    return;
  }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) {
    LOG("Infrared: %s is not valid (%s), slots empty", SLOTS_FILE, err.c_str());
    return;
  }

  JsonArrayConst list = doc["slots"].as<JsonArrayConst>();
  int i = 0, stored = 0;
  for (JsonObjectConst o : list) {
    if (i >= IR_SLOTS) break;
    IrSlot &s = s_slots[i];
    const char *name = o["name"] | "";
    if (*name) s.name = name;
    const int khz = o["khz"] | (int)IR_CARRIER_KHZ;
    s.khz = validKhz(khz) ? khz : IR_CARRIER_KHZ;
    const uint16_t timings = o["timings"] | 0;
    // The raw file must exist with the expected size, otherwise the slot is empty.
    if (timings) {
      File raw = LittleFS.open(rawPath(i + 1), "r");
      if (raw && raw.size() == (size_t)timings * sizeof(uint16_t)) {
        s.info.protocol = (const char *)(o["protocol"] | "UNKNOWN");
        s.info.bits     = o["bits"] | 0;
        s.info.timings  = timings;
        s.info.code     = (const char *)(o["code"] | "");
        stored++;
      } else {
        LOG("Infrared: raw data of slot %d missing or damaged, slot empty", i + 1);
      }
      if (raw) raw.close();
    }
    i++;
  }
  LOG("Infrared: %d stored code(s)", stored);
}

// ---------------------------------------------------------------------------
// Public functions
// ---------------------------------------------------------------------------
bool irEnabled() { return true; }

void irBegin() {
  s_send.begin();                                // LED pin as output, LED off
  s_recv.setUnknownThreshold(MIN_FRAME_TIMINGS);
  s_recv.enableIRIn();
  loadSlots();
  LOG("Infrared ready (receiver GPIO%d, transmitter GPIO%d, %d slots)",
      PIN_IR_RECV, PIN_IR_SEND, IR_SLOTS);
}

void irLoop() {
  if (s_learn == LearnState::Listening && (int32_t)(millis() - s_learnUntil) >= 0) {
    s_learn = LearnState::Timeout;
    LOG("Infrared learning: nothing received");
  }

  // decode() re-arms the receiver by itself (save buffer in use).
  if (!s_recv.decode(&s_results)) return;

  IrCode frame;
  frame.protocol = typeToString(s_results.decode_type, s_results.repeat);
  frame.bits     = s_results.bits;
  frame.timings  = getCorrectedRawLength(&s_results);
  frame.code     = resultToHexidecimal(&s_results);
  const bool truncated = s_results.overflow;
  LOG("IR received: %s, %u bits, %u timings, code %s%s",
      frame.protocol.c_str(), (unsigned)frame.bits, (unsigned)frame.timings, frame.code.c_str(),
      truncated ? " - TRUNCATED, frame longer than the buffer" : "");

  if (s_learn != LearnState::Listening) return;
  freeCapture();
  s_captureRaw = resultToRawArray(&s_results);   // microseconds, allocated with new[]
  if (!s_captureRaw) {
    LOG("Infrared learning: not enough memory");
    s_learn = LearnState::Timeout;
    return;
  }
  s_capture = frame;
  s_captureTruncated = truncated;
  s_learn = LearnState::Captured;
  LOG("Infrared learning: frame captured");
}

void irLearnStart() {
  freeCapture();
  s_learn = LearnState::Listening;
  s_learnUntil = millis() + IR_LEARN_TIMEOUT_S * 1000UL;
  LOG("Infrared learning: listening for %lu s", (unsigned long)IR_LEARN_TIMEOUT_S);
}

void irLearnCancel() {
  if (s_learn != LearnState::Idle) LOG("Infrared learning: cancelled");
  freeCapture();
  s_learn = LearnState::Idle;
}

void irLearnToJson(JsonObject out) {
  switch (s_learn) {
    case LearnState::Idle:      out["state"] = "idle"; break;
    case LearnState::Listening: out["state"] = "listening"; break;
    case LearnState::Captured:  out["state"] = "captured"; break;
    case LearnState::Timeout:   out["state"] = "timeout"; break;
  }
  if (s_learn == LearnState::Listening) {
    const int32_t left = (int32_t)(s_learnUntil - millis());
    out["remaining"] = left > 0 ? (left + 999) / 1000 : 0;
  }
  if (s_learn == LearnState::Captured) {
    JsonObject c = out["capture"].to<JsonObject>();
    c["protocol"]  = s_capture.protocol;
    c["bits"]      = s_capture.bits;
    c["timings"]   = s_capture.timings;
    c["code"]      = s_capture.code;
    c["truncated"] = s_captureTruncated;
  }
}

void irSlotsToJson(JsonArray out) {
  for (int i = 0; i < IR_SLOTS; i++) {
    const IrSlot &s = s_slots[i];
    JsonObject o = out.add<JsonObject>();
    o["slot"]  = i + 1;
    o["name"]  = s.name;
    o["khz"]   = s.khz;
    o["empty"] = s.info.timings == 0;
    if (s.info.timings) {
      o["protocol"] = s.info.protocol;
      o["bits"]     = s.info.bits;
      o["timings"]  = s.info.timings;
      o["code"]     = s.info.code;
    }
  }
}

int irSave(int slot, const char *name, int khz, const char **error) {
  if (!validSlot(slot)) { *error = "Unknown slot."; return 400; }
  String n = name ? name : "";
  n.trim();
  if (n.length() == 0 || utf8Length(n.c_str()) > NAME_MAX_CHARS) {
    *error = "Enter a name of 1 to 20 characters.";
    return 400;
  }
  if (!validKhz(khz)) { *error = "The frequency must be 36, 38 or 40 kHz."; return 400; }
  if (s_learn != LearnState::Captured || !s_captureRaw) {
    *error = "There is no captured code to save. Press Learn and try again.";
    return 409;
  }
  if (s_captureTruncated) {
    *error = "The code is incomplete (longer than the capture buffer) and cannot be saved.";
    return 409;
  }

  if (!writeFile(rawPath(slot), (const uint8_t *)s_captureRaw,
                 (size_t)s_capture.timings * sizeof(uint16_t))) {
    *error = "The code could not be written to the flash memory.";
    return 500;
  }
  IrSlot &s = s_slots[slot - 1];
  s.name = n;
  s.khz  = khz;
  s.info = s_capture;
  if (!saveSlotsFile()) {
    *error = "The slot list could not be written to the flash memory.";
    return 500;
  }
  LOG("Infrared: slot %d saved as \"%s\" (%s, %u timings, %d kHz)",
      slot, n.c_str(), s.info.protocol.c_str(), (unsigned)s.info.timings, khz);
  freeCapture();
  s_learn = LearnState::Idle;
  s_changed = true;
  return 200;
}

int irSend(int slot, const char **error) {
  if (!validSlot(slot)) { *error = "Unknown slot."; return 400; }
  const IrSlot &s = s_slots[slot - 1];
  if (!s.info.timings) { *error = "The slot is empty."; return 409; }

  File f = LittleFS.open(rawPath(slot), "r");
  const size_t bytes = (size_t)s.info.timings * sizeof(uint16_t);
  if (!f || f.size() != bytes) {
    if (f) f.close();
    *error = "The stored code is damaged: learn it again.";
    return 500;
  }
  uint16_t *raw = new uint16_t[s.info.timings];
  if (!raw) {
    f.close();
    *error = "Not enough memory to send the code.";
    return 500;
  }
  const size_t got = f.read((uint8_t *)raw, bytes);
  f.close();
  if (got != bytes) {
    delete[] raw;
    *error = "The stored code could not be read.";
    return 500;
  }

  // The receiver would capture our own signal: pause it while sending.
  s_recv.disableIRIn();
  s_send.sendRaw(raw, s.info.timings, (uint16_t)(s.khz * 1000));
  s_recv.enableIRIn();
  delete[] raw;
  LOG("Infrared: slot %d \"%s\" sent", slot, s.name.c_str());
  s_lastSent = slot;
  s_changed  = true;
  return 200;
}

int irClear(int slot, const char **error) {
  if (!validSlot(slot)) { *error = "Unknown slot."; return 400; }
  IrSlot &s = s_slots[slot - 1];
  s = IrSlot();
  s.name = defaultName(slot);
  LittleFS.remove(rawPath(slot));
  if (!saveSlotsFile()) {
    *error = "The slot list could not be written to the flash memory.";
    return 500;
  }
  LOG("Infrared: slot %d cleared", slot);
  s_changed = true;
  return 200;
}

int irLastSent() { return s_lastSent; }

void irSlotNamesToJson(JsonArray out) {
  for (int i = 0; i < IR_SLOTS; i++) {
    const IrSlot &s = s_slots[i];
    out.add(s.info.timings ? s.name.c_str() : "");
  }
}

bool irTakeChanged() {
  const bool changed = s_changed;
  s_changed = false;
  return changed;
}

#else  // CFG_INFRARED_ENABLED

static const char *const NOT_ENABLED = "Infrared is not enabled in this firmware.";

bool irEnabled() { return false; }
void irBegin() {}
void irLoop() {}
void irLearnStart() {}
void irLearnCancel() {}
void irLearnToJson(JsonObject) {}
void irSlotsToJson(JsonArray) {}
int irSave(int, const char *, int, const char **error) { *error = NOT_ENABLED; return 404; }
int irSend(int, const char **error) { *error = NOT_ENABLED; return 404; }
int irClear(int, const char **error) { *error = NOT_ENABLED; return 404; }
int irLastSent() { return 0; }
void irSlotNamesToJson(JsonArray) {}
bool irTakeChanged() { return false; }

#endif  // CFG_INFRARED_ENABLED
