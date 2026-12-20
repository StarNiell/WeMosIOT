// defaults.h - compile-time defaults of the firmware.
//
// Every value guarded by #ifndef can be overridden from platformio.ini
// (build_flags = -DNAME=value) without touching the sources.
#pragma once

// ---------------------------------------------------------------------------
// Firmware identity
// ---------------------------------------------------------------------------
#define FW_NAME     "IOT eXperience"
#define FW_VERSION  "1.5.0"

// ---------------------------------------------------------------------------
// Features
// Every function is built into the firmware and switched on or off from the
// web page (stored in /store/config.json). The values below only apply to a
// configuration saved by an older firmware, which has no functions: such a
// device keeps the functions it was built with. All off by default;
// platformio.ini sets them per environment (-DCFG_..._ENABLED=1).
// CFG_FAKE_SENSOR stays a build option (test firmware only).
// ---------------------------------------------------------------------------
#ifndef CFG_SWITCH_ENABLED
#define CFG_SWITCH_ENABLED    0   // on/off output driven by MQTT
#endif
#ifndef CFG_BUTTON_ENABLED
#define CFG_BUTTON_ENABLED    0   // pulse on the output driven by MQTT
#endif
#ifndef CFG_SENSOR_ENABLED
#define CFG_SENSOR_ENABLED    0   // temperature / humidity: AHT10/AHT20 or DHT11/DHT22
#endif
#ifndef CFG_FAKE_SENSOR
#define CFG_FAKE_SENSOR       0   // random sensor values, for testing
#endif
#ifndef CFG_CONTACT_ENABLED
#define CFG_CONTACT_ENABLED   0   // dry contact input (door, window...)
#endif
#ifndef CFG_INFRARED_ENABLED
#define CFG_INFRARED_ENABLED  0   // infrared code learning and sending
#endif

// ---------------------------------------------------------------------------
// Pins (GPIO numbers)
// ---------------------------------------------------------------------------
#if defined(ESP8266)
  // WeMos D1 / D1 mini
  #ifndef PIN_OUTPUT
  #define PIN_OUTPUT       4    // D2  relay / output
  #endif
  #ifndef PIN_CONTACT
  #define PIN_CONTACT      0    // D3  contact input (boot pin: must not be LOW at power on)
  #endif
  #ifndef PIN_SENSOR
  #define PIN_SENSOR       2    // D4  DHT data (boot pin)
  #endif
  // AHT10 / AHT20 (I2C): no free pair of pins on the D1 mini yet, so the
  // sensor is looked for only when the build sets both pins.
  #ifndef PIN_I2C_SDA
  #define PIN_I2C_SDA      -1
  #endif
  #ifndef PIN_I2C_SCL
  #define PIN_I2C_SCL      -1
  #endif
  #ifndef PIN_MANUAL
  #define PIN_MANUAL       14   // D5  local push button (not used yet)
  #endif
  #ifndef PIN_IR_RECV
  #define PIN_IR_RECV      12   // D6  infrared receiver module output (power it at 3.3 V)
  #endif
  #ifndef PIN_IR_SEND
  #define PIN_IR_SEND      13   // D7  infrared LED driver (base of an NPN transistor)
  #endif
  #ifndef PIN_LED_RED
  #define PIN_LED_RED      16   // D0  output state / configuration mode
  #endif
  #ifndef PIN_LED_GREEN
  #define PIN_LED_GREEN    5    // D1  network state
  #endif
  #ifndef PIN_MODE
  #define PIN_MODE         15   // D8  configuration mode request (external pull-down)
  #endif
  #ifndef PIN_MODE_ACTIVE
  #define PIN_MODE_ACTIVE  HIGH // D8 to 3.3V requests configuration mode
  #endif
#elif defined(ESP32)
  // Generic ESP32 C series profile (C3 / C6 / C5).
  // Uses only GPIOs that are neither strapping, flash nor USB pins on these
  // chips. PROVISIONAL: pins will be configurable from the web page.
  #ifndef PIN_OUTPUT
  #define PIN_OUTPUT       6
  #endif
  #ifndef PIN_CONTACT
  #define PIN_CONTACT      7
  #endif
  #ifndef PIN_SENSOR
  #define PIN_SENSOR       3    // DHT data
  #endif
  // AHT10 / AHT20 (I2C). GPIO20 / GPIO21 are the UART0 pins, free when the
  // serial runs on the native USB (the boot messages still toggle GPIO21).
  #ifndef PIN_I2C_SDA
  #define PIN_I2C_SDA      20
  #endif
  #ifndef PIN_I2C_SCL
  #define PIN_I2C_SCL      21
  #endif
  #ifndef PIN_MANUAL
  #define PIN_MANUAL       10
  #endif
  // GPIO4 / GPIO5: free on the C3; secondary strapping pins (JTAG / SDIO
  // selection) on the C6, harmless with an idle-high receiver and a
  // pulled-down transmitter.
  #ifndef PIN_IR_RECV
  #define PIN_IR_RECV      4
  #endif
  #ifndef PIN_IR_SEND
  #define PIN_IR_SEND      5
  #endif
  #ifndef PIN_LED_RED
  #define PIN_LED_RED      0
  #endif
  #ifndef PIN_LED_GREEN
  #define PIN_LED_GREEN    1
  #endif
  #ifndef PIN_MODE
  #define PIN_MODE         9    // BOOT button on most boards (press after power on)
  #endif
  #ifndef PIN_MODE_ACTIVE
  #define PIN_MODE_ACTIVE  LOW
  #endif
#else
  #error "Unsupported platform: only ESP8266 and ESP32 are supported"
#endif

// ---------------------------------------------------------------------------
// Configuration defaults (used when /store/config.json lacks a value)
// ---------------------------------------------------------------------------
#ifndef DEFAULT_MQTT_SERVER
#define DEFAULT_MQTT_SERVER  ""
#endif
#ifndef DEFAULT_MQTT_PORT
#define DEFAULT_MQTT_PORT    1883
#endif
#ifndef DEFAULT_DEVICE_UID
#define DEFAULT_DEVICE_UID   "999"
#endif
#ifndef DEFAULT_TOPIC_SUB
#define DEFAULT_TOPIC_SUB    "iotx/in"
#endif
#ifndef DEFAULT_TOPIC_PUB
#define DEFAULT_TOPIC_PUB    "iotx/out"
#endif
#ifndef WEB_USER
#define WEB_USER             "admin"      // user name of the web pages
#endif
#ifndef DEFAULT_WEB_PWD
#define DEFAULT_WEB_PWD      "iotxadmin"  // default password of the web pages
#endif

// ---------------------------------------------------------------------------
// Access point used for configuration
// ---------------------------------------------------------------------------
// Name: "<AP_SSID_PREFIX><device uid>" (e.g. IOTX-001), or
// "<AP_SSID_PREFIX><chip id>" (e.g. IOTX-A1B2C3) while no WiFi is configured,
// so that new devices, which all have the same default uid, differ.
#ifndef AP_SSID_PREFIX
#define AP_SSID_PREFIX       "IOTX-"
#endif
// Default password, used until one is set from the web page ("ap-pwd"),
// and for one boot when the configuration request is held for
// AP_PWD_RESET_HOLD_MS (forgotten password).
#ifndef AP_PWD
#define AP_PWD               "12345678"   // 8 to 63 characters
#endif
#define AP_PWD_RESET_HOLD_MS    10000UL

// ---------------------------------------------------------------------------
// Infrared
// Codes are always captured and sent as raw timings (the whole frame of the
// remote, e.g. power + mode + temperature of an air conditioner); the
// protocol, when recognised, is shown for information only.
// ---------------------------------------------------------------------------
#ifndef IR_SLOTS
#define IR_SLOTS                3       // number of stored codes
#endif
#ifndef IR_CARRIER_KHZ
#define IR_CARRIER_KHZ          38      // default carrier frequency when sending
#endif
#ifndef IR_MARK_EXCESS_US
#define IR_MARK_EXCESS_US       0       // receiver correction when sending (us): the
                                        // receiver lengthens marks and shortens spaces
#endif
#define IR_LEARN_TIMEOUT_S      15UL    // learning: time to press the remote button
#define IR_CAPTURE_BUFFER       1024    // max timings of one capture (long A/C frames)
#define IR_CAPTURE_TIMEOUT_MS   50      // silence that ends a capture: keeps the
                                        // frames of multi-frame A/C codes together

// ---------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------
#define BOOT_WINDOW_MS          2000UL  // window to request configuration mode
#define WIFI_AP_FALLBACK_S      60UL    // without WiFi for this long -> open the AP
#define WIFI_RETRY_MS           30000UL // WiFi retry period while the fallback AP is open
#define AP_CLOSE_AFTER_MS       60000UL // close the fallback AP after WiFi is back for this long
#define MQTT_RETRY_MS           5000UL  // pause between MQTT connection attempts
#define OFFLINE_RESTART_S       600UL   // offline (WiFi or MQTT) for this long -> restart (0 = never)
#define STATUS_INTERVAL_S       60UL    // default period of the status messages
#define PULSE_MS                1000UL  // button / infrared pulse length
#define AHT_PERIOD_MS           10000UL // AHT10/AHT20: one measurement every 10 s
                                        // (the last one is sent with the status)
#define NTP_SERVER_1            "pool.ntp.org"
#define NTP_SERVER_2            "time.google.com"
