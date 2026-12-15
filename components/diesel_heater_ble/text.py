import esphome.codegen as cg
from esphome.components import text
import esphome.config_validation as cv

from . import CONF_DIESEL_HEATER_BLE, DieselHeaterBLE, diesel_heater_ble_ns

DEPENDENCIES = ["diesel_heater_ble"]
AUTO_LOAD = ["text"]

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_DIESEL_HEATER_BLE): cv.use_id(DieselHeaterBLE),
        cv.Optional("mac_address"): text.text_schema(
            diesel_heater_ble_ns.class_("DieselHeaterMacText", text.Text),
            icon="mdi:bluetooth-connect",
            mode="text",
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_DIESEL_HEATER_BLE])

    if conf := config.get("mac_address"):
        var = await text.new_text(conf, max_length=17)
        await cg.register_parented(var, parent)
        cg.add(parent.set_mac_text(var))
