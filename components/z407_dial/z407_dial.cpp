#include "z407_dial.h"
#include "esphome/core/application.h"
#include "esphome/components/esp32_ble/ble.h"
#include "esphome/components/esp32_ble/ble_uuid.h"

#include <cstdio>
#include <cstring>
#include <string>

#ifdef USE_Z407_SPOOF_BT_MAC
#include "esp_mac.h"
#endif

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

const char *Z407Dial::smp_key_type_to_str_(esp_ble_key_type_t t) {
  switch (t) {
    case ESP_LE_KEY_NONE:
      return "NONE";
    case ESP_LE_KEY_PENC:
      return "PENC (peer LTK)";
    case ESP_LE_KEY_PID:
      return "PID (peer IRK)";
    case ESP_LE_KEY_PCSRK:
      return "PCSRK";
    case ESP_LE_KEY_PLK:
      return "PLK";
    case ESP_LE_KEY_LLK:
      return "LLK";
    case ESP_LE_KEY_LENC:
      return "LENC (local LTK)";
    case ESP_LE_KEY_LID:
      return "LID (local IRK)";
    case ESP_LE_KEY_LCSRK:
      return "LCSRK";
    default:
      return "UNKNOWN";
  }
}

void Z407Dial::configure_smp_bonding_() {
  // Dial is BLE 4.1-ish: Legacy Just Works bond only — SC bit breaks older stacks.
  esp_ble_auth_req_t auth_req = ESP_LE_AUTH_BOND;  // 0x01, no SC / no MITM
  esp_ble_io_cap_t iocap = ESP_IO_CAP_NONE;
  uint8_t key_size = 16;
  // Peripheral: INIT = keys we want from dial; RSP = keys we give. ENC|ID first;
  // if still silent after KEY_EVT, try ENC-only (static-random dial may skip IRK).
  uint8_t init_key = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
  uint8_t rsp_key = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
  uint8_t auth_option = ESP_BLE_ONLY_ACCEPT_SPECIFIED_AUTH_DISABLE;
  uint8_t oob_support = ESP_BLE_OOB_DISABLE;

  auto setp = [](esp_ble_sm_param_t p, void *v, size_t n, const char *name) {
    esp_err_t err = esp_ble_gap_set_security_param(p, v, n);
    if (err != ESP_OK)
      ESP_LOGW(TAG, "SM %s failed: %s", name, esp_err_to_name(err));
  };
  setp(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth_req, sizeof(auth_req), "AUTHEN_REQ");
  setp(ESP_BLE_SM_IOCAP_MODE, &iocap, sizeof(iocap), "IOCAP");
  setp(ESP_BLE_SM_MAX_KEY_SIZE, &key_size, sizeof(key_size), "MAX_KEY_SIZE");
  setp(ESP_BLE_SM_SET_INIT_KEY, &init_key, sizeof(init_key), "INIT_KEY");
  setp(ESP_BLE_SM_SET_RSP_KEY, &rsp_key, sizeof(rsp_key), "RSP_KEY");
  setp(ESP_BLE_SM_ONLY_ACCEPT_SPECIFIED_SEC_AUTH, &auth_option, sizeof(auth_option), "ACCEPT_AUTH");
  setp(ESP_BLE_SM_OOB_SUPPORT, &oob_support, sizeof(oob_support), "OOB");
  ESP_LOGI(TAG, "SMP: legacy BOND + Just Works, key dist ENC|ID both ways");
}

void Z407Dial::clear_all_bonds_() {
  int n = esp_ble_get_bond_device_num();
  if (n <= 0) {
    ESP_LOGI(TAG, "No BLE bonds stored — next dial link will full-pair (expect KEY_EVT)");
    return;
  }
  esp_ble_bond_dev_t *list = new esp_ble_bond_dev_t[n];
  int got = n;
  esp_err_t err = esp_ble_get_bond_device_list(&got, list);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "esp_ble_get_bond_device_list failed: %s", esp_err_to_name(err));
    delete[] list;
    return;
  }
  for (int i = 0; i < got; i++) {
    char addr[18];
    snprintf(addr, sizeof(addr), "%02X:%02X:%02X:%02X:%02X:%02X", list[i].bd_addr[0], list[i].bd_addr[1],
             list[i].bd_addr[2], list[i].bd_addr[3], list[i].bd_addr[4], list[i].bd_addr[5]);
    err = esp_ble_remove_bond_device(list[i].bd_addr);
    ESP_LOGI(TAG, "Cleared bond %s → %s (force full SMP + key exchange)", addr, esp_err_to_name(err));
  }
  delete[] list;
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

  this->configure_smp_bonding_();
  // Stale LTK (encrypt-only, no KEY_EVT) leaves the dial mute — wipe bonds each boot
  // so the next connect does a real Pairing Feature Exchange + key distribution.
  this->clear_all_bonds_();

  esp32_ble_server::global_ble_server->on_connect([this](uint16_t conn_id) {
    ESP_LOGI(TAG, "Dial CONNECTED (conn_id=%u) — expect: encrypt → CCCD → WRITE 84 05",
             static_cast<unsigned>(conn_id));
    ESP_LOGI(TAG,
             "  Our handles so far: response=0x%04X cccd=0x%04X command=0x%04X "
             "(real speaker: resp=0x0008 cmd=0x000B)",
             this->response_handle_, this->response_cccd_handle_, this->command_handle_);
    this->saw_command_write_ = false;
    this->saw_any_att_ = false;
    this->encryption_started_ = false;
    this->smp_keys_this_link_ = 0;
    this->set_state_(DialState::CONNECTED);
  });
  esp32_ble_server::global_ble_server->on_disconnect([this](uint16_t conn_id) {
    ESP_LOGI(TAG,
             "Dial DISCONNECTED (conn_id=%u) saw_att=%s saw_command_write=%s enc_started=%s — "
             "advertising resumes",
             static_cast<unsigned>(conn_id), YESNO(this->saw_any_att_),
             YESNO(this->saw_command_write_), YESNO(this->encryption_started_));
    this->encryption_started_ = false;
    this->set_state_(DialState::IDLE);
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
      ESP_LOGI(TAG, "Waiting for dial — ADV should show FFC0+FDC2 + Logitech 0x01DA (no name)");
    }
  });
  // While connected but silent, remind what we are waiting for
  this->set_interval("z407_conn_wait", 3000, [this]() {
    if (this->state_ == DialState::CONNECTED && !this->saw_command_write_) {
      ESP_LOGW(TAG,
               "Connected but silent — att=%s enc=%s dis_stripped=%s (need CCCD + 0x8405). "
               "handles resp=0x%04X cmd=0x%04X",
               YESNO(this->saw_any_att_), YESNO(this->encryption_started_),
               YESNO(this->dis_stripped_), this->response_handle_, this->command_handle_);
    } else if (this->state_ == DialState::HANDSHAKING) {
      ESP_LOGI(TAG, "Handshaking… (waiting for 0x8400 or finishing notifies)");
    }
  });

  ESP_LOGI(TAG, "Setup complete — will kick esp_ble_set_encryption on dial connect");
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
    return;
  }

  server->remove_service(dis_uuid);
  this->dis_stripped_ = true;
  ESP_LOGI(TAG, "Removed GATT 0x180A — dial should only see GAP + FDC2");
  // Refresh ADV so scanners pick up the post-removal DB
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
      ESP_LOGI(TAG, "GATTS CONNECT peer=%s conn=%u role=%u — starting encryption (speaker-like)",
               addr, c.conn_id, c.link_role);
      // Real speaker initiates SMP as soon as the dial links (Crowley / pair-replacement flow).
      // NO_MITM → Just Works bonding with auth_req bond (dial has no display/keyboard).
      esp_bd_addr_t peer{};
      memcpy(peer, c.remote_bda, sizeof(esp_bd_addr_t));
      esp_err_t err = esp_ble_set_encryption(peer, ESP_BLE_SEC_ENCRYPT_NO_MITM);
      this->encryption_started_ = (err == ESP_OK);
      if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_ble_set_encryption failed: %s (%d)", esp_err_to_name(err), err);
      }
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
    case ESP_GAP_BLE_AUTH_CMPL_EVT: {
      const auto &a = param->ble_security.auth_cmpl;
      char addr[18];
      snprintf(addr, sizeof(addr), "%02X:%02X:%02X:%02X:%02X:%02X", a.bd_addr[0], a.bd_addr[1],
               a.bd_addr[2], a.bd_addr[3], a.bd_addr[4], a.bd_addr[5]);
      if (a.success) {
        ESP_LOGI(TAG,
                 "SMP AUTH OK peer=%s addr_type=%u auth_mode=0x%02X key_present=%u key_type=0x%02X "
                 "keys_exchanged=%u — dial should now CCCD + 0x8405",
                 addr, a.addr_type, a.auth_mode, a.key_present, a.key_type,
                 this->smp_keys_this_link_);
        if (this->smp_keys_this_link_ == 0) {
          ESP_LOGW(TAG,
                   "AUTH without KEY_EVT — encrypt-only (old LTK?), no IRK/LTK distribution. "
                   "Dial may stay mute; clear dial bond + re-pair.");
        }
        // Nudge dial out of post-SMP stall: many BLE 4.1 clients wait for an
        // L2CAP Connection Parameter Update before starting ATT (CCCD / 0x8405).
        esp_ble_conn_update_params_t cp{};
        memcpy(cp.bda, a.bd_addr, sizeof(esp_bd_addr_t));
        cp.min_int = 0x10;  // 20 ms
        cp.max_int = 0x20;  // 40 ms
        cp.latency = 0;
        cp.timeout = 400;  // 4 s
        esp_err_t err = esp_ble_gap_update_conn_params(&cp);
        if (err != ESP_OK) {
          ESP_LOGW(TAG, "esp_ble_gap_update_conn_params failed: %s", esp_err_to_name(err));
        } else {
          ESP_LOGI(TAG, "Sent L2CAP conn_params update after AUTH (expect UPDATE_CONN_PARAMS)");
        }
      } else {
        ESP_LOGW(TAG, "SMP AUTH FAIL peer=%s reason=0x%x — dial will stay silent", addr,
                 a.fail_reason);
      }
      break;
    }
    case ESP_GAP_BLE_UPDATE_CONN_PARAMS_EVT: {
      const auto &p = param->update_conn_params;
      ESP_LOGI(TAG,
               "CONN PARAMS UPDATED: status=%d min=%d max=%d conn_int=%d latency=%d timeout=%d",
               p.status, p.min_int, p.max_int, p.conn_int, p.latency, p.timeout);
      break;
    }
    case ESP_GAP_BLE_SEC_REQ_EVT: {
      char addr[18];
      const auto &r = param->ble_security.ble_req;
      snprintf(addr, sizeof(addr), "%02X:%02X:%02X:%02X:%02X:%02X", r.bd_addr[0], r.bd_addr[1],
               r.bd_addr[2], r.bd_addr[3], r.bd_addr[4], r.bd_addr[5]);
      ESP_LOGI(TAG, "SMP SEC_REQ from %s (ble_server should accept when pairing_enabled: true)",
               addr);
      break;
    }
    case ESP_GAP_BLE_KEY_EVT: {
      const auto kt = param->ble_security.ble_key.key_type;
      this->smp_keys_this_link_++;
      ESP_LOGI(TAG, "SMP KEY_EVT #%u type=%s (0x%02X) — bonding key distribution in progress",
               this->smp_keys_this_link_, smp_key_type_to_str_(kt), kt);
      break;
    }
    default:
      break;
  }
}

void Z407Dial::ensure_advertising_() {
  if (esp32_ble::global_ble == nullptr)
    return;

  // Real speaker ADV (nRF RAW): 02010A 0503C0FFC2FD 09FFDA01160300000000
  // CMake-patches adv_payload.h → flags 0x0A, UUID then mfg, empty scan rsp.
  // FFC0 is advertising-only (not in the real GATT table).
  esp32_ble::global_ble->advertising_set_service_data_and_name(std::span<const uint8_t>{}, false);
  esp32_ble::global_ble->advertising_clear_priority_uuid();
  // Only add once — repeated add_service_uuid() would duplicate FFC0 in the ADV packet
  if (!this->ffc0_uuid_added_) {
    esp32_ble::global_ble->advertising_add_service_uuid(esp32_ble::ESPBTUUID::from_uint16(0xFFC0));
    this->ffc0_uuid_added_ = true;
  }

  if (!this->advertising_held_) {
    esp32_ble::global_ble->advertising_start();
    this->advertising_held_ = true;
    ESP_LOGI(TAG, "BLE advertising hold taken (speaker ADV: flags 0x0A + FFC0/FDC2 + 0x01DA)");
  } else {
    esp32_ble::global_ble->advertising_refresh();
  }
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
             "GAP grew; bonded dial will write into the void");
  } else {
    ESP_LOGCONFIG(TAG, "  Handle layout: matches real speaker");
  }
  ESP_LOGCONFIG(TAG, "  DIS 0x180A stripped: %s", YESNO(this->dis_stripped_));
  ESP_LOGCONFIG(TAG, "  Advertising hold: %s", YESNO(this->advertising_held_));
#ifdef USE_Z407_SPOOF_BT_MAC
  {
    uint8_t mac[6] = {};
    if (esp_read_mac(mac, ESP_MAC_BT) == ESP_OK) {
      ESP_LOGCONFIG(TAG, "  Spoof BT MAC (esp_read_mac): %02X:%02X:%02X:%02X:%02X:%02X", mac[0],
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
    // Captured from real speaker after 0x8400: CF 0B, then D4 00 02
    ESP_LOGI(TAG, "Handshake step 2: got 0x8400 → CF 0B then D4 00 02 (+compat 01/03)");
    this->notify_response_({0xCF, 0x0B});
    this->set_timeout("z407_hs2a", 20, [this]() {
      this->notify_response_({0xD4, 0x00, 0x02});
      this->notify_response_({0xD4, 0x00, 0x01});
      this->notify_response_({0xD4, 0x00, 0x03});
    });
    this->set_timeout("z407_hs2b", 50, [this]() {
      this->notify_response_({0xCF, 0x0B});
      this->notify_response_({0xD4, 0x00, 0x02});
    });
    // Dial LED follows CF0x input status (CF05=AUX purple on this setup)
    this->set_timeout("z407_post_hs_status", 100, [this]() {
      ESP_LOGI(TAG, "Post-handshake input status CF05 (AUX / purple LED)");
      this->notify_response_({0xCF, 0x05});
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
