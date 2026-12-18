#pragma once

#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/components/esp32_ble_server/ble_server.h"
#include "esphome/components/esp32_ble_server/ble_characteristic.h"
#include "esphome/components/z407_dial/z407_protocol.h"

#include <cstdint>
#include <span>
#include <string>

#ifdef USE_ESP32

namespace esphome {
namespace z407_dial {

static const char *const TAG = "z407_dial";

enum class DialState {
  IDLE,
  CONNECTED,
  HANDSHAKING,
  READY,
};

/**
 * Protocol handler for a stock Z407 dial.
 *
 * GATT service/characteristics are declared in YAML on esp32_ble_server
 * (advertise: true) so advertising is owned by ESPHome's static service path.
 * This component wires writes/notifies and maps commands to triggers.
 *
 * Stock dial↔speaker: open ATT only — no SMP / LL_ENC. Need speaker-like ADV +
 * GATT handles (GAP 1–5, FDC2 6–B), then CCCD @9 → 0x8405 → 0x8400.
 */
class Z407Dial : public Component {
 public:
  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_BLUETOOTH; }

  void gatts_event_handler(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if,
                           esp_ble_gatts_cb_param_t *param);
  void gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);

  void set_command_characteristic(esp32_ble_server::BLECharacteristic *characteristic) {
    this->command_char_ = characteristic;
  }
  void set_response_characteristic(esp32_ble_server::BLECharacteristic *characteristic) {
    this->response_char_ = characteristic;
  }

  DialState get_state() const { return this->state_; }
  bool is_ready() const { return this->state_ == DialState::READY; }
  bool is_dial_connected() const {
    return this->state_ == DialState::CONNECTED || this->state_ == DialState::HANDSHAKING ||
           this->state_ == DialState::READY;
  }

  void add_on_volume_up_callback(std::function<void()> &&cb) {
    this->volume_up_callbacks_.add(std::move(cb));
  }
  void add_on_volume_down_callback(std::function<void()> &&cb) {
    this->volume_down_callbacks_.add(std::move(cb));
  }
  void add_on_play_pause_callback(std::function<void()> &&cb) {
    this->play_pause_callbacks_.add(std::move(cb));
  }
  void add_on_next_track_callback(std::function<void()> &&cb) {
    this->next_track_callbacks_.add(std::move(cb));
  }
  void add_on_previous_track_callback(std::function<void()> &&cb) {
    this->previous_track_callbacks_.add(std::move(cb));
  }
  void add_on_bass_up_callback(std::function<void()> &&cb) {
    this->bass_up_callbacks_.add(std::move(cb));
  }
  void add_on_bass_down_callback(std::function<void()> &&cb) {
    this->bass_down_callbacks_.add(std::move(cb));
  }
  void add_on_bluetooth_pair_callback(std::function<void()> &&cb) {
    this->bluetooth_pair_callbacks_.add(std::move(cb));
  }
  void add_on_input_bluetooth_callback(std::function<void()> &&cb) {
    this->input_bluetooth_callbacks_.add(std::move(cb));
  }
  void add_on_input_aux_callback(std::function<void()> &&cb) {
    this->input_aux_callbacks_.add(std::move(cb));
  }
  void add_on_input_usb_callback(std::function<void()> &&cb) {
    this->input_usb_callbacks_.add(std::move(cb));
  }
  void add_on_sound_1_callback(std::function<void()> &&cb) {
    this->sound_1_callbacks_.add(std::move(cb));
  }
  void add_on_sound_2_callback(std::function<void()> &&cb) {
    this->sound_2_callbacks_.add(std::move(cb));
  }
  void add_on_sound_3_callback(std::function<void()> &&cb) {
    this->sound_3_callbacks_.add(std::move(cb));
  }
  void add_on_command_callback(std::function<void(uint16_t)> &&cb) {
    this->command_callbacks_.add(std::move(cb));
  }
  void add_on_state_callback(std::function<void(DialState)> &&cb) {
    this->state_callbacks_.add(std::move(cb));
  }

 protected:
  void handle_command_write_(std::span<const uint8_t> data, uint16_t conn_id);
  void notify_response_(std::initializer_list<uint8_t> bytes);
  void notify_confirmation_(uint16_t command);
  void notify_input_status_(uint16_t input_command);
  void dispatch_command_(uint16_t command);
  void set_state_(DialState state);
  void ensure_advertising_();
  void kick_advertising_(const char *why);
  void strip_device_information_service_();
  void prepare_adv_payload_();
  void begin_stop_for_rand_(const char *why);
  void install_speaker_adv_raw_();
  void start_random_advertising_();
  void request_set_rand_addr_();
  void set_adv_phase_(AdvPhase phase);
  static std::string format_hex_(std::span<const uint8_t> data);

  enum class AdvPhase : uint8_t {
    IDLE = 0,
    INSTALL_PAYLOAD,  // ESPHome advertising_start (PUBLIC, payload only)
    STOP_FOR_RAND,    // waiting ADV_STOP after payload install
    SET_RAND,         // set_rand queued; ESPHome drops evt 19 — use timeout
    SET_ADV_RAW,      // speaker raw ADV + empty scan rsp
    START_RANDOM,     // waiting ADV_START with BLE_ADDR_TYPE_RANDOM
    RUNNING,          // sniffer should show 'random'
  };

  esp32_ble_server::BLECharacteristic *command_char_{nullptr};
  esp32_ble_server::BLECharacteristic *response_char_{nullptr};

  DialState state_{DialState::IDLE};
  AdvPhase adv_phase_{AdvPhase::IDLE};
  uint32_t adv_phase_since_ms_{0};
  bool advertising_held_{false};
  bool ffc0_uuid_added_{false};
  bool adv_payload_installed_{false};
  bool saw_command_write_{false};
  bool dis_stripped_{false};
  uint16_t response_handle_{0};
  uint16_t command_handle_{0};
  uint16_t response_cccd_handle_{0};

  CallbackManager<void()> volume_up_callbacks_;
  CallbackManager<void()> volume_down_callbacks_;
  CallbackManager<void()> play_pause_callbacks_;
  CallbackManager<void()> next_track_callbacks_;
  CallbackManager<void()> previous_track_callbacks_;
  CallbackManager<void()> bass_up_callbacks_;
  CallbackManager<void()> bass_down_callbacks_;
  CallbackManager<void()> bluetooth_pair_callbacks_;
  CallbackManager<void()> input_bluetooth_callbacks_;
  CallbackManager<void()> input_aux_callbacks_;
  CallbackManager<void()> input_usb_callbacks_;
  CallbackManager<void()> sound_1_callbacks_;
  CallbackManager<void()> sound_2_callbacks_;
  CallbackManager<void()> sound_3_callbacks_;
  CallbackManager<void(uint16_t)> command_callbacks_;
  CallbackManager<void(DialState)> state_callbacks_;
};

const char *dial_state_to_string(DialState state);

}  // namespace z407_dial
}  // namespace esphome

#endif  // USE_ESP32
