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

The app, browser and authorized MCP settings clients reuse the saved password
when you edit the broker, port, TLS or CA certificate. Grant settings access
only to clients you trust to choose where your credentials go. With TLS off,
credentials and messages travel unencrypted. Backup imports without a password
still protect your existing broker credentials.

### Choose what to publish

Open **Settings → MQTT → Publishing Options → Choose what to publish** in
Decenza or its browser client. Check the groups you want, then press **Save**.
**Select all** and **Restore defaults** change the draft. **Cancel** discards it.
Your saved choices travel with a settings backup.

| Category | Published data | Default |
|---|---|---|
| Machine status | State, substate, phase, steam mode and heater state, connection indicators | On |
| Temperatures | Head, mix and steam temperatures | On |
| Live telemetry and target weight | Pressure, flow, weight, shot time and target weight | On |
| Water level | Percentage and milliliters | On |
| Profiles and recipes | Active selections, filename and discovery options | On |
| Shot events | Started, finished and aborted | On |
| Last shot | Saved shot summary | On |
| Shot counters | Espresso count | On |
| Battery diagnostics | Tablet charge and charging status, scale battery | On |
| Coffee and grinder | Current coffee, grinder and dose | Off |
| Recent brews | Up to 20 saved beverages | Off |
| Visualizer links | Last shot link, upload event and links in enabled recent brews | Off |

Saving stops publication of unchecked groups, removes their Home Assistant
entities and sends an empty retained message to each disabled state topic.
This clears broker copies even when **Retain Messages** is off. Decenza repeats
cleanup on connection, including after offline changes. Give each publisher
a **unique base topic**. Cleanup only reaches the configured broker and topic,
requires publish access and cannot erase a subscriber's own database.
Turning off links also clears and refreshes the recent list without URLs.

Connection and availability topics remain active for other entities. Stop and
MQTT command permissions are independent of publishing choices. Hiding a
selector or switch does not revoke broker access. Historical profiles in
enabled shot summaries, events and brew lists are independent of the current
profile selector.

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
| Reduce idle telemetry | off | During Idle, Ready and Sleep, skip unchanged periodic readings and weight drift under 0.5 g since the last published weight. Active operations keep every tick. |
| Allow MQTT scale tare | off | Enable the DE1 Tare Scale button for a connected physical scale while the machine is idle or ready. |
| Allow MQTT shot feedback | off | Permit ratings and tasting notes for shots shared by Last shot or Recent brews. |

The two write permissions are separate from **Select all** and stay local to this
installation. Changing either reconnects MQTT. Use a private broker with TLS and
restrict command publishing to trusted controllers. Anyone able to read command
traffic may see submitted notes. Send commands with **retain disabled**. Decenza
ignores retained replays and MQTT duplicate deliveries, but a broker can deliver
a newly published retained command to a live subscriber as a regular message.

### Scale tare

Press **DE1 Tare Scale** in Home Assistant. For a custom controller, send the
current value of `scale/tare_token` unchanged to `scale/tare` once. `None` means
unavailable. This availability value stays retained even with telemetry retention
off. A press, scale change, loss of eligibility or reconnect invalidates
the previous value. Disabling the option removes the button and clears its
retained token on connection.

### Shot feedback

Enable **Allow MQTT shot feedback** and select **Last shot** or **Recent brews**.
The **DE1 Feedback Targets** sensor has a `shots` attribute from `feedback/targets`.
It lists the latest saved shot if eligible, or up to 20 beverages with Recent
brews selected. Maintenance records are excluded. Match the displayed
`shot_id` and capture its `shot_uuid` and `revision` when the user selects a
shot. Keep that pair throughout editing so a newer shot cannot receive the edit.
Deselecting both categories or revoking permission clears the retained list and
removes its discovery sensor on connection.

For example, this Home Assistant action uses the captured target and a fresh
request ID supplied by the calling script. Replace the default topic prefix
if necessary.

```yaml
action: mqtt.publish
data:
  topic: decenza/feedback/set
  qos: 1
  retain: false
  payload: >-
    {{ {"request_id": request_id, "shot_uuid": target.shot_uuid,
        "revision": target.revision, "enjoyment": 87,
        "notes": "Sweet finish"} | to_json }}
```

Use a unique `request_id` of 1–64 ASCII letters, digits, underscores or hyphens.
Include an integer `enjoyment` from 0 to 100, a `notes` string up to 1024 UTF-8
bytes, or both. Omit a field to keep it unchanged. An empty string clears notes.
Send only the fields shown. Listen on `feedback/result` for a non-retained
reply such as `{"request_id":"edit-42","status":"saved"}`. Saved means the
local transaction committed. Existing upload settings govern later sync.
For `stale`, recheck the shot and revision. For `busy`, wait for the outstanding
edit. A `duplicate` is ignored. Check the input on `invalid` and local storage
on `failed`. Commands without a usable request ID, oversized messages and
unauthorized requests are silently ignored.

---

## Home Assistant Integration

With Auto-Discovery off, **Publish Discovery Now** keeps controls and options up to date until MQTT disconnects. The next connection clears that manual announcement unless you enable Auto-Discovery.

Auto-Discovery configures telemetry sensors, power and steam-heater switches, a Stop button and, when choices are available, profile and recipe selectors. Use the entity IDs assigned by Home Assistant in the examples below.

### Coffee dashboard

Selected read-only topics work with or without discovery. They use QoS 0 and the
configured retain setting. The original `last_shot` summary remains retained.
On reconnect or Home Assistant restart, Decenza refreshes state without
replaying events. Use the actual entity IDs shown on your device.

| Topic suffix | What it shows |
|---|---|
| `recent_brews` | The count in Home Assistant and a `shots` attribute with up to 20 newest saved beverages, newest first. Cleaning, descaling and calibration are excluded. |
| `last_shot_visualizer` | The last saved shot's local `shot_id` and optional `visualizer_url`. The link is unknown until saved and clears on a new unlinked shot. |
| `event/visualizer` | Non-retained `visualizer_linked` event with the linked brew's `shot_id` and `visualizer_url`. |
| `tablet/battery`, `tablet/charging` | OS battery percentage and charging status, even when the DE1 disconnects. Desktop reports unknown. |
| `scale/battery` | Active physical scale percentage, unavailable when disconnected and unknown when unsupported. `None` denotes an unknown battery reading. |
| `coffee` | Current setup with optional `bean`, `roaster`, `roast_date`, `roast_level`, `grinder_brand`, `grinder_model`, `grinder_setting` (text) and `dose_g`. Target yield uses the existing `target_weight` sensor. |

Restrict broker read access to trusted clients. Coffee details and shot links
can be visible to subscribers even with discovery off. Disabling retention
does not erase existing retained messages. If removing the integration, stop
the publisher and clear its retained topics using your broker's management
tools. Check the base topic first, especially on a shared broker.

#### Example dashboard with simulated data

Enable Coffee and grinder, Recent brews and Visualizer links for this example.
With the tablet at 62% and charging, a scale at 45%, and a grinder set to
`3.2a`, the coffee topic might read
`{"bean":"Natural","roaster":"Sample","grinder_setting":"3.2a","dose_g":18}`.
The existing target weight might read 36 g. The following example shows a new
brew awaiting upload and an older one with a link. The UUID is illustrative.

```json
{"shots":[
  {"shot_id":"42","started_at":"2026-12-29T15:32:00Z","profile":"Blooming","beverage_type":"espresso","duration_s":29,"dose_g":18,"yield_g":37,"ratio":2.06,"enjoyment":85},
  {"shot_id":"41","started_at":"2026-12-29T15:15:00Z","profile":"Adaptive","duration_s":28,"dose_g":18,"yield_g":36,"ratio":2,"visualizer_url":"https://visualizer.coffee/shots/00000000-0000-4000-8000-000000000041"}
]}
```

Only available values appear. Duration is in seconds, dose and yield in
grams, ratio is yield divided by dose, and enjoyment uses the 0–100 scale.
Dashboard messages omit notes and curves. Edits and deletions refresh the list.
Add a Markdown card for the table and an Entities card for the current
coffee, target weight and battery readings.

```yaml
type: markdown
content: |
  | Time | Profile | Yield (g) | Ratio | Shot |
  |---|---|---|---|---|
  {% for s in state_attr('sensor.de1_recent_brews', 'shots') or [] -%}
  | {{ as_local(as_datetime(s.started_at)).strftime('%b %d %H:%M') }} | {{ s.profile | default('—') }} | {{ s.yield_g | default('—') }} | {{ s.ratio | default('—') }} | {% if s.visualizer_url is defined %}[View]({{ s.visualizer_url }}){% else %}—{% endif %} |
  {% else -%}
  | No brews yet | | | | |
  {% endfor %}
```

To avoid recording repeated copies of the list, merge this exclusion into
your Home Assistant recorder configuration.

```yaml
recorder:
  exclude:
    entities:
      - sensor.de1_recent_brews
```

#### Notify when a link arrives

Uploads can finish out of order. Use the event's own ID and URL so a late
upload for shot 41 opens shot 41 even if 42 is now the latest. The example
assumes the default base topic. Replace the notification action with yours.

```yaml
alias: Visualizer shot ready
triggers:
  - trigger: mqtt
    topic: decenza/event/visualizer
actions:
  - action: notify.mobile_app_phone
    data:
      message: "Shot {{ trigger.payload_json.shot_id }} is ready"
      data:
        url: "{{ trigger.payload_json.visualizer_url }}"
```

#### Warn when the scale battery drops below 20%

A numeric trigger ignores unknown and unavailable readings. Substitute the
tablet battery sensor for a tablet warning.

```yaml
alias: Charge the coffee scale
triggers:
  - trigger: numeric_state
    entity_id: sensor.de1_scale_battery
    below: 20
actions:
  - action: persistent_notification.create
    data:
      message: "Coffee scale battery is below 20%."
```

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
