import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_CURRENT,
    DEVICE_CLASS_FREQUENCY,
    DEVICE_CLASS_POWER,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_VOLTAGE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_AMPERE,
    UNIT_CELSIUS,
    UNIT_HERTZ,
    UNIT_PERCENT,
    UNIT_VOLT,
    UNIT_WATT,
)

from . import CONF_HUAWEI_R4850_ID, HuaweiR4850

# Key -> (index of proto::Field, schema). Order of the indices MUST match proto::Field.
FIELDS = {
    "input_power": (0, dict(unit_of_measurement=UNIT_WATT, accuracy_decimals=1, device_class=DEVICE_CLASS_POWER)),
    "input_frequency": (1, dict(unit_of_measurement=UNIT_HERTZ, accuracy_decimals=2, device_class=DEVICE_CLASS_FREQUENCY)),
    "input_current": (2, dict(unit_of_measurement=UNIT_AMPERE, accuracy_decimals=2, device_class=DEVICE_CLASS_CURRENT)),
    "output_power": (3, dict(unit_of_measurement=UNIT_WATT, accuracy_decimals=1, device_class=DEVICE_CLASS_POWER)),
    "efficiency": (4, dict(unit_of_measurement=UNIT_PERCENT, accuracy_decimals=1)),
    "output_voltage": (5, dict(unit_of_measurement=UNIT_VOLT, accuracy_decimals=2, device_class=DEVICE_CLASS_VOLTAGE)),
    "max_output_current_raw": (6, dict(accuracy_decimals=0, entity_category=ENTITY_CATEGORY_DIAGNOSTIC)),
    "input_voltage": (7, dict(unit_of_measurement=UNIT_VOLT, accuracy_decimals=1, device_class=DEVICE_CLASS_VOLTAGE)),
    "output_temperature": (8, dict(unit_of_measurement=UNIT_CELSIUS, accuracy_decimals=1, device_class=DEVICE_CLASS_TEMPERATURE)),
    "input_temperature": (9, dict(unit_of_measurement=UNIT_CELSIUS, accuracy_decimals=1, device_class=DEVICE_CLASS_TEMPERATURE)),
    "output_current": (10, dict(unit_of_measurement=UNIT_AMPERE, accuracy_decimals=2, device_class=DEVICE_CLASS_CURRENT)),
    "output_current_alt": (11, dict(unit_of_measurement=UNIT_AMPERE, accuracy_decimals=2, entity_category=ENTITY_CATEGORY_DIAGNOSTIC)),
    "operating_hours": (12, dict(unit_of_measurement="h", accuracy_decimals=0, entity_category=ENTITY_CATEGORY_DIAGNOSTIC)),
}
CONF_FRAMES_RX = "frames_received"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_HUAWEI_R4850_ID): cv.use_id(HuaweiR4850),
        **{
            cv.Optional(key): sensor.sensor_schema(state_class=STATE_CLASS_MEASUREMENT, **kw)
            for key, (_, kw) in FIELDS.items()
        },
        cv.Optional(CONF_FRAMES_RX): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_HUAWEI_R4850_ID])
    for key, (index, _) in FIELDS.items():
        if key in config:
            s = await sensor.new_sensor(config[key])
            cg.add(hub.set_field_sensor(index, s))
    if CONF_FRAMES_RX in config:
        s = await sensor.new_sensor(config[CONF_FRAMES_RX])
        cg.add(hub.set_frames_rx_sensor(s))
