"""Text sensors for Z407 Dial emulator (BT MAC diagnostics)."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text_sensor
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC
from .. import z407_dial_ns, Z407Dial

DEPENDENCIES = ["z407_dial"]

Z407DialBtMacTextSensor = z407_dial_ns.class_(
    "Z407DialBtMacTextSensor", text_sensor.TextSensor, cg.Component
)

CONF_Z407_DIAL_ID = "z407_dial_id"
CONF_BT_MAC = "bt_mac"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_Z407_DIAL_ID): cv.use_id(Z407Dial),
        cv.Optional(CONF_BT_MAC): text_sensor.text_sensor_schema(
            Z407DialBtMacTextSensor,
            icon="mdi:bluetooth",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    cg.add_global(
        cg.RawStatement(
            '#include "esphome/components/z407_dial/text_sensor/z407_dial_bt_mac_text_sensor.h"'
        )
    )
    # Depend on z407_dial for setup ordering (MAC after BLE/spoof init).
    await cg.get_variable(config[CONF_Z407_DIAL_ID])

    if CONF_BT_MAC in config:
        conf = config[CONF_BT_MAC]
        sens = await text_sensor.new_text_sensor(conf)
        await cg.register_component(sens, conf)
