# HyphenOS

**HyphenOS** is the firmware foundation of the **Hyphen Ecosystem** — built for real-time, always-ready, field-deployed IoT systems for **environmental sensing and interactive monitoring**.

Our long-term goal is simple to say and hard to do:

> **Never fail. Never hang. Never miss a measurement. Always recover.**

While we haven’t yet achieved “never fail” in the absolute sense (no IoT OS in the world truly has), **this remains our primary engineering objective**. Every subsystem in HyphenOS is designed to recover, reconnect, self-heal, and continue sensing with the **lowest possible downtime**, especially in **resource-limited, remote, or disaster-prone deployments**.

HyphenOS is optimized for use with **Hyphen Command Center**, but it is **fully usable independently**.  
To enable remote control, telemetry, OTA updates, and device configuration, **HyphenOS requires HyphenConnect**.

---

## Features

- 🛰️ **IoT firmware optimized for field deployments**
- 🔁 **Auto-reconnect & self-recovery networking**
- 📡 **WiFi + Cellular (SIM7600) hybrid connectivity**
- 🔒 **Secure MQTT with TLS (device, private key, and CA pinned)**
- 🔧 **Real-time variable and function remote access (HyphenConnect)**
- 🌍 **Fleet-wide OTA (cloud or local flash)**
- 📡 **Environmental sensor support + forwarder pipelines**
- ⚡ **Non-blocking architecture with optional threaded mode**
- 🧭 Designed for **flood, hydrology, climate and early-warning systems**

---

# Architecture Overview

Hyphen Ecosystem Overview

```
Hyphen Ecosystem Overview

+-----------------------+            +----------------------------+
|   Hyphen Command      |            |    External Services       |
|       Center          |            | (Dashboards, Databases,    |
|  - Device Fleet Mgmt  |   MQTT     |  Alerts, Integrations)     |
|  - OTA Updates        | <------->  |                            |
|  - Telemetry Viewer   |   HTTPS    |  (via Forwarders/Decoders) |
+----------+------------+            +-------------+--------------+
           |                                           ^
           |                                           |
           v                                           |
+----------+------------+                              |
|     Hyphen Connect     |                             |
|  (Client Networking)   |                             |
|  - Secure MQTT Auth    |                             |
|  - Session Handling    |                             |
|  - WiFi / Cellular     |                             |
+----------+------------+                              |
           |                                           |
           v                                           |
+----------+------------+                              |
|        HyphenOS        |                             |
|  (Embedded Runtime)    |                             |
|  - Sensor Drivers      |                             |
|  - Control Loops       |                             |
|  - OTA + Watchdogs     |                             |
|  - Non-blocking Core   |                             |
+-----------------------+------------------------------+
```

### Sequence of Operation

1. Device boots → HyphenOS starts.
2. HyphenConnect initializes WiFi or Cellular.
3. Secure MQTT handshake occurs using device certificates.
4. Device registers itself with Command Center.
5. Command Center can now:
   - Send function calls
   - Request variables
   - Push OTA firmware
   - Stream telemetry
6. Optional: Forwarders + Decoders route data to other systems using Command Center.

### Smaller messages

Readings and heartbeats go out as JSON. Call the function `setMessagePack` with `1` and they go out
as [MessagePack](https://msgpack.org) on the same topics, which is about a quarter smaller. The
device remembers it, the variable `messagePack` tells it, and `0` goes back to JSON.

The API of Hyphen Command Center reads both from version 2.0.2, so update that first. Numbers of up
to six digits arrive exactly as in JSON.

### What belongs to one board

The id, the certificates, the broker, the WiFi and the other settings of a board are also kept
outside the firmware, in a record at the end of the file area. It is written twice, with checksums,
and stays when the firmware is updated. A new firmware writes it only after it has reached the
server, so that going back to the one before always works.

With that, one firmware can serve all boards: built without `DEVICE_PUBLIC_ID` and without the
device's certificates, it takes everything from the record. The heartbeat says in `sys.own` whether
a board has its record. Built for one board, as below, HyphenOS works as before. The last 32 KB of
the file area belong to the record, so keep no files of your own there.

### Other settings over the air

The WiFi, the APN and a few more settings can change over the air without new firmware, with the
function `changeSettings`. The board restarts and tries them. When it reaches the server, they
stay. When it doesn't within 30 minutes, when it only gets online through another WiFi, or when it
restarts before that is known, it goes back to the ones it had. So a typing mistake can't cut a
board off.

The order has to be signed like the one for an update, and looks like this inside:

```json
{"order": "<an id without spaces>", "device": "<id of the board>", "values": {"wifi_ssid": "...", "wifi_pass": "..."}}
```

The values that can change are `wifi_ssid`, `wifi_pass`, `apn`, `connection`, `ap`, `ap_pass`,
`cam_host`, `cam_port`, `wss_host`, `wss_port`, `wss_path` and `wss_insecure`. The id, the
certificates, the key and the server can't: nobody could tell the board to come back. Nor can the
PIN of the SIM card, because three wrong tries lock the card until
somebody enters its PUK.

| Answer | Meaning |
| --- | --- |
| `1` | taken, the board restarts |
| `-1` | not readable, or not signed by your server |
| `-2` | one of the values can't be set, so none is changed |
| `-3` | other settings or a new firmware are on trial |
| `-4` | the board doesn't have its record yet |
| `-5` | it couldn't be saved |

How it went is in `sys.set` of every heartbeat afterwards, and the first one comes at once:
`<order> trial`, `<order> kept`, or `<order> back` with the reason (`wifi`, `offline` or `restart`).
`<order> kept unused` means that the board is online in another way, over the modem for example, so
nobody knows yet whether the new value works.

`setApn` changes the APN alone and takes it as plain text. It is meant for the app: a board with a
wrong APN is offline, so somebody has to stand next to it, over Bluetooth. It is tried in the same
way, has the same answers, and appears in `sys.set` as `apn-<number>`. Leave the board switched on
until it is online, because a restart brings the old APN back.

The heartbeat says in `sys.apn` which APN the modem gets, also while the board is on WiFi.

What counts is what was changed last. An APN that was set on the board stays through updates, until
the board is flashed with another one than the time before.

### Where it is

`getPosition` looks for the place of the board with the GPS of its modem, and answers at once: `1` it
is looking, `-1` it has no modem or is set to WiFi only, `-2` it is taking new firmware. It looks for up to 3 minutes,
next to the connection and the readings, also when the board is online over WiFi. Then it switches GPS
off again and sends a heartbeat. That one and every heartbeat until the next restart say how it went:

```json
{"sys": {"gps": {"at": 1798848212, "lat": 1.234567, "lng": 2.345678, "alt": 149, "sat": 23, "hdop": 0.6}}}
```

`alt` is its elevation in metres above the sea. Trust it only with 16 satellites or more: indoors it can be off by
50 metres, whatever `hdop` says. Command Center only uses it then when somebody accepts it. Under the open sky it is a rough value too: five searches
at one place gave 143 to 162 metres. Where that matters, measure the elevation another way and type it in. When the board found nothing it says
`{"at": 1798848212, "found": false}`. GPS needs its own antenna in the GNSS socket of the modem, and a view of the sky.
Mind which side is up: the ceramic one, often white with a small bump in the middle. The metal side shields it. In the
same closed enclosure one board heard 13 and 14 satellites with the metal side up, and 17 later with the ceramic side up.

### While it updates

A download takes about 7 minutes over the modem. The board goes on measuring and sending its
readings meanwhile, and says how far it is on `Hy/Config/OTA/ack/<id>`. The download has a
connection of its own next to the one to the server, and takes turns with the main loop: a sensor
that answers with timed pulses, such as one on SDI-12, can't be heard while the chip writes to its
flash. What would get in the way of the download waits until it is over: restarts, switching the
radio off to save power, the heartbeat, GPS, Bluetooth and pictures of an IP camera. This needs
HyphenConnect 1.5.0 or later.

When the connection breaks off, the board says `{"status":"waiting","progress":43,"error":"..."}` and
tries again after 5, 15 and 30 seconds, and then every minute while it is in touch with the server. It
asks the web server for the rest only (`Range: bytes=991852-`). A server that doesn't know this
sends the whole file, and the board starts from the beginning, three times at most. The checksum is
still checked over the whole file, so parts that don't belong together are never started. While the
board waits it takes a restart or a newer order, which replaces the one that waits.

It gives up after one hour (`HYPHEN_OTA_TOTAL_MS`), when the server refuses the file, or after five tries
without a single byte of it. Then it goes on with the firmware it has. A restart in the middle
also starts the next update from the beginning.

### The finished firmware

That one firmware for all boards is `platformio.firmware.ini`. GitHub builds it, a person approves
it, and it gets signed. A board checks the signature before it downloads the file and the checksum
before it starts it. Once it runs on a board, files without a signature are refused over the air;
over USB everything works as before. How it works, and how to set it up with your own keys:
[docs/signed-firmware.md](docs/signed-firmware.md).

# Getting Started (Quick Flash Guide)

User Hyphen Command Center to Flash your device

Or:

1. Install Requirements

- VS Code
- PlatformIO Extension
- Git

```bash
git clone https://github.com/similie/hyphen-os.git
cd hyphen-os
```

## Certificate Setup

To connect manually (outside of Hyphen Command Center), place your MQTT certificates here:

- src/certs/root-ca.pem
- src/certs/device-cert.pem
- src/certs/private-key.pem

These filenames **must** match exactly.  
You may optionally include a chain root such as Let's Encrypt:

- src/certs/isrgrootx1.pem

## (If using Hyphen Command Center, these are provisioned for you automatically.)

## PlatformIO Build Configuration

> **Note:** This file is **not included in the repo**.  
> Hyphen Command Center generates it automatically.  
> If building manually, create `platformio.ini` similar to:

```ini
[env:esp32dev]
platform = espressif32@6.12.0
board = esp32dev
framework = arduino
monitor_speed = 115200
upload_speed = 921600
board_upload.flash_size = 16MB
board_build.partitions = part_16mb_app.csv
monitor_filters = esp32_exception_decoder

board_build.embed_txtfiles =
  src/certs/root-ca.pem
  src/certs/device-cert.pem
  src/certs/private-key.pem
  src/certs/isrgrootx1.pem

lib_deps =
  guernica0131/HyphenConnect@^1.5.0
  https://github.com/similie/Arduino-SDI-12.git#v2.3.3
  emanuelefeola/ArduinoHttpClient@^0.5.0
  ArduinoJson@^7.4.2
  https://github.com/similie/Adafruit-VC0706-Serial-Camera-Library
  greiman/SdFat@^2.2.3
  adafruit/Adafruit INA219

build_flags =
  -D CORE_DEBUG_LEVEL=ARDUHAL_LOG_LEVEL_VERBOSE
  -D CELLULAR_APN="{apn}"
  -D GSM_SIM_PIN="{sim_pin}"
  -D MQTT_IOT_ENDPOINT="{mqtt_endpoint}"
  -D MQTT_IOT_PORT={mqtt_port}
  -D DEVICE_PUBLIC_ID="{unique-id-on-network}"
  -D CONNECTION_TYPE={connection_type}
  -D TINY_GSM_MODEM_SIM7600
  -D LED_PIN=14
  -D UART_BAUD=115200
  -D CELLULAR_PIN_TX=27
  -D CELLULAR_PIN_RX=26
  -D CELLULAR_POWER_PIN_AUX=4
  -D CELLULAR_POWER_PIN=25
  -D DEFAULT_WIFI_SSID="{wifi_ssid}"
  -D DEFAULT_WIFI_PASS="{wifi_pass}"
  -D MQTT_TOPIC_BASE="{topic_base}"
  -D MQTT_MAX_PACKET_SIZE=2048
  -D OTA_ALLOWED_HOSTS="hyphen-api.similie.com,api.hyphen.systems"
  -D MQTT_KEEP_ALIVE_INTERVAL=300
  -D MQTT_KEEP_ALIVE_INTERVAL_LOOP_OFFSET=0.04
  -D MQTT_SOCKET_TIMEOUT=20
  -D HYPHEN_THREADED
  -D NETWORK_MODE=2
  -D CONFIG_SPIRAM_USE_CAPS_ALLOC=1
  -D DISABLE_FS_H_WARNING
  -D BOARD_HAS_PSRAM
  -D BUILD_TIMESTAMP=$UNIX_TIME
```

```mermaid
flowchart TD
  CC[Hyphen Command Center] <--> MQTT((Secure MQTT Broker))
  MQTT <--> HC[HyphenConnect]
  HC <--> OS[HyphenOS]
  OS --> Sensors[(Sensors / Actuators)]
  CC --> Forwarders --> External[(External Systems)]
```

# ROADMAP

| Feature / Goal                        | Status      | Description                                                                 |
| ------------------------------------- | ----------- | --------------------------------------------------------------------------- |
| Self-Healing "Never Fail" Runtime     | In Progress | Core architecture focused on recovery and uptime in remote deployments.     |
| Local + Cloud OTA Updates             | Stable      | OTA supported over WiFi and Cellular with authenticated update validation.  |
| Finished, Signed Firmware             | Beta        | One file for all boards, built by GitHub, checked by the board.             |
| Unified Sensor + Peripheral Framework | Active      | Supports SDI-12, I2C, analog, GPS, cameras, storage, and expansion modules. |
| Hybrid Networking (WiFi + Cellular)   | Stable      | Automatic fallback, reconnection, and adaptive network recovery.            |
| Dual-SIM / Roaming Support            | Planned     | Intended for deployments across roaming or cross-border networks.           |
| Edge Analytics & TinyML Support       | Planned     | Lightweight inference for environmental anomaly and trend detection.        |
| Full Power-Cycle + Watchdog Hardening | In Progress | Goal: multi-year uptime with no manual physical resets.                     |

HyphenOS is built for real-world reliability in remote environments, and we welcome contributions that move us closer to resilient and self-recovering field deployments.

Ways to contribute:

- Report real-world reliability issues and reconnection edge cases.
- Submit improvements to stability, watchdog logic, and network recovery.
- Add sensor driver integrations (SDI-12, I2C, RS-485, Modbus, analog).
- Contribute improvements to power management and low-power modes.
- Improve documentation, examples, deployment workflows, or field practices.
- Share PCB, shielding, antenna, or enclosure improvements for harsh environments.

To contribute:

1. Fork the repository
2. Create a feature branch
3. Submit a pull request with a clear explanation of the change

# License

This project is released under the MIT License.
You are free to use, modify, adapt, and integrate it into your own systems — commercial or otherwise — with attribution.

---

## Related Repositories

| Package / Repo                | Description                                                                                                                                 | Technology           | Link                                                 |
| ----------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------- | -------------------- | ---------------------------------------------------- |
| **HyphenConnect**             | Manages WiFi/Cellular connectivity, MQTT connections, device function calls, and remote variables. Powers firmware communications.          | C++ (ESP32/MCU)      | https://github.com/similie/hyphen-connect            |
| **Hyphen Command Center**     | Web UI for managing your entire device fleet, performing OTA updates, monitoring telemetry, configuring profiles, and provisioning devices. | SvelteKit (Web UI)   | https://github.com/similie/hyphen-command-center     |
| **Hyphen Command Center API** | REST API that backs the Command Center UI. Fleet management, auth, telemetry, devices, profiles, provisioning flows.                        | Node.js / TypeScript | https://github.com/similie/hyphen-command-center-api |
| **Hyphen Elemental**          | The hardware schematics Similie uses to for our Hyphen Elemental 4 line of Products.                                                        | PCB Design           | https://github.com/similie/hyphen-elemental          |
| **Ellipsies**                 | Backend engine powering Command Center API: multi-tenant models, orchestration, permissions, and business logic layer.                      | Node.js / TypeScript | https://github.com/similie/ellipsies                 |

### About Similie

[Similie](https://similie.com) is a technology company based out of Timor-Leste, dedicated to developing innovative solutions that support international development initiatives and climate-change adaption. Our mission is to harness the power of technology to drive positive change and improve lives around the world. With a focus on sustainability, community engagement, and social impact, we strive to create products and services that make a real difference in people's lives.
