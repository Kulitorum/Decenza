# Home Automation Integration

Decenza supports home automation integration via MQTT and REST API. This allows you to:

- Monitor machine state and telemetry in your home automation dashboard
- Wake/sleep the machine remotely (e.g., turn on when your alarm goes off)
- Integrate with Home Assistant, Node-RED, and other platforms

For browser origin and host restrictions see [ShotServer](CLAUDE_MD/SHOTSERVER.md#cross-site-requests).

---

## Quick Start

### Option 1: REST API (simplest)

1. In Settings → Connections → Network, enable the network service.
2. Use the displayed HTTPS address. Sign in when security is enabled.
3. Access endpoints:
   - `GET /api/state` - Machine state
   - `GET /api/telemetry` - All sensor data
   - `POST /api/command` - Send wake/sleep commands

### Option 2: MQTT (for home automation)

1. Go to Settings → MQTT
2. Enable MQTT and enter the broker host and port.
3. For Home Assistant, enable **Auto-Discovery** before connecting to the broker.

---

## REST API Reference

Use the [REST connection settings](#option-1-rest-api-simplest) above.

### GET /api/state

For brew readiness, check `connected` and `phase == "Ready"`.

**Response:**
```json
{
  "connected": true,
  "state": "Idle",
  "substate": "Ready",
  "phase": "Ready",
  "isFlowing": false,
  "isHeating": false,
  "isReady": true
}
```

**Fields:**
| Field | Type | Description |
|-------|------|-------------|
| `connected` | boolean | Connection to the DE1 |
| `state` | string | DE1 state: Sleep, Idle, Espresso, Steam, HotWater, Flush, etc. |
| `substate` | string | Case-sensitive DE1 substate, such as `Ready` or `Pouring` |
| `phase` | string | App phase: Disconnected, Sleep, Idle, Heating, Ready, Preinfusion, Pouring, etc. |
| `isFlowing` | boolean | Active flow phase, including cleaning and descaling |
| `isHeating` | boolean | True while machine is heating up |
| `isReady` | boolean | [True in Ready, Idle, Sleep and Heating](../src/machine/machinestate.cpp) |

### GET /api/telemetry

See [sessionTelemetrySnapshot](../src/network/shotserver_session.cpp) for the full response. Fields depend on the connected services.

**Response:**
```json
{
  "connected": true,
  "pressure": 0.0,
  "flow": 0.0,
  "temperature": 92.5,
  "mixTemperature": 91.8,
  "steamTemperature": 155.0,
  "waterLevel": 75,
  "waterLevelMl": 1200,
  "scaleWeight": 0.0,
  "scaleFlowRate": 0.0,
  "shotTime": 0.0,
  "targetWeight": 36.0,
  "state": "Idle",
  "substate": "Ready",
  "phase": "Ready",
  "timestamp": "2024-01-19T10:30:00Z"
}
```

**Fields:**
| Field | Type | Unit | Description |
|-------|------|------|-------------|
| `connected` | boolean | - | DE1 connection status |
| `pressure` | number | bar | Current pressure at puck |
| `flow` | number | ml/s | Current flow rate |
| `temperature` | number | °C | Group head temperature |
| `mixTemperature` | number | °C | Mix valve temperature |
| `steamTemperature` | number | °C | Steam boiler temperature |
| `waterLevel` | number | % | Tank water level (0-100) |
| `waterLevelMl` | number | ml | Tank water level in milliliters |
| `scaleWeight` | number | g | Current scale weight |
| `scaleFlowRate` | number | g/s | Weight-based flow rate |
| `shotTime` | number | s | Elapsed shot time (during extraction) |
| `targetWeight` | number | g | Stop-at-weight target |
| `state` | string | - | DE1 state |
| `substate` | string | - | DE1 substate |
| `phase` | string | - | App phase |
| `firmwareVersion` | string | - | DE1 version information, which can span multiple lines |
| `timestamp` | string | ISO 8601 | Server timestamp |

### POST /api/command

Execute a command. Only wake/sleep commands are supported.

**Request:**
```json
{
  "command": "wake"
}
```

**Valid commands:**
| Command | Description |
|---------|-------------|
| `wake` | Wake machine from sleep → idle |
| `sleep` | Put machine to sleep |

A successful response acknowledges the request. Check [machine state](#get-apistate) for the result.
```json
{
  "success": true,
  "command": "wake"
}
```

**Response (error):**
```json
{
  "error": "Invalid command. Valid commands: wake, sleep"
}
```

### Existing Endpoints

The server also provides these existing endpoints:

| Endpoint | Description |
|----------|-------------|
| `GET /api/power/status` | Power state: `connected`, `awake`, `state`, `substate`, `phase`, and `temperature` / `averageWarmupSec` when known. Also served over Remote Web Access, for Pocket's widgets |
| `POST /api/power/wake` | Wake machine (legacy; GET answers 405) |
| `POST /api/power/sleep` | Sleep machine (legacy; GET answers 405) |
| `GET /api/shots` | Return up to the 1,000 most recent shots |
| `GET /api/shot/{id}` | Get shot details |
| `GET /` | [Wasm application](CLAUDE_MD/SHOTSERVER.md#browser-entry-points) |

---

## MQTT Reference

### Connection Settings

| Setting | Default | Description |
|---------|---------|-------------|
| Broker Host | (empty) | MQTT broker hostname or IP address |
| Port | 1883 | MQTT broker port (1883 standard, 8883 for TLS) |
| Username | (empty) | Optional authentication username |
| Password | (empty) | Optional authentication password |
| Client ID | auto | Generated on setup. Use a unique, nonempty value when editing. |
| Base Topic | decenza | Root topic for all messages |

### Published Topics

Common telemetry topics are shown below, relative to the base topic. See [MqttClient](../src/network/mqttclient.cpp) for all published state, shot events and discovery messages.

| Topic | Payload | Update Trigger |
|-------|---------|----------------|
| `state` | Machine state name | On state change |
| `substate` | Machine substate name | On substate change |
| `phase` | Full phase name from app | On phase change |
| `connected` | "true" / "false" | On DE1 connection change |
| `availability` | "online" / "offline" | On app connect/disconnect (LWT) |
| `temperature/head` | number (°C) | At publish interval |
| `temperature/mix` | number (°C) | At publish interval |
| `temperature/steam` | number (°C) | At publish interval |
| `pressure` | number (bar) | At publish interval |
| `flow` | number (ml/s) | At publish interval |
| `weight` | number (g) | At publish interval |
| `water_level` | number (%) | On change |
| `water_level_ml` | number (ml) | On change |
| `shot_time` | number (s) | At publish interval |
| `target_weight` | number (g) | At publish interval |

### Command Topic

Publish to the following topics under the configured base topic. Decenza subscribes to these inputs. Restrict publish access to trusted controllers and avoid retained commands that could replay after reconnection.

| Topic suffix | Payload | Effect |
|---|---|---|
| `command` | `wake` or `sleep` | Change the machine’s power state |
| `command` | `steam_on` or `steam_off` | Control the steam heater without starting steam dispensing |
| `command` | `stop` | Stop an active espresso, steam, hot water or flush operation. Stopping steam can trigger a purge. Maintenance cycles are excluded. |
| `profile/set` or `profile/select` | Profile title or filename | Load a known profile |
| `recipe/select` | Recipe name | Activate the named recipe |

**Example (mosquitto):**
```bash
# Wake the machine
mosquitto_pub -h broker_ip -t "decenza/command" -m "wake"

# Put to sleep
mosquitto_pub -h broker_ip -t "decenza/command" -m "sleep"
```

### Publishing Options

| Option | Default | Description |
|--------|---------|-------------|
| Publish Interval | 1000 ms | Telemetry interval. Choose a supported value in [MQTT settings](../src/remote/mqttservicepolicy.h). |
| Retain Messages | true | Broker retains last value for new subscribers |
| Auto-Discovery | true | Publish discovery config for automatic HA setup |

---

## Home Assistant Integration

Auto-Discovery configures telemetry sensors, power and steam-heater switches, a Stop button and, when choices are available, profile and recipe selectors. Use the entity IDs assigned by Home Assistant in the examples below.

### Example Automations

**Wake machine at 6:30 AM on weekdays:**
```yaml
automation:
  - alias: "Wake espresso machine on weekday mornings"
    trigger:
      - platform: time
        at: "06:30:00"
    condition:
      - condition: time
        weekday:
          - mon
          - tue
          - wed
          - thu
          - fri
    action:
      - service: switch.turn_on
        target:
          entity_id: switch.de1_power
```

**Send notification when water is low:**
```yaml
automation:
  - alias: "Notify when DE1 water low"
    trigger:
      - platform: numeric_state
        entity_id: sensor.de1_water_level
        below: 20
    action:
      - service: notify.mobile_app
        data:
          title: "DE1 Water Low"
          message: "Water tank is at {{ states('sensor.de1_water_level') }}%"
```

**Turn off if idle for 2 hours:**
```yaml
automation:
  - alias: "Auto-sleep DE1 after 2 hours idle"
    trigger:
      - platform: state
        entity_id: sensor.de1_state
        to: "Idle"
        for:
          hours: 2
    action:
      - service: switch.turn_off
        target:
          entity_id: switch.de1_power
```

---

## Troubleshooting

### MQTT Connection Issues

**"Connection refused"**
- Check broker host and port are correct
- Verify broker is running: `mosquitto -v`
- Check firewall allows port 1883

**"Bad username or password"**
- Verify credentials in app settings
- Check broker ACL configuration

**"Client ID rejected"**
- Check for another client using the same ID. Clearing the field leaves the saved ID unchanged.

### REST API Issues

**"Connection refused"**
- Verify the [REST connection settings](#option-1-rest-api-simplest)
- Check the URL shown matches what you're using
- Verify the firewall allows the port in the displayed URL.

**No data in responses**
- Check the DE1 connection in Decenza.

### Home Assistant Not Discovering

1. Verify MQTT is connected (check status in app)
2. Check Home Assistant MQTT integration is configured
3. Verify broker is the same one HA uses
4. Try "Publish Discovery Now" button
5. Check HA logs for MQTT errors

---

## Security Considerations

Use trusted networks. [REST commands](#post-apicommand) and [MQTT controls](#command-topic) have different capabilities. The [paired browser application](CLAUDE_MD/SHOTSERVER.md#remote-web-access) is a separate interface that can operate the connected machine. Keep credentials and pairing links private.
