"""Connect my Cerberus settings to ESPHome.

The schema checks the names and types in my YAML files. Then to_code connects
the board to the display, button, and any Home Assistant controls I enabled.
I can test the face and its reactions separately in plain C++.
"""

from esphome import automation
import esphome.codegen as cg
from esphome.components import binary_sensor, display, light, output, text, text_sensor
from esphome.components import time as time_
import esphome.config_validation as cv
from esphome.const import CONF_ID, DEVICE_CLASS_PROBLEM

DEPENDENCIES = ["esp32", "display"]
AUTO_LOAD = ["binary_sensor", "output", "text_sensor"]

CONF_DISPLAY_ID = "display_id"
CONF_BACKLIGHT = "backlight"
CONF_LITTLE_LIGHT = "little_light"
CONF_BUTTON = "button"
CONF_WATCH = "watch"
CONF_HEARTBEAT = "heartbeat"
CONF_NIGHT_GRACE = "night_grace"
CONF_DAY_GRACE = "day_grace"
CONF_ON_LOCK_REQUEST = "on_lock_request"
CONF_STATE = "state"
CONF_ALARM = "alarm"

# I can leave any of the other boxes empty once I choose a lock.
WATCHED = ("lock", "door", "person", "doorbell", "battery")

cerberus_ns = cg.esphome_ns.namespace("cerberus")
Cerberus = cerberus_ns.class_("Cerberus", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Cerberus),
        cv.Required(CONF_DISPLAY_ID): cv.use_id(display.Display),
        cv.Optional(CONF_BACKLIGHT): cv.use_id(output.FloatOutput),
        cv.Optional(CONF_LITTLE_LIGHT): cv.use_id(light.LightState),
        cv.Optional(CONF_BUTTON): cv.use_id(binary_sensor.BinarySensor),
        # Each box holds an entity ID from Home Assistant.
        cv.Optional(CONF_WATCH): cv.All(
            cv.requires_component("api"),
            cv.Schema({cv.Optional(what): cv.use_id(text.Text) for what in WATCHED}),
        ),
        # A reply from the clock tells me Home Assistant is still there.
        cv.Optional(CONF_HEARTBEAT): cv.use_id(time_.RealTimeClock),
        cv.Optional(CONF_NIGHT_GRACE, default="5min"): cv.positive_time_period_seconds,
        cv.Optional(CONF_DAY_GRACE, default="0s"): cv.positive_time_period_seconds,
        cv.Optional(CONF_ON_LOCK_REQUEST): automation.validate_automation(single=True),
        cv.Optional(CONF_STATE): text_sensor.text_sensor_schema(icon="mdi:eye"),
        cv.Optional(CONF_ALARM): binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_PROBLEM
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_display(await cg.get_variable(config[CONF_DISPLAY_ID])))
    for key, setter in (
        (CONF_BACKLIGHT, var.set_backlight),
        (CONF_LITTLE_LIGHT, var.set_little_light),
        (CONF_BUTTON, var.set_button),
    ):
        if key in config:
            cg.add(setter(await cg.get_variable(config[key])))
    if CONF_WATCH in config:
        cg.add_define("USE_CERBERUS_WATCH")
        cg.add_define("USE_API_HOMEASSISTANT_STATES")
        for what, box in config[CONF_WATCH].items():
            cg.add(getattr(var, f"set_watch_{what}")(await cg.get_variable(box)))
    if CONF_LITTLE_LIGHT in config:
        cg.add_define("USE_CERBERUS_LITTLE_LIGHT")
    if CONF_HEARTBEAT in config:
        cg.add_define("USE_CERBERUS_HEARTBEAT")
        cg.add(var.set_heartbeat(await cg.get_variable(config[CONF_HEARTBEAT])))

    cg.add(var.set_night_grace(config[CONF_NIGHT_GRACE].total_seconds))
    cg.add(var.set_day_grace(config[CONF_DAY_GRACE].total_seconds))

    if CONF_ON_LOCK_REQUEST in config:
        await automation.build_automation(
            var.get_lock_request_trigger(), [], config[CONF_ON_LOCK_REQUEST]
        )
    if CONF_STATE in config:
        cg.add(var.set_state_sensor(await text_sensor.new_text_sensor(config[CONF_STATE])))
    if CONF_ALARM in config:
        cg.add(var.set_alarm_sensor(await binary_sensor.new_binary_sensor(config[CONF_ALARM])))
