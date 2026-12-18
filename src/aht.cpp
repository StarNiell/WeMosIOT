// aht.cpp - AHT10 / AHT20 driver, written against the datasheets (no library).
//
//   status byte   bit 7 = busy, bit 3 = calibration loaded
//   initialise    AHT10: 0xE1 0x08 0x00   AHT20: 0xBE 0x08 0x00
//   measure       0xAC 0x33 0x00, then read 6 bytes after ~80 ms:
//                 status, 20 bits humidity, 20 bits temperature
#include "aht.h"

#include <Wire.h>

#include "log.h"

static const uint8_t AHT_ADDR = 0x38;

static bool writeCommand(uint8_t a, uint8_t b, uint8_t c) {
  Wire.beginTransmission(AHT_ADDR);
  Wire.write(a);
  Wire.write(b);
  Wire.write(c);
  return Wire.endTransmission() == 0;
}

// Status byte, or -1 if the sensor does not answer.
static int readStatus() {
  if (Wire.requestFrom(AHT_ADDR, (uint8_t)1) != 1) return -1;
  return Wire.read();
}

static bool calibrated() {
  const int st = readStatus();
  return st >= 0 && (st & 0x08);
}

bool ahtBegin(int sda, int scl) {
  Wire.begin(sda, scl);
  Wire.setClock(100000);

  Wire.beginTransmission(AHT_ADDR);
  if (Wire.endTransmission() != 0) {
#if defined(ESP32)
    Wire.end();                    // pins free again for other uses
#endif
    return false;
  }

  // Most sensors come up calibrated; otherwise load the calibration with the
  // AHT10 command, then with the AHT20 one (each chip ignores the other's).
  if (!calibrated()) {
    writeCommand(0xE1, 0x08, 0x00);
    delay(10);
  }
  if (!calibrated()) {
    writeCommand(0xBE, 0x08, 0x00);
    delay(10);
  }
  if (!calibrated()) LOG("AHT sensor: calibration not confirmed, readings may be wrong");
  return true;
}

bool ahtStart() {
  return writeCommand(0xAC, 0x33, 0x00);
}

bool ahtRead(float &temperature, float &humidity) {
  uint8_t d[6];
  if (Wire.requestFrom(AHT_ADDR, (uint8_t)6) != 6) return false;
  for (uint8_t i = 0; i < 6; i++) d[i] = Wire.read();
  if (d[0] & 0x80) return false;   // still measuring

  const uint32_t rawH = ((uint32_t)d[1] << 12) | ((uint32_t)d[2] << 4) | (d[3] >> 4);
  const uint32_t rawT = ((uint32_t)(d[3] & 0x0F) << 16) | ((uint32_t)d[4] << 8) | d[5];
  humidity    = rawH * 100.0f / 1048576.0f;
  temperature = rawT * 200.0f / 1048576.0f - 50.0f;
  return true;
}
