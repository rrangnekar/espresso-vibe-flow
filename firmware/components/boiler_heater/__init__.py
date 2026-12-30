# Boiler heater control through an SSR: brew by PID, steam on/off, autotune, limits and fault checks.
CODEOWNERS = []
import esphome.codegen as cg
from esphome.components import output
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_OUTPUT

CONF_BREW_MAX = "brew_max"
CONF_STEAM_MAX = "steam_max"
CONF_TRIP = "trip"
CONF_HEAT_RATE = "heat_rate"
CONF_HEAT_LAG = "heat_lag"
CONF_HEAT_LOSS = "heat_loss"
CONF_STEAM_READY_BELOW = "steam_ready_below"
CONF_WATTS = "watts"

boiler_heater_ns = cg.esphome_ns.namespace("boiler_heater")
BoilerHeater = boiler_heater_ns.class_("BoilerHeater", cg.Component)
BoilerConfig = boiler_heater_ns.struct("BoilerConfig")


def _check_limits(config):
    if not config[CONF_BREW_MAX] <= config[CONF_STEAM_MAX] <= config[CONF_TRIP] - 10:
        raise cv.Invalid("limits must rise: brew_max, steam_max, then trip at least 10 C above that")
    return config


# Temperatures are at the boiler sensor, in C. All of these come from the machine file.
CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(BoilerHeater),
            cv.Required(CONF_OUTPUT): cv.use_id(output.BinaryOutput),  # the SSR
            cv.Required(CONF_BREW_MAX): cv.float_range(min=80, max=130),
            cv.Required(CONF_STEAM_MAX): cv.float_range(min=100, max=155),
            cv.Required(CONF_TRIP): cv.float_range(min=110, max=165),
            cv.Required(CONF_HEAT_RATE): cv.float_range(min=0.05, max=10),
            cv.Required(CONF_HEAT_LAG): cv.float_range(min=1, max=120),
            cv.Required(CONF_HEAT_LOSS): cv.float_range(min=0, max=0.01),
            cv.Required(CONF_STEAM_READY_BELOW): cv.float_range(min=0, max=40),
            cv.Required(CONF_WATTS): cv.float_range(min=200, max=5000),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _check_limits,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_output(await cg.get_variable(config[CONF_OUTPUT])))
    keys = (
        CONF_BREW_MAX, CONF_STEAM_MAX, CONF_TRIP, CONF_HEAT_RATE,
        CONF_HEAT_LAG, CONF_HEAT_LOSS, CONF_STEAM_READY_BELOW, CONF_WATTS,
    )
    cg.add(var.configure(cg.StructInitializer(BoilerConfig, *((k, config[k]) for k in keys))))
