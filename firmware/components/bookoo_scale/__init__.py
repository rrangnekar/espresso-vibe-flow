# Bookoo Themis Mini (and other BOOKOO_SC scales) over BLE.
# Protocol: https://github.com/BooKooCode/OpenSource/blob/main/bookoo_mini_scale/protocols.md
# (BOOKOO open-source protocol, MIT licence, (c) 2024 BooKoo). Written from that document;
# no BooKoo code is copied.
# The scale is found by its advertised name (no MAC needed): the ble_client is given a
# placeholder MAC, and this component fills in the real one the first time it sees the scale.
import esphome.codegen as cg
from esphome.components import ble_client, esp32_ble_tracker, sensor, text_sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_ID,
    DEVICE_CLASS_BATTERY,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    UNIT_PERCENT,
)

CODEOWNERS = []
DEPENDENCIES = ["ble_client", "esp32_ble_tracker"]
AUTO_LOAD = ["sensor", "text_sensor"]

CONF_NAME_PREFIX = "name_prefix"
CONF_WEIGHT = "weight"
CONF_FLOW_RATE = "flow_rate"
CONF_BATTERY_LEVEL = "battery_level"
CONF_STATUS = "status"
CONF_LOW_BATTERY = "low_battery"

bookoo_ns = cg.esphome_ns.namespace("bookoo_scale")
BookooScale = bookoo_ns.class_(
    "BookooScale",
    cg.Component,
    ble_client.BLEClientNode,
    esp32_ble_tracker.ESPBTDeviceListener,
)

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(BookooScale),
            cv.Optional(CONF_NAME_PREFIX, default="BOOKOO_SC"): cv.string,
            cv.Optional(CONF_WEIGHT): sensor.sensor_schema(
                unit_of_measurement="g", icon="mdi:scale", accuracy_decimals=1,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_FLOW_RATE): sensor.sensor_schema(
                unit_of_measurement="g/s", icon="mdi:water-outline", accuracy_decimals=1,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_BATTERY_LEVEL): sensor.sensor_schema(
                unit_of_measurement=UNIT_PERCENT, device_class=DEVICE_CLASS_BATTERY,
                accuracy_decimals=0, entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            # "Not connected - shots still work" / "Ready" / "Ready · battery low (12 %)" / "Connected, no data"
            cv.Optional(CONF_STATUS): text_sensor.text_sensor_schema(icon="mdi:scale-balance"),
            cv.Optional(CONF_LOW_BATTERY, default=15): cv.int_range(min=0, max=100),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(ble_client.BLE_CLIENT_SCHEMA)
    .extend(esp32_ble_tracker.ESP_BLE_DEVICE_SCHEMA)
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await ble_client.register_ble_node(var, config)
    await esp32_ble_tracker.register_ble_device(var, config)
    cg.add(var.set_name_prefix(config[CONF_NAME_PREFIX]))
    if CONF_WEIGHT in config:
        cg.add(var.set_weight_sensor(await sensor.new_sensor(config[CONF_WEIGHT])))
    if CONF_FLOW_RATE in config:
        cg.add(var.set_flow_sensor(await sensor.new_sensor(config[CONF_FLOW_RATE])))
    if CONF_BATTERY_LEVEL in config:
        cg.add(var.set_battery_sensor(await sensor.new_sensor(config[CONF_BATTERY_LEVEL])))
    if CONF_STATUS in config:
        cg.add(var.set_status_sensor(await text_sensor.new_text_sensor(config[CONF_STATUS])))
    cg.add(var.set_low_battery(config[CONF_LOW_BATTERY]))
