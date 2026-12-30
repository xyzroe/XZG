# Automations

The gateway can run simple rules by itself, without Home Assistant, HOMEd or a broker: **when** something happens, **if** some conditions hold, **do** some actions. Example: a Zigbee remote toggles a plug; a motion sensor turns a lamp on after sunset and off two minutes later.

Full reference of every block and field: [automation.md](https://github.com/xyzroe/XZG/blob/main/docs/automation.md) and [AUTOMATIONS.md](https://github.com/xyzroe/XZG/blob/main/docs/AUTOMATIONS.md) in the firmware repository.

## Turn it on

Open **Automations** in the menu. The page has two tabs:

![Automations page with the list of rules](assets/images/wiki/automations-page.png)

- **Rules:** the list of rules, *Add rule*, *Export* / *Import* (one JSON file) and *JSON* (edit the whole file by hand).
- **Settings:** location and protection limits.

The *Engine* switch at the top starts the rule engine. After a reboot it starts after the start delay (60 s by default), so the network, MQTT and Zigbee are up first. Over MQTT: `<topic>/cmd/automation` with `ON` or `OFF`.

!!! note "Zigbee blocks"
    Zigbee triggers, conditions and actions work only while the gateway itself is the Zigbee coordinator (**Zigbee** page, local mode). In LAN bridge mode (Zigbee2MQTT, ZHA) they wait. Bluetooth blocks need Bluetooth in parser mode; infrared blocks need the IR pins.

## What a rule can use

**Triggers (when)**

- Zigbee: a device value changes, a button or remote action, device availability (online, offline, joined, left), network state
- Bluetooth sensor values
- Infrared codes received
- Radio events (radio read again, firmware update state)
- MQTT messages and broker connection state
- Time (a clock time, sunrise or sunset with an offset, chosen days), a repeating interval, and schedules
- Gateway boot, network up/down, low free memory
- Another rule finishing

**Conditions (if)**: Zigbee or Bluetooth value now, device online, time window (also over midnight, sunrise/sunset), days of the week, variable, another rule on/off, MQTT connected, infrared device state (air conditioner or fan; the state is assumed from the last command sent), plus *any of* and *not*.

**Actions (do)**: set Zigbee devices or groups, Bluetooth commands, infrared (presets, air conditioners, fans, remote keys), publish MQTT, wait (delay), set or change variables, switch another rule, write a log line, reset a radio, restart the gateway.

## Make a rule with clicks

1. *Add rule*, give it a name.
2. **When** → *+ Add* → choose a trigger, for example *Zigbee action*. Choose the device and the action (`single`, `double`, `toggle` ...).
3. **If** (optional) → for example *Time* from *sunset* to `23:30`.
4. **Do** → *+ Add* → *Zigbee*: choose the device, then the property (for example *state*) and click its value (*ON*, *OFF*, *TOGGLE*). *+ value* adds another property (brightness ...).
5. *Save*. An incomplete rule is not saved: the message names the missing field.

![Rule editor with When, If and Then blocks](assets/images/wiki/automations-editor.png)

*Mode* decides what a new trigger does while the rule is still running (for example during a *Wait*): **restart** starts again, **single** ignores it, **queued** runs it afterwards.

The ▶ button in the list runs the actions of a rule at once (conditions are skipped), handy for testing. *Export* and *Import* move all rules as one JSON file.

## Placeholders

Under text fields and next to Zigbee values there are chips like **New value**. A click inserts a placeholder that is replaced with data of the event that started the rule:

| Chip | Placeholder | Becomes |
|---|---|---|
| New value | <code>&#123;&#123;val&#125;&#125;</code> | the new value (Zigbee/BLE property, MQTT payload, remote action) |
| Previous value | <code>&#123;&#123;old&#125;&#125;</code> | the value before the change (empty for MQTT) |
| Device | <code>&#123;&#123;dev&#125;&#125;</code> | the device that started the rule |
| Property | <code>&#123;&#123;key&#125;&#125;</code> | the property or field that changed |
| Variable | <code>&#123;&#123;var.NAME&#125;&#125;</code> | the value of variable `NAME` |

Triggers without a value (time, interval, boot) leave <code>&#123;&#123;val&#125;&#125;</code> empty.

## Settings tab

**Location**: latitude and longitude for *sunrise* / *sunset*. Empty or 0/0 means unknown; sun blocks then wait.

**Protection** stops a broken rule from flooding your network:

![Automations settings tab](assets/images/wiki/automations-settings.png)

| Setting | Default | Meaning |
|---|---|---|
| Runs per rule in a window | 10 in 10 s | a rule that runs more often is paused |
| Pause, s | 60 | how long it is paused (the rule stays enabled) |
| Actions per second, all rules | 20 | actions above this are skipped and logged |
| Start delay after boot, s | 60 | wait before the engine starts |

*Defaults* restores these values; *Save* applies them at once, without a restart.

Fixed protections: a value set by a rule does not trigger the same rule again (loop guard), rules cannot publish to `<topic>/cmd/...`, restart is allowed at most once per hour, radio reset at most once per 10 minutes. After repeated crashes the engine enters **safe mode**: the page shows it, and *Leave safe mode* turns it back on.

The *Log* card shows the last runs and problems (rate limit, skipped actions, refused commands, safe mode).

## Limits

Without PSRAM: 16 rules, file up to 8 KB. With PSRAM: 48 rules, 24 KB. Each rule: up to 4 triggers, 4 conditions, 8 actions and 4 *else* actions. 8 global variables.

On a 4 MB board without PSRAM, Zigbee, Bluetooth parser and IR together leave little free memory; enable only what you need.
