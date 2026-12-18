// devices.h - the device functions (switch, button, sensor, contact,
// infrared) and the MQTT status messages.
#pragma once
#include <Arduino.h>

void devicesBeginLeds();      // LED pins (before the configuration is loaded)
void devicesBegin();          // pins and sensor of the enabled functions
void devicesLoop();           // commands, pulses, contact, periodic status
void devicesOnMqttConnected();// send the status of every enabled function

// Queue a command received from MQTT (executed in devicesLoop()).
void devicesQueueCommand(const char *deviceId, long value);

bool devicesOutputState();

// Temperature / humidity sensor found at start-up: "AHT10/AHT20", "DHT11",
// "DHT22", "simulated", or "not found" ("" when the sensor is disabled).
const char *devicesSensorModel();
