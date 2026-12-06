// ir.h - infrared receiver (code learning) and transmitter.
//
// IR_SLOTS codes are stored on LittleFS, outside the configuration file
// (a factory reset of the configuration keeps them):
//   /store/ir-slots.json   name, carrier and description of every slot
//   /store/ir-<n>.bin      raw timings of slot n (uint16_t, microseconds)
//
// Every code is captured and sent as raw timings: the whole frame of the
// remote is sent back unchanged, whatever the protocol.
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

void irBegin();               // receiver, transmitter, stored slots
void irLoop();                // frames received, learning time-out

bool irEnabled();             // false when the firmware is built without infrared

// Learning: irLearnStart() listens for IR_LEARN_TIMEOUT_S seconds; the
// first frame received is kept until it is saved, cancelled or replaced.
void irLearnStart();
void irLearnCancel();
void irLearnToJson(JsonObject out);   // state of the learning
void irSlotsToJson(JsonArray out);    // description of every slot

// Actions on a slot (1..IR_SLOTS). They return 200 on success, otherwise an
// HTTP status code with *error set to a message for the user.
int irSave(int slot, const char *name, int khz, const char **error);  // last capture -> slot
int irSend(int slot, const char **error);           // default options
// Diagnostic options of a single send.
struct IrSendOptions {
  int  markExcessUs;   // receiver correction: marks shorter, spaces longer (us)
  int  dutyPercent;    // carrier duty cycle, 10..90 (ESP32 only)
  bool loopback;       // keep the receiver on: our own signal is logged
};
IrSendOptions irDefaultSendOptions();
int irSendWith(int slot, const IrSendOptions &opt, const char **error);
// Raw timings of a slot, for diagnosis: {"slot","khz","protocol","count","raw":[...]}
int irRawToJson(int slot, JsonObject out, const char **error);
int irClear(int slot, const char **error);

// MQTT status (type "infrar"):
int  irLastSent();                    // last slot sent since start-up, 0 = none
void irSlotNamesToJson(JsonArray out);// name of every slot, "" when empty
bool irTakeChanged();                 // true once after a save, clear or send
