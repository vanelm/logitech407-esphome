#include "z407_dial.h"
#include "esphome/core/application.h"
#include "esphome/components/esp32_ble/ble.h"

#include <cstdio>
#include <string>

#ifdef USE_ESP32

namespace esphome {
namespace z407_dial {

using namespace z407_protocol;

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

  esp32_ble_server::global_ble_server->on_connect([this](uint16_t conn_id) {
    ESP_LOGI(TAG, "Dial CONNECTED (conn_id=%u) — expect: CCCD on response, then WRITE 84 05",
             static_cast<unsigned>(conn_id));
    this->saw_command_write_ = false;
    this->set_state_(DialState::CONNECTED);
  });

  esp32_ble_server::global_ble_server->on_disconnect([this](uint16_t conn_id) {
    ESP_LOGI(TAG, "Dial DISCONNECTED (conn_id=%u) saw_command_write=%s — advertising resumes",
             static_cast<unsigned>(conn_id), YESNO(this->saw_command_write_));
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

  this->set_interval("z407_adv_wait", 15000, [this]() {
    if (this->state_ == DialState::IDLE) {
      this->ensure_advertising_();
      ESP_LOGI(TAG, "Waiting for dial — ADV should show FFC0+FDC2 + Logitech 0x01DA (no name)");
    }
  });
  // While connected but silent, remind what we are waiting for
  this->set_interval("z407_conn_wait", 3000, [this]() {
    if (this->state_ == DialState::CONNECTED && !this->saw_command_write_) {
      ESP_LOGW(TAG, "Connected but no GATT writes yet — dial has not sent 0x8405 / CCCD?");
    } else if (this->state_ == DialState::HANDSHAKING) {
      ESP_LOGI(TAG, "Handshaking… (waiting for 0x8400 or finishing notifies)");
    }
  });

  ESP_LOGI(TAG, "Setup complete — RX/TX logged at INFO; enable BT GATT VERBOSE for CCCD/ATT");
}

void Z407Dial::ensure_advertising_() {
  if (esp32_ble::global_ble == nullptr)
    return;

  // Real speaker ADV has no Complete Local Name — only flags, Logitech mfg data, FFC0+FDC2.
  // FFC0 is advertising-only (not present in the real GATT table).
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
    ESP_LOGI(TAG, "BLE advertising hold taken (ADV: FFC0+FDC2 + Logitech mfg; GATT: FDC2 only)");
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
  ESP_LOGCONFIG(TAG, "  Advertising hold: %s", YESNO(this->advertising_held_));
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
