# Automations

The gateway can run simple rules by itself, without Home Assistant, HOMEd or a broker: **when** something happens, **if** some conditions hold, **do** some actions. Example: a Zigbee remote toggles a plug; a motion sensor turns a lamp on after sunset and off two minutes later.

The full reference of every block and field: [AUTOMATIONS.md](https://github.com/xyzroe/XZG/blob/main/docs/AUTOMATIONS.md).

## Turn it on

**Automations** in the menu. The page has two tabs:

- **Rules:** the list of rules, *Add rule*, *Export* / *Import* (one JSON file) and *JSON* (edit the whole file by hand).
- **Settings:** location and protection limits (below).

The *Engine* switch at the top starts the rule engine. After a reboot it starts after the start delay (60 s by default), so the network, MQTT and Zigbee are up first. Over MQTT: `<topic>/cmd/automation` with `ON` or `OFF`.

!!! note "Zigbee blocks"
    Zigbee triggers, conditions and actions work only while the gateway itself is the Zigbee coordinator (Zigbee page, local mode). In LAN bridge mode (Zigbee2MQTT, ZHA) they wait.

## Make a rule with clicks

1. *Add rule*, give it a name.
2. **When** → *+ Add* → choose a trigger, for example *Zigbee action*. Choose the device (the list shows the names of your devices) and the action (`single`, `double`, `toggle` ...).
3. **If** (optional) → for example *Time* from *sunset* to `23:30`.
4. **Do** → *+ Add* → *Zigbee*: choose the device, then the property (for example *state*) and click its value (*ON*, *OFF*, *TOGGLE*). *+ value* adds another property (brightness ...).
5. *Save*. An incomplete rule is not saved: the message names the field that is missing.

*Mode* decides what a new trigger does while the rule is still running (for example during a *Wait*): **restart** starts again, **single** ignores it, **queued** runs it afterwards.

The ▶ button in the list runs the actions of a rule at once (conditions are skipped), handy for testing.

## Gateway device

The gateway itself is one more entry in the device group of the picker (*Gateway*). Pick a property and compare it like a Zigbee value (no comparator = any change, `=` `≠` `<` `>` `≤` `≥`, and in *When* also *crosses* with a direction and an optional *For*):

| Property | Values |
|---|---|
| Temperature (Board), Temperature (1-Wire) | °C, with the configured offset. Only listed when the sensor is there; a missing sensor gives no events and a false condition. |
| Ethernet, Wi-Fi, Access point, MQTT, VPN | On / Off (Wi-Fi = connected to a network with an address; VPN = WireGuard or Husarnet up). |

`>` fires on every changed value above the limit; to fire once when the value goes over a limit, use *crosses* with the direction *up*.

## Why did a rule run (or not)?

The list shows, next to the result of the last run, **⚡ trigger N** (which trigger of *When* started it) and **✗ condition N false** (the first condition of *If* that was false). Open the rule: the trigger is outlined blue, the false condition red. They update live while the page is open.

*Check now* (in the *If* header of a saved rule) evaluates the conditions **now** on the gateway, without running anything: each condition gets ✓ or ✗ and the value it read (gateway property, Zigbee value, variable ...); conditions inside *Any of* / *Not* get their own badges. It checks the saved rule: save first to check your changes.

## Placeholders: {{val}} and friends

Under text fields (MQTT payload, log text, variable value) and next to Zigbee values there are chips like **New value `{{val}}`**. A click inserts the placeholder. **When the rule runs**, it is replaced with data of the event that started the rule:

| Chip | Placeholder | Becomes |
|---|---|---|
| New value | `{{val}}` | the new value: of the Zigbee/BLE property, the MQTT payload (or its field), the remote action |
| Previous value | `{{old}}` | the value before the change (Zigbee and BLE; empty for MQTT) |
| Device | `{{dev}}` | the address of the device that started the rule |
| Property | `{{key}}` | the name of the property / field that changed |
| Variable | `{{var.NAME}}` | the value of the variable `NAME` (replace NAME) |

Examples:

- Trigger: Zigbee *temperature* of a sensor. Action: MQTT `~/temp` with payload `{{val}}` → publishes `21.5`.
- Trigger: MQTT topic `home/lamp`. Action: Zigbee lamp, *state* = `{{val}}` → the lamp follows the messages `ON` / `OFF`.
- Log text `{{key}} changed from {{old}} to {{val}}` → `occupancy changed from false to true`.

Triggers without a value (*Time*, *Every*, *Boot*) leave `{{val}}` empty. If you just want a fixed value (always *ON*), click the value instead of a placeholder.

## Settings tab

**Location** — latitude and longitude for *sunrise* / *sunset*. Empty or 0/0 = unknown, sun blocks then wait.

**Protection** — stops a broken rule from flooding your network:

| Setting | Default | Range | Meaning |
|---|---|---|---|
| Runs per rule … in, s | 10 in 10 s | 1-100, 1-255 s | a rule that runs more often is paused |
| then off for, s | 60 | 1-3600 | how long it is paused (logged, the rule stays enabled) |
| Actions per second, all rules | 20 | 1-100 | actions above this are skipped (logged, result `err:limit`) |
| Start delay after boot, s | 60 | 10-600 | wait before the engine starts |

*Defaults* puts the default values back; *Save* applies them at once, without a restart.

Other protections are fixed: a value set by a rule does not trigger the same rule again (loop guard), rules cannot publish to `<topic>/cmd/...`, restart at most once per hour, radio reset at most once per 10 minutes, and **safe mode** after repeated crashes (the page shows it, *Leave safe mode* turns it back on).

## Log

The *Log* card shows the last runs and problems: rate limit, skipped actions, refused commands, safe mode.

## Limits

Without PSRAM: 16 rules, file up to 8 KB. With PSRAM: 48 rules, 24 KB. Each rule: up to 4 triggers, 4 conditions, 8 actions, 4 *else* actions. 8 global variables.

On a 4 MB board without PSRAM, Zigbee + Bluetooth parser + IR together leave little free memory; use only what you need.
