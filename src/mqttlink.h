// mqttlink.h - connection to the MQTT broker (non blocking).
#pragma once
#include <Arduino.h>

// Called for every valid command addressed to the commands topic.
// deviceId: "<type>-<uid>"; value: -1 when missing.
using MqttCommandHandler = void (*)(const char *deviceId, long value);
using MqttConnectedHandler = void (*)();

void mqttBegin(MqttCommandHandler onCommand, MqttConnectedHandler onConnected);
void mqttLoop();
bool mqttConnected();
// Publishes "offline" on the availability topic and disconnects: call it
// before a planned restart (the broker sends the Last Will only when the
// connection is lost).
void mqttGoOffline();
bool mqttPublish(const char *topic, const char *payload, bool retained = true);
