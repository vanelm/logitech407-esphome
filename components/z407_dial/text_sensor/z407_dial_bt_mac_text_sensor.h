#pragma once

#include "esphome/core/component.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "../z407_dial.h"

#include <cstdio>

#ifdef USE_ESP32
#include "esp_mac.h"
#endif

namespace esphome {
namespace z407_dial {

/** Diagnostic text sensor: current Bluetooth public/random address (ESP_MAC_BT). */
class Z407DialBtMacTextSensor : public text_sensor::TextSensor, public Component {
 public:
  void set_parent(Z407Dial *parent) { this->parent_ = parent; }

  void setup() override {
#ifdef USE_ESP32
    uint8_t mac[6] = {};
    if (esp_read_mac(mac, ESP_MAC_BT) != ESP_OK) {
      this->publish_state("read_failed");
      return;
    }
    char buf[18];
    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3],
             mac[4], mac[5]);
    this->publish_state(buf);
#else
    this->publish_state("n/a");
#endif
  }

  float get_setup_priority() const override { return setup_priority::AFTER_BLUETOOTH; }

  void dump_config() override { LOG_TEXT_SENSOR("", "Z407 Dial BT MAC", this); }

 protected:
  Z407Dial *parent_{nullptr};
};

}  // namespace z407_dial
}  // namespace esphome
