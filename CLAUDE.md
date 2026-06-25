# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project overview

ESP32 firmware that controls a Panasonic AC32 air conditioner via IR blaster over MQTT. The ESP32 subscribes to `ac/command`, applies the requested settings, fires the IR signal, and publishes the resulting state back to `ac/status`.

## Build & flash

Building and flashing is done by the user in the Arduino IDE.

## Required libraries

Install via Arduino Library Manager or `arduino-cli lib install`:

- `IRremoteESP8266` — IR send/receive (provides `IRPanasonicAc32`)
- `PubSubClient` — MQTT client
- `ArduinoJson` — JSON parsing/serialisation

Board package: `esp32` by Espressif.

## Architecture

The sketch is split across four files that the Arduino IDE compiles as a single translation unit:

| File | Responsibility |
|---|---|
| `ac_turn_on.ino` | `setup()` / `loop()` — wires the subsystems together |
| `networking.ino` | WiFi + MQTT connect/reconnect, `onMessage()` MQTT callback, IR send logic, `toggleAcPower()` |
| `led_status.ino` | Non-blocking status-LED state machine + `ledBlink()` boot helper; `acLedSet()` drives the AC-power LED |
| `button.ino` | Debounced manual toggle button; `buttonUpdate()` is polled from `loop()` |
| `photoresistor.ino` | LDR over the AC indicator LED reads true power state; `photoUpdate()` is polled from `loop()` and resyncs the belief |
| `led_status.h` | `LedState` enum shared between files |

**Data flow:** MQTT message → `onMessage()` → parse JSON → set AC parameters on the `IRPanasonicAc32` object → `ac.send()` → publish status JSON back.

## Key constants (networking.ino)

- WiFi SSID/password, MQTT broker IP (`192.168.0.213:1883`), and client ID are hardcoded at the top of `networking.ino`.
- IR LED is on GPIO 4 (`kIrLed`), status LED is on GPIO 2 (`LED_PIN`).
- AC-power LED is on GPIO 18 (`AC_LED_PIN`, in `led_status.ino`): solid on = AC believed ON,
  off = OFF. Driven by `acLedSet()`, called from `saveAcPower()`/`loadAcState()` so it always
  mirrors `gAcPowerOn`.
- Manual toggle button is on GPIO 5 (`BUTTON_PIN`, in `button.ino`): wired GPIO 5 → button →
  GND, using the internal pull-up (active-low). A debounced press calls `toggleAcPower()`,
  which fires an IR toggle, flips/persists the belief, and publishes status (works offline).
  Note: the button is only polled while the link is up — `loop()` blocks in WiFi/MQTT
  reconnect when disconnected, so presses during a reconnect are missed.
- Photoresistor (LDR) is on GPIO 34 (`PHOTO_PIN`, in `photoresistor.ino`): an ADC1,
  input-only pin (ADC2 is unusable while WiFi is up). Wired as a voltage divider:
  3.3V → LDR → node → 10k → GND, node → GPIO 34. Brighter (AC indicator lit) =>
  higher ADC reading. Mounted over the AC's front-panel power indicator so it can
  observe the AC's *true* on/off state.

## Photoresistor true-state sensing (photoresistor.ino)

The toggle-only protocol means the ESP32 can never read AC power over IR, so the
LDR closes that loop optically. `photoUpdate()` (polled from `loop()`) samples the
divider (16-sample average), classifies on/off with a **hysteresis band**
(reading ≥ `PHOTO_ON_THRESHOLD` 400 ⇒ ON, ≤ `PHOTO_OFF_THRESHOLD` 100 ⇒ OFF,
in-between ignored), and requires the classified state to hold for `kPhotoStableMs`
(3 s) before trusting it. When the trusted reading disagrees with `gAcPowerOn`, it
calls `saveAcPower()` — the **same no-IR belief correction as an MQTT `resync`** —
and publishes status. It never sends IR, so it can't fight an in-flight command;
it only nudges the belief toward observed reality (e.g. after the physical remote
was used, or a stale belief after power loss). Calibrated thresholds: indicator
ON reads ~650, OFF ~0. Set `PHOTO_DEBUG` to 1 to log raw ADC values for re-calibration.
Like the button, the LDR is only polled while the link is up (`loop()` blocks during
reconnect).

## MQTT message format

**Command** (`ac/command`):
```json
{ "power": true, "temp": 22, "mode": "cool", "fan": "auto" }
```
All fields are optional. `power` is the **desired state** (`true`=on, `false`=off): the
AC32 only has a toggle bit, so the ESP32 sends a toggle *only when* the desired state
differs from its tracked belief (see Power state tracking below). A `resync` field
(`true`/`false`) corrects that belief **without** sending IR — use it after operating
the AC with the physical remote.

**Status** (`ac/status`, retained): `power` is the believed on/off state; `power_toggled`
is whether this command actually sent a toggle.
```json
{ "power": true, "temp": 22, "mode": "cool", "fan": "auto", "power_toggled": true }
```

## Power state tracking

The AC32 protocol is toggle-only, so the ESP32 can never *read* the AC's power state —
it tracks what it believes (`gAcPowerOn` in `networking.ino`) and persists it to NVS via
the `Preferences` library (namespace `acstate`, key `power`), so the belief survives
reboots and power loss. `saveAcPower()` only writes on change to limit flash wear.
`loadAcState()` restores it in `setup()`. The belief is published (retained) to
`ac/status` on every command and on each MQTT (re)connect.

**Disconnect → AC off:** `loop()` tracks the link (`WiFi.status()` + `client.connected()`).
On the edge where the link drops, `ensureAcOff()` fires a toggle (IR is local, no network
needed) if the AC is believed on, so the unit is never left running uncontrolled. The
broker's retained LWT (`ac/lwt` = `offline`) covers the case where the ESP32 itself loses
power and cannot fire IR.

**Availability** (`ac/lwt`, retained): `online`/`offline`. The ESP32 publishes `online` on
MQTT connect; the broker publishes the Last Will `offline` if the TCP session dies (crash /
power loss / WiFi loss). Registered via the will args to `client.connect()` in `connectMQTT()`.
This matches the liveness convention used by the `aranet_esp32` module on the shared broker.

## LED codes

| Pattern | Meaning |
|---|---|
| Solid on (status LED, GPIO 2) | Connected and idle |
| Solid on (AC LED, GPIO 18) | AC believed ON (off = OFF) |
| 5 rapid flashes (50 ms) | IR command sent |
| 1 Hz slow blink | Error / not connected |
| 1 slow blink (250 ms) during boot | Waiting for WiFi |
| 3 quick flashes (100 ms) during boot | WiFi connected |
| 2 medium flashes (150 ms) during boot | MQTT connect attempt |
| 3 slow blinks (200 ms) in loop | MQTT connection lost |
