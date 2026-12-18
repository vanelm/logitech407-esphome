// Linker wraps for the Z407 dial GATT server.
// The dial discovers FDC2 by UUID; handles may sit above a DIS hole after
// ESPHome creates 0x180A first. Wraps still force FDC2 to 16-bit with a tight
// end handle (YAML integer 0xFDC2 otherwise becomes 128-bit / e_hdl=0xFFFF
// and the dial stalls). Quoted YAML "FDC2" is already UUID16. GAP stays
// Name+PPCP; 0x1801 is omitted.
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
static UINT16 z407_fdc2_s_hdl_;
static UINT16 z407_fdc2_e_hdl_;

// Real Z407 has no Generic Attribute service (0x1801).
void __wrap_gatt_profile_db_init(void) {
  esp_rom_printf("[z407_handles] skip 0x1801 (gatt_profile_db_init)\n");
}

// ESPHome parse_uuid(0xFDC2) uses from_uint32 → LEN_UUID_32, which Bluedroid
// expands to 128-bit. YAML "FDC2" is from_raw → UUID16. Stock uses 16-bit.
static bool z407_uuid_is_fdc2_(const tBT_UUID *u) {
  if (u == NULL)
    return false;
  if (u->len == LEN_UUID_16)
    return u->uu.uuid16 == 0xFDC2;
  if (u->len == LEN_UUID_32)
    return (u->uu.uuid32 & 0x0000FFFFu) == 0xFDC2;
  if (u->len == LEN_UUID_128) {
    // ATT/LE: … c2 fd 00 00 at bytes 12-15 of 0000fdc2-0000-1000-8000-00805f9b34fb
    const UINT8 *b = u->uu.uuid128;
    if (b[12] == 0xc2 && b[13] == 0xfd && b[14] == 0x00 && b[15] == 0x00)
      return true;
    // Some stacks store UUID-string order (BE) in uuid128
    if (b[2] == 0xfd && b[3] == 0xc2)
      return true;
  }
  return false;
}

// Clamp FDC2 end handle after attrs are populated (CreateService alone still
// left e_hdl=0xFFFF on ESP-IDF 5.5 / control-pairing-003).
void z407_fix_fdc2_gatt_db(void) {
  if (z407_fdc2_s_hdl_ == 0 || z407_fdc2_e_hdl_ == 0)
    return;
  for (int i = 0; i < GATT_MAX_SR_PROFILES; i++) {
    tGATT_SR_REG *r = &gatt_cb.sr_reg[i];
    if (!r->in_use || r->s_hdl != z407_fdc2_s_hdl_)
      continue;
    if (r->e_hdl != z407_fdc2_e_hdl_) {
      esp_rom_printf("[z407_handles] fix FDC2 sr_reg[%d] e_hdl %u → 0x%04X\n", i,
                     (unsigned) r->e_hdl, (unsigned) z407_fdc2_e_hdl_);
      r->e_hdl = z407_fdc2_e_hdl_;
    }
    if (r->p_db != NULL)
      r->p_db->end_handle = z407_fdc2_e_hdl_;
  }
  for (int i = 0; i < GATT_MAX_SR_PROFILES; i++) {
    tGATT_HDL_LIST_ELEM *h = &gatt_cb.hdl_list[i];
    if (!h->in_use || h->asgn_range.s_handle != z407_fdc2_s_hdl_)
      continue;
    if (h->asgn_range.e_handle != z407_fdc2_e_hdl_) {
      esp_rom_printf("[z407_handles] fix FDC2 hdl_list[%d] e_handle %u → 0x%04X\n", i,
                     (unsigned) h->asgn_range.e_handle, (unsigned) z407_fdc2_e_hdl_);
    }
    h->asgn_range.e_handle = z407_fdc2_e_hdl_;
    h->svc_db.end_handle = z407_fdc2_e_hdl_;
  }
}

UINT16 __wrap_GATTS_CreateService(tGATT_IF gatt_if, tBT_UUID *p_svc_uuid, UINT16 svc_inst,
                                  UINT16 num_handles, BOOLEAN is_pri) {
  // Always clamp GAP to 5 handles (svc + name + ppcp) — stock Bluedroid
  // asks for GAP_MAX_ATTR_NUM and then also adds pref-conn / addr-resolution.
  // 0x1800 — do not use UUID_SERVCLASS_GAP_SERVER (not in the private headers we get).
  if (p_svc_uuid != NULL && p_svc_uuid->len == LEN_UUID_16 && p_svc_uuid->uu.uuid16 == 0x1800) {
    esp_rom_printf("[z407_handles] GAP CreateService %u → 5\n", (unsigned) num_handles);
    num_handles = 5;
  }
  // Real speaker Read By Group: GAP 1-5 + FDC2 6-B as *16-bit* UUIDs in one PDU.
  // control-pairing-003: still 128-bit / end=0xFFFF because YAML 0xFDC2 → uint32.
  if (z407_uuid_is_fdc2_(p_svc_uuid)) {
    esp_rom_printf("[z407_handles] FDC2 CreateService len=%u num=%u → 16-bit/6\n",
                   p_svc_uuid ? (unsigned) p_svc_uuid->len : 0, (unsigned) num_handles);
    p_svc_uuid->len = LEN_UUID_16;
    p_svc_uuid->uu.uuid16 = 0xFDC2;
    num_handles = 6;
  }
  UINT16 s_hdl = __real_GATTS_CreateService(gatt_if, p_svc_uuid, svc_inst, num_handles, is_pri);
  if (s_hdl != 0 && p_svc_uuid != NULL && p_svc_uuid->len == LEN_UUID_16 &&
      p_svc_uuid->uu.uuid16 == 0xFDC2) {
    z407_fdc2_s_hdl_ = s_hdl;
    z407_fdc2_e_hdl_ = (UINT16) (s_hdl + 5);
    esp_rom_printf("[z407_handles] FDC2 handles 0x%04X-0x%04X\n", (unsigned) z407_fdc2_s_hdl_,
                   (unsigned) z407_fdc2_e_hdl_);
  }
  return s_hdl;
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

#else   // !USE_Z407_DIAL_BLUEDROID_HANDLES

void z407_fix_fdc2_gatt_db(void) {}

#endif  // USE_Z407_DIAL_BLUEDROID_HANDLES
