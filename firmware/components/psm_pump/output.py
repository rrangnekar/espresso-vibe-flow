from esphome import pins
import esphome.codegen as cg
from esphome.components import output
import esphome.config_validation as cv
from esphome.const import CONF_ID

CONF_GATE_PIN = "gate_pin"
CONF_ZERO_CROSS_PIN = "zero_cross_pin"
CONF_MIN_ZC_INTERVAL = "min_zero_cross_interval"
CONF_ZC_TIMEOUT = "zero_cross_timeout"
CONF_VALID_WIDTH_MIN = "valid_pulse_width_min"
CONF_VALID_WIDTH_MAX = "valid_pulse_width_max"
CONF_FULL_WIDTH_MAX = "full_power_pulse_width_max"
CONF_PROBE_INTERVAL = "probe_interval"
CONF_DIAGNOSTICS = "diagnostics"
CONF_ZC_EDGE = "zero_cross_interrupt_type"
CONF_MAINS_FREQUENCY = "mains_frequency"
CONF_SHOT_START_PULSES = "shot_start_pulses"
CONF_SHOT_START_MAX_GAP = "shot_start_max_gap"

gpio_ns = cg.esphome_ns.namespace("gpio")
ZC_EDGES = {
    "RISING": gpio_ns.INTERRUPT_RISING_EDGE,
    "FALLING": gpio_ns.INTERRUPT_FALLING_EDGE,
}

psm_pump_ns = cg.esphome_ns.namespace("psm_pump")
PSMOutput = psm_pump_ns.class_("PSMOutput", output.FloatOutput, cg.Component)

CONFIG_SCHEMA = output.FLOAT_OUTPUT_SCHEMA.extend(
    {
        cv.Required(CONF_ID): cv.declare_id(PSMOutput),
        cv.Required(CONF_GATE_PIN): pins.internal_gpio_output_pin_schema,
        cv.Required(CONF_ZERO_CROSS_PIN): pins.internal_gpio_input_pin_schema,
        cv.Optional(CONF_ZC_EDGE, default="RISING"): cv.enum(ZC_EDGES, upper=True),
        # Half-cycle is 8.33 ms @ 60 Hz / 10 ms @ 50 Hz; faster pulses are noise.
        cv.Optional(
            CONF_MIN_ZC_INTERVAL, default="6000us"
        ): cv.positive_time_period_microseconds,
        # Only pulses this wide count as real mains. Machine-specific: on the Bambino, idle
        # leakage gives ~10 ms pulses; real mains ~0.5 ms (full power) to ~4 ms (pre-infusion).
        cv.Optional(
            CONF_VALID_WIDTH_MIN, default="250us"
        ): cv.positive_time_period_microseconds,
        cv.Optional(
            CONF_VALID_WIDTH_MAX, default="6ms"
        ): cv.positive_time_period_microseconds,
        # Machine at full power: valid pulses one cycle apart and no wider than this.
        cv.Optional(
            CONF_FULL_WIDTH_MAX, default="1200us"
        ): cv.positive_time_period_microseconds,
        # Pass at least one cycle this often, even at 0 %, so a running shot stays visible.
        cv.Optional(
            CONF_PROBE_INTERVAL, default="500ms"
        ): cv.positive_time_period_milliseconds,
        # No valid pulse for this long => pump not being called. Keep it above probe_interval.
        cv.Optional(
            CONF_ZC_TIMEOUT, default="600ms"
        ): cv.positive_time_period_milliseconds,
        # Mains frequency: sets the full-power pulse spacing and the PSM cycle timing.
        cv.Optional(CONF_MAINS_FREQUENCY, default="60Hz"): cv.All(
            cv.frequency, cv.float_range(min=45, max=65)
        ),
        # A pump call starts after this many valid pulses in a row, each at most
        # shot_start_max_gap after the previous one (filters stray leakage pulses).
        cv.Optional(CONF_SHOT_START_PULSES, default=4): cv.int_range(min=1, max=50),
        cv.Optional(
            CONF_SHOT_START_MAX_GAP, default="40ms"
        ): cv.positive_time_period_microseconds,
        # Log Z-C pulse statistics once per second (tag "zcdiag"). Boot default; can be
        # changed at runtime with set_diagnostics() (the "Zero-cross logging" switch).
        cv.Optional(CONF_DIAGNOSTICS, default=False): cv.boolean,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await output.register_output(var, config)

    gate = await cg.gpio_pin_expression(config[CONF_GATE_PIN])
    cg.add(var.set_gate_pin(gate))
    zc = await cg.gpio_pin_expression(config[CONF_ZERO_CROSS_PIN])
    cg.add(var.set_zero_cross_pin(zc))
    cg.add(var.set_zero_cross_interrupt_type(config[CONF_ZC_EDGE]))
    cg.add(var.set_min_zero_cross_interval(config[CONF_MIN_ZC_INTERVAL].total_microseconds))
    cg.add(
        var.set_valid_pulse_width(
            config[CONF_VALID_WIDTH_MIN].total_microseconds,
            config[CONF_VALID_WIDTH_MAX].total_microseconds,
        )
    )
    cg.add(var.set_full_power_pulse_width_max(config[CONF_FULL_WIDTH_MAX].total_microseconds))
    cg.add(var.set_probe_interval(config[CONF_PROBE_INTERVAL].total_milliseconds))
    cg.add(var.set_mains_frequency(config[CONF_MAINS_FREQUENCY]))
    cg.add(
        var.set_shot_start(
            config[CONF_SHOT_START_PULSES],
            config[CONF_SHOT_START_MAX_GAP].total_microseconds,
        )
    )
    cg.add(var.set_diagnostics(config[CONF_DIAGNOSTICS]))
    cg.add(var.set_zero_cross_timeout(config[CONF_ZC_TIMEOUT].total_milliseconds))
