import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_HUAWEI_R4850_ID, HuaweiR4850

CONF_CAN_STATE = "can_state"
CONF_CONTROL_STATE = "control_state"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_HUAWEI_R4850_ID): cv.use_id(HuaweiR4850),
        cv.Optional(CONF_CAN_STATE): text_sensor.text_sensor_schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
        cv.Optional(CONF_CONTROL_STATE): text_sensor.text_sensor_schema(),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_HUAWEI_R4850_ID])
    if CONF_CAN_STATE in config:
        cg.add(hub.set_can_state_sensor(await text_sensor.new_text_sensor(config[CONF_CAN_STATE])))
    if CONF_CONTROL_STATE in config:
        cg.add(hub.set_control_state_sensor(await text_sensor.new_text_sensor(config[CONF_CONTROL_STATE])))
