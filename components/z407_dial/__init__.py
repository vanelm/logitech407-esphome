"""
Z407 Dial Emulator for ESPHome

Impersonates a Logitech Z407 speaker over BLE so the stock dial can drive
Home Assistant actions (media_player volume / transport, etc.).

GATT service 0xFDC2 must be declared on esp32_ble_server in YAML with
advertise: true; this component binds to those characteristics.

The dial discovers FDC2 by UUID (re-pair after the stock speaker still works
when handles are shifted). Linker wraps keep FDC2 16-bit with a tight end
handle, GAP Name+PPCP, and no 0x1801. Open ATT, no SMP.
"""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import esp32_ble, esp32_ble_server
from esphome.components.esp32 import add_src_cmake
from esphome.const import CONF_ID, CONF_TRIGGER_ID
from esphome.core import CORE, HexInt
from esphome import automation

DEPENDENCIES = ["esp32_ble_server"]
AUTO_LOAD = ["esp32_ble_server"]
CODEOWNERS = ["@vanelm"]
MULTI_CONF = False

CONF_COMMAND_CHARACTERISTIC = "command_characteristic"
CONF_RESPONSE_CHARACTERISTIC = "response_characteristic"
CONF_SPOOF_BT_MAC = "spoof_bt_mac"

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
            # Speaker was D3:81:93:94:8F:0E — use +1 on the last octet so the
            # real speaker can stay powered without a MAC clash; re-pair dial after flash.
            cv.Optional(CONF_SPOOF_BT_MAC): cv.mac_address,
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

# Spoof path: keep ESPHome ADV starts on RANDOM so a refresh cannot flip PUBLIC
# before z407_dial.cpp reinstalls the speaker payload. One-line replace; if the
# pattern moves, the runtime set_rand_addr path still runs.
_Z407_RANDOM_ADDR_CMAKE = r"""
# z407_dial: BLE_ADDR_TYPE_RANDOM for spoofed speaker MAC
set(_z407_ble_adv "${CMAKE_CURRENT_SOURCE_DIR}/esphome/components/esp32_ble/ble_advertising.cpp")
if(EXISTS "${_z407_ble_adv}")
  file(READ "${_z407_ble_adv}" _z407_ba)
  if(_z407_ba MATCHES "z407_dial: static random own_addr")
    message(STATUS "z407_dial: ble_advertising.cpp already patched for RANDOM addr")
  else()
    string(REPLACE
      "this->advertising_params_.own_addr_type = BLE_ADDR_TYPE_PUBLIC;"
      "this->advertising_params_.own_addr_type = BLE_ADDR_TYPE_RANDOM;  // z407_dial: static random own_addr (match speaker)"
      _z407_ba_new "${_z407_ba}")
    if(_z407_ba STREQUAL _z407_ba_new)
      message(WARNING "z407_dial: ble_advertising.cpp own_addr_type pattern not found")
    else()
      file(WRITE "${_z407_ble_adv}" "${_z407_ba_new}")
      message(STATUS "z407_dial: patched ble_advertising.cpp → BLE_ADDR_TYPE_RANDOM")
    endif()
  endif()
endif()
"""

# Dial discovers FDC2 by UUID. Wraps fix the 128-bit / e_hdl=0xFFFF trap and
# keep GAP short. No in-tree edits of ESPHome or ESP-IDF sources.
_Z407_HANDLES_CMAKE = r"""
# z407_dial: Bluedroid linker wraps (FDC2 16-bit, GAP Name+PPCP, no 0x1801)
idf_component_get_property(esphome_bt_lib bt COMPONENT_LIB)

set(_z407_handles "${CMAKE_CURRENT_SOURCE_DIR}/esphome/components/z407_dial/bluedroid_z407_handles.c")
set_source_files_properties(
    "${_z407_handles}"
    PROPERTIES
        INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:${esphome_bt_lib},INCLUDE_DIRECTORIES>"
        COMPILE_DEFINITIONS USE_Z407_DIAL_BLUEDROID_HANDLES
)

foreach(_z407_wrap_tgt ${COMPONENT_LIB} ${esphome_bt_lib})
  if(TARGET ${_z407_wrap_tgt})
    target_link_options(${_z407_wrap_tgt} INTERFACE
        "LINKER:--wrap=gatt_profile_db_init"
        "LINKER:--wrap=gap_attr_db_init"
        "LINKER:--wrap=GATTS_CreateService"
        "LINKER:--wrap=GATTS_AddCharacteristic"
        "LINKER:--undefined=__wrap_gatt_profile_db_init"
        "LINKER:--undefined=__wrap_gap_attr_db_init"
        "LINKER:--undefined=__wrap_GATTS_CreateService"
        "LINKER:--undefined=__wrap_GATTS_AddCharacteristic"
    )
  endif()
endforeach()
message(STATUS "z407_dial: Bluedroid handle wraps configured")
"""


async def to_code(config):
    # Native ESP-IDF toolchain: linker wraps only (no ESPHome/IDF source patches).
    # Do NOT import idf_private_headers_* — those only exist on ESPHome dev > 2026.11.1
    # and an ImportError becomes "Component not found: z407_dial".
    if getattr(CORE, "using_toolchain_esp_idf", False) or CORE.is_esp32:
        add_src_cmake(_Z407_HANDLES_CMAKE)
        # Also keep add_build_flag path for PlatformIO / older generators.
        for symbol in (
            "gatt_profile_db_init",
            "gap_attr_db_init",
            "GATTS_CreateService",
            "GATTS_AddCharacteristic",
        ):
            cg.add_build_flag(f"-Wl,--wrap={symbol}")
            cg.add_build_flag(f"-Wl,--undefined=__wrap_{symbol}")

    if CONF_SPOOF_BT_MAC in config:
        mac = config[CONF_SPOOF_BT_MAC]
        cg.add_define("USE_Z407_SPOOF_BT_MAC")
        for i, part in enumerate(mac.parts):
            cg.add_define(f"Z407_SPOOF_BT_MAC_{i}", HexInt(part))
        # Archive + --gc-sections otherwise drop z407_spoof_bt_mac.c (static init only).
        cg.add_build_flag("-Wl,--undefined=z407_spoof_bt_mac_force_link")
        # ADV must use RANDOM own_addr + esp_ble_gap_set_rand_addr (see z407_dial.cpp).
        add_src_cmake(_Z407_RANDOM_ADDR_CMAKE)

    # Stock path is open ATT — GATT/GAP traces are enough; no SMP.
    esp32_ble.register_bt_logger(
        esp32_ble.BTLoggers.GATT,
        esp32_ble.BTLoggers.GAP,
    )

    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    ble = await cg.get_variable(config[esp32_ble.CONF_BLE_ID])
    esp32_ble.register_gatts_event_handler(ble, var)
    esp32_ble.register_gap_event_handler(ble, var)

    command_char = await cg.get_variable(config[CONF_COMMAND_CHARACTERISTIC])
    response_char = await cg.get_variable(config[CONF_RESPONSE_CHARACTERISTIC])
    cg.add(var.set_command_characteristic(command_char))
    cg.add(var.set_response_characteristic(response_char))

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
