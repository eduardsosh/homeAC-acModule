# Controlling the AC over MQTT

The ESP32 connects to the Mosquitto broker at `192.168.0.213:1883` (client id
`ESP32-AC-CTRL`) and listens on two topics. You publish a JSON command, the
ESP32 fires the IR signal and publishes the resulting state back.

| Topic | Direction | Purpose |
|---|---|---|
| `ac/command` | laptop → ESP32 | Normal control (AC32 toggle protocol) |
| `ac/status` | ESP32 → laptop | State after an `ac/command` |
| `ac/test` | laptop → ESP32 | Full protocol with **explicit** on/off |
| `ac/test/status` | ESP32 → laptop | State after an `ac/test` |

All command fields are optional — send only what you want to change.

## Prerequisites

```bash
# Install the Mosquitto client tools (one time)
sudo apt install mosquitto-clients
```

The commands below use `-h 192.168.0.213` so they hit the same broker the ESP32
uses. If you run them on the laptop hosting the broker you can use `-h localhost`
instead.

## Watch what the device reports

Leave this running in one terminal to see every status update:

```bash
mosquitto_sub -h 192.168.0.213 -t 'ac/status' -t 'ac/test/status' -v
```

## `ac/command` — normal use (desired power state)

The AC32 has **no explicit on/off**, only a toggle bit. The ESP32 hides this: `power`
is the **state you want** (`true`=on, `false`=off), and it sends a toggle only when that
differs from the state it currently believes the AC is in. So `power: true` twice in a
row turns the AC on once and then does nothing — no more counting toggles. Omit `power`
to change temp/mode/fan without touching power.

```bash
# Turn ON and set cool, 22°C, auto fan (sends a toggle only if currently off)
mosquitto_pub -h 192.168.0.213 -t 'ac/command' \
  -m '{ "power": true, "temp": 22, "mode": "cool", "fan": "auto" }'

# Turn OFF
mosquitto_pub -h 192.168.0.213 -t 'ac/command' -m '{ "power": false }'

# Change settings only, leave power as-is
mosquitto_pub -h 192.168.0.213 -t 'ac/command' \
  -m '{ "temp": 24, "mode": "heat", "fan": "high" }'

# Just nudge the temperature
mosquitto_pub -h 192.168.0.213 -t 'ac/command' -m '{ "temp": 21 }'
```

Status reply on `ac/status` (retained — a fresh subscriber sees the last known state):

```json
{ "power": true, "temp": 22, "mode": "cool", "fan": "auto", "power_toggled": true }
```

`power` is the believed on/off state; `power_toggled` says whether *this* command actually
sent a toggle. `mode`/`fan` always report the device's current setting.

### Resyncing after using the physical remote

Because power is toggle-only, the ESP32's belief can drift if you operate the AC by hand.
Correct it **without** sending IR using `resync` (the value is the AC's real state):

```bash
# Tell the ESP32 the AC is actually OFF right now
mosquitto_pub -h 192.168.0.213 -t 'ac/command' -m '{ "resync": false }'
```

### Auto-off on disconnect

If the ESP32 loses WiFi or the MQTT broker, it turns the AC **off** (fires the IR locally)
so it is never left running while uncontrollable. If the ESP32 itself loses power it can't
send IR, but the broker still flips `ac/lwt` to `offline` so you know it dropped.

## `ac/test` — explicit on/off

Use this topic when you want to set power state directly rather than toggling.
`model` selects the Panasonic protocol variant and defaults to `"dke"`.

```bash
# Explicitly turn ON
mosquitto_pub -h 192.168.0.213 -t 'ac/test' \
  -m '{ "model": "dke", "power": true, "temp": 22, "mode": "cool", "fan": "auto" }'

# Explicitly turn OFF
mosquitto_pub -h 192.168.0.213 -t 'ac/test' -m '{ "power": false }'
```

Status reply is published on `ac/test/status`.

## Accepted values

| Field | Values |
|---|---|
| `power` | `true`, `false` (desired state on `ac/command`, explicit on `ac/test`) |
| `resync` | `true`, `false` (`ac/command` only — fixes belief, sends no IR) |
| `temp` | integer °C |
| `mode` | `cool`, `heat`, `dry`, `fan`, `auto` |
| `fan` | `auto`, `min`, `low`, `med`, `high`, `max` |
| `model` | `dke`, `nke`, `lke`, `jke`, `ckp`, `rkr` (`ac/test` only) |

## Troubleshooting

- **No status reply / status LED slow-blinking** → the ESP32 isn't connected to
  WiFi or the broker. Check the broker is reachable: `mosquitto_sub -h 192.168.0.213 -t 'ac/status'`.
- **`Bad JSON` on the serial monitor** → the payload wasn't valid JSON. Watch
  your quoting; wrap the whole `-m` argument in single quotes as shown above.
- **5 rapid LED flashes** → a command was received and the IR signal was sent.
