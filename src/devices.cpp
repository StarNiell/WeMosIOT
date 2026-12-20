// devices.cpp - device functions and status messages.
//
// MQTT contract (unchanged, compatible with IotxApp):
//   publish  <topic_pub>/<type>-<uid>   retained JSON status
//   receive  <topic_sub>                {"device_id": "<type>-<uid>", "value": n}
//
// The infrared status also carries "slots": the names of the stored codes
// ("" for an empty slot). Its value is the last slot sent (0 = none).
//
// The functions are chosen in the configuration (config.fn_...).
// Switch and button drive the same output (relay) and can be enabled together:
// the app then has two widgets for it. The switch state is the output state;
// the button state is 1 while its pulse runs. A switch command cancels a
// running pulse, and the end of a pulse switches the output off.
// Temperature / humidity sensor, found at start-up: an AHT10 / AHT20 on the
// I2C pins if one answers, otherwise a DHT11 / DHT22 on PIN_SENSOR.
#include "devices.h"

#include <ArduinoJson.h>
#include <DHTesp.h>
#include <time.h>

#include "aht.h"
#include "config.h"
#include "defaults.h"
#include "ir.h"
#include "log.h"
#include "mqttlink.h"
#include "net.h"

static const char *TYPE_SWITCH  = "switch";
static const char *TYPE_BUTTON  = "button";
static const char *TYPE_SENSOR  = "sensor";
static const char *TYPE_CONTACT = "contact";
static const char *TYPE_INFRAR  = "infrar";

enum class SensorKind : uint8_t { None, Fake, Aht, Dht, Missing };

static DHTesp     s_dht;
static SensorKind s_sensor     = SensorKind::None;
static float      s_ahtT       = NAN, s_ahtH = NAN;   // last AHT measurement
static uint32_t   s_ahtNext    = 0;                   // next measurement start
static uint32_t   s_ahtReadAt  = 0;                   // 0 = no measurement running
static uint32_t s_statusIntervalS = STATUS_INTERVAL_S;
static uint32_t s_lastStatus      = 0;
static bool     s_lastContactHigh = true;
static uint32_t s_buttonPulseEnd  = 0;   // 0 = no pulse running

// ---------------------------------------------------------------------------
// Command queue (filled by the MQTT callback, drained by devicesLoop())
// ---------------------------------------------------------------------------
struct Command {
  char type[12];
  long value;
};
static const uint8_t QUEUE_SIZE = 4;
static Command s_queue[QUEUE_SIZE];
static uint8_t s_queueHead = 0, s_queueCount = 0;

void devicesQueueCommand(const char *deviceId, long value) {
  // device_id must be exactly "<type>-<uid>" for this device.
  const size_t idLen  = strlen(deviceId);
  const size_t uidLen = strlen(config.device_uid);
  if (idLen < uidLen + 2) return;
  const size_t typeLen = idLen - uidLen - 1;
  if (deviceId[typeLen] != '-' || strcmp(deviceId + typeLen + 1, config.device_uid) != 0) return;
  if (typeLen >= sizeof(Command::type)) return;

  if (s_queueCount == QUEUE_SIZE) {
    LOG("Command queue full: command dropped");
    return;
  }
  Command &cmd = s_queue[(s_queueHead + s_queueCount) % QUEUE_SIZE];
  memcpy(cmd.type, deviceId, typeLen);
  cmd.type[typeLen] = '\0';
  cmd.value = value;
  s_queueCount++;
}

// ---------------------------------------------------------------------------
// Status messages
// ---------------------------------------------------------------------------
static void timestamp(char *buf, size_t size) {
  time_t now = time(nullptr);
  if (now < 1700000000) {                       // clock not synchronised yet
    strlcpy(buf, "0000-00-00T00:00:00Z", size);
    return;
  }
  struct tm tmUtc;
  gmtime_r(&now, &tmUtc);
  strftime(buf, size, "%Y-%m-%dT%H:%M:%SZ", &tmUtc);
}

static void publishState(const char *type, float value, const char *unit, int decimals,
                         float value2 = 0.0f, const char *unit2 = "", int decimals2 = 0) {
  char deviceId[32];
  snprintf(deviceId, sizeof(deviceId), "%s-%s", type, config.device_uid);

  char topic[128];
  snprintf(topic, sizeof(topic), "%s/%s", config.topic_pub, deviceId);

  char ts[24], v1[16], v2[16];
  timestamp(ts, sizeof(ts));
  dtostrf(value, 1, decimals, v1);
  dtostrf(value2, 1, decimals2, v2);

  char payload[384];
  snprintf(payload, sizeof(payload),
           "{\"device_id\": \"%s\", \"timestamp\": \"%s\", \"type\": \"%s\", "
           "\"value\": %s, \"unit\": \"%s\", \"value2\": %s, \"unit2\": \"%s\", "
           "\"subscription\": \"%s\", \"status\": \"ok\", \"ip\": \"%s\"}",
           deviceId, ts, type, v1, unit, v2, unit2, config.topic_sub, netIp().c_str());

  mqttPublish(topic, payload, true);
}

// ---------------------------------------------------------------------------
// Infrared: same fields as the other types, plus the slot names. Built with
// ArduinoJson because names and status messages are free text.
// ---------------------------------------------------------------------------
static void publishInfrared(const char *status = "ok") {
  char deviceId[32];
  snprintf(deviceId, sizeof(deviceId), "%s-%s", TYPE_INFRAR, config.device_uid);
  char topic[128];
  snprintf(topic, sizeof(topic), "%s/%s", config.topic_pub, deviceId);
  char ts[24];
  timestamp(ts, sizeof(ts));

  JsonDocument doc;
  doc["device_id"]    = deviceId;
  doc["timestamp"]    = ts;
  doc["type"]         = TYPE_INFRAR;
  doc["value"]        = irLastSent();
  doc["unit"]         = "slot";
  doc["value2"]       = 0;
  doc["unit2"]        = "";
  doc["subscription"] = config.topic_sub;
  doc["status"]       = status;
  doc["ip"]           = netIp();
  irSlotNamesToJson(doc["slots"].to<JsonArray>());

  char payload[640];
  if (serializeJson(doc, payload, sizeof(payload)) >= sizeof(payload) - 1) {
    LOG("Infrared status too long: not published");
    return;
  }
  mqttPublish(topic, payload, true);
}

// ---------------------------------------------------------------------------
// Output (shared by switch and button)
// ---------------------------------------------------------------------------
static bool outputUsed() { return config.fn_switch || config.fn_button; }

static void setOutput(bool on) {
  if (!outputUsed()) return;
  digitalWrite(PIN_OUTPUT, on ? HIGH : LOW);
  digitalWrite(PIN_LED_RED, on ? HIGH : LOW);
}

bool devicesOutputState() { return outputUsed() && digitalRead(PIN_OUTPUT) == HIGH; }

static bool pulseRunning() { return s_buttonPulseEnd != 0; }

static void publishSwitch() { publishState(TYPE_SWITCH, devicesOutputState() ? 1 : 0, "state", 0); }
static void publishButton() { publishState(TYPE_BUTTON, pulseRunning() ? 1 : 0, "state", 0); }

// ---------------------------------------------------------------------------
// Sensor
// ---------------------------------------------------------------------------
const char *devicesSensorModel() {
  switch (s_sensor) {
    case SensorKind::Fake:    return "simulated";
    case SensorKind::Aht:     return "AHT10/AHT20";
    case SensorKind::Dht:     return s_dht.getModel() == DHTesp::DHT11 ? "DHT11" : "DHT22";
    case SensorKind::Missing: return "not found";
    default:                  return "";
  }
}

// Find the sensor: AHT on the I2C pins first, then DHT on PIN_SENSOR.
static void sensorBegin() {
  if (CFG_FAKE_SENSOR) {
    s_sensor = SensorKind::Fake;
  } else if (PIN_I2C_SDA >= 0 && PIN_I2C_SCL >= 0 && ahtBegin(PIN_I2C_SDA, PIN_I2C_SCL)) {
    s_sensor = SensorKind::Aht;
    // First measurement now (setup), so that the first status has a value.
    float t, h;
    if (ahtStart()) {
      delay(AHT_MEASURE_MS);
      if (ahtRead(t, h)) { s_ahtT = t; s_ahtH = h; }
    }
    s_ahtNext = millis() + AHT_PERIOD_MS;
  } else {
    // DHTesp tries a DHT22 and falls back to DHT11 when it does not answer;
    // a DHT11 needs 1 s before the first reading, which tells if one is there.
    s_dht.setup(PIN_SENSOR, DHTesp::AUTO_DETECT);
    if (s_dht.getModel() == DHTesp::DHT11) {
      delay(1100);
      s_dht.getTempAndHumidity();
    }
    // "Missing" only when nothing answered as DHT22 nor as DHT11; the
    // readings go on in any case, a failed one is sent as 0.
    s_sensor = (s_dht.getModel() == DHTesp::DHT11 && s_dht.getStatus() == DHTesp::ERROR_TIMEOUT)
               ? SensorKind::Missing : SensorKind::Dht;
  }
  if (s_sensor == SensorKind::Aht)
    LOG("Sensor: AHT10/AHT20 on I2C (SDA GPIO%d, SCL GPIO%d)", PIN_I2C_SDA, PIN_I2C_SCL);
  else if (s_sensor == SensorKind::Missing)
    LOG("Sensor: none found (no AHT on I2C, no DHT on GPIO%d)", PIN_SENSOR);
  else
    LOG("Sensor: %s on GPIO%d", devicesSensorModel(), PIN_SENSOR);
}

// AHT: one measurement every AHT_PERIOD_MS, without blocking the loop.
static void sensorLoop(uint32_t now) {
  if (s_sensor != SensorKind::Aht) return;
  if (s_ahtReadAt) {
    if ((int32_t)(now - s_ahtReadAt) < 0) return;
    float t, h;
    if (ahtRead(t, h)) { s_ahtT = t; s_ahtH = h; }
    else { s_ahtT = NAN; s_ahtH = NAN; }
    s_ahtReadAt = 0;
    s_ahtNext = now + AHT_PERIOD_MS;
  } else if ((int32_t)(now - s_ahtNext) >= 0) {
    if (ahtStart()) {
      s_ahtReadAt = now + AHT_MEASURE_MS;
      if (s_ahtReadAt == 0) s_ahtReadAt = 1;
    } else {
      s_ahtT = NAN; s_ahtH = NAN;
      s_ahtNext = now + AHT_PERIOD_MS;
    }
  }
}

// A missing or failed reading is sent as 0, as before.
static void publishSensor() {
  float t = NAN, h = NAN;
  if (s_sensor == SensorKind::Fake) {
    t = random(0, 600) / 10.0f;
    h = random(0, 1000) / 10.0f;
  } else if (s_sensor == SensorKind::Aht) {
    t = s_ahtT;
    h = s_ahtH;
  } else if (s_sensor == SensorKind::Dht || s_sensor == SensorKind::Missing) {
    TempAndHumidity th = s_dht.getTempAndHumidity();
    t = th.temperature;
    h = th.humidity;
  }
  if (isnan(t)) t = 0.0f;
  if (isnan(h)) h = 0.0f;
  publishState(TYPE_SENSOR, t, "°C", 1, h, "%RH", 1);
}

// ---------------------------------------------------------------------------
// Contact (pin LOW = closed = 1)
// ---------------------------------------------------------------------------
static void publishContact() {
  s_lastContactHigh = digitalRead(PIN_CONTACT) == HIGH;
  publishState(TYPE_CONTACT, s_lastContactHigh ? 0 : 1, "state", 0);
}

// ---------------------------------------------------------------------------
// Command execution
// ---------------------------------------------------------------------------
static void execute(const Command &cmd) {
  if (config.fn_switch && strcmp(cmd.type, TYPE_SWITCH) == 0) {
    if (cmd.value < 0) return;
    if (pulseRunning()) {                      // the switch takes over the output
      s_buttonPulseEnd = 0;
      LOG("Button pulse cancelled by the switch");
      publishButton();
    }
    setOutput(cmd.value > 0);
    LOG("Switch %s", cmd.value > 0 ? "ON" : "OFF");
    publishSwitch();
  } else if (config.fn_button && strcmp(cmd.type, TYPE_BUTTON) == 0) {
    setOutput(true);
    s_buttonPulseEnd = millis() + PULSE_MS;
    if (s_buttonPulseEnd == 0) s_buttonPulseEnd = 1;
    LOG("Button pulse started");
    publishButton();
    if (config.fn_switch) publishSwitch();
  } else if (config.fn_sensor && strcmp(cmd.type, TYPE_SENSOR) == 0) {
    if (cmd.value > 1) {
      s_statusIntervalS = cmd.value;
      LOG("Status interval set to %lu s", (unsigned long)s_statusIntervalS);
    }
    publishSensor();
  } else if (config.fn_infrared && strcmp(cmd.type, TYPE_INFRAR) == 0) {
    // value 1..IR_SLOTS: send that slot; 0 or missing: nothing to send.
    // The status is always published again, so the app gets an answer.
    const char *error = nullptr;
    if (cmd.value >= 1 && irSend((int)cmd.value, &error) == 200) {
      irTakeChanged();
      publishInfrared();
    } else if (cmd.value >= 1) {
      LOG("Infrared: slot %ld not sent (%s)", cmd.value, error);
      publishInfrared(error);
    } else {
      publishInfrared();
    }
  }
}

// ---------------------------------------------------------------------------
// Public functions
// ---------------------------------------------------------------------------
void devicesBeginLeds() {
  pinMode(PIN_LED_RED, OUTPUT);
  pinMode(PIN_LED_GREEN, OUTPUT);
  digitalWrite(PIN_LED_RED, LOW);
  digitalWrite(PIN_LED_GREEN, LOW);
}

void devicesBegin() {
  // The output pin is driven only when a switch or button uses it.
  if (outputUsed()) {
    pinMode(PIN_OUTPUT, OUTPUT);
    setOutput(false);
  }
  if (config.fn_contact) {
    pinMode(PIN_CONTACT, INPUT_PULLUP);
    s_lastContactHigh = digitalRead(PIN_CONTACT) == HIGH;
  }
  if (config.fn_sensor) sensorBegin();
}

// Status of every enabled function.
static void publishAll() {
  if (config.fn_switch) publishSwitch();
  if (config.fn_button) publishButton();
  if (config.fn_sensor)  publishSensor();
  if (config.fn_contact) publishContact();
  if (config.fn_infrared) {
    irTakeChanged();
    publishInfrared();
  }
}

void devicesOnMqttConnected() {
  publishAll();
  s_lastStatus = millis();
}

void devicesLoop() {
  const uint32_t now = millis();

  // Commands received from MQTT
  while (s_queueCount > 0) {
    Command cmd = s_queue[s_queueHead];
    s_queueHead = (s_queueHead + 1) % QUEUE_SIZE;
    s_queueCount--;
    execute(cmd);
  }

  // End of the button pulse
  if (s_buttonPulseEnd && (int32_t)(now - s_buttonPulseEnd) >= 0) {
    s_buttonPulseEnd = 0;
    setOutput(false);
    LOG("Button pulse ended");
    publishButton();
    if (config.fn_switch) publishSwitch();
  }

  // AHT measurements
  if (config.fn_sensor) sensorLoop(now);

  // Infrared slots changed from the web page (learn, clear, send)
  if (config.fn_infrared && mqttConnected() && irTakeChanged()) publishInfrared();

  // Contact change
  if (config.fn_contact) {
    bool high = digitalRead(PIN_CONTACT) == HIGH;
    if (high != s_lastContactHigh) publishContact();
  }

  // Periodic status
  if (mqttConnected() && now - s_lastStatus >= s_statusIntervalS * 1000UL) {
    s_lastStatus = now;
    publishAll();
  }
}
