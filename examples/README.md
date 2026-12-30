# Example configurations

Two ready-made configurations, one per supported protocol family. Each contains
only the entities that the protocol can actually serve.

| file | device | protocol | service |
|---|---|---|---|
| [sunster-aa55.yaml](sunster-aa55.yaml) | Sunster-style heaters (AirHeaterBLE app) | AA55 / AA66 (`protocol: auto` or explicit `aa55_*` / `aa66_*`) | FFE0 + FFE1 |
| [fdik-u7.yaml](fdik-u7.yaml) | FDik U7 (AirHeaterCC app) | BAAB (`protocol: baab`) | FFF0, notify FFF1, write FFF2 |

Both use `!secret wifi_ssid` / `!secret wifi_password`; add a `secrets.yaml` or
replace them. Both expect the component from this repository:

```yaml
external_components:
  - source: github://warehog/esphome-diesel-heater-ble@ai-refactor
    components: [diesel_heater_ble]
```

## Controls per protocol

| entity | AA55 / AA66 | BAAB (FDik U7) |
|---|---|---|
| `climate` | yes | yes |
| `sensor`: running_state, error_code, altitude, running_mode, set_level, set_temp, supply_voltage, case_temp, cab_temp, temp_unit, altitude_unit, automatic_heating | yes | yes |
| `sensor`: running_step, start_time, auto_time, run_time, is_auto, language, temp_offset, tank_volume, oil_pump_type, rf433_on_off | yes | no |
| `number`: power_level, set_temp | yes | yes |
| `number`: temperature_offset | yes | no |
| `number`: startup_offset, shutdown_offset | no | yes |
| `switch`: power, automatic_heating, bluetooth | yes | yes |
| `switch`: high_altitude | no | yes |
| `button`: level_up, level_down, temp_up, temp_down | yes | yes |
| `button`: ventilation, temp_unit_c, temp_unit_f, altitude_unit_m, altitude_unit_ft | no | yes |
| `text`: mac_address | yes (runtime MAC, stored in NVS) | yes (runtime MAC, stored in NVS) |

`switch.bluetooth` is a local gate of the ESP's BLE link in both: off
disconnects the client and stops reconnects so the phone app can take the
heater; on resumes within a couple of seconds.
