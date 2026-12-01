"""Binary sensor platform for Z407 Dial emulator — dial connected status."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor
from esphome.const import DEVICE_CLASS_CONNECTIVITY
from .. import z407_dial_ns, Z407Dial

DEPENDENCIES = ["z407_dial"]

Z407DialBinarySensor = z407_dial_ns.class_(
    "Z407DialBinarySensor", binary_sensor.BinarySensor, cg.Component
)

CONF_Z407_DIAL_ID = "z407_dial_id"
CONF_CONNECTED = "connected"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_Z407_DIAL_ID): cv.use_id(Z407Dial),
        cv.Optional(CONF_CONNECTED): binary_sensor.binary_sensor_schema(
            Z407DialBinarySensor,
            device_class=DEVICE_CLASS_CONNECTIVITY,
            icon="mdi:knob",
        ),
    }
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_Z407_DIAL_ID])

    if CONF_CONNECTED in config:
        conf = config[CONF_CONNECTED]
        sens = await binary_sensor.new_binary_sensor(conf)
        await cg.register_component(sens, conf)
        cg.add(sens.set_parent(parent))
