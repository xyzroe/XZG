# Zigbee device options (homed parity)

Option lookup works like homed (`device.cpp` loads the description `options`, then `options.json` user options win):

1. `d->options` = user options (persisted in devdb `opt`, edited via `POST /api/zigbee/device/options`
   `{"ieee":"…","options":{"key":value,"gone":null}}` (merge; `null` deletes) or the web tab **Options**),
   plus the generic scaling dividers the firmware detects itself for devices without a description.
2. the description `options` object (`GET /api/zigbee/device` returns it as `descOptions`).
3. While a frame from endpoint N is parsed (or an action for endpoint N is sent), `"<key>_<N>"` wins over `"<key>"`
   (homed stores endpoint-specific options as `<key>_<ep>`). Code: `zbh_opt()` in `handlers/handlers.c`.

All handlers read options only through `zbh_opt*()`, so every option below works the same for description
options and user options.

## Options → support

| Option (homed source) | Status | Notes |
|---|---|---|
| `<property>ResetTimeout` (device.cpp:486, updateEndpoints resetValue) | yes, **generic** | any state key; every report touching the key re-arms the timer (also when the value is unchanged); value falls back to homed `resetValue()`: `false`; `lumiData` → `occupancy`; `warning` → `sirenMode:"stop"`, `strobe:false`; `<…>ResetTimeout_<ep>` per endpoint. Restored true values re-arm after boot / option change. 32 timers. |
| `<key>_<ep>` endpoint options (device.cpp:293) | yes, generic | see lookup rule 3 |
| `energyDivider`, `ac/dcVoltageDivider`, `ac/dcCurrentDivider`, `ac/dcPowerDivider`, `frequencyDivider`, `humidityDivider` | yes | same defaults as homed properties/common.cpp |
| `temperatureOffsetDivider`, `hysteresisDivider` (thermostat) | yes | |
| `battery.undivided`, `illuminance.raw`, `pressure.unit:"mmHg"` | yes | |
| `invertCover`, `invertControls`, `softwareToggle`, `transitionTime` | yes | actions/properties |
| `tuyaDataPoints`, `tuyaCustomCommand`, `<name>.enum/min/max/type` | yes | Tuya DP mapping |
| `multiEp` (ours) | yes | force `_<ep>` key suffix |
| `retain`, `availability` (ours: `availTimeout`, s) | yes | MQTT retain / offline timeout; homed name `availability` not aliased yet |
| expose options `unit/type/class/enum/min/max` | partly | passed to the web/discovery from the description; `round`, `icon`, `title`, `diagnostic`, `control`, `state`, `step` are HA-discovery concerns (stage "discovery") |
| `resetOnPowerOff` | no | homed zeroes listed keys when status turns off; small, next step |
| `logicalType`, `powerSource` override (device.cpp:330) | no | device record fields are set by interview only; needs a hook in core after options load |
| `customAttributes` / `customCommands` (device.cpp:558-601: clusterId/attributeId/dataType/divider/offset/reporting) | no | needs dynamic properties/actions + reporting config; biggest missing piece |
| `pollInterval` / `<…>Poll` | no | no poll scheduler yet |
| `ikeaBattery`, `ikeaCover`, `ikeaRemote`, `tuyaMagic`, `tuyaDataQuery` | no | vendor init quirks of the interview |
| `light` capability lists, `programType/programDataPoints/programTransitions/thermostatProgram` | no | thermostat schedules / light capability exposes not ported |
| `iasAlarm2`, `ptvo*` | no | not ported (no test device) |
| generic `*Offset` / `*Multiplier` / `*Scale` / `*Min/Max` clamp on any property | n/a | **homed has no such host-side mechanism**: `temperatureOffset`, `humidityOffset`, `pressureOffset` in homed descriptions are device attributes (exposes written to the device), handled as ordinary properties/actions. Host-side scaling in homed = the `*Divider` options above. Not invented here. |
| LUMI `actionResetTimeout` (ButtonAction → `hold`) | no | our `action` is an event key (published once, not kept in state); homed's hold emulation is not ported |

## Tests

`tests/zigbee/test_handlers.c`: `test_lumi_motion_golden` (real Aqara RTCGQ01LM frame, occupancy reset via timer),
`test_generic_options` (vibration reset with per-endpoint timeout, `lumiData`/`warning` mappings, restore,
S60 voltage golden frame with description divider vs user `acVoltageDivider_1`).
