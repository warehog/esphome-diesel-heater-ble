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
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_DIESEL_HEATER_BLE])

    for switch_type in ["power", "automatic_heating"]:
        if conf := config.get(switch_type):
            sw_var = await switch.new_switch(conf)
            await cg.register_parented(sw_var, parent)
            cg.add(getattr(parent, f"set_{switch_type}_switch")(sw_var))
