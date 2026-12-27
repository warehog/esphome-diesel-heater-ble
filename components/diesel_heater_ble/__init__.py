import esphome.codegen as cg
from esphome.components import ble_client, time
import esphome.config_validation as cv
from esphome.const import CONF_ID

CODEOWNERS = ["@warehog"]
DEPENDENCIES = ["ble_client"]

CONF_DIESEL_HEATER_BLE = "diesel_heater_ble"
CONF_PROTOCOL = "protocol"
CONF_PASSKEY = "passkey"
CONF_TIME_ID = "time_id"
CONF_POLL_INTERVAL = "poll_interval"
CONF_STATE_TIMEOUT = "state_timeout"
CONF_ACK_TIMEOUT = "ack_timeout"
CONF_WRITE_TIMEOUT = "write_timeout"
CONF_RETRIES = "retries"
CONF_SERVICE_UUID = "service_uuid"
CONF_CHARACTERISTIC_UUID = "characteristic_uuid"
CONF_WRITE_UUID = "write_uuid"
DEFAULT_SERVICE_UUID = "0000ffe0-0000-1000-8000-00805f9b34fb"
DEFAULT_CHARACTERISTIC_UUID = "0000ffe1-0000-1000-8000-00805f9b34fb"

diesel_heater_ble_ns = cg.esphome_ns.namespace("diesel_heater_ble")
DieselHeaterBLE = diesel_heater_ble_ns.class_(
    "DieselHeaterBLE", cg.Component, ble_client.BLEClientNode
)
ProtocolVariant = diesel_heater_ble_ns.enum("ProtocolVariant", is_class=True)

PROTOCOL_VARIANTS = {
    "auto": ProtocolVariant.UNKNOWN,
    "aa55_plain": ProtocolVariant.MD1_AA55_PLAIN,
    "aa55_encrypted": ProtocolVariant.MD2_AA55_ENCRYPTED,
    "aa66_plain": ProtocolVariant.MD3_AA66_PLAIN,
    "aa66_encrypted": ProtocolVariant.MD4_AA66_ENCRYPTED,
    # AirHeaterCC family: AB BA responses on service FFF0.
    "baab": ProtocolVariant.BAAB_ABBA,
}

CONFIG_SCHEMA = (
    cv.Schema({
        cv.GenerateID(): cv.declare_id(DieselHeaterBLE),
        cv.Optional(CONF_PROTOCOL, default="auto"): cv.enum(PROTOCOL_VARIANTS, lower=True),
        cv.Optional(CONF_PASSKEY, default=1234): cv.int_range(min=1, max=9999),
        cv.Optional(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
        # Status cadence is a host choice, not a device limit: the controller
        # answers every request. 500 ms halves the age of every published state
        # and the wait a command spends behind a poll; raise it back to 1000ms
        # if a controller turns out to dislike the faster cadence.
        cv.Optional(CONF_POLL_INTERVAL, default="500ms"): cv.positive_time_period_milliseconds,
        # Silence longer than this (30 polls) with an established link means the controller
        # stopped answering; entities are made unavailable and the link is rebuilt.
        cv.Optional(CONF_STATE_TIMEOUT, default="15s"): cv.positive_time_period_milliseconds,
        # How long one frame waits for its echo, and how many resends follow a
        # miss. The controller echoes promptly, so a shorter wait plus one resend
        # bounds a command at ~1.6 s instead of 4.5 s.
        cv.Optional(CONF_ACK_TIMEOUT, default="800ms"): cv.positive_time_period_milliseconds,
        # How long a GATT write may stay without its completion. Some
        # controllers answer a Write Request in ~1 s and the first frame also
        # queues behind the notify-enable descriptor write; after this bound
        # the link is rebuilt instead of waiting for state_timeout.
        cv.Optional(CONF_WRITE_TIMEOUT, default="3000ms"): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_RETRIES, default=1): cv.int_range(min=0, max=5),
        # GATT UUIDs; the AirHeaterCC family uses service FFF0 with a separate
        # notify (FFF1) and write (FFF2) characteristic.
        cv.Optional(CONF_SERVICE_UUID, default=DEFAULT_SERVICE_UUID): cv.uuid,
        cv.Optional(CONF_CHARACTERISTIC_UUID, default=DEFAULT_CHARACTERISTIC_UUID): cv.uuid,
        cv.Optional(CONF_WRITE_UUID): cv.uuid,
    })
    .extend(cv.COMPONENT_SCHEMA)
    .extend(ble_client.BLE_CLIENT_SCHEMA)
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    cg.add(var.set_protocol(config[CONF_PROTOCOL]))
    cg.add(var.set_passkey(config[CONF_PASSKEY]))
    cg.add(var.set_poll_interval(config[CONF_POLL_INTERVAL].total_milliseconds))
    cg.add(var.set_state_timeout(config[CONF_STATE_TIMEOUT].total_milliseconds))
    cg.add(var.set_command_timings(config[CONF_ACK_TIMEOUT].total_milliseconds, config[CONF_RETRIES]))
    cg.add(var.set_write_timeout(config[CONF_WRITE_TIMEOUT].total_milliseconds))
    cg.add(var.set_service_uuid(str(config[CONF_SERVICE_UUID])))
    cg.add(var.set_characteristic_uuid(str(config[CONF_CHARACTERISTIC_UUID])))
    if CONF_WRITE_UUID in config:
        cg.add(var.set_write_uuid(str(config[CONF_WRITE_UUID])))
    if CONF_TIME_ID in config:
        clock = await cg.get_variable(config[CONF_TIME_ID])
        cg.add(var.set_time(clock))
    await cg.register_component(var, config)
    await ble_client.register_ble_node(var, config)
