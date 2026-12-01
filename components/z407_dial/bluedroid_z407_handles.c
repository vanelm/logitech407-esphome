// Linker wraps so the dial's hardcoded ATT handles match a real Z407 speaker:
//   GAP 0x1800 at 0x0001-0x0005, FDC2 at 0x0006-0x000B (resp=0x0008, cmd=0x000B).
// Stock ESP-IDF: GATT@1, GAP@20, APP@40 — dial finishes SMP and stays silent.
//
// Compiled only with Bluedroid private headers (see __init__.py).

#ifdef USE_Z407_DIAL_BLUEDROID_HANDLES

#include <stdbool.h>

#include "common/bt_target.h"
#include "gatt_int.h"
#include "stack/gatt_api.h"
#include "stack/gattdefs.h"

void __real_gatt_profile_db_init(void);
void __real_gap_attr_db_init(void);
UINT16 __real_GATTS_CreateService(tGATT_IF gatt_if, tBT_UUID *p_svc_uuid, UINT16 svc_inst,
                                  UINT16 num_handles, BOOLEAN is_pri);

static bool z407_gap5_;

// Real Z407 has no Generic Attribute service (0x1801).
void __wrap_gatt_profile_db_init(void) {}

UINT16 __wrap_GATTS_CreateService(tGATT_IF gatt_if, tBT_UUID *p_svc_uuid, UINT16 svc_inst,
                                  UINT16 num_handles, BOOLEAN is_pri) {
  // Stock gap_attr_db_init reserves GAP_MAX_ATTR_NUM (~11) handles; the real
  // speaker GAP is only handles 1-5 (Device Name + Appearance). Clamp while
  // our gap_attr_db_init wrap is on the stack; later AddCharacteristic calls
  // for PPCP/CAR simply fail to allocate and are ignored.
  // 0x1800 = GAP — avoid UUID_SERVCLASS_GAP_SERVER (needs sdpdefs.h not always visible)
  if (z407_gap5_ && p_svc_uuid != NULL && p_svc_uuid->len == LEN_UUID_16 &&
      p_svc_uuid->uu.uuid16 == 0x1800) {
    num_handles = 5;
  }
  return __real_GATTS_CreateService(gatt_if, p_svc_uuid, svc_inst, num_handles, is_pri);
}

void __wrap_gap_attr_db_init(void) {
  // Speaker-like map before GAP is created. gatt_profile_db_init was skipped.
  gatt_cb.hdl_cfg.gatt_start_hdl = 50;
  gatt_cb.hdl_cfg.gap_start_hdl = 1;
  gatt_cb.hdl_cfg.app_start_hdl = 6;

  z407_gap5_ = true;
  __real_gap_attr_db_init();
  z407_gap5_ = false;
}

#endif  // USE_Z407_DIAL_BLUEDROID_HANDLES
