"""
Z407 Dial Emulator for ESPHome

Impersonates a Logitech Z407 speaker over BLE so the stock dial can drive
Home Assistant actions (media_player volume / transport, etc.).

GATT service 0xFDC2 must be declared on esp32_ble_server in YAML with
advertise: true (before 0x180A); this component binds to those characteristics.

Bluedroid linker wraps + a CMake patch force the real-speaker ATT layout
(GAP 1-5, FDC2 6-B → response 0x0008 / command 0x000B). Sniffer: open ATT,
no SMP — wrong handles still leave the dial silent after connect.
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
CONF_ALT_COMMAND_CHARACTERISTIC = "alt_command_characteristic"
CONF_ALT_RESPONSE_CHARACTERISTIC = "alt_response_characteristic"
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
            cv.Optional(CONF_ALT_COMMAND_CHARACTERISTIC): cv.use_id(
                esp32_ble_server.BLECharacteristic
            ),
            cv.Optional(CONF_ALT_RESPONSE_CHARACTERISTIC): cv.use_id(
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

# Create FDC2 before Device Information so handles land at 0x0006-0x000B.
# CMake [=*[...]=*] brackets keep real newlines for string(REPLACE).
_BLE_SERVER_PATCH_CMAKE = r"""
# z407_dial: reorder esp32_ble_server service creation (FDC2 before DIS)
set(_z407_ble_server "${CMAKE_CURRENT_SOURCE_DIR}/esphome/components/esp32_ble_server/ble_server.cpp")
if(EXISTS "${_z407_ble_server}")
  file(READ "${_z407_ble_server}" _z407_bs)
  if(_z407_bs MATCHES "z407_dial: create FDC2 BEFORE")
    message(STATUS "z407_dial: ble_server.cpp already patched")
  else()
    # ESPHome 2026.11 uses services_ as vector of entries with .service
    set(_z407_old [=[        // Create the device information service first so
        // it is at the top of the GATT table
        this->device_information_service_->do_create(this);
        // Create all services previously created
        for (auto &entry : this->services_) {
          if (entry.service == this->device_information_service_) {
            continue;
          }
          entry.service->do_create(this);
        }
]=])
    set(_z407_new [=[        // z407_dial: create FDC2 BEFORE 0x180A (real speaker has no DIS ahead of FDC2)
        for (auto &entry : this->services_) {
          if (entry.service == this->device_information_service_) {
            continue;
          }
          entry.service->do_create(this);
        }
        this->device_information_service_->do_create(this);
]=])
    string(REPLACE "${_z407_old}" "${_z407_new}" _z407_bs_new "${_z407_bs}")
    if(_z407_bs STREQUAL _z407_bs_new)
      message(WARNING "z407_dial: ble_server.cpp create-order pattern not found")
    else()
      file(WRITE "${_z407_ble_server}" "${_z407_bs_new}")
      message(STATUS "z407_dial: patched ble_server.cpp create order (FDC2 before DIS)")
    endif()
  endif()
endif()

# Match real Z407 ADV: flags 0x0A, UUID then mfg, empty scan response (no name/tx/dup UUID)
set(_z407_adv_payload "${CMAKE_CURRENT_SOURCE_DIR}/esphome/components/ble_device_base/adv_payload.h")
if(EXISTS "${_z407_adv_payload}")
  file(READ "${_z407_adv_payload}" _z407_ap)
  if(_z407_ap MATCHES "z407_dial: speaker ADV layout")
    message(STATUS "z407_dial: adv_payload.h already patched")
  else()
    set(_z407_ap_old [=[inline void build_adv_packets(const AdvContent &content, AdvPayload &adv, AdvPayload &rsp) {
  const bool priority = content.priority_uuid.is_set();
  AdvPayload &extras = priority ? rsp : adv;
  adv.add_flags(0x06);  // LE general discoverable, BR/EDR not supported
  extras.add_appearance(content.appearance);
  if (content.name_in_adv)
    adv.add_name(content.name, content.name_len);
  rsp.add_name(content.name, content.name_len);
  extras.add_manufacturer_data(content.manufacturer_data);
  rsp.add_tx_power(content.tx_power_dbm);
  if (priority) {
    adv.add_uuids({&content.priority_uuid, 1});
  } else {
    adv.add_uuids(content.uuids);
  }
  rsp.add_uuids(content.uuids, content.priority_uuid);
  adv.add_service_data(content.service_data);
  if (!priority)
    rsp.add_service_data(content.service_data);
}
]=])
    set(_z407_ap_new [=[inline void build_adv_packets(const AdvContent &content, AdvPayload &adv, AdvPayload &rsp) {
  // z407_dial: speaker ADV layout — 02010A + UUIDs + Logitech mfg; no name/tx/dup in scan rsp
  (void) rsp;
  adv.add_flags(0x0A);  // LE general discoverable + LE and BR/EDR Capable (Controller)
  if (content.priority_uuid.is_set()) {
    adv.add_uuids({&content.priority_uuid, 1});
  } else {
    adv.add_uuids(content.uuids);
  }
  adv.add_manufacturer_data(content.manufacturer_data);
  adv.add_service_data(content.service_data);
  if (content.name_in_adv)
    adv.add_name(content.name, content.name_len);
}
]=])
    string(REPLACE "${_z407_ap_old}" "${_z407_ap_new}" _z407_ap_new_file "${_z407_ap}")
    if(_z407_ap STREQUAL _z407_ap_new_file)
      message(WARNING "z407_dial: adv_payload.h build_adv_packets pattern not found")
    else()
      file(WRITE "${_z407_adv_payload}" "${_z407_ap_new_file}")
      message(STATUS "z407_dial: patched adv_payload.h for speaker ADV (flags 0x0A, no scan-rsp fluff)")
    endif()
  endif()
endif()
"""

# Spoof path only: advertise as static-random (real speaker is "random" in nRF, not public).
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

# Linker --wrap is flaky when the call site lives in the same bt archive (HA
# 2026.11 / IDF 5.x often shows resp=0x000B cmd=0x000E = +3 from 0x1801).
# Patch Bluedroid sources in-tree AND keep wraps as a second line of defense.
_Z407_HANDLES_CMAKE = r"""
# z407_dial: force GAP 1-5 + FDC2 6-B (no 0x1801)
idf_component_get_property(esphome_bt_lib bt COMPONENT_LIB)
idf_component_get_property(_z407_bt_dir bt COMPONENT_DIR)

set(_z407_handles "${CMAKE_CURRENT_SOURCE_DIR}/esphome/components/z407_dial/bluedroid_z407_handles.c")
set_source_files_properties(
    "${_z407_handles}"
    PROPERTIES
        INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:${esphome_bt_lib},INCLUDE_DIRECTORIES>"
        COMPILE_DEFINITIONS USE_Z407_DIAL_BLUEDROID_HANDLES
)

# --- Patch gatt_attr.c: skip Generic Attribute 0x1801 entirely ---
set(_z407_gatt_attr "${_z407_bt_dir}/host/bluedroid/stack/gatt/gatt_attr.c")
if(EXISTS "${_z407_gatt_attr}")
  file(READ "${_z407_gatt_attr}" _z407_ga)
  if(_z407_ga MATCHES "z407_dial: skip 0x1801")
    message(STATUS "z407_dial: gatt_attr.c already patched (no 0x1801)")
  else()
    string(REGEX REPLACE
      "(void[ \t]+gatt_profile_db_init[ \t]*\\([ \t]*void[ \t]*\\)[ \t]*\\{)"
      "\\1\n    /* z407_dial: skip 0x1801 — dial needs GAP@1-5 FDC2@6-B */\n    return;"
      _z407_ga_new "${_z407_ga}")
    if(_z407_ga STREQUAL _z407_ga_new)
      message(WARNING "z407_dial: gatt_profile_db_init pattern not found in gatt_attr.c")
    else()
      file(WRITE "${_z407_gatt_attr}" "${_z407_ga_new}")
      message(STATUS "z407_dial: patched gatt_attr.c → no 0x1801")
    endif()
  endif()
else()
  message(WARNING "z407_dial: gatt_attr.c not found at ${_z407_gatt_attr}")
endif()

# --- Patch gap_ble.c: Device Name + PPCP only (real speaker), fix start hdls ---
set(_z407_gap_ble "${_z407_bt_dir}/host/bluedroid/stack/gap/gap_ble.c")
if(EXISTS "${_z407_gap_ble}")
  file(READ "${_z407_gap_ble}" _z407_gb)
  if(_z407_gb MATCHES "z407_dial: skip GATT_UUID_GAP_ICON" AND _z407_gb MATCHES "app_start_hdl = 6")
    message(STATUS "z407_dial: gap_ble.c already patched (GAP Name+PPCP)")
  else()
    # CreateService → 5 handles + fixed start hdls (also upgrades older appearance-only patch).
    string(REPLACE
      "service_handle = GATTS_CreateService (gap_cb.gatt_if, &uuid, 0, GAP_MAX_ATTR_NUM, TRUE);"
      "/* z407_dial: GAP Name+PPCP (5 handles: svc+name+ppcp) like real speaker */\n    gatt_cb.hdl_cfg.gatt_start_hdl = 50;\n    gatt_cb.hdl_cfg.gap_start_hdl = 1;\n    gatt_cb.hdl_cfg.app_start_hdl = 6;\n    service_handle = GATTS_CreateService (gap_cb.gatt_if, &uuid, 0, 5, TRUE);"
      _z407_gb "${_z407_gb}")
    string(REPLACE
      "/* z407_dial: GAP 5 handles (svc+name+appearance) like real speaker */"
      "/* z407_dial: GAP Name+PPCP (5 handles: svc+name+ppcp) like real speaker */"
      _z407_gb "${_z407_gb}")
    # Drop Appearance (Icon) — real Z407 has PPCP at @5, not Appearance.
    string(REGEX REPLACE
      "/\\*[ \t]*add Icon characteristic[^*]*\\*/[ \t\n]*uuid\\.uu\\.uuid16 = p_db_attr->uuid = GATT_UUID_GAP_ICON;[ \t\n]*p_db_attr->handle = GATTS_AddCharacteristic\\(service_handle, &uuid,[ \t\n]*#if[^#]*#endif[ \t\n]*NULL, NULL\\);[ \t\n]*p_db_attr \\+\\+;"
      "/* z407_dial: skip GATT_UUID_GAP_ICON (Appearance) */"
      _z407_gb "${_z407_gb}")
    # Drop Central Address Resolution.
    string(REGEX REPLACE
      "/\\*[ \t]*add Central address resolution Characteristic[^*]*\\*/[ \t\n]*uuid\\.len = LEN_UUID_16;[ \t\n]*uuid\\.uu\\.uuid16 = p_db_attr->uuid = GATT_UUID_GAP_CENTRAL_ADDR_RESOL;[ \t\n]*p_db_attr->handle = GATTS_AddCharacteristic\\(service_handle, &uuid,[ \t\n]*GATT_PERM_READ, GATT_CHAR_PROP_BIT_READ,[ \t\n]*NULL, NULL\\);[ \t\n]*p_db_attr->attr_value\\.addr_resolution = 0;[ \t\n]*p_db_attr\\+\\+;"
      "/* z407_dial: skip GATT_UUID_GAP_CENTRAL_ADDR_RESOL */"
      _z407_gb "${_z407_gb}")
    file(WRITE "${_z407_gap_ble}" "${_z407_gb}")
    if(_z407_gb MATCHES "z407_dial: skip GATT_UUID_GAP_ICON")
      message(STATUS "z407_dial: patched gap_ble.c → GAP Name+PPCP @1-5, app@6")
    else()
      message(WARNING "z407_dial: gap_ble.c Icon strip failed — linker wrap must skip Appearance")
    endif()
  endif()
else()
  message(WARNING "z407_dial: gap_ble.c not found at ${_z407_gap_ble}")
endif()

# Linker wraps (backup if source patch misses)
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
message(STATUS "z407_dial: Bluedroid handle source patches + wraps configured")
"""


async def to_code(config):
    # Native ESP-IDF toolchain (HA 2026.11): linker wraps + CMake patch.
    # Do NOT import idf_private_headers_* — those only exist on ESPHome dev > 2026.11.1
    # and an ImportError becomes "Component not found: z407_dial".
    add_src_cmake(_BLE_SERVER_PATCH_CMAKE)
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
