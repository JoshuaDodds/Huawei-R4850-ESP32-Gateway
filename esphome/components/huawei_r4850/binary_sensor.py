import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_CONNECTIVITY, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_HUAWEI_R4850_ID, HuaweiR4850

CONF_TELEMETRY_VALID = "telemetry_valid"
CONF_RECTIFIER_SEEN = "rectifier_seen"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_HUAWEI_R4850_ID): cv.use_id(HuaweiR4850),
        cv.Optional(CONF_TELEMETRY_VALID): binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_CONNECTIVITY),
        cv.Optional(CONF_RECTIFIER_SEEN): binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_CONNECTIVITY, entity_category=ENTITY_CATEGORY_DIAGNOSTIC
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_HUAWEI_R4850_ID])
    if CONF_TELEMETRY_VALID in config:
        cg.add(hub.set_telemetry_valid_sensor(await binary_sensor.new_binary_sensor(config[CONF_TELEMETRY_VALID])))
    if CONF_RECTIFIER_SEEN in config:
        cg.add(hub.set_rectifier_seen_sensor(await binary_sensor.new_binary_sensor(config[CONF_RECTIFIER_SEEN])))
