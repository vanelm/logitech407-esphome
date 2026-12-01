#pragma once

#include "esphome/core/component.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "../z407_dial.h"

namespace esphome {
namespace z407_dial {

class Z407DialBinarySensor : public binary_sensor::BinarySensor, public Component {
 public:
  void set_parent(Z407Dial *parent) { this->parent_ = parent; }

  void setup() override {
    if (this->parent_ == nullptr)
      return;
    this->parent_->register_connected_sensor(this);
    this->parent_->add_on_state_callback([this](DialState state) {
      this->update_from_parent_(state);
    });
    // Always publish once so HA does not stay Unknown while Idle/Off
    this->publish_state(this->parent_->is_dial_connected());
  }

  void dump_config() override {
    LOG_BINARY_SENSOR("", "Z407 Dial Connected", this);
  }

 protected:
  void update_from_parent_(DialState state) {
    this->publish_state(state != DialState::IDLE);
  }

  Z407Dial *parent_{nullptr};
};

}  // namespace z407_dial
}  // namespace esphome
