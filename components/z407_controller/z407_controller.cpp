#include "z407_controller.h"
#include "esphome/core/log.h"
#include "esphome/core/application.h"
#include <cinttypes>

namespace esphome {
namespace z407_controller {

void Z407Controller::setup() {
  ESP_LOGCONFIG(TAG, "Setting up Z407 Controller...");

  this->input_pref_ = global_preferences->make_preference<uint8_t>(INPUT_PREF_HASH);
  this->load_input_preference_();
  
  if (this->discovery_mode_) {
    ESP_LOGI(TAG, "Discovery mode enabled - will scan for Z407 devices");
    this->start_discovery_();
  } else {
    if (this->client_ == nullptr) {
      ESP_LOGE(TAG, "BLE client not set! Component will not work.");
      this->mark_failed();
      return;
    }
    ESP_LOGCONFIG(TAG, "Normal operation mode - MAC address: %s", 
                  this->client_->address_str());
  }
}

void Z407Controller::loop() {
  // Retry the handshake if it timed out. Not every Z407 firmware emits the
  // final 0xD40003 "fully established" frame, so a handshake can also land in
  // ERROR legitimately; retrying is what stops the controller sitting in ERROR
  // until the ESP reboots (BLE stays ESTABLISHED and nothing else re-triggers it).
  if (this->state_ != Z407State::HANDSHAKING && this->state_ != Z407State::ERROR)
    return;

  uint32_t now = millis();
  if (now - this->connection_start_time_ <= this->connection_timeout_)
    return;

  ESP_LOGW(TAG, "Handshake timeout - retrying handshake");
  this->connection_start_time_ = now;
  this->start_handshake_();
}

void Z407Controller::dump_config() {
  ESP_LOGCONFIG(TAG, "Z407 Controller:");
  ESP_LOGCONFIG(TAG, "  State: %s", z407_state_to_string(this->state_));
  ESP_LOGCONFIG(TAG, "  Current Input: %s", z407_input_to_string(this->current_input_));
  ESP_LOGCONFIG(TAG, "  Discovery Mode: %s", YESNO(this->discovery_mode_));
  if (!this->discovery_mode_) {
    ESP_LOGCONFIG(TAG, "  MAC Address: %s", this->client_->address_str());
    ESP_LOGCONFIG(TAG, "  Auto Reconnect: %s", YESNO(this->auto_reconnect_));
    ESP_LOGCONFIG(TAG, "  Connection Timeout: %" PRIu32 " ms", this->connection_timeout_);
  } else {
    ESP_LOGCONFIG(TAG, "  Discovery Duration: %" PRIu32 " ms", this->discovery_duration_);
  }
  ESP_LOGCONFIG(TAG, "  Registered Buttons: %d", this->buttons_.size());
  ESP_LOGCONFIG(TAG, "  Registered Selects: %d", this->selects_.size());
  ESP_LOGCONFIG(TAG, "  Registered Binary Sensors: %d", this->binary_sensors_.size());
  ESP_LOGCONFIG(TAG, "  Registered Sensors: %d", this->sensors_.size());
  ESP_LOGCONFIG(TAG, "  Registered Text Sensors: %d", this->text_sensors_.size());
}

void Z407Controller::gattc_event_handler(esp_gattc_cb_event_t event, 
                                        esp_gatt_if_t gattc_if,
                                        esp_ble_gattc_cb_param_t *param) {
  switch (event) {
    case ESP_GATTC_OPEN_EVT: {
      if (param->open.status == ESP_GATT_OK) {
        ESP_LOGI(TAG, "BLE connection established");
        this->set_state_(Z407State::CONNECTING);
        this->connection_start_time_ = millis();
      } else {
        ESP_LOGW(TAG, "BLE connection failed, status=%d", param->open.status);
        this->set_state_(Z407State::ERROR);
      }
      break;
    }
    
    case ESP_GATTC_DISCONNECT_EVT: {
      ESP_LOGW(TAG, "BLE disconnected");
      this->handshake_step1_complete_ = false;
      this->handshake_step2_complete_ = false;
      this->command_handle_ = 0;
      this->response_handle_ = 0;
      this->set_state_(Z407State::DISCONNECTED);
      // Keep last known input — the protocol has no poll/query for current
      // source, and clearing to UNKNOWN made HA show Unknown after every
      // reconnect/reboot until the user switched input again.
      break;
    }
    
    case ESP_GATTC_SEARCH_RES_EVT: {
      // Log every service the real speaker exposes (for dial-emulator parity)
      const auto &u = param->search_res.srvc_id.uuid;
      if (u.len == ESP_UUID_LEN_16) {
        ESP_LOGI(TAG, "GATT service discovered: 0x%04" PRIX16 " start=0x%04X end=0x%04X",
                 u.uuid.uuid16, param->search_res.start_handle, param->search_res.end_handle);
      } else if (u.len == ESP_UUID_LEN_32) {
        ESP_LOGI(TAG, "GATT service discovered: 0x%08" PRIX32 " start=0x%04X end=0x%04X",
                 u.uuid.uuid32, param->search_res.start_handle, param->search_res.end_handle);
      } else {
        ESP_LOGI(TAG,
                 "GATT service discovered: 128-bit "
                 "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X "
                 "start=0x%04X end=0x%04X",
                 u.uuid.uuid128[15], u.uuid.uuid128[14], u.uuid.uuid128[13], u.uuid.uuid128[12],
                 u.uuid.uuid128[11], u.uuid.uuid128[10], u.uuid.uuid128[9], u.uuid.uuid128[8],
                 u.uuid.uuid128[7], u.uuid.uuid128[6], u.uuid.uuid128[5], u.uuid.uuid128[4],
                 u.uuid.uuid128[3], u.uuid.uuid128[2], u.uuid.uuid128[1], u.uuid.uuid128[0],
                 param->search_res.start_handle, param->search_res.end_handle);
      }
      break;
    }

    case ESP_GATTC_SEARCH_CMPL_EVT: {
      ESP_LOGI(TAG, "Service discovery complete — dumping GATT table");
      this->dump_gatt_table_();
      this->start_handshake_();
      break;
    }
    
    case ESP_GATTC_REG_FOR_NOTIFY_EVT: {
      ESP_LOGI(TAG, "Registered for notifications (status=%d)", param->reg_for_notify.status);
      // Send handshake initiate after registering for notifications
      if (this->state_ == Z407State::HANDSHAKING) {
        ESP_LOGI(TAG, "Sending handshake initiate (0x8405)");
        this->send_raw_command_(0x84, 0x05);
      } else {
        ESP_LOGW(TAG, "Not in HANDSHAKING state, current state: %s", z407_state_to_string(this->state_));
      }
      break;
    }
    
    case ESP_GATTC_NOTIFY_EVT: {
      // Handle notifications from response characteristic
      if (param->notify.handle != this->response_handle_) {
        return;
      }
      
      std::vector<uint8_t> data(param->notify.value, 
                               param->notify.value + param->notify.value_len);

      if (data.empty()) {
        ESP_LOGW(TAG, "Empty notification");
        return;
      }

      // Command confirmations (0xCxxx) and status updates (0xCFxx) are 2 bytes.
      // Handshake frames (0xD4xxxx) are 3 bytes. Do not require 3 bytes here —
      // that used to drop every C1/CF frame, so input never updated or saved.
      if (data.size() == 1) {
        ESP_LOGW(TAG, "Short notification len=1: %02X", data[0]);
        return;
      }

      if (data.size() >= 3) {
        ESP_LOGD(TAG, "Received notification: %02X %02X %02X", data[0], data[1], data[2]);
      } else {
        ESP_LOGD(TAG, "Received notification: %02X %02X", data[0], data[1]);
      }
      
      if (this->state_ == Z407State::HANDSHAKING) {
        if (data.size() >= 3)
          this->handle_handshake_response_(data);
      } else if (this->state_ == Z407State::CONNECTED) {
        if (data[0] == 0xC0 || data[0] == 0xC1 || data[0] == 0xC2 ||
            data[0] == 0xC3 || data[0] == 0xC5) {
          this->handle_command_confirmation_(data);
        } else if (data[0] == 0xCF) {
          this->handle_status_update_(data);
        }
      }
      break;
    }
    
    default:
      break;
  }
}

void Z407Controller::dump_gatt_table_() {
  // Probe services we care about for dial advertising/GATT parity
  static const uint16_t k_probe[] = {0x1800, 0x1801, 0x180A, 0xFFC0, 0xFDC2};
  for (uint16_t uuid16 : k_probe) {
    auto *service = this->parent()->get_service(uuid16);
    if (service == nullptr) {
      ESP_LOGI(TAG, "GATT 0x%04X: not present", uuid16);
      continue;
    }
    if (!service->parsed)
      service->parse_characteristics();
    ESP_LOGI(TAG, "GATT 0x%04X chars=%u (handles 0x%04X-0x%04X)", uuid16,
             static_cast<unsigned>(service->characteristics.size()), service->start_handle,
             service->end_handle);
    for (auto *chr : service->characteristics) {
      ESP_LOGI(TAG, "  char handle=0x%04X props=0x%02X", chr->handle,
               static_cast<unsigned>(chr->properties));
      if (!chr->parsed)
        chr->parse_descriptors();
      for (auto *descr : chr->descriptors) {
        ESP_LOGI(TAG, "    descr handle=0x%04X", descr->handle);
      }
    }
  }

  // Explicit lookups the dial emulator must match
  auto *ffc0 = this->parent()->get_service(0xFFC0);
  if (ffc0 != nullptr) {
    ESP_LOGI(TAG, "Lookup FFC0/FFC1: %s",
             YESNO(ffc0->get_characteristic(0xFFC1) != nullptr));
    ESP_LOGI(TAG, "Lookup FFC0/FFC2: %s",
             YESNO(ffc0->get_characteristic(0xFFC2) != nullptr));
  }
  auto *fdc2 = this->parent()->get_service(esp32_ble::ESPBTUUID::from_raw(SERVICE_UUID));
  if (fdc2 != nullptr) {
    ESP_LOGI(TAG, "Lookup FDC2/command: %s",
             YESNO(fdc2->get_characteristic(esp32_ble::ESPBTUUID::from_raw(COMMAND_UUID)) !=
                   nullptr));
    ESP_LOGI(TAG, "Lookup FDC2/response: %s",
             YESNO(fdc2->get_characteristic(esp32_ble::ESPBTUUID::from_raw(RESPONSE_UUID)) !=
                   nullptr));
  }
}

void Z407Controller::start_handshake_() {
  ESP_LOGI(TAG, "Starting handshake sequence");
  this->set_state_(Z407State::HANDSHAKING);
  this->handshake_step1_complete_ = false;
  this->handshake_step2_complete_ = false;
  
  // Find characteristics by iterating through services
  auto *service = this->parent()->get_service(esp32_ble::ESPBTUUID::from_raw(SERVICE_UUID));
  if (service == nullptr) {
    ESP_LOGE(TAG, "Service not found!");
    this->set_state_(Z407State::ERROR);
    return;
  }
  
  auto *response_chr = service->get_characteristic(esp32_ble::ESPBTUUID::from_raw(RESPONSE_UUID));
  if (response_chr == nullptr) {
    ESP_LOGE(TAG, "Response characteristic not found!");
    this->set_state_(Z407State::ERROR);
    return;
  }
  
  auto *command_chr = service->get_characteristic(esp32_ble::ESPBTUUID::from_raw(COMMAND_UUID));
  if (command_chr == nullptr) {
    ESP_LOGE(TAG, "Command characteristic not found!");
    this->set_state_(Z407State::ERROR);
    return;
  }
  
  // Store handles for later use
  this->response_handle_ = response_chr->handle;
  this->command_handle_ = command_chr->handle;
  
  ESP_LOGI(TAG, "Found characteristics - Response: 0x%04X, Command: 0x%04X", 
           this->response_handle_, this->command_handle_);
  
  // Enable notifications on response characteristic
  auto status = esp_ble_gattc_register_for_notify(
      this->parent()->get_gattc_if(),
      this->parent()->get_remote_bda(),
      response_chr->handle);
      
  if (status != ESP_OK) {
    ESP_LOGE(TAG, "Failed to register for notifications: %d", status);
    this->set_state_(Z407State::ERROR);
    return;
  }
  
  ESP_LOGI(TAG, "Registered for notifications, waiting for callback...");
}

void Z407Controller::handle_handshake_response_(const std::vector<uint8_t> &data) {
  ESP_LOGD(TAG, "Handshake response: %02X %02X %02X (step1=%d, step2=%d)", 
           data[0], data[1], data[2], this->handshake_step1_complete_, this->handshake_step2_complete_);
  
  // Check for 0xD4 0x05 0x01 (response to initiate)
  if (data[0] == 0xD4 && data[1] == 0x05 && data[2] == 0x01) {
    ESP_LOGI(TAG, "Handshake step 1 complete, sending acknowledge (0x8400)");
    this->handshake_step1_complete_ = true;
    this->send_raw_command_(0x84, 0x00);
  }
  // Check for 0xD4 0x00 0x01 (response to acknowledge)
  // Some older Z407 units reply with 0xD4 0x00 0x02 instead — treat the same.
  else if (data[0] == 0xD4 && data[1] == 0x00 &&
           (data[2] == 0x01 || data[2] == 0x02)) {
    ESP_LOGI(TAG, "Handshake step 2 complete (0xD400%02X)", data[2]);
    this->handshake_step2_complete_ = true;
    // This is the last frame most Z407 firmware sends - treat it as fully
    // connected. The spec also lists a follow-up 0xD40003, but it is not
    // emitted in practice; waiting for it left the controller stuck in Error.
    this->set_state_(Z407State::CONNECTED);
  }
  // Check for 0xD4 0x00 0x03 (connection established)
  else if (data[0] == 0xD4 && data[1] == 0x00 && data[2] == 0x03) {
    ESP_LOGI(TAG, "Handshake complete - connection established!");
    // Mark step 2 as complete if we skip directly to connection established
    this->handshake_step2_complete_ = true;
    this->set_state_(Z407State::CONNECTED);
  }
  else {
    ESP_LOGW(TAG, "Unexpected handshake response: %02X %02X %02X", 
             data[0], data[1], data[2]);
  }
}

void Z407Controller::handle_command_confirmation_(const std::vector<uint8_t> &data) {
  if (data.size() < 2) return;
  
  uint16_t confirmation = (data[0] << 8) | data[1];
  ESP_LOGD(TAG, "Command confirmed: 0x%04X", confirmation);
  
  // Update input state based on confirmation
  switch (confirmation) {
    case 0xC101:
      this->set_input_(Z407Input::BLUETOOTH);
      break;
    case 0xC102:
      this->set_input_(Z407Input::AUX);
      break;
    case 0xC103:
      this->set_input_(Z407Input::USB);
      break;
    default:
      // Other command confirmations don't change state
      break;
  }
}

void Z407Controller::handle_status_update_(const std::vector<uint8_t> &data) {
  if (data.size() < 2) return;
  
  uint16_t status = (data[0] << 8) | data[1];
  ESP_LOGI(TAG, "Status update: 0x%04X", status);
  
  // Update input state based on status
  switch (status) {
    case 0xCF04:
      ESP_LOGI(TAG, "Input switched to Bluetooth");
      this->set_input_(Z407Input::BLUETOOTH);
      break;
    case 0xCF05:
      ESP_LOGI(TAG, "Input switched to AUX");
      this->set_input_(Z407Input::AUX);
      break;
    case 0xCF06:
      ESP_LOGI(TAG, "Input switched to USB");
      this->set_input_(Z407Input::USB);
      break;
    default:
      ESP_LOGD(TAG, "Unknown status update: 0x%04X", status);
      break;
  }
}

bool Z407Controller::send_command(Z407Command cmd) {
  uint16_t command = static_cast<uint16_t>(cmd);
  uint8_t hi = (command >> 8) & 0xFF;
  uint8_t lo = command & 0xFF;
  
  if (!this->can_send_command_()) {
    ESP_LOGW(TAG, "Cannot send command 0x%04X - not ready (state=%s, handle=0x%04X, hs1=%d, hs2=%d)", 
             command, z407_state_to_string(this->state_), this->command_handle_,
             this->handshake_step1_complete_, this->handshake_step2_complete_);
    return false;
  }
  
  ESP_LOGD(TAG, "Sending command: 0x%04X", command);
  return this->send_raw_command_(hi, lo);
}

bool Z407Controller::set_input(Z407Input input) {
  Z407Command cmd;
  switch (input) {
    case Z407Input::BLUETOOTH:
      cmd = Z407Command::INPUT_BLUETOOTH;
      break;
    case Z407Input::AUX:
      cmd = Z407Command::INPUT_AUX;
      break;
    case Z407Input::USB:
      cmd = Z407Command::INPUT_USB;
      break;
    default:
      ESP_LOGW(TAG, "Invalid input source");
      return false;
  }
  return this->send_command(cmd);
}

bool Z407Controller::send_raw_command_(uint8_t hi, uint8_t lo) {
  if (this->command_handle_ == 0) {
    ESP_LOGW(TAG, "Command characteristic not initialized");
    return false;
  }
  
  // Rate limiting
  uint32_t now = millis();
  if (now - this->last_command_time_ < COMMAND_DELAY_MS) {
    ESP_LOGD(TAG, "Rate limiting - waiting before sending command");
    delay(COMMAND_DELAY_MS - (now - this->last_command_time_));
  }
  
  std::vector<uint8_t> data{hi, lo};
  ESP_LOGD(TAG, "Write command %02X %02X to handle 0x%04X", hi, lo, this->command_handle_);
  
  auto status = esp_ble_gattc_write_char(
      this->parent()->get_gattc_if(),
      this->parent()->get_conn_id(),
      this->command_handle_,
      data.size(),
      data.data(),
      ESP_GATT_WRITE_TYPE_NO_RSP,
      ESP_GATT_AUTH_REQ_NONE);
  
  if (status != ESP_OK) {
    ESP_LOGW(TAG, "Failed to send command: %d", status);
    return false;
  }
  
  this->last_command_time_ = millis();
  return true;
}

bool Z407Controller::can_send_command_() const {
  if (this->state_ != Z407State::CONNECTED) {
    return false;
  }
  if (this->command_handle_ == 0) {
    return false;
  }
  if (!this->handshake_step1_complete_ || !this->handshake_step2_complete_) {
    return false;
  }
  return true;
}

void Z407Controller::set_state_(Z407State state) {
  if (this->state_ != state) {
    ESP_LOGI(TAG, "State changed: %s -> %s", 
             z407_state_to_string(this->state_),
             z407_state_to_string(state));
    this->state_ = state;
    this->state_callbacks_.call(state);
    // Re-publish restored/last-known input once the link is up so the select
    // entity is not left on HA "unknown" after reboot/reconnect.
    if (state == Z407State::CONNECTED)
      this->publish_current_input_();
  }
}

bool Z407Controller::is_known_input(Z407Input input) {
  return input == Z407Input::BLUETOOTH || input == Z407Input::AUX ||
         input == Z407Input::USB;
}

void Z407Controller::publish_current_input_() {
  if (!is_known_input(this->current_input_))
    return;
  this->input_callbacks_.call(this->current_input_);
}

void Z407Controller::load_input_preference_() {
  uint8_t saved = 0;
  if (!this->input_pref_.load(&saved)) {
    ESP_LOGI(TAG, "No saved input preference yet — switch input once to seed it");
    return;
  }
  auto input = static_cast<Z407Input>(saved);
  if (!is_known_input(input)) {
    ESP_LOGW(TAG, "Ignoring invalid saved input value: %u",
             static_cast<unsigned>(saved));
    return;
  }
  ESP_LOGI(TAG, "Restored input preference: %s", z407_input_to_string(input));
  this->current_input_ = input;
}

void Z407Controller::save_input_preference_() {
  if (!is_known_input(this->current_input_))
    return;
  uint8_t value = static_cast<uint8_t>(this->current_input_);
  if (!this->input_pref_.save(&value)) {
    ESP_LOGW(TAG, "Failed to save input preference");
    return;
  }
  // Default flash_write_interval is 1min — sync so a quick reboot keeps it.
  global_preferences->sync();
  ESP_LOGI(TAG, "Saved input preference: %s",
           z407_input_to_string(this->current_input_));
}

void Z407Controller::set_input_(Z407Input input) {
  if (this->current_input_ != input) {
    ESP_LOGI(TAG, "Input changed: %s -> %s",
             z407_input_to_string(this->current_input_),
             z407_input_to_string(input));
    this->current_input_ = input;
    this->input_callbacks_.call(input);
    this->save_input_preference_();
  }
}

void Z407Controller::schedule_reconnect_() {
  // BLE client handles auto-reconnect automatically
  ESP_LOGD(TAG, "Reconnect will be handled by BLE client auto-reconnect");
}

void Z407Controller::attempt_reconnect_() {
  // No longer needed - BLE client handles reconnection
  ESP_LOGD(TAG, "Reconnect is handled by BLE client");
}

void Z407Controller::start_discovery_() {
  ESP_LOGI(TAG, "Starting Z407 discovery for %" PRIu32 " seconds",
           this->discovery_duration_ / 1000);
  
  // Discovery implementation would use esp32_ble_tracker
  // This is a placeholder - actual implementation would scan for SERVICE_UUID
  ESP_LOGW(TAG, "Discovery mode not yet fully implemented");
  ESP_LOGW(TAG, "Please use esp32_ble_tracker to find devices advertising service:");
  ESP_LOGW(TAG, "  %s", SERVICE_UUID);
}

void Z407Controller::handle_discovery_result_(const std::string &address, 
                                              const std::string &name) {
  ESP_LOGI(TAG, "Discovered Z407 device:");
  ESP_LOGI(TAG, "  Name: %s", name.c_str());
  ESP_LOGI(TAG, "  Address: %s", address.c_str());
  
  // Update text sensors with discovery result
  // This would be implemented when text_sensor platform is added
}

// Helper functions
const char *z407_input_to_string(Z407Input input) {
  switch (input) {
    case Z407Input::BLUETOOTH: return "Bluetooth";
    case Z407Input::AUX: return "AUX";
    case Z407Input::USB: return "USB";
    case Z407Input::UNKNOWN: return "Unknown";
    default: return "Invalid";
  }
}

const char *z407_state_to_string(Z407State state) {
  switch (state) {
    case Z407State::DISCONNECTED: return "Disconnected";
    case Z407State::CONNECTING: return "Connecting";
    case Z407State::HANDSHAKING: return "Handshaking";
    case Z407State::CONNECTED: return "Connected";
    case Z407State::ERROR: return "Error";
    default: return "Invalid";
  }
}

}  // namespace z407_controller
}  // namespace esphome
