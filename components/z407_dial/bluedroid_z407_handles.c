// Linker wraps so the dial's hardcoded ATT handles match a real Z407 speaker:
//   GAP 0x1800 at 0x0001-0x0005, FDC2 at 0x0006-0x000B (resp=0x0008, cmd=0x000B).
// Also force response char props to 0x92 (READ|NOTIFY|EXT) like the real unit.
//
// Compiled with USE_Z407_DIAL_BLUEDROID_HANDLES + Bluedroid private includes
// (see __init__.py CMake). Linker wraps must come from target_link_options.

#include "esphome/core/defines.h"

#ifdef USE_Z407_DIAL_BLUEDROID_HANDLES

#include <stdbool.h>

#include "esp_rom_sys.h"

#include "common/bt_target.h"
#include "gatt_int.h"
#include "stack/gatt_api.h"
#include "stack/gattdefs.h"

void __real_gatt_profile_db_init(void);
void __real_gap_attr_db_init(void);
UINT16 __real_GATTS_CreateService(tGATT_IF gatt_if, tBT_UUID *p_svc_uuid, UINT16 svc_inst,
                                  UINT16 num_handles, BOOLEAN is_pri);
UINT16 __real_GATTS_AddCharacteristic(UINT16 service_handle, tBT_UUID *p_char_uuid, tGATT_PERM perm,
                                      tGATT_CHAR_PROP property, tGATT_ATTR_VAL *attr_val,
                                      tGATTS_ATTR_CONTROL *control);

static bool z407_gap5_;

// Real Z407 has no Generic Attribute service (0x1801).
void __wrap_gatt_profile_db_init(void) {
  esp_rom_printf("[z407_handles] skip 0x1801 (gatt_profile_db_init)\n");
}

UINT16 __wrap_GATTS_CreateService(tGATT_IF gatt_if, tBT_UUID *p_svc_uuid, UINT16 svc_inst,
                                  UINT16 num_handles, BOOLEAN is_pri) {
  // Always clamp GAP to 5 handles (svc + name + appearance) — stock Bluedroid
  // asks for GAP_MAX_ATTR_NUM and then also adds pref-conn / addr-resolution.
  // 0x1800 — do not use UUID_SERVCLASS_GAP_SERVER (not in the private headers we get).
  if (p_svc_uuid != NULL && p_svc_uuid->len == LEN_UUID_16 && p_svc_uuid->uu.uuid16 == 0x1800) {
    esp_rom_printf("[z407_handles] GAP CreateService %u → 5\n", (unsigned) num_handles);
    num_handles = 5;
  }
  return __real_GATTS_CreateService(gatt_if, p_svc_uuid, svc_inst, num_handles, is_pri);
}

void __wrap_gap_attr_db_init(void) {
  gatt_cb.hdl_cfg.gatt_start_hdl = 50;
  gatt_cb.hdl_cfg.gap_start_hdl = 1;
  gatt_cb.hdl_cfg.app_start_hdl = 6;
  esp_rom_printf("[z407_handles] gap_attr_db_init gap=1 app=6 gatt=50\n");

  z407_gap5_ = true;
  __real_gap_attr_db_init();
  z407_gap5_ = false;
}

UINT16 __wrap_GATTS_AddCharacteristic(UINT16 service_handle, tBT_UUID *p_char_uuid, tGATT_PERM perm,
                                      tGATT_CHAR_PROP property, tGATT_ATTR_VAL *attr_val,
                                      tGATTS_ATTR_CONTROL *control) {
  // Real speaker GAP 1–5 (nRF): Device Name @3 + PPCP @5 — NOT Appearance.
  // Some ESP-IDF builds never add PPCP (only Name+Icon); sniffer then shows char
  // discovery 1→3→8→B (Name, Response, Command) with holes at 4–5. Force Name+PPCP.
  if (z407_gap5_ && p_char_uuid != NULL && p_char_uuid->len == LEN_UUID_16) {
    UINT16 u = p_char_uuid->uu.uuid16;
    if (u == GATT_UUID_GAP_DEVICE_NAME) {
      // Stock speaker: Device Name props=0x0A (Read|Write), PPCP props=0x02.
      perm = (tGATT_PERM) (GATT_PERM_READ | GATT_PERM_WRITE);
      property = (tGATT_CHAR_PROP) (GATT_CHAR_PROP_BIT_READ | GATT_CHAR_PROP_BIT_WRITE);
      UINT16 h = __real_GATTS_AddCharacteristic(service_handle, p_char_uuid, perm, property,
                                                  attr_val, control);
      tBT_UUID ppcp;
      ppcp.len = LEN_UUID_16;
      ppcp.uu.uuid16 = GATT_UUID_GAP_PREF_CONN_PARAM;
      UINT16 ph =
          __real_GATTS_AddCharacteristic(service_handle, &ppcp, GATT_PERM_READ,
                                         GATT_CHAR_PROP_BIT_READ, NULL, NULL);
      esp_rom_printf("[z407_handles] GAP Name props=0x0A + PPCP (ppcp_add=%u)\n", (unsigned) ph);
      return h;
    }
    if (u == GATT_UUID_GAP_PREF_CONN_PARAM) {
      esp_rom_printf("[z407_handles] skip GAP PPCP (already forced after Name)\n");
      return 0;
    }
    esp_rom_printf("[z407_handles] skip GAP char uuid=0x%04x\n", (unsigned) u);
    return 0;
  }

  // Real speaker response char: props=0x92 = READ|NOTIFY|EXT_PROP (no 0x2900 descr;
  // only CCCD at 0x0009). ESPHome YAML cannot set EXT; OR it in for notify-only
  // 128-bit chars (our FDC2 response — command is write-only).
  if (p_char_uuid != NULL && p_char_uuid->len == LEN_UUID_128 &&
      (property & GATT_CHAR_PROP_BIT_NOTIFY) != 0 &&
      (property & GATT_CHAR_PROP_BIT_WRITE) == 0 &&
      (property & GATT_CHAR_PROP_BIT_WRITE_NR) == 0) {
    property = (tGATT_CHAR_PROP) (property | GATT_CHAR_PROP_BIT_EXT_PROP);
    esp_rom_printf("[z407_handles] FDC2 response props → 0x%02x (want 0x92)\n",
                   (unsigned) property);
  }
  return __real_GATTS_AddCharacteristic(service_handle, p_char_uuid, perm, property, attr_val,
                                        control);
}

#endif  // USE_Z407_DIAL_BLUEDROID_HANDLES
