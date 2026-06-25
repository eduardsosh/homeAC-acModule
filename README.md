# ac_turn_on

ESP32 firmware that controls a **Panasonic AC32** air conditioner over MQTT using
an IR blaster. The ESP32 subscribes to `ac/command`, applies the requested
settings, fires the IR signal, and publishes the resulting state back to
`ac/status`. A physical button and a couple of status LEDs make it usable
standalone too.

## Features

- **MQTT control** of power, temperature, mode and fan over a local broker.
- **Deterministic power** despite the AC32's toggle-only protocol — the firmware
  tracks the believed on/off state and toggles only when the desired state
  differs. The belief is persisted to NVS so it survives reboots/power loss.
- **`resync`** to correct the tracked state after using the physical remote
  (no IR sent).
- **Manual toggle button** that works offline (IR is local).
- **Safety auto-off**: if WiFi or the broker drops, the AC is switched off so it
  is never left running uncontrolled.
- **Availability via LWT** (`ac/lwt` = `online`/`offline`) so a dashboard knows
  whether the device is alive.
- **Status LEDs** for connection state, IR activity, and believed AC power.

## Hardware

| Function | GPIO | Notes |
|---|---|---|
| IR LED (blaster) | 4 | `kIrLed` |
| Status LED | 2 | Connection / activity (`LED_PIN`) |
| AC-power LED | 18 | Solid on = AC believed ON (`AC_LED_PIN`) |
| Toggle button | 5 | Wired GPIO 5 → button → GND, internal pull-up (active-low) |

## Build & flash

Built and flashed from the **Arduino IDE**. Install the board package `esp32`
by Espressif, then the libraries below via the Library Manager (or
`arduino-cli lib install`):

- `IRremoteESP8266` — IR send/receive (`IRPanasonicAc32`)
- `PubSubClient` — MQTT client
- `ArduinoJson` — JSON parsing/serialisation

### Configure credentials

WiFi credentials and the broker IP live in `secrets.h`, which is git-ignored.
Copy the template and fill in your values:

```bash
cp secrets.example.h secrets.h
```

```c
#define WIFI_SSID     "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#define MQTT_SERVER   "192.168.0.213"
```

## Usage

Quick start (Mosquitto client tools):

```bash
# Turn ON: cool, 22°C, auto fan
mosquitto_pub -h 192.168.0.213 -t 'ac/command' \
  -m '{ "power": true, "temp": 22, "mode": "cool", "fan": "auto" }'

# Turn OFF
mosquitto_pub -h 192.168.0.213 -t 'ac/command' -m '{ "power": false }'

# Watch reported state
mosquitto_sub -h 192.168.0.213 -t 'ac/status' -v
```

See **[USAGE.md](USAGE.md)** for the full topic/command reference, accepted
values, resyncing, and troubleshooting.

## Source layout

The Arduino IDE compiles these as a single translation unit:

| File | Responsibility |
|---|---|
| `ac_turn_on.ino` | `setup()` / `loop()` — wires the subsystems together |
| `networking.ino` | WiFi + MQTT connect/reconnect, MQTT callback, IR send, power-state tracking |
| `led_status.ino` | Non-blocking status-LED state machine; `acLedSet()` drives the AC-power LED |
| `button.ino` | Debounced manual toggle button |
| `led_status.h` | `LedState` enum shared between files |

For deeper architecture notes (data flow, power-state tracking, LED codes) see
[CLAUDE.md](CLAUDE.md).
