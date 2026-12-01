"""
Z407 Dial Emulator for ESPHome

Impersonates a Logitech Z407 speaker over BLE so the stock dial can drive
Home Assistant actions (media_player volume / transport, etc.).

GATT service 0xFDC2 must be declared on esp32_ble_server in YAML with
advertise: true; this component binds to those characteristics.

Also registers a PlatformIO pre-script that patches Bluedroid so FDC2 lands
at the same ATT handles as the real speaker (response 0x0008 / command 0x000B).
Without that the dial finishes SMP and stays silent.
"""
from pathlib import Path

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import esp32, esp32_ble, esp32_ble_server
from esphome.const import CONF_ID, CONF_TRIGGER_ID
from esphome import automation

DEPENDENCIES = ["esp32_ble_server"]
AUTO_LOAD = ["esp32_ble_server"]
CODEOWNERS = ["@vanelm"]
MULTI_CONF = False

CONF_COMMAND_CHARACTERISTIC = "command_characteristic"
CONF_RESPONSE_CHARACTERISTIC = "response_characteristic"
CONF_ALT_COMMAND_CHARACTERISTIC = "alt_command_characteristic"
CONF_ALT_RESPONSE_CHARACTERISTIC = "alt_response_characteristic"

CONF_ON_VOLUME_UP = "on_volume_up"
CONF_ON_VOLUME_DOWN = "on_volume_down"
CONF_ON_PLAY_PAUSE = "on_play_pause"
CONF_ON_NEXT_TRACK = "on_next_track"
CONF_ON_PREVIOUS_TRACK = "on_previous_track"
CONF_ON_BASS_UP = "on_bass_up"
CONF_ON_BASS_DOWN = "on_bass_down"
CONF_ON_BLUETOOTH_PAIR = "on_bluetooth_pair"
CONF_ON_INPUT_BLUETOOTH = "on_input_bluetooth"
CONF_ON_INPUT_AUX = "on_input_aux"
CONF_ON_INPUT_USB = "on_input_usb"
CONF_ON_SOUND_1 = "on_sound_1"
CONF_ON_SOUND_2 = "on_sound_2"
CONF_ON_SOUND_3 = "on_sound_3"
CONF_ON_COMMAND = "on_command"
CONF_ON_STATE = "on_state"

z407_dial_ns = cg.esphome_ns.namespace("z407_dial")
Z407Dial = z407_dial_ns.class_("Z407Dial", cg.Component)
DialState = z407_dial_ns.enum("DialState")

Z407VolumeUpTrigger = z407_dial_ns.class_(
    "Z407VolumeUpTrigger", automation.Trigger.template()
)
Z407VolumeDownTrigger = z407_dial_ns.class_(
    "Z407VolumeDownTrigger", automation.Trigger.template()
)
Z407PlayPauseTrigger = z407_dial_ns.class_(
    "Z407PlayPauseTrigger", automation.Trigger.template()
)
Z407NextTrackTrigger = z407_dial_ns.class_(
    "Z407NextTrackTrigger", automation.Trigger.template()
)
Z407PreviousTrackTrigger = z407_dial_ns.class_(
    "Z407PreviousTrackTrigger", automation.Trigger.template()
)
Z407BassUpTrigger = z407_dial_ns.class_(
    "Z407BassUpTrigger", automation.Trigger.template()
)
Z407BassDownTrigger = z407_dial_ns.class_(
    "Z407BassDownTrigger", automation.Trigger.template()
)
Z407BluetoothPairTrigger = z407_dial_ns.class_(
    "Z407BluetoothPairTrigger", automation.Trigger.template()
)
Z407InputBluetoothTrigger = z407_dial_ns.class_(
    "Z407InputBluetoothTrigger", automation.Trigger.template()
)
Z407InputAuxTrigger = z407_dial_ns.class_(
    "Z407InputAuxTrigger", automation.Trigger.template()
)
Z407InputUsbTrigger = z407_dial_ns.class_(
    "Z407InputUsbTrigger", automation.Trigger.template()
)
Z407Sound1Trigger = z407_dial_ns.class_(
    "Z407Sound1Trigger", automation.Trigger.template()
)
Z407Sound2Trigger = z407_dial_ns.class_(
    "Z407Sound2Trigger", automation.Trigger.template()
)
Z407Sound3Trigger = z407_dial_ns.class_(
    "Z407Sound3Trigger", automation.Trigger.template()
)
Z407DialCommandTrigger = z407_dial_ns.class_(
    "Z407DialCommandTrigger", automation.Trigger.template(cg.uint16)
)
Z407DialStateTrigger = z407_dial_ns.class_(
    "Z407DialStateTrigger", automation.Trigger.template(DialState)
)


def _automation_schema(trigger_class):
    return automation.validate_automation(
        {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(trigger_class)}
    )


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Z407Dial),
            cv.GenerateID(esp32_ble.CONF_BLE_ID): cv.use_id(esp32_ble.ESP32BLE),
            cv.Required(CONF_COMMAND_CHARACTERISTIC): cv.use_id(
                esp32_ble_server.BLECharacteristic
            ),
            cv.Required(CONF_RESPONSE_CHARACTERISTIC): cv.use_id(
                esp32_ble_server.BLECharacteristic
            ),
            cv.Optional(CONF_ALT_COMMAND_CHARACTERISTIC): cv.use_id(
                esp32_ble_server.BLECharacteristic
            ),
            cv.Optional(CONF_ALT_RESPONSE_CHARACTERISTIC): cv.use_id(
                esp32_ble_server.BLECharacteristic
            ),
            cv.Optional(CONF_ON_VOLUME_UP): _automation_schema(Z407VolumeUpTrigger),
            cv.Optional(CONF_ON_VOLUME_DOWN): _automation_schema(Z407VolumeDownTrigger),
            cv.Optional(CONF_ON_PLAY_PAUSE): _automation_schema(Z407PlayPauseTrigger),
            cv.Optional(CONF_ON_NEXT_TRACK): _automation_schema(Z407NextTrackTrigger),
            cv.Optional(CONF_ON_PREVIOUS_TRACK): _automation_schema(
                Z407PreviousTrackTrigger
            ),
            cv.Optional(CONF_ON_BASS_UP): _automation_schema(Z407BassUpTrigger),
            cv.Optional(CONF_ON_BASS_DOWN): _automation_schema(Z407BassDownTrigger),
            cv.Optional(CONF_ON_BLUETOOTH_PAIR): _automation_schema(
                Z407BluetoothPairTrigger
            ),
            cv.Optional(CONF_ON_INPUT_BLUETOOTH): _automation_schema(
                Z407InputBluetoothTrigger
            ),
            cv.Optional(CONF_ON_INPUT_AUX): _automation_schema(Z407InputAuxTrigger),
            cv.Optional(CONF_ON_INPUT_USB): _automation_schema(Z407InputUsbTrigger),
            cv.Optional(CONF_ON_SOUND_1): _automation_schema(Z407Sound1Trigger),
            cv.Optional(CONF_ON_SOUND_2): _automation_schema(Z407Sound2Trigger),
            cv.Optional(CONF_ON_SOUND_3): _automation_schema(Z407Sound3Trigger),
            cv.Optional(CONF_ON_COMMAND): _automation_schema(Z407DialCommandTrigger),
            cv.Optional(CONF_ON_STATE): _automation_schema(Z407DialStateTrigger),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on("esp32"),
)


async def to_code(config):
    # Patch Bluedroid + ble_server create order so ATT handles match the real Z407
    esp32.add_extra_script(
        "pre",
        "patch_z407_gatt_handles.py",
        Path(__file__).parent / "patch_z407_gatt_handles.py.script",
    )

    # Bluedroid traces — CCCD/value writes show up under GATT/SMP
    esp32_ble.register_bt_logger(
        esp32_ble.BTLoggers.GATT,
        esp32_ble.BTLoggers.SMP,
        esp32_ble.BTLoggers.GAP,
    )

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    ble = await cg.get_variable(config[esp32_ble.CONF_BLE_ID])
    # Raw ATT + connect BDA (needed to kick encryption like the real speaker)
    esp32_ble.register_gatts_event_handler(ble, var)
    esp32_ble.register_gap_event_handler(ble, var)

    command_char = await cg.get_variable(config[CONF_COMMAND_CHARACTERISTIC])
    response_char = await cg.get_variable(config[CONF_RESPONSE_CHARACTERISTIC])
    cg.add(var.set_command_characteristic(command_char))
    cg.add(var.set_response_characteristic(response_char))
    if CONF_ALT_COMMAND_CHARACTERISTIC in config:
        alt_cmd = await cg.get_variable(config[CONF_ALT_COMMAND_CHARACTERISTIC])
        cg.add(var.set_alt_command_characteristic(alt_cmd))
    if CONF_ALT_RESPONSE_CHARACTERISTIC in config:
        alt_resp = await cg.get_variable(config[CONF_ALT_RESPONSE_CHARACTERISTIC])
        cg.add(var.set_alt_response_characteristic(alt_resp))

    # Trigger classes live in automation.h (external component include path)
    cg.add_global(
        cg.RawStatement('#include "esphome/components/z407_dial/automation.h"')
    )

    for conf in config.get(CONF_ON_VOLUME_UP, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_VOLUME_DOWN, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_PLAY_PAUSE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_NEXT_TRACK, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_PREVIOUS_TRACK, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_BASS_UP, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_BASS_DOWN, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_BLUETOOTH_PAIR, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_INPUT_BLUETOOTH, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_INPUT_AUX, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_INPUT_USB, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_SOUND_1, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_SOUND_2, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_SOUND_3, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_COMMAND, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [(cg.uint16, "command")], conf)

    for conf in config.get(CONF_ON_STATE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [(DialState, "state")], conf)
