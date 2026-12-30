# Shot history: the last N espresso shots, kept in flash and served as /shots.json for the
# web page's "Shot history" box. Shots are added from YAML with id(...).record(...).
import esphome.codegen as cg
from esphome.components import web_server_base
from esphome.components.web_server_base import CONF_WEB_SERVER_BASE_ID
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_SENSOR
from esphome.core import CORE

CODEOWNERS = []
AUTO_LOAD = ["web_server_base"]

shot_log_ns = cg.esphome_ns.namespace("shot_log")
ShotLog = shot_log_ns.class_("ShotLog", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(ShotLog),
        cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(web_server_base.WebServerBase),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    cg.add_define("USE_SHOT_LOG")  # /profiles.json tells the web page there is a history
    if any(str(s.get(CONF_ID)) == "boiler_temperature" for s in CORE.config.get(CONF_SENSOR, [])):
        cg.add_define("USE_SHOT_LOG_TEMPERATURE")  # features/temperature.yaml: the graphs have it too
    base = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    var = cg.new_Pvariable(config[CONF_ID], base)
    await cg.register_component(var, config)
