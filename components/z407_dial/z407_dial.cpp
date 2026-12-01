#include "z407_dial.h"
#include "esphome/core/application.h"
#include "esphome/components/esp32_ble_server/ble_2902.h"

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

  esp32_ble_server::global_ble_server->on_connect([this](uint16_t conn_id) {
    ESP_LOGI(TAG, "Dial CONNECTED (conn_id=%u) — waiting for CCCD + handshake",
             static_cast<unsigned>(conn_id));
    this->set_state_(DialState::CONNECTED);
  });

  esp32_ble_server::global_ble_server->on_disconnect([this](uint16_t conn_id) {
    ESP_LOGI(TAG, "Dial DISCONNECTED (conn_id=%u) — advertising will resume",
             static_cast<unsigned>(conn_id));
    this->set_state_(DialState::IDLE);
  });

  this->setup_complete_ = true;
  ESP_LOGI(TAG, "Setup complete — will create FDC2 service when BLE server is running");
}

void Z407Dial::loop() {
  if (!this->setup_complete_)
    return;

  if (esp32_ble_server::global_ble_server == nullptr ||
      !esp32_ble_server::global_ble_server->is_running())
    return;

  if (this->service_ == nullptr) {
    this->setup_service_();
    return;
  }

  this->start_service_if_ready_();
}

void Z407Dial::dump_config() {
  ESP_LOGCONFIG(TAG, "Z407 Dial Emulator:");
  ESP_LOGCONFIG(TAG, "  State: %s", dial_state_to_string(this->state_));
  ESP_LOGCONFIG(TAG, "  Service UUID: %s", SERVICE_UUID);
  ESP_LOGCONFIG(TAG, "  Command UUID: %s", COMMAND_UUID);
  ESP_LOGCONFIG(TAG, "  Response UUID: %s", RESPONSE_UUID);
  ESP_LOGCONFIG(TAG, "  Service started: %s", YESNO(this->service_started_));
}

void Z407Dial::setup_service_() {
  ESP_LOGI(TAG, "Creating Z407 speaker service UUID=%s (advertise=yes, handles=20)",
           SERVICE_UUID);
  this->service_ = esp32_ble_server::global_ble_server->create_service(
      esp32_ble::ESPBTUUID::from_raw(SERVICE_UUID), true, 20);
  this->setup_characteristics_();
  esp32_ble_server::global_ble_server->enqueue_start_service(this->service_);
  ESP_LOGI(TAG, "Service create enqueued — waiting for GATT stack");
}

void Z407Dial::setup_characteristics_() {
  using esp32_ble_server::BLECharacteristic;
  using esp32_ble_server::BLE2902;

  ESP_LOGI(TAG, "Adding response characteristic UUID=%s (READ|NOTIFY + CCCD)",
           RESPONSE_UUID);
  this->response_char_ = this->service_->create_characteristic(
      std::string(RESPONSE_UUID),
      BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
  this->response_char_->add_descriptor(new BLE2902());

  ESP_LOGI(TAG, "Adding command characteristic UUID=%s (WRITE|WRITE_NR)", COMMAND_UUID);
  this->command_char_ = this->service_->create_characteristic(
      std::string(COMMAND_UUID),
      BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  this->command_char_->on_write([this](auto data, uint16_t conn_id) {
    this->handle_command_write_(std::span<const uint8_t>(data.data(), data.size()), conn_id);
  });
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
  this->command_char_->add_descriptor(new BLE2902());
  ESP_LOGI(TAG, "Characteristics registered");
}

void Z407Dial::start_service_if_ready_() {
  if (this->service_->is_running()) {
    if (!this->service_started_) {
      ESP_LOGI(TAG, "Z407 speaker service RUNNING — advertising FDC2");
      this->service_started_ = true;
      // Periodic reminder while Idle so bring-up logs confirm advertising is alive
      this->set_interval("z407_adv_wait", 15000, [this]() {
        if (this->state_ == DialState::IDLE) {
          ESP_LOGI(TAG, "Still advertising FDC2 — wake/rotate dial (speakers must not advertise)");
        }
      });
    }
    return;
  }

  if (this->service_->is_failed()) {
    ESP_LOGE(TAG, "Z407 speaker service FAILED to create");
    this->mark_failed();
    return;
  }

  // Pump start() until characteristics finish creating and the service runs
  if (this->service_->is_created() || this->service_->is_stopped()) {
    ESP_LOGD(TAG, "Pumping service->start() (created/stopped)");
    this->service_->start();
  }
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
    // Retry in case CCCD was not enabled yet when the write arrived
    this->set_timeout("z407_hs1", 50, [this]() {
      ESP_LOGI(TAG, "Handshake step 1 retry notify D4 05 01");
      this->notify_response_({0xD4, 0x05, 0x01});
    });
    return;
  }

  if (command == static_cast<uint16_t>(Command::PAIRING_ACKNOWLEDGE)) {
    ESP_LOGI(TAG, "Handshake step 2: got 0x8400 → notify D4 00 01 then D4 00 03");
    this->notify_response_({0xD4, 0x00, 0x01});
    this->set_timeout("z407_hs2a", 20, [this]() {
      ESP_LOGI(TAG, "Handshake step 2 notify D4 00 03");
      this->notify_response_({0xD4, 0x00, 0x03});
    });
    this->set_timeout("z407_hs2b", 50, [this]() {
      ESP_LOGI(TAG, "Handshake step 2 retry notify D4 00 01 / D4 00 03");
      this->notify_response_({0xD4, 0x00, 0x01});
      this->notify_response_({0xD4, 0x00, 0x03});
    });
    this->set_state_(DialState::READY);
    return;
  }

  this->notify_confirmation_(command);
  this->dispatch_command_(command);
}

void Z407Dial::notify_response_(std::initializer_list<uint8_t> bytes) {
  if (this->response_char_ == nullptr) {
    ESP_LOGW(TAG, "notify_response_: response characteristic is null");
    return;
  }
  std::vector<uint8_t> data(bytes);
  ESP_LOGI(TAG, "NOTIFY response [%s] (%u bytes)",
           format_hex_(std::span<const uint8_t>(data.data(), data.size())).c_str(),
           static_cast<unsigned>(data.size()));
  this->response_char_->set_value(std::move(data));
  this->response_char_->notify();
}

void Z407Dial::notify_confirmation_(uint16_t command) {
  uint16_t conf = command_confirmation(command);
  ESP_LOGI(TAG, "Command confirmation 0x%04X → 0x%04X", command, conf);
  this->notify_response_({static_cast<uint8_t>((conf >> 8) & 0xFF),
                          static_cast<uint8_t>(conf & 0xFF)});
}

void Z407Dial::notify_input_status_(uint16_t input_command) {
  // Dial LED follows status frames: CF04=BT(blue), CF05=AUX(purple), CF06=USB(white)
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
  // Real speaker sends status after the C1xx confirmation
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
  this->publish_connected_();
}

void Z407Dial::publish_connected_() {
  // Connected binary_sensor subscribes via add_on_state_callback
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
