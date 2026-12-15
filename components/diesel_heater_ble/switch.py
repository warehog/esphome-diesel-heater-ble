import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv

from . import CONF_DIESEL_HEATER_BLE, DieselHeaterBLE, diesel_heater_ble_ns

DEPENDENCIES = ["diesel_heater_ble"]
AUTO_LOAD = ["switch"]

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_DIESEL_HEATER_BLE): cv.use_id(DieselHeaterBLE),
        cv.Optional("power"): switch.switch_schema(
            diesel_heater_ble_ns.class_("PowerSwitch", switch.Switch),
            icon="mdi:power",
        ),
        cv.Optional("automatic_heating"): switch.switch_schema(
            diesel_heater_ble_ns.class_("AutomaticHeatingSwitch", switch.Switch),
            icon="mdi:thermostat-auto",
        ),
        cv.Optional("high_altitude"): switch.switch_schema(
            diesel_heater_ble_ns.class_("HighAltitudeSwitch", switch.Switch),
            icon="mdi:image-filter-hdr",
        ),
        # Local BLE gate (not a controller feature): off releases the heater
        # link so the phone app can connect.
        cv.Optional("bluetooth"): switch.switch_schema(
            diesel_heater_ble_ns.class_("BluetoothSwitch", switch.Switch),
            icon="mdi:bluetooth",
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_DIESEL_HEATER_BLE])

    for switch_type in ["power", "automatic_heating", "high_altitude", "bluetooth"]:
        if conf := config.get(switch_type):
            sw_var = await switch.new_switch(conf)
            await cg.register_parented(sw_var, parent)
            cg.add(getattr(parent, f"set_{switch_type}_switch")(sw_var))
