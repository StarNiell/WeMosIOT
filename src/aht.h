// aht.h - AHT10 / AHT20 temperature and humidity sensor (I2C, address 0x38).
//
// A measurement takes about 80 ms: ahtStart() starts it, ahtRead() collects
// it at least AHT_MEASURE_MS later, so the main loop is never blocked.
#pragma once
#include <Arduino.h>

static const uint32_t AHT_MEASURE_MS = 80;

// Start the I2C bus on the given pins and look for the sensor.
// Returns false (and releases the bus where possible) when there is none.
bool ahtBegin(int sda, int scl);

// Start a measurement. Returns false if the sensor does not answer.
bool ahtStart();

// Read the measurement started by ahtStart(). Returns false if the sensor
// does not answer or is still busy.
bool ahtRead(float &temperature, float &humidity);
