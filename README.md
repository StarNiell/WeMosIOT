# WeMosIOT
## IOT eXperience – device firmware

Firmware for the devices of the **IOT eXperience** home automation ecosystem. Devices join the WiFi network and talk to the server **only through MQTT**. Each device serves its own web page for configuration.

These devices were built together with **[IoteXperience](https://github.com/StarNiell/IoteXperience)**, the self-hosted home automation system they work with: web app, API server and MQTT broker. Its app shows and controls the switches, buttons, sensors, contacts and infrared remotes driven by this firmware.

> **Project status**: the firmware is being refactored in steps (see [Roadmap](#roadmap)). This document describes the **current** firmware and is updated at every step.

---

## Supported hardware

| Board | PlatformIO env | Status |
|---|---|---|
| WeMos D1 / D1 mini (ESP8266, 4 MB flash) | `d1_mini` | in service |
| ESP32-C3 (generic C series profile) | `esp32c3` | tested on ESP32-C3 SuperMini boards (infrared, AHT10) |
| ESP32-C6 (generic C series profile) | `esp32c6` | experimental, builds, not tested on hardware |

The source tree is the same for every board; the differences between the ESP8266 and ESP32 cores are isolated in `src/platform.h`. Each chip family needs its own binary.

ESP32-C3 "SuperMini" boards: the `esp32c3` environment limits the WiFi transmit power to 8.5 dBm (`-DWIFI_TX_POWER=WIFI_POWER_8_5dBm`), because on many of these boards the access point is invisible or unstable at full power. Remove the flag for C3 boards with a good antenna. If the board keeps rebooting with `invalid header: 0xffffffff`, the flash needs `board_build.flash_mode = dio` (already set).

ESP32 builds are about three times larger than ESP8266 ones (the Arduino core runs on top of ESP-IDF), so the ESP32 environments:
- use the partition table `min_spiffs.csv` (4 MB flash): two 1.875 MB app partitions, keeping OTA possible, and 128 KB of LittleFS, which is plenty for the configuration and the infrared codes. The default table (1.25 MB per app) is too small once the infrared library is included. Changing the partition table needs a USB upload and recreates the file system: configuration and infrared codes on that board are lost.
- pin the pioarduino platform to a release (Arduino core 3.3.13, ESP-IDF 5.5), so every PC builds with the same core. The `stable` download URL always fetches the newest release, which since November 2026 is core 4.x; move to a newer release on purpose and check the size reported by the build.

### Pins

Pins are defined in `src/defaults.h` and can be overridden per environment from `platformio.ini` (see [Build options](#build-options)).

| Function | D1 mini | GPIO | ESP32-C (provisional) | Notes |
|---|---|---|---|---|
| Output (relay) | D2 | 4 | 6 | used by *switch* and *button* |
| Contact input | D3 | 0 | 7 | pull-up; D3 is a boot pin on ESP8266 |
| DHT sensor | D4 | 2 | 3 | DHT11/DHT22 auto-detected; D4 is a boot pin on ESP8266 |
| AHT sensor, I2C SDA / SCL | – | – | 20 / 21 | AHT10/AHT20 powered at **3.3 V**; ESP8266: only if the build sets `PIN_I2C_SDA` / `PIN_I2C_SCL` |
| Local push button | D5 | 14 | 10 | reserved, not used yet |
| Infrared receiver | D6 | 12 | 4 | demodulating module (VS1838B, TSOP382xx...) powered at **3.3 V** |
| Infrared LED | D7 | 13 | 5 | through an NPN transistor (see [Infrared](#infrared)) |
| Red LED | D0 | 16 | 0 | output state / configuration mode |
| Green LED | D1 | 5 | 1 | network state |
| Configuration mode | D8 | 15 | 9 (BOOT button) | D8: active HIGH (3.3 V); ESP32-C: active LOW |

## Functions

Every function is built into the firmware and **switched on or off from the web page** (section *Functions*); the device restarts to apply the change. One firmware per board family serves every device, whatever is connected to it.

| Function | MQTT type | Description |
|---|---|---|
| Output: switch | `switch` | on/off output |
| Output: button | `button` | 1 s pulse on the output |
| Temperature and humidity sensor | `sensor` | temperature (°C) and humidity (%RH) |
| Contact input | `contact` | dry contact state (door, window...) |
| Infrared | `infrar` | infrared code learning and sending (see [Infrared](#infrared)) |

Switch and button drive the same output pin (relay) and can be enabled together: the app then shows two widgets for the same relay, one for each behaviour. The switch reports the output state; the button reports `1` while its pulse runs. A switch command cancels a running pulse, and the end of a pulse switches the output off.

**Sensor.** At start-up the device looks for an AHT10 / AHT20 on the I2C pins; if none answers, it uses a DHT11 / DHT22 on the DHT pin (the DHT model is detected too: connect the sensor before powering the device). The model found is shown in the status panel of the page. The AHT is measured every 10 s; a missing sensor is sent as 0.

**Devices updated from an older firmware** keep the functions they were built with (`CFG_..._ENABLED` in `platformio.ini`) until the configuration is saved from the page. A new device starts with the same build defaults (see [Build options](#build-options)).

### Infrared

The device learns the codes of a remote control and sends them again, to drive appliances without smart features (air conditioners, boilers...).

- Codes are **always captured as raw timings**: the whole frame of the remote is stored and sent back unchanged, whether or not the protocol is known. The protocol, when recognised by [IRremoteESP8266](https://github.com/crankyoldgit/IRremoteESP8266), is shown for information only.
- An air-conditioner remote sends its whole state (power, mode, temperature, fan...) at every key press, so each stored code is a complete *scene* (e.g. "cool 24 °C"), not a single key.
- `IR_SLOTS` codes (default 3) can be stored; the capture buffer holds up to 1024 timings.

Hardware:
- **Receiver**: a demodulating module (38 kHz) powered from the 3.3 V pin, output to D6. A bare IR LED or photodiode does not work as a receiver.
- **Transmitter**: D7 → 1 kΩ → base of an NPN transistor (10 kΩ pull-down from base to GND); emitter to GND; collector → series resistor → cathode of the IR LED; anode to 5 V. The series resistor sets the range: about 390 Ω ≈ 9 mA (short range), 47 Ω ≈ 75 mA, 33 Ω ≈ 100 mA (pulsed, safe for the LED).

Using the codes (section **Infrared codes** of the web page, shown when the function is enabled):
- **Learn**: the device listens for 15 s; point the remote at the receiver and press the button once. The page shows protocol, length and fingerprint of the signal; give it a name (up to 20 characters), choose the carrier frequency (38 kHz for most remotes, 36 kHz for example for Philips RC5/RC6) and press **Save code**, or press Retry.
- **Send**: sends the stored code. The receiver is paused while sending. On ESP32 the frame is generated by the RMT peripheral (hardware timing, unaffected by WiFi); on ESP8266 by software. The serial log reports the duration of every frame sent.
- **Clear**: deletes the code of the slot.

The codes are stored on LittleFS outside the configuration file, so **a factory reset from the page keeps them** (`uploadfs` erases the whole file system, codes included):
- `/store/ir-slots.json`: name, frequency and description of every slot;
- `/store/ir-<n>.bin`: raw timings of slot *n* (16-bit values, microseconds).

Every frame received is also described on the serial monitor (protocol, bits, timings, fingerprint), which helps to compare buttons.

Protocol names: codes are always stored and sent as raw timings, so the protocol name is only informative. To leave room for OTA, the `d1_mini` build decodes only common protocols (NEC, Samsung, Sony, RC5, RC6, Panasonic, LG, JVC, Sharp; the `DECODE_*` flags in `platformio.ini`): any other remote shows as "Unknown" but is learned and sent in the same way. The ESP32 builds decode every protocol of the IRremoteESP8266 library.

Over MQTT (type `infrar`) the app sends a stored code with `{"device_id": "infrar-<uid>", "value": n}` (n = slot number). The status message carries the name of every slot and the last slot sent; it is published again after every learn, clear or send, also when made from the web page (see [MQTT protocol](#mqtt-protocol)).

## Operating modes

### Normal operation
1. At power on both LEDs stay on for 2 seconds (configuration window).
2. The device joins the configured WiFi network and MQTT broker. Connections are retried in the background: the device and its web page stay responsive while the broker is unreachable.
3. If the WiFi is unreachable for 60 s, the configuration access point is opened **as well**; it closes again by itself once the WiFi is back.
4. If the device stays offline (WiFi or MQTT) for 10 minutes and nobody is connected to its access point, it restarts.

### Configuration mode (access point only)
Entered when:
- the configuration pin is activated during the 2 s window at power on (D1 mini: connect D8 to 3.3 V; ESP32-C: press BOOT), or
- **Restart in access point mode** is pressed on the web page, or
- no WiFi network has been configured yet.

The device creates the WiFi network `IOTX-<device-uid>` (e.g. `IOTX-001`) and does not connect to MQTT. While no WiFi is configured (new device, factory reset) the name is `IOTX-<chip id>` (e.g. `IOTX-A1B2C3`), because every new device has the same default uid. Its station interface stays on, so that the configuration page can list the networks in range. Firmware older than 1.5 used the name `WD1R2-REMOTE` for every device.

The password of the access point is `12345678` until a new one is set on the page (section *Access point password*). **Forgotten password**: hold the configuration pin active for 10 s after power on (both LEDs blink fast when the time is reached); the access point then starts with the default password, for that boot only, and a new password can be set.

### LEDs

| LED | State | Meaning |
|---|---|---|
| Red | on/off | output state |
| Red | steady on | configuration mode |
| Green | on | connected to the MQTT broker |
| Green | slow blink | WiFi connected, MQTT not connected |
| Green | fast blink | access point active |
| Green | off | offline |

## Web configuration

The configuration page is **always available**:

| Situation | Address |
|---|---|
| Normal operation | `http://<device IP>/` or `http://iotx-<device-uid>.local/` (mDNS) |
| Access point | `http://192.168.4.1/` |

Type `http://` explicitly: browsers that try `https://` first will not reach the device.

Every page requires a login. The user is `admin`; the default password is `iotxadmin`, which can be changed from the page itself (section *Page password*).

The page shows the state of the device (with the two LEDs as they are on the board) and lets you change:

- the Wi-Fi network, chosen from the networks in range or typed by hand (hidden networks);
- the MQTT broker;
- device ID and topics;
- the password of the page;
- the password of the access point (a warning is shown while it is the default one);
- the functions of the device.

**Save and restart** validates the values, saves them and restarts the device. Password fields left empty keep the stored password, with one exception: when you choose a different Wi-Fi network and leave its password empty, the network is treated as open.

The list of networks is filled automatically when the device has no working Wi-Fi (first configuration, access point); otherwise press **Find networks**. Each network shows its signal, whether it is secured, and which one the device is connected to.

The page also offers three device actions:

| Action | Effect |
|---|---|
| **Restart** | normal restart; in configuration mode the button reads *Restart in normal mode* |
| **Restart in access point mode** | the same as activating the configuration pin at power on: nothing is erased, and the device stays in configuration mode until you save or press *Restart in normal mode* |
| **Reset to factory settings** | erases the configuration, access point password included; the device restarts as the access point `IOTX-<chip id>` |

### Firmware update from the browser (OTA)

Section **Firmware update** of the page: choose the `firmware.bin` built for the board (`.pio/build/<environment>/firmware.bin`, e.g. `esp32c3` or `d1_mini`) and press **Update**. The device restarts with the new firmware and the page reloads by itself; the configuration and the infrared codes on LittleFS are kept. It works in normal operation and in access point mode.

- A file built for another chip is refused (the device checks the image header: ESP8266 entry point, ESP32 chip id).
- The new firmware is written to the free application area and used only when it is complete and verified: an interrupted or damaged transfer leaves the current firmware running.
- Space: ESP32-C3 has two 1.875 MB application areas. On the D1 mini (`eagle.flash.4m2m.ld`) the application area is about 1 MB and must hold the running firmware and the new one, so OTA works while the firmware stays below about 510 KB (1.5.0: about 450 KB, with the reduced infrared decoders described in [Infrared](#infrared)). The layout cannot grow without erasing the stored configuration.
- The file system (`uploadfs`) cannot be updated this way: it would erase the configuration.

The page (`web/index.html`) is compressed and **embedded in the firmware** by `tools/embed_web.py`, which PlatformIO runs before every build. Flashing the firmware updates the page; the configuration on LittleFS is not touched.

### JSON API

All endpoints require the same login as the page.

| Method | Path | Description |
|---|---|---|
| `GET` | `/api/status` | device state: firmware, uptime, free memory, Wi-Fi, access point, MQTT, active functions, output |
| `GET` | `/api/config` | configuration; passwords are never returned, `<name>-set` tells whether one is stored |
| `POST` | `/api/config` | JSON body with the keys to change; validated, saved, then the device restarts |
| `POST` | `/api/restart` | restart the device; `?mode=ap` restarts it in configuration (access point) mode |
| `POST` | `/api/reset` | erase the configuration and restart |
| `GET` | `/api/scan` | Wi-Fi networks in range, strongest first; `?refresh=1` starts a new scan. While `"scanning": true`, ask again after a second or two |
| `GET` | `/api/ir` | infrared slots (`slot`, `name`, `khz`, `empty`, `protocol`, `bits`, `timings`, `code`) and learning state |
| `POST` | `/api/ir/learn` | starts learning: the device listens for 15 s |
| `GET` | `/api/ir/learn` | learning state: `idle`, `listening` (with `remaining` seconds), `captured` (with `capture`: protocol, bits, timings, code, `truncated`) or `timeout` |
| `POST` | `/api/ir/cancel` | stops learning and discards the captured code |
| `POST` | `/api/ir/save` | saves the captured code: `{"slot": 1, "name": "Summer", "khz": 38}` |
| `POST` | `/api/ir/send` | sends a slot: `?slot=1`. Diagnostic options, for that send only: `&excess=<us>` receiver correction (marks shorter, spaces longer), `&duty=<10..90>` carrier duty cycle (ESP32), `&loopback=1` keeps the receiver on so that the device logs its own signal (e.g. reflected by a sheet of paper) |
| `GET` | `/api/ir/raw` | raw timings of a slot (`?slot=1`), in microseconds, for diagnosis |
| `POST` | `/api/ir/clear` | empties a slot: `?slot=1` |
| `POST` | `/api/update` | new firmware: multipart upload of `firmware.bin`, then restart |

Errors return `{"ok": false, "error": "<message>", "field": "<key>"}` with HTTP status 400 or 500.

### Stored configuration

The configuration is stored on LittleFS in `/store/config.json` (never served by the web server):

| Key | Description | Default |
|---|---|---|
| `config-version` | format version (current: 3) | – |
| `wifi-ssid`, `wifi-pwd` | WiFi network | – |
| `mqtt-server`, `mqtt-port` | MQTT broker (empty server = no MQTT) | –, `1883` |
| `mqtt-username`, `mqtt-pwd` | broker credentials (optional) | – |
| `device-uid` | device identifier: 1–15 letters, digits, `-`, `_` | `999` |
| `topic-sub` | commands topic | `iotx/in` |
| `topic-pub` | root of the status topics | `iotx/out` |
| `web-pwd` | password of the web page | `iotxadmin` |
| `ap-pwd` | password of the access point: 8–63 characters (added in 1.5, no new format version) | `12345678` |
| `func-switch`, `func-button`, `func-sensor`, `func-contact`, `func-infrared` | functions on (`true`) or off | build options |

Files written by firmware 1.0 (no `config-version`) are read as they are and converted at the next save. Files of version 1 and 2 have no functions: the device uses the functions it was built with, and the next save writes them as version 3. The files of the old page (`index.html`, `index.static`, `css/`, `js/`) are removed from LittleFS at start-up.

`data/store/config.json` in this repository is only a template: **never commit real credentials**.

## MQTT protocol

### Messages published by the device
Topic: `<topic-pub>/<type>-<device-uid>` (e.g. `iotx/out/switch-999`), **retained**.

```json
{
  "device_id": "switch-999",
  "timestamp": "2026-10-17T10:00:00Z",
  "type": "switch",
  "value": 1,
  "unit": "state",
  "value2": 0,
  "unit2": "",
  "subscription": "iotx/in",
  "status": "ok",
  "ip": "192.168.1.50"
}
```

| Field | Notes |
|---|---|
| `timestamp` | UTC time from NTP, ISO 8601. It is `0000-00-00T00:00:00Z` until the clock is synchronised. |
| `subscription` | topic on which the device receives its commands |
| `ip` | IP address of the device, to reach its web page |
| `value`, `value2` | for `sensor`: temperature (`°C`) and humidity (`%RH`) |
| `status` | `ok`, or for `infrar` the reason why the last command was not carried out (e.g. `The slot is empty.`) |

The `infrar` message has two differences: `value` is the last slot sent since start-up (`0` = none, `unit` = `slot`), and an extra field `slots` lists the name of every slot, `""` for an empty one:

```json
{"device_id": "infrar-999", "type": "infrar", "value": 2, "unit": "slot", "status": "ok",
 "slots": ["Summer", "Winter", "Off"], "...": "other fields as above"}
```

The value is the last code sent, not the actual state of the appliance (which can also be changed with its own remote).

The state of every enabled function is published when the device connects to the broker, and then periodically (default every 60 s).

### Online / offline status (Last Will)
Topic: `<first segment of topic-pub>/status/<device-uid>` (e.g. `iotx/status/999`), **retained**, QoS 1. It is kept outside `<topic-pub>` on purpose: IotxApp turns every message under `iotx/out/#` into a device. `device_id` is the bare uid, because the status belongs to the board, not to one function.

| When | Payload |
|---|---|
| The device connects to the broker | `{"device_id": "999", "status": "online", "ip": "192.168.1.50", "fw": "1.5.0"}` |
| The device disappears (power loss, WiFi lost) | `{"device_id": "999", "status": "offline"}`, sent by the broker as Last Will, about 20 s later (1.5 × the 15 s keep-alive) |
| Planned restart (configuration saved, firmware update, restart, reset) | the same `offline` message, published by the device before restarting |

If the broker restricts topics per user (ACL), allow the devices to publish on `iotx/status/#`.

### Commands received by the device
Topic: `<topic-sub>` (e.g. `iotx/in`). `device_id` must match `<type>-<device-uid>` exactly.

| Command | Payload |
|---|---|
| Switch on / off | `{"device_id": "switch-999", "value": 1}` / `"value": 0` |
| Button pulse | `{"device_id": "button-999"}` |
| Immediate sensor reading | `{"device_id": "sensor-999"}` |
| Reading + new status interval (s) | `{"device_id": "sensor-999", "value": 300}` |
| Send infrared slot *n* | `{"device_id": "infrar-999", "value": 2}` (`0` = nothing sent, status published again) |

## Build and upload (VS Code + PlatformIO)

1. Install VS Code and the PlatformIO IDE extension, then open this folder.
2. Libraries are installed automatically:
   - ArduinoJson 7
   - PubSubClient 2.8
   - DHT sensor library for ESPx
3. Build and flash:

| Command | Action |
|---|---|
| `pio run -e d1_mini` | build (also embeds the web page) |
| `pio run -e d1_mini -t upload` | flash the firmware: this is all an update needs |
| `pio run -e d1_mini -t uploadfs` | flash the LittleFS image built from `data/` |
| `pio device monitor` | serial monitor (115200 baud) |

`uploadfs` **replaces the stored configuration** with the template in `data/`. Use it only on a new device, never for updates.

The `d1_mini` environment uses the same flash layout as the Arduino IDE default (FS 2 MB). The configuration already stored on existing devices is therefore preserved.

## Build options

Every option below is defined in `src/defaults.h` and can be overridden per environment in `platformio.ini`:

```ini
build_flags =
    -DCFG_SENSOR_ENABLED=1
    -DDEFAULT_WEB_PWD=\"mypassword\"
```

Write each flag without spaces around `=`; text values need escaped quotes (`\"...\"`).

### Functions (`1` on, `0` off)

The functions are chosen from the web page. These flags only set the functions of a device whose configuration has none yet: a new device, or one updated from a firmware older than 1.4. All default to `0`. Current environments: `d1_mini` and `esp32c3` switch on infrared only.

| Flag | Default | Description |
|---|---|---|
| `CFG_SWITCH_ENABLED` | 0 | on/off output |
| `CFG_BUTTON_ENABLED` | 0 | 1 s pulse on the output |
| `CFG_SENSOR_ENABLED` | 0 | temperature / humidity |
| `CFG_CONTACT_ENABLED` | 0 | contact input |
| `CFG_INFRARED_ENABLED` | 0 | infrared learning / sending |
| `CFG_FAKE_SENSOR` | 0 | random sensor values, for testing (build option only) |

### Pins (GPIO numbers)

| Flag | D1 mini | ESP32-C |
|---|---|---|
| `PIN_OUTPUT` | 4 (D2) | 6 |
| `PIN_CONTACT` | 0 (D3) | 7 |
| `PIN_SENSOR` | 2 (D4) | 3 |
| `PIN_I2C_SDA` | -1 (none) | 20 |
| `PIN_I2C_SCL` | -1 (none) | 21 |
| `PIN_MANUAL` | 14 (D5) | 10 |
| `PIN_IR_RECV` | 12 (D6) | 4 |
| `PIN_IR_SEND` | 13 (D7) | 5 |
| `PIN_LED_RED` | 16 (D0) | 0 |
| `PIN_LED_GREEN` | 5 (D1) | 1 |
| `PIN_MODE` | 15 (D8) | 9 |
| `PIN_MODE_ACTIVE` | `HIGH` | `LOW` |

On the WeMos D1 in Arduino UNO format the silkscreen differs from the D1 mini: GPIO4 is marked D4/D14 and GPIO16 is marked D2.

### Defaults of the configuration

Used only when `/store/config.json` lacks the value:

| Flag | Default |
|---|---|
| `DEFAULT_MQTT_SERVER` | `""` |
| `DEFAULT_MQTT_PORT` | `1883` |
| `DEFAULT_DEVICE_UID` | `"999"` |
| `DEFAULT_TOPIC_SUB` | `"iotx/in"` |
| `DEFAULT_TOPIC_PUB` | `"iotx/out"` |
| `WEB_USER` | `"admin"` |
| `DEFAULT_WEB_PWD` | `"iotxadmin"` |
| `AP_SSID_PREFIX` | `"IOTX-"` (followed by the uid, or by the chip id while no WiFi is configured) |
| `AP_PWD` | `"12345678"` (8 to 63 characters): default password of the access point |

Timings (`WIFI_AP_FALLBACK_S`, `STATUS_INTERVAL_S`, `OFFLINE_RESTART_S`...) are set directly in `src/defaults.h`.

## Repository layout

```
platformio.ini          build environments
src/
  main.cpp              start-up, main loop, LEDs, restart guard
  defaults.h            compile-time defaults: functions, pins, timings
  platform.h            ESP8266 / ESP32 abstraction
  config.h/.cpp         configuration load/save
  net.h/.cpp            WiFi, access point, mDNS, time sync
  mqttlink.h/.cpp       MQTT connection and commands
  devices.h/.cpp        device functions and status messages
  aht.h/.cpp            AHT10 / AHT20 sensor (I2C)
  ir.h/.cpp             infrared receiver and transmitter
  web.h/.cpp            web server and JSON API
  web_assets.h          generated from web/index.html (not in git)
web/index.html          configuration page (embedded in the firmware)
tools/embed_web.py      compresses the page into src/web_assets.h
data/store/config.json  configuration template for new devices (uploadfs)
```

## Roadmap

| Step | Content | Status |
|---|---|---|
| 0 | Minimal fixes (compile error, invalid `config.json`, credentials removed) | done |
| 1 | PlatformIO, modular structure, non-blocking loop, web server always on, automatic access point, mDNS, IP in the payload | done |
| 2 | JSON API and new configuration page (password editable, automatic restart) | done |
| 3 | WiFi network selection from a scan | **done** |
| 4 | Functions and pins configurable from the web page ("Advanced" section) | functions done (4a); pins (4b) and timings (4c) on hold |
| 5 | Smart features (see below) | firmware update from the browser, online/offline status, access point name and password done |
| 6 | Remaining fixes and clean-up | |

Brought forward because it was needed sooner: **infrared** learning and sending, from the web page and over MQTT (type `infrar`) — done. Next for infrared: more slots, codes generated per brand / model.

Smart features planned for step 5:
- captive portal
- status panel
- firmware update from the browser (OTA) — **done**
- unique access point name and editable access point password — **done**
- test buttons
- local push button
- state restore after a power loss
- online/offline status (MQTT Last Will) on `iotx/status/<uid>` — **done**

The MQTT format stays compatible with [IotxApp](https://github.com/StarNiell/IoteXperience/tree/main/IotxApp); it will be revised together with the [IoteXperience](https://github.com/StarNiell/IoteXperience) server.
