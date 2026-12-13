#include "z407_dial.h"
#include "esphome/core/application.h"
#include "esphome/components/esp32_ble/ble.h"
#include "esphome/components/esp32_ble/ble_uuid.h"

#include <cstdio>
#include <cstring>
#include <string>

#include <esp_gap_ble_api.h>

#ifdef USE_Z407_SPOOF_BT_MAC
#include "esp_mac.h"
#endif

extern "C" void z407_fix_fdc2_gatt_db(void);

#ifdef USE_ESP32

namespace esphome {
namespace z407_dial {

using namespace z407_protocol;

namespace {

const char *gatts_event_name_(esp_gatts_cb_event_t event) {
  switch (event) {
    case ESP_GATTS_CONNECT_EVT:
      return "CONNECT";
    case ESP_GATTS_DISCONNECT_EVT:
      return "DISCONNECT";
    case ESP_GATTS_READ_EVT:
      return "READ";
    case ESP_GATTS_WRITE_EVT:
      return "WRITE";
    case ESP_GATTS_EXEC_WRITE_EVT:
      return "EXEC_WRITE";
    case ESP_GATTS_MTU_EVT:
      return "MTU";
    case ESP_GATTS_CONF_EVT:
      return "CONF";
    case ESP_GATTS_ADD_CHAR_EVT:
      return "ADD_CHAR";
    case ESP_GATTS_ADD_CHAR_DESCR_EVT:
      return "ADD_DESCR";
    case ESP_GATTS_CREATE_EVT:
      return "CREATE_SVC";
    case ESP_GATTS_START_EVT:
      return "START_SVC";
    default:
      return nullptr;
  }
}

}  // namespace

std::string Z407Dial::format_hex_(std::span<const uint8_t> data) {
  std::string out;
  out.reserve(data.size() * 3);
  char buf[4];
  for (size_t i = 0; i < data.size(); i++) {
    if (i)
      out.push_back(' ');
    snprintf(buf, sizeof(buf), "%02X", data[i]);
    out += buf;
  }
  return out;
}

void Z407Dial::setup() {
  ESP_LOGCONFIG(TAG, "Setting up Z407 Dial emulator...");

  if (esp32_ble_server::global_ble_server == nullptr) {
    ESP_LOGE(TAG, "esp32_ble_server is required but not available");
    this->mark_failed();
    return;
  }
  if (this->command_char_ == nullptr || this->response_char_ == nullptr) {
    ESP_LOGE(TAG, "command_characteristic and response_characteristic are required");
    this->mark_failed();
    return;
  }

  // Real speaker: open ATT only. Drop any leftover bonds from earlier SMP experiments
  // (encrypted writes look "malformed" in the sniffer and never hit our handlers).
  {
    esp_ble_auth_req_t auth = ESP_LE_AUTH_NO_BOND;
    esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth, sizeof(auth));
    int n = esp_ble_get_bond_device_num();
    if (n > 0) {
      esp_ble_bond_dev_t list[16];
      int out = n > 16 ? 16 : n;
      if (esp_ble_get_bond_device_list(&out, list) == ESP_OK) {
        for (int i = 0; i < out; i++) {
          esp_ble_remove_bond_device(list[i].bd_addr);
          ESP_LOGW(TAG, "Removed leftover BLE bond %02X:%02X:%02X:%02X:%02X:%02X",
                   list[i].bd_addr[0], list[i].bd_addr[1], list[i].bd_addr[2], list[i].bd_addr[3],
                   list[i].bd_addr[4], list[i].bd_addr[5]);
        }
      }
    }
  }

  esp32_ble_server::global_ble_server->on_connect([this](uint16_t conn_id) {
    ESP_LOGI(TAG, "Dial CONNECTED (conn_id=%u) — waiting for CCCD@9 then WRITE 84 05 (open ATT)",
             static_cast<unsigned>(conn_id));
    ESP_LOGI(TAG,
             "  Our handles so far: response=0x%04X cccd=0x%04X command=0x%04X "
             "(real speaker: resp=0x0008 cmd=0x000B)",
             this->response_handle_, this->response_cccd_handle_, this->command_handle_);
    this->saw_command_write_ = false;
    this->saw_any_att_ = false;
    this->set_state_(DialState::CONNECTED);
  });
  esp32_ble_server::global_ble_server->on_disconnect([this](uint16_t conn_id) {
    ESP_LOGI(TAG,
             "Dial DISCONNECTED (conn_id=%u) saw_att=%s saw_command_write=%s — advertising resumes",
             static_cast<unsigned>(conn_id), YESNO(this->saw_any_att_),
             YESNO(this->saw_command_write_));
    this->set_state_(DialState::IDLE);
#ifdef USE_Z407_SPOOF_BT_MAC
    // ESPHome may restart PUBLIC ADV on disconnect — force RANDOM again.
    this->advertising_held_ = false;
    if (this->adv_phase_ == AdvPhase::RUNNING)
      this->adv_phase_ = AdvPhase::IDLE;
    this->set_timeout("z407_adv_after_disc", 200, [this]() { this->ensure_advertising_(); });
#endif
  });

  this->command_char_->on_write([this](auto data, uint16_t conn_id) {
    this->saw_command_write_ = true;
    ESP_LOGI(TAG, "<<< RX command char write conn=%u len=%d", static_cast<unsigned>(conn_id),
             (int) data.size());
    this->handle_command_write_(std::span<const uint8_t>(data.data(), data.size()), conn_id);
  });
  // Log unexpected writes to the notify/response characteristic too
  this->response_char_->on_write([this](auto data, uint16_t conn_id) {
    ESP_LOGW(TAG, "<<< RX response char WRITE (unusual) conn=%u len=%d bytes=[%s]",
             static_cast<unsigned>(conn_id), (int) data.size(),
             format_hex_(std::span<const uint8_t>(data.data(), data.size())).c_str());
  });
  if (this->alt_command_char_ != nullptr) {
    ESP_LOGI(TAG, "Also binding alt command characteristic");
    this->alt_command_char_->on_write([this](auto data, uint16_t conn_id) {
      this->saw_command_write_ = true;
      ESP_LOGI(TAG, "<<< RX alt-command write conn=%u len=%d", static_cast<unsigned>(conn_id),
               (int) data.size());
      this->handle_command_write_(std::span<const uint8_t>(data.data(), data.size()), conn_id);
    });
  }

  this->ensure_advertising_();

  // Real speaker GATT is only 0x1800 + 0xFDC2. ESPHome needs 0x180A to reach
  // RUNNING; strip it once the server is up so the dial never sees DIS.
  this->set_interval("z407_strip_dis", 200, [this]() { this->strip_device_information_service_(); });

  this->set_interval("z407_adv_wait", 15000, [this]() {
    if (this->state_ == DialState::IDLE) {
      this->ensure_advertising_();
      ESP_LOGI(TAG, "Waiting for dial — ADV phase=%u held=%s payload=%s",
               static_cast<unsigned>(this->adv_phase_), YESNO(this->advertising_held_),
               YESNO(this->adv_payload_installed_));
    }
  });
  // While connected but silent, remind what we are waiting for
  this->set_interval("z407_conn_wait", 3000, [this]() {
    if (this->state_ == DialState::CONNECTED && !this->saw_command_write_) {
      if (this->response_handle_ != 0x0008 || this->command_handle_ != 0x000B) {
        ESP_LOGE(TAG,
                 "Connected but silent — HANDLE LAYOUT WRONG resp=0x%04X cmd=0x%04X "
                 "(want 0x0008/0x000B). Dial uses hardcoded handles; rebuild with clean "
                 "so Bluedroid 0x1801/GAP patches apply.",
                 this->response_handle_, this->command_handle_);
      } else {
        ESP_LOGW(TAG,
                 "Still waiting: discovery may already be done on-air; need plaintext "
                 "CCCD write @0x%04X then cmd 0x8405 @0x%04X (att_app=%s). "
                 "If sniffer shows Malformed Write — factory-reset the dial (clear bond).",
                 this->response_cccd_handle_ ? this->response_cccd_handle_ : 0x0009,
                 this->command_handle_, YESNO(this->saw_any_att_));
      }
    } else if (this->state_ == DialState::HANDSHAKING) {
      ESP_LOGI(TAG, "Handshaking… (waiting for 0x8400 or finishing notifies)");
    }
  });

  ESP_LOGI(TAG, "Setup complete — open ATT (no encryption); wait for dial CCCD + 0x8405");
}

void Z407Dial::strip_device_information_service_() {
  if (this->dis_stripped_)
    return;
  auto *server = esp32_ble_server::global_ble_server;
  if (server == nullptr || !server->is_running())
    return;

  auto dis_uuid = esp32_ble::ESPBTUUID::from_uint16(0x180A);
  if (server->get_service(dis_uuid) == nullptr) {
    this->dis_stripped_ = true;
    ESP_LOGI(TAG, "GATT 0x180A already absent (table matches real speaker: 0x1800+0xFDC2)");
    z407_fix_fdc2_gatt_db();
    return;
  }

  server->remove_service(dis_uuid);
  this->dis_stripped_ = true;
  ESP_LOGI(TAG, "Removed GATT 0x180A — dial should only see GAP + FDC2");
  // ESPHome registers 0xFDC2 via from_uint32 → 128-bit / e_hdl=0xFFFF on the wire.
  // Stock returns 16-bit FDC2 with end=0x000B; clamp DB before the dial discovers.
  z407_fix_fdc2_gatt_db();
#ifdef USE_Z407_SPOOF_BT_MAC
  // remove_service can poke ESPHome into PUBLIC refresh — re-enter RANDOM path.
  this->advertising_held_ = false;
  if (this->adv_phase_ == AdvPhase::RUNNING)
    this->adv_phase_ = AdvPhase::IDLE;
#endif
  this->ensure_advertising_();
}

void Z407Dial::gatts_event_handler(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if,
                                   esp_ble_gatts_cb_param_t *param) {
  switch (event) {
    case ESP_GATTS_CONNECT_EVT: {
      char addr[18];
      const auto &c = param->connect;
      snprintf(addr, sizeof(addr), "%02X:%02X:%02X:%02X:%02X:%02X", c.remote_bda[0], c.remote_bda[1],
               c.remote_bda[2], c.remote_bda[3], c.remote_bda[4], c.remote_bda[5]);
      memcpy(this->peer_bda_, c.remote_bda, sizeof(esp_bd_addr_t));
      // Do NOT remove_bond here — Bluedroid tears the ACL down (HCI disconnect 0x13)
      // and the dial reconnect-storms. Bonds are wiped once at setup only.
      z407_fix_fdc2_gatt_db();  // before dial's Read By Group
      ESP_LOGI(TAG, "GATTS CONNECT peer=%s conn=%u role=%u — open ATT", addr, c.conn_id,
               c.link_role);
      break;
    }
    case ESP_GATTS_READ_EVT: {
      this->saw_any_att_ = true;
      ESP_LOGI(TAG, "<<< ATT READ handle=0x%04X conn=%u need_rsp=%u", param->read.handle,
               param->read.conn_id, param->read.need_rsp);
      break;
    }
    case ESP_GATTS_WRITE_EVT: {
      this->saw_any_att_ = true;
      const auto &w = param->write;
      ESP_LOGI(TAG, "<<< ATT WRITE handle=0x%04X conn=%u len=%u is_prep=%u need_rsp=%u bytes=[%s]",
               w.handle, w.conn_id, w.len, w.is_prep, w.need_rsp,
               format_hex_(std::span<const uint8_t>(w.value, w.len)).c_str());
      if (this->response_cccd_handle_ && w.handle == this->response_cccd_handle_) {
        ESP_LOGI(TAG, "  (this is response CCCD — dial subscribed for notifies)");
      } else if (this->command_handle_ && w.handle == this->command_handle_) {
        ESP_LOGI(TAG, "  (this is command characteristic value)");
      } else if (this->response_handle_ && w.handle == this->response_handle_) {
        ESP_LOGI(TAG, "  (this is response characteristic value)");
      } else if (w.handle == 0x0008 || w.handle == 0x000B || w.handle == 0x0009) {
        ESP_LOGW(TAG,
                 "  WRITE to real-speaker handle 0x%04X but our cmd/resp are 0x%04X/0x%04X — "
                 "dial is using hardcoded handles!",
                 w.handle, this->command_handle_, this->response_handle_);
      }
      break;
    }
    case ESP_GATTS_MTU_EVT:
      ESP_LOGI(TAG, "GATTS MTU conn=%u mtu=%u", param->mtu.conn_id, param->mtu.mtu);
      break;
    case ESP_GATTS_CREATE_EVT:
      ESP_LOGI(TAG, "GATTS CREATE_SVC status=%u svc_handle=0x%04X", param->create.status,
               param->create.service_handle);
      break;
    case ESP_GATTS_ADD_CHAR_EVT: {
      const auto &a = param->add_char;
      ESP_LOGI(TAG, "GATTS ADD_CHAR status=%u attr_handle=0x%04X svc=0x%04X uuid_len=%u", a.status,
               a.attr_handle, a.service_handle, a.char_uuid.len);
      if (a.status == ESP_GATT_OK) {
        auto got = esp32_ble::ESPBTUUID::from_uuid(a.char_uuid);
        if (a.char_uuid.len == ESP_UUID_LEN_128) {
          const uint8_t *u = a.char_uuid.uuid.uuid128;
          ESP_LOGI(TAG,
                   "  uuid128 LE=%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                   u[15], u[14], u[13], u[12], u[11], u[10], u[9], u[8], u[7], u[6], u[5], u[4],
                   u[3], u[2], u[1], u[0]);
        } else if (a.char_uuid.len == ESP_UUID_LEN_16) {
          ESP_LOGI(TAG, "  uuid16=0x%04X", a.char_uuid.uuid.uuid16);
        }
        if (got == esp32_ble::ESPBTUUID::from_raw(RESPONSE_UUID)) {
          this->response_handle_ = a.attr_handle;
          ESP_LOGI(TAG, "  → response value handle 0x%04X (want 0x0008 on real speaker)",
                   this->response_handle_);
        } else if (got == esp32_ble::ESPBTUUID::from_raw(COMMAND_UUID)) {
          this->command_handle_ = a.attr_handle;
          ESP_LOGI(TAG, "  → command value handle 0x%04X (want 0x000B on real speaker)",
                   this->command_handle_);
        }
      }
      break;
    }
    case ESP_GATTS_ADD_CHAR_DESCR_EVT: {
      const auto &d = param->add_char_descr;
      ESP_LOGI(TAG, "GATTS ADD_DESCR status=%u handle=0x%04X svc=0x%04X", d.status, d.attr_handle,
               d.service_handle);
      // CCCD is usually the descriptor added right after the response value
      if (d.status == ESP_GATT_OK && this->response_handle_ != 0 && this->response_cccd_handle_ == 0 &&
          d.attr_handle > this->response_handle_ &&
          (this->command_handle_ == 0 || d.attr_handle < this->command_handle_)) {
        this->response_cccd_handle_ = d.attr_handle;
        ESP_LOGI(TAG, "  → assuming response CCCD handle 0x%04X", this->response_cccd_handle_);
      }
      break;
    }
    default: {
      if (const char *name = gatts_event_name_(event)) {
        ESP_LOGV(TAG, "GATTS %s (event=%d)", name, static_cast<int>(event));
      }
      break;
    }
  }
}

void Z407Dial::gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  switch (event) {
#ifdef USE_Z407_SPOOF_BT_MAC
    case ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT: {
      ESP_LOGI(TAG, "ADV_DATA_RAW_SET status=%d phase=%u",
               static_cast<int>(param->adv_data_raw_cmpl.status),
               static_cast<unsigned>(this->adv_phase_));
      break;
    }
    case ESP_GAP_BLE_SCAN_RSP_DATA_RAW_SET_COMPLETE_EVT: {
      ESP_LOGI(TAG, "SCAN_RSP_RAW_SET status=%d phase=%u",
               static_cast<int>(param->scan_rsp_data_raw_cmpl.status),
               static_cast<unsigned>(this->adv_phase_));
      if (this->adv_phase_ == AdvPhase::SET_ADV_RAW) {
        this->cancel_timeout("z407_after_adv_raw");
        this->start_random_advertising_();
      }
      break;
    }
    case ESP_GAP_BLE_ADV_START_COMPLETE_EVT: {
      const int st = static_cast<int>(param->adv_start_cmpl.status);
      ESP_LOGI(TAG, "ADV_START_COMPLETE status=%d phase=%u", st,
               static_cast<unsigned>(this->adv_phase_));
      if (this->adv_phase_ == AdvPhase::INSTALL_PAYLOAD) {
        // Payload is in the controller; stop before set_rand_addr (BTM rejects while ADV up).
        this->adv_payload_installed_ = true;
        this->begin_stop_for_rand_("payload installed");
      } else if (this->adv_phase_ == AdvPhase::START_RANDOM) {
        if (st == 0) {
          this->adv_phase_ = AdvPhase::RUNNING;
          this->advertising_held_ = true;
          ESP_LOGI(TAG, "RANDOM ADV running — sniffer: d3:…:8f:0f random, nameless, 0x01DA");
        } else {
          ESP_LOGW(TAG, "RANDOM ADV start failed status=%d — retry stop/set/start", st);
          this->begin_stop_for_rand_("start failed");
        }
      } else if (this->adv_phase_ == AdvPhase::SET_RAND || this->adv_phase_ == AdvPhase::STOP_FOR_RAND ||
                 this->adv_phase_ == AdvPhase::SET_ADV_RAW) {
        // ESPHome advertising_refresh() raced us back to PUBLIC — stop again.
        ESP_LOGW(TAG, "ESPHome restarted ADV during phase=%u — forcing stop",
                 static_cast<unsigned>(this->adv_phase_));
        this->begin_stop_for_rand_("esphome race");
      }
      break;
    }
    case ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT: {
      ESP_LOGI(TAG, "ADV_STOP_COMPLETE status=%d phase=%u",
               static_cast<int>(param->adv_stop_cmpl.status),
               static_cast<unsigned>(this->adv_phase_));
      if (this->adv_phase_ == AdvPhase::STOP_FOR_RAND) {
        this->cancel_timeout("z407_stop_fallback");
        this->request_set_rand_addr_();
      }
      break;
    }
      // ESPHome 2026.11 drops ESP_GAP_BLE_SET_STATIC_RAND_ADDR_EVT (19) in
      // ESP32BLE::gap_event_handler — never reaches registered handlers. After
      // set_rand_addr() returns ESP_OK we arm a timeout instead (see request_set_rand_addr_).
#endif
    case ESP_GAP_BLE_UPDATE_CONN_PARAMS_EVT: {
      const auto &p = param->update_conn_params;
      ESP_LOGI(TAG,
               "CONN PARAMS UPDATED: status=%d min=%d max=%d conn_int=%d latency=%d timeout=%d",
               p.status, p.min_int, p.max_int, p.conn_int, p.latency, p.timeout);
      break;
    }
    case ESP_GAP_BLE_SEC_REQ_EVT:
      ESP_LOGW(TAG, "Dial sent SEC_REQ — rejecting (stock path is open ATT, no SMP)");
      esp_ble_gap_security_rsp(param->ble_security.ble_req.bd_addr, false);
      break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT:
      ESP_LOGW(TAG, "AUTH_CMPL success=%u — stock dial should not encrypt",
               param->ble_security.auth_cmpl.success);
      break;
    case ESP_GAP_BLE_KEY_EVT:
      ESP_LOGW(TAG, "BLE_KEY evt — unexpected on open-ATT path");
      break;
    default:
      break;
  }
}

void Z407Dial::prepare_adv_payload_() {
  if (esp32_ble::global_ble == nullptr)
    return;
  // WARNING: advertising_set_service_data_and_name() calls advertising_refresh() and
  // restarts ADV as PUBLIC. Only call while intentionally installing payload.
  esp32_ble::global_ble->advertising_set_service_data_and_name(std::span<const uint8_t>{}, false);
  esp32_ble::global_ble->advertising_clear_priority_uuid();
  if (!this->ffc0_uuid_added_) {
    esp32_ble::global_ble->advertising_add_service_uuid(esp32_ble::ESPBTUUID::from_uint16(0xFFC0));
    this->ffc0_uuid_added_ = true;
  }
}

void Z407Dial::begin_stop_for_rand_(const char *why) {
#ifdef USE_Z407_SPOOF_BT_MAC
  this->advertising_held_ = false;
  this->cancel_timeout("z407_after_set_rand");
  this->cancel_timeout("z407_rand_retry");
  this->adv_phase_ = AdvPhase::STOP_FOR_RAND;
  esp_err_t err = esp_ble_gap_stop_advertising();
  ESP_LOGI(TAG, "stop ADV for rand (%s) → %s", why, esp_err_to_name(err));
  this->set_timeout("z407_stop_fallback", 300, [this]() {
    if (this->adv_phase_ == AdvPhase::STOP_FOR_RAND)
      this->request_set_rand_addr_();
  });
#endif
}

void Z407Dial::request_set_rand_addr_() {
#ifdef USE_Z407_SPOOF_BT_MAC
  this->adv_phase_ = AdvPhase::SET_RAND;
  this->cancel_timeout("z407_after_set_rand");
  esp_bd_addr_t addr = {
      Z407_SPOOF_BT_MAC_0, Z407_SPOOF_BT_MAC_1, Z407_SPOOF_BT_MAC_2,
      Z407_SPOOF_BT_MAC_3, Z407_SPOOF_BT_MAC_4, Z407_SPOOF_BT_MAC_5,
  };
  esp_err_t err = esp_ble_gap_set_rand_addr(addr);
  ESP_LOGI(TAG, "esp_ble_gap_set_rand_addr %02X:%02X:%02X:%02X:%02X:%02X → %s", addr[0], addr[1],
           addr[2], addr[3], addr[4], addr[5], esp_err_to_name(err));
  if (err != ESP_OK) {
    // Still advertising/scanning — stop and retry.
    this->set_timeout("z407_rand_retry", 400, [this]() { this->begin_stop_for_rand_("set_rand err"); });
    return;
  }
  // Event 19 is dropped by ESPHome — wait for BTM to apply, then install speaker ADV bytes.
  this->set_timeout("z407_after_set_rand", 150, [this]() {
    if (this->adv_phase_ == AdvPhase::SET_RAND)
      this->install_speaker_adv_raw_();
  });
#endif
}

void Z407Dial::install_speaker_adv_raw_() {
#ifdef USE_Z407_SPOOF_BT_MAC
  // Real speaker ADV (nRF RAW): 02 01 0A | 05 03 C0 FF C2 FD | 09 FF DA 01 16 03 00 00 00 00
  // No Complete Local Name — sniffer must NOT show "z407-dial" on the ADV itself.
  static const uint8_t k_adv[] = {
      0x02, 0x01, 0x0A, 0x05, 0x03, 0xC0, 0xFF, 0xC2, 0xFD,
      0x09, 0xFF, 0xDA, 0x01, 0x16, 0x03, 0x00, 0x00, 0x00, 0x00,
  };
  this->adv_phase_ = AdvPhase::SET_ADV_RAW;
  esp_err_t adv_err = esp_ble_gap_config_adv_data_raw(const_cast<uint8_t *>(k_adv), sizeof(k_adv));
  // Empty scan rsp (real speaker: no name / tx power / dup UUIDs).
  static uint8_t k_empty_rsp[] = {0x00};
  esp_err_t rsp_err = esp_ble_gap_config_scan_rsp_data_raw(k_empty_rsp, 0);
  ESP_LOGI(TAG, "speaker ADV raw (%u B) → %s; empty scan rsp → %s", static_cast<unsigned>(sizeof(k_adv)),
           esp_err_to_name(adv_err), esp_err_to_name(rsp_err));
  // Events 4/5 are delivered by ESPHome; also arm a timeout in case ordering races.
  this->set_timeout("z407_after_adv_raw", 100, [this]() {
    if (this->adv_phase_ == AdvPhase::SET_ADV_RAW)
      this->start_random_advertising_();
  });
#endif
}

void Z407Dial::start_random_advertising_() {
#ifdef USE_Z407_SPOOF_BT_MAC
  this->cancel_timeout("z407_after_adv_raw");
  this->adv_phase_ = AdvPhase::START_RANDOM;
  esp_ble_adv_params_t p = {};
  p.adv_int_min = 0x20;
  p.adv_int_max = 0x40;
  p.adv_type = ADV_TYPE_IND;
  p.own_addr_type = BLE_ADDR_TYPE_RANDOM;
  p.channel_map = ADV_CHNL_ALL;
  p.adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY;
  esp_err_t err = esp_ble_gap_start_advertising(&p);
  ESP_LOGI(TAG, "ADV start own_addr=RANDOM → %s", esp_err_to_name(err));
  if (err != ESP_OK) {
    this->advertising_held_ = false;
    this->set_timeout("z407_rand_retry", 400, [this]() { this->begin_stop_for_rand_("start err"); });
  }
#endif
}

void Z407Dial::ensure_advertising_() {
  if (esp32_ble::global_ble == nullptr)
    return;

#ifdef USE_Z407_SPOOF_BT_MAC
  // Do NOT call prepare_adv_payload_ here when mid-flight or RUNNING — it triggers
  // ESPHome advertising_refresh() → PUBLIC ADV and races set_rand_addr.
  if (this->adv_phase_ == AdvPhase::RUNNING && this->advertising_held_)
    return;
  if (this->adv_phase_ != AdvPhase::IDLE && this->adv_phase_ != AdvPhase::RUNNING)
    return;  // state machine in progress

  if (!this->adv_payload_installed_) {
    this->adv_phase_ = AdvPhase::INSTALL_PAYLOAD;
    this->prepare_adv_payload_();
    esp32_ble::global_ble->advertising_start();
    ESP_LOGI(TAG, "Installing ADV payload via ESPHome (PUBLIC, then switch to RANDOM)");
    return;
  }

  // Payload already in controller but not RUNNING as RANDOM.
  this->begin_stop_for_rand_("ensure re-enter");
#else
  this->prepare_adv_payload_();
  if (!this->advertising_held_) {
    esp32_ble::global_ble->advertising_start();
    this->advertising_held_ = true;
    ESP_LOGI(TAG, "BLE advertising hold taken (speaker ADV: flags 0x0A + FFC0/FDC2 + 0x01DA)");
  } else {
    esp32_ble::global_ble->advertising_refresh();
  }
#endif
}

void Z407Dial::dump_config() {
  ESP_LOGCONFIG(TAG, "Z407 Dial Emulator:");
  ESP_LOGCONFIG(TAG, "  State: %s", dial_state_to_string(this->state_));
  ESP_LOGCONFIG(TAG, "  Service UUID: 0xFDC2 (YAML esp32_ble_server)");
  ESP_LOGCONFIG(TAG, "  Command UUID: %s", COMMAND_UUID);
  ESP_LOGCONFIG(TAG, "  Response UUID: %s", RESPONSE_UUID);
  ESP_LOGCONFIG(TAG, "  Handles: response=0x%04X cccd=0x%04X command=0x%04X",
                this->response_handle_, this->response_cccd_handle_, this->command_handle_);
  if (this->response_handle_ != 0x0008 || this->command_handle_ != 0x000B) {
    ESP_LOGE(TAG,
             "  HANDLE LAYOUT WRONG (want resp=0x0008 cmd=0x000B) — Bluedroid wraps missing/"
             "GAP grew; dial may write into the void");
  } else {
    ESP_LOGCONFIG(TAG, "  Handle layout: matches real speaker");
  }
  ESP_LOGCONFIG(TAG, "  Security: open ATT (no bonding / no esp_ble_set_encryption)");
  ESP_LOGCONFIG(TAG, "  DIS 0x180A stripped: %s", YESNO(this->dis_stripped_));
  ESP_LOGCONFIG(TAG, "  Advertising hold: %s phase=%u", YESNO(this->advertising_held_),
                static_cast<unsigned>(this->adv_phase_));
#ifdef USE_Z407_SPOOF_BT_MAC
  {
    uint8_t mac[6] = {};
    if (esp_read_mac(mac, ESP_MAC_BT) == ESP_OK) {
      ESP_LOGCONFIG(TAG,
                    "  Spoof BT MAC: %02X:%02X:%02X:%02X:%02X:%02X (static random ADV type)", mac[0],
                    mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
  }
#endif
}

void Z407Dial::handle_command_write_(std::span<const uint8_t> data, uint16_t conn_id) {
  ESP_LOGI(TAG, "Command WRITE from conn=%u len=%d bytes=[%s] (state=%s)",
           static_cast<unsigned>(conn_id), (int) data.size(), format_hex_(data).c_str(),
           dial_state_to_string(this->state_));

  if (data.size() < 2) {
    ESP_LOGW(TAG, "Ignoring short command write (need >= 2 bytes)");
    return;
  }

  uint16_t command = (static_cast<uint16_t>(data[0]) << 8) | data[1];
  ESP_LOGI(TAG, "Parsed command 0x%04X", command);

  if (command == static_cast<uint16_t>(Command::PAIRING_INITIATE)) {
    this->set_state_(DialState::HANDSHAKING);
    ESP_LOGI(TAG, "Handshake step 1: got 0x8405 → notify D4 05 01 (+retry 50ms)");
    this->notify_response_({0xD4, 0x05, 0x01});
    this->set_timeout("z407_hs1", 50, [this]() {
      ESP_LOGI(TAG, "Handshake step 1 retry notify D4 05 01");
      this->notify_response_({0xD4, 0x05, 0x01});
    });
    return;
  }

  if (command == static_cast<uint16_t>(Command::PAIRING_ACKNOWLEDGE)) {
    // Sniffer dial↔speaker after 0x8400: notify D4 00 02 only (no CF0B / D40001/03).
    ESP_LOGI(TAG, "Handshake step 2: got 0x8400 → notify D4 00 02");
    this->notify_response_({0xD4, 0x00, 0x02});
    this->set_timeout("z407_hs2_retry", 50, [this]() {
      ESP_LOGI(TAG, "Handshake step 2 retry notify D4 00 02");
      this->notify_response_({0xD4, 0x00, 0x02});
    });
    this->set_state_(DialState::READY);
    return;
  }

  this->notify_confirmation_(command);
  this->dispatch_command_(command);
}

void Z407Dial::notify_response_(std::initializer_list<uint8_t> bytes) {
  if (this->response_char_ == nullptr && this->alt_response_char_ == nullptr) {
    ESP_LOGW(TAG, "notify_response_: no response characteristic");
    return;
  }
  ESP_LOGI(TAG, ">>> TX notify [%s] (%u bytes)",
           format_hex_(std::span<const uint8_t>(bytes.begin(), bytes.size())).c_str(),
           static_cast<unsigned>(bytes.size()));
  // Prefer pointer+length — lvalue vector hits a protected ByteBuffer ctor on newer ESPHome.
  if (this->response_char_ != nullptr) {
    this->response_char_->set_value(bytes.begin(), bytes.size());
    this->response_char_->notify();
  }
  if (this->alt_response_char_ != nullptr) {
    this->alt_response_char_->set_value(bytes.begin(), bytes.size());
    this->alt_response_char_->notify();
  }
}

void Z407Dial::notify_confirmation_(uint16_t command) {
  uint16_t conf = command_confirmation(command);
  ESP_LOGI(TAG, "Command confirmation 0x%04X → 0x%04X", command, conf);
  this->notify_response_({static_cast<uint8_t>((conf >> 8) & 0xFF),
                          static_cast<uint8_t>(conf & 0xFF)});
}

void Z407Dial::notify_input_status_(uint16_t input_command) {
  uint8_t status_lo = 0;
  const char *label = "?";
  switch (static_cast<Command>(input_command)) {
    case Command::INPUT_BLUETOOTH:
      status_lo = 0x04;
      label = "Bluetooth (LED blue)";
      break;
    case Command::INPUT_AUX:
      status_lo = 0x05;
      label = "AUX (LED purple)";
      break;
    case Command::INPUT_USB:
      status_lo = 0x06;
      label = "USB (LED white)";
      break;
    default:
      return;
  }
  ESP_LOGI(TAG, "Input status update CF%02X — %s", status_lo, label);
  this->set_timeout("z407_input_status", 30, [this, status_lo]() {
    this->notify_response_({0xCF, status_lo});
  });
}

void Z407Dial::dispatch_command_(uint16_t command) {
  this->command_callbacks_.call(command);

  switch (static_cast<Command>(command)) {
    case Command::VOLUME_UP:
      ESP_LOGI(TAG, "Dispatch VOLUME_UP → on_volume_up");
      this->volume_up_callbacks_.call();
      break;
    case Command::VOLUME_DOWN:
      ESP_LOGI(TAG, "Dispatch VOLUME_DOWN → on_volume_down");
      this->volume_down_callbacks_.call();
      break;
    case Command::PLAY_PAUSE:
      ESP_LOGI(TAG, "Dispatch PLAY_PAUSE → on_play_pause");
      this->play_pause_callbacks_.call();
      break;
    case Command::NEXT_TRACK:
      ESP_LOGI(TAG, "Dispatch NEXT_TRACK → on_next_track");
      this->next_track_callbacks_.call();
      break;
    case Command::PREVIOUS_TRACK:
      ESP_LOGI(TAG, "Dispatch PREVIOUS_TRACK → on_previous_track");
      this->previous_track_callbacks_.call();
      break;
    case Command::BASS_UP:
      ESP_LOGI(TAG, "Dispatch BASS_UP → on_bass_up");
      this->bass_up_callbacks_.call();
      break;
    case Command::BASS_DOWN:
      ESP_LOGI(TAG, "Dispatch BASS_DOWN → on_bass_down");
      this->bass_down_callbacks_.call();
      break;
    case Command::BLUETOOTH_PAIR:
      ESP_LOGI(TAG, "Dispatch BLUETOOTH_PAIR (bottom BT button) → on_bluetooth_pair");
      this->bluetooth_pair_callbacks_.call();
      break;
    case Command::INPUT_BLUETOOTH:
      ESP_LOGI(TAG, "Dispatch INPUT_BLUETOOTH → on_input_bluetooth");
      this->notify_input_status_(command);
      this->input_bluetooth_callbacks_.call();
      break;
    case Command::INPUT_AUX:
      ESP_LOGI(TAG, "Dispatch INPUT_AUX (wired button) → on_input_aux");
      this->notify_input_status_(command);
      this->input_aux_callbacks_.call();
      break;
    case Command::INPUT_USB:
      ESP_LOGI(TAG, "Dispatch INPUT_USB (wired button) → on_input_usb");
      this->notify_input_status_(command);
      this->input_usb_callbacks_.call();
      break;
    case Command::SOUND_1:
      ESP_LOGI(TAG, "Dispatch SOUND_1 (0x8501 failure/disconnect) → on_sound_1");
      this->sound_1_callbacks_.call();
      break;
    case Command::SOUND_2:
      ESP_LOGI(TAG, "Dispatch SOUND_2 (0x8502 mode switch / bass enter-exit) → on_sound_2");
      this->sound_2_callbacks_.call();
      break;
    case Command::SOUND_3:
      ESP_LOGI(TAG, "Dispatch SOUND_3 (0x8503 connection) → on_sound_3");
      this->sound_3_callbacks_.call();
      break;
    default:
      ESP_LOGW(TAG, "Unhandled command 0x%04X (confirmed, no trigger)", command);
      break;
  }
}

void Z407Dial::set_state_(DialState state) {
  if (this->state_ == state)
    return;
  ESP_LOGI(TAG, "State: %s -> %s", dial_state_to_string(this->state_), dial_state_to_string(state));
  this->state_ = state;
  this->state_callbacks_.call(state);
}

const char *dial_state_to_string(DialState state) {
  switch (state) {
    case DialState::IDLE:
      return "Idle";
    case DialState::CONNECTED:
      return "Connected";
    case DialState::HANDSHAKING:
      return "Handshaking";
    case DialState::READY:
      return "Ready";
    default:
      return "Unknown";
  }
}

}  // namespace z407_dial
}  // namespace esphome

#endif  // USE_ESP32
