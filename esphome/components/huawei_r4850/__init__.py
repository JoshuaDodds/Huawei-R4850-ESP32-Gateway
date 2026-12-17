"""Huawei R4850G2 rectifier gateway: CAN polling, settings (48.0 V hard cap), release latch, REST API."""

import esphome.codegen as cg
from esphome import pins
from esphome.components import web_server_base
from esphome.components.esp32 import include_builtin_idf_component
from esphome.components.web_server_base import CONF_WEB_SERVER_BASE_ID
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_RX_PIN, CONF_TX_PIN

CODEOWNERS = ["@JoshuaDodds"]
DEPENDENCIES = ["network", "esp32"]
AUTO_LOAD = ["web_server_base"]
MULTI_CONF = False

CONF_HUAWEI_R4850_ID = "huawei_r4850_id"
CONF_LISTEN_ONLY = "listen_only"
CONF_POLL_INTERVAL = "poll_interval"
CONF_STALE_TIMEOUT = "stale_timeout"
CONF_STARTUP_HOLDOFF = "startup_holdoff"
CONF_PUBLISH_INTERVAL = "publish_interval"
CONF_FIRMWARE_VERSION = "firmware_version"
CONF_ALLOW_SETTINGS_WRITES = "allow_settings_writes"
CONF_ALLOW_STANDBY = "allow_standby"
CONF_ALLOW_EMERGENCY_TEST = "allow_emergency_test"

huawei_ns = cg.esphome_ns.namespace("huawei_r4850")
HuaweiR4850 = huawei_ns.class_("HuaweiR4850", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(HuaweiR4850),
        cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(web_server_base.WebServerBase),
        cv.Required(CONF_TX_PIN): pins.internal_gpio_output_pin_number,
        cv.Required(CONF_RX_PIN): pins.internal_gpio_input_pin_number,
        # true: the TWAI node never leaves listen-only (can never transmit or ACK)
        cv.Optional(CONF_LISTEN_ONLY, default=False): cv.boolean,
        cv.Optional(CONF_POLL_INTERVAL, default="1000ms"): cv.All(
            cv.positive_time_period_milliseconds,
            cv.Range(min=cv.TimePeriod(milliseconds=250), max=cv.TimePeriod(seconds=10)),
        ),
        cv.Optional(CONF_STALE_TIMEOUT, default="3000ms"): cv.All(
            cv.positive_time_period_milliseconds,
            cv.Range(min=cv.TimePeriod(milliseconds=500), max=cv.TimePeriod(seconds=60)),
        ),
        # Listen-only after boot until the rectifier has been heard this long without a gap.
        cv.Optional(CONF_STARTUP_HOLDOFF, default="20s"): cv.All(
            cv.positive_time_period_milliseconds,
            cv.Range(min=cv.TimePeriod(seconds=5), max=cv.TimePeriod(seconds=120)),
        ),
        cv.Optional(CONF_PUBLISH_INTERVAL, default="1000ms"): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_FIRMWARE_VERSION, default="unknown"): cv.string_strict,
        # Online/offline setting writes over the API. The 48.0 V voltage cap is compiled into the
        # encoder and applies whatever this says.
        cv.Optional(CONF_ALLOW_SETTINGS_WRITES, default=False): cv.boolean,
        # EXPERIMENTAL: POST /api/v1/control/standby switches the rectifier output off (01 32)
        cv.Optional(CONF_ALLOW_STANDBY, default=False): cv.boolean,
        # TEST ONLY: POST /api/v1/control/emergency-off|-clear (01 31 = 01 / 00)
        cv.Optional(CONF_ALLOW_EMERGENCY_TEST, default=False): cv.boolean,
    }
).extend(cv.COMPONENT_SCHEMA)


def _validate_timing(config):
    if config[CONF_STALE_TIMEOUT] <= config[CONF_POLL_INTERVAL]:
        raise cv.Invalid(f"{CONF_STALE_TIMEOUT} must be longer than {CONF_POLL_INTERVAL}")
    return config


CONFIG_SCHEMA = cv.All(CONFIG_SCHEMA, _validate_timing)


async def to_code(config):
    base = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    var = cg.new_Pvariable(config[CONF_ID], base)
    await cg.register_component(var, config)
    # ESP-IDF 6 TWAI node API (the legacy driver is not built for the ESP32-C5)
    include_builtin_idf_component("esp_driver_twai")
    cg.add(var.set_pins(config[CONF_TX_PIN], config[CONF_RX_PIN]))
    cg.add(var.set_always_listen_only(config[CONF_LISTEN_ONLY]))
    cg.add(var.set_poll_interval(config[CONF_POLL_INTERVAL].total_milliseconds))
    cg.add(var.set_stale_timeout(config[CONF_STALE_TIMEOUT].total_milliseconds))
    cg.add(var.set_startup_holdoff(config[CONF_STARTUP_HOLDOFF].total_milliseconds))
    cg.add(var.set_publish_interval(config[CONF_PUBLISH_INTERVAL].total_milliseconds))
    cg.add(var.set_firmware_version(config[CONF_FIRMWARE_VERSION]))
    cg.add(var.set_allow_settings_writes(config[CONF_ALLOW_SETTINGS_WRITES]))
    cg.add(var.set_allow_standby(config[CONF_ALLOW_STANDBY]))
    cg.add(var.set_allow_emergency_test(config[CONF_ALLOW_EMERGENCY_TEST]))
