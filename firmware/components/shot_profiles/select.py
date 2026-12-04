import math
import re

import esphome.codegen as cg
from esphome.components import select, text, text_sensor, web_server_base
from esphome.components.web_server_base import CONF_WEB_SERVER_BASE_ID
import esphome.config_validation as cv
from esphome.const import CONF_INITIAL_OPTION, CONF_RESTORE_VALUE

CONF_PROFILES = "profiles"
CONF_NAME = "name"
CONF_RECIPE = "recipe"
CONF_STATUS = "status"
CONF_RECOMMENDATION = "recommendation"
CONF_DOSE = "dose"
CONF_MANUAL_OPTION = "manual_option"
CONF_HANDLER_ID = "profiles_handler_id"
CONF_MACHINE = "machine"
CONF_PUMP = "pump"
CONF_TYPICAL_PI = "typical_pre_infusion"
CONF_PROFILE_NAME = "profile_name"
RECIPE_MAX = 255
NAME_MAX = 32

AUTO_LOAD = ["web_server_base", "text", "text_sensor"]

shot_profiles_ns = cg.esphome_ns.namespace("shot_profiles")
ShotProfileSelect = shot_profiles_ns.class_(
    "ShotProfileSelect", select.Select, cg.Component
)
ProfileRecipeText = shot_profiles_ns.class_("ProfileRecipeText", text.Text)
ProfileNameText = shot_profiles_ns.class_("ProfileNameText", text.Text)
ProfilesHandler = shot_profiles_ns.class_("ProfilesHandler", cg.Component)


# --- Recipe check at compile time: same rules as profile_parser.h ------------------------
_NUM = r"(?:\d+(?:\.\d*)?|\.\d+)"


def _num(s):
    if not re.fullmatch(_NUM, s):
        return None
    v = float(s)
    return v if math.isfinite(v) else None


def _duration(s):
    s = s.lower()
    mult = 1.0
    if len(s) > 2 and s.endswith("ms"):
        s, mult = s[:-2], 0.001
    elif s.endswith("s"):
        s = s[:-1]
    v = _num(s)
    if v is None or v <= 0 or v * mult > 600:
        return None
    return v * mult


def _pct(s):
    if s.endswith("%"):
        s = s[:-1]
    v = _num(s)
    return v if v is not None and 0 <= v <= 100 else None


def _power(s):
    dash = s.find("-", 1)
    if dash < 0:
        return _pct(s) is not None
    return _pct(s[:dash]) is not None and _pct(s[dash + 1 :]) is not None


def _until(s):
    s = s.lower()
    sign = s[0] if s[:1] in ("+", "<", ">") else ""
    s = s[len(sign) :]
    flow = len(s) > 3 and s.endswith("g/s")
    if flow:
        s = s[:-3]
    elif s.endswith("g"):
        s = s[:-1]
    else:
        return False
    v = _num(s)
    if v is None or v <= 0:
        return False
    if flow:
        return sign != "+" and v <= 20
    return sign != "<" and v <= 200


def check_recipe(src):
    """Returns None if OK (or empty), else the error text."""
    steps = 0
    last_has_until = last_untimed = False
    for n, seg in enumerate([s.strip() for s in src.split(";") if s.strip()], 1):
        where = f"step {n} ('{seg}')"
        tok = seg.split()
        has_until = has_max = False
        dur = max_s = None
        while len(tok) >= 4:
            kw = tok[-2].lower()
            if kw == "until" and not has_until:
                if not _until(tok[-1]):
                    return f"{where}: bad trigger '{tok[-1]}' (use 4g, +4g, 1.5g/s or <1g/s)"
                has_until = True
            elif kw == "max" and not has_max:
                max_s = _duration(tok[-1])
                if max_s is None:
                    return f"{where}: bad max '{tok[-1]}' (use 20s)"
                has_max = True
            else:
                break
            tok = tok[:-2]
        if not tok:
            return f"{where}: need <duration> <power>"
        if not _power(tok[-1]):
            if len(tok) < 2:
                return f"{where}: need <duration> <power>"
            return f"{where}: bad power '{tok[-1]}' (use 0-100 or 25-100)"
        dur = _duration(tok[-2]) if len(tok) >= 2 else None
        if len(tok) >= 2 and dur is None and tok[-2][:1] in "0123456789.":
            return f"{where}: bad duration '{tok[-2]}' (use 4s, 1500ms)"
        if has_max and not has_until:
            return f"{where}: max needs a trigger (until ...)"
        if has_max and dur is not None and max_s < dur:
            return f"{where}: max is shorter than the step"
        if last_untimed:
            return f"step {n - 1}: needs a time (only the last step can leave it out)"
        last_untimed = dur is None
        if dur is None and "-" in tok[-1][1:]:
            a, b = tok[-1].replace("%", "").split("-", 1)
            if float(a) != float(b):
                return f"step {n}: a ramp needs a time"
        steps += 1
        last_has_until = has_until
    if steps and last_has_until:
        return "the last step can't have a trigger: it runs until you stop the shot"
    return None


def _validate_recipe(value):
    value = cv.string(value)
    if len(value) > RECIPE_MAX:
        raise cv.Invalid(f"recipe is {len(value)} characters, the limit is {RECIPE_MAX}")
    err = check_recipe(value)
    if err:
        raise cv.Invalid(f"recipe: {err}")
    return value


PROFILE_SCHEMA = cv.Schema(
    {
        # Default name shown in the dropdown (renamable at runtime with "Profile name").
        cv.Required(CONF_NAME): cv.All(cv.string_strict, cv.Length(min=1, max=NAME_MAX)),
        cv.Optional(CONF_RECIPE, default=""): _validate_recipe,  # default recipe ("" = empty slot)
    }
)


def _validate(config):
    names = [p[CONF_NAME] for p in config[CONF_PROFILES]]
    if CONF_MANUAL_OPTION in config:
        names.append(config[CONF_MANUAL_OPTION])
    dupes = {n for n in names if names.count(n) > 1}
    if dupes:
        raise cv.Invalid(f"Duplicate profile names: {', '.join(sorted(dupes))}")
    init = config.get(CONF_INITIAL_OPTION, names[0])
    if init not in names:
        raise cv.Invalid(
            f"initial_option '{init}' is not one of the profiles [{', '.join(names)}]",
            path=[CONF_INITIAL_OPTION],
        )
    config[CONF_INITIAL_OPTION] = init
    return config


CONFIG_SCHEMA = cv.All(
    select.select_schema(ShotProfileSelect)
    .extend(
        {
            cv.Required(CONF_PROFILES): cv.All(
                cv.ensure_list(PROFILE_SCHEMA), cv.Length(min=1)
            ),
            # Optional extra dropdown entry that hands control to a manual power slider.
            cv.Optional(CONF_MANUAL_OPTION): cv.string_strict,
            # Text entity that shows and edits the selected profile's recipe.
            cv.Required(CONF_RECIPE): text.text_schema(ProfileRecipeText, mode="TEXT"),
            # Optional text entity that renames the selected profile ("" = its default name).
            cv.Optional(CONF_PROFILE_NAME): text.text_schema(ProfileNameText, mode="TEXT"),
            # OK / exact error for the selected profile's recipe.
            cv.Optional(CONF_STATUS): text_sensor.text_sensor_schema(),
            # Roast and ratio the selected recipe suits, e.g. "medium 1:2 18g/36g" (information only).
            cv.Optional(CONF_RECOMMENDATION): text_sensor.text_sensor_schema().extend(
                {cv.Optional(CONF_DOSE, default=18.0): cv.float_range(min=1, max=50)}
            ),
            # The espresso machine, for the web page's labels and graphs.
            cv.Optional(CONF_MACHINE, default={}): cv.Schema(
                {
                    cv.Optional(CONF_NAME, default="Machine"): cv.string_strict,
                    # How long its own pre-infusion usually runs before the handover (0 = none).
                    cv.Optional(CONF_TYPICAL_PI, default="0s"): cv.positive_time_period_milliseconds,
                    # Pump model whose curve gives the pressure estimate ("" = no estimate).
                    cv.Optional(CONF_PUMP, default=""): cv.string,
                }
            ),
            cv.Optional(CONF_INITIAL_OPTION): cv.string_strict,
            cv.Optional(CONF_RESTORE_VALUE, default=True): cv.boolean,
            # Serves /profiles.json for the profile cards on the web page.
            cv.GenerateID(CONF_HANDLER_ID): cv.declare_id(ProfilesHandler),
            cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(web_server_base.WebServerBase),
        }
    )
    .extend(cv.COMPONENT_SCHEMA),
    _validate,
)


async def to_code(config):
    profiles = config[CONF_PROFILES]
    names = [p[CONF_NAME] for p in profiles]
    if CONF_MANUAL_OPTION in config:
        names.append(config[CONF_MANUAL_OPTION])
    var = await select.new_select(config, options=names)
    await cg.register_component(var, config)

    for prof in profiles:
        cg.add(var.add_profile(prof[CONF_NAME], prof[CONF_RECIPE]))
    if CONF_MANUAL_OPTION in config:
        cg.add(var.add_profile(config[CONF_MANUAL_OPTION], ""))
        cg.add(var.set_manual_index(len(names) - 1))

    rt = await text.new_text(config[CONF_RECIPE], min_length=0, max_length=RECIPE_MAX)
    cg.add(rt.set_parent(var))
    cg.add(var.set_recipe_text(rt))
    if CONF_PROFILE_NAME in config:
        nt = await text.new_text(config[CONF_PROFILE_NAME], min_length=0, max_length=NAME_MAX)
        cg.add(nt.set_parent(var))
        cg.add(var.set_name_text(nt))
    if CONF_STATUS in config:
        st = await text_sensor.new_text_sensor(config[CONF_STATUS])
        cg.add(var.set_status_sensor(st))
    if CONF_RECOMMENDATION in config:
        rs = await text_sensor.new_text_sensor(config[CONF_RECOMMENDATION])
        cg.add(var.set_recommendation(rs, config[CONF_RECOMMENDATION][CONF_DOSE]))
    cg.add(var.set_initial_index(names.index(config[CONF_INITIAL_OPTION])))
    cg.add(var.set_restore(config[CONF_RESTORE_VALUE]))
    m = config[CONF_MACHINE]
    cg.add(var.set_machine(m[CONF_NAME], m[CONF_TYPICAL_PI].total_milliseconds / 1000.0, m[CONF_PUMP]))

    base = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    handler = cg.new_Pvariable(config[CONF_HANDLER_ID], base, var)
    await cg.register_component(handler, {})
