#pragma once

#include "esphome/core/automation.h"
#include "z407_dial.h"

namespace esphome {
namespace z407_dial {

class Z407VolumeUpTrigger : public Trigger<> {
 public:
  explicit Z407VolumeUpTrigger(Z407Dial *parent) {
    parent->add_on_volume_up_callback([this]() { this->trigger(); });
  }
};

class Z407VolumeDownTrigger : public Trigger<> {
 public:
  explicit Z407VolumeDownTrigger(Z407Dial *parent) {
    parent->add_on_volume_down_callback([this]() { this->trigger(); });
  }
};

class Z407PlayPauseTrigger : public Trigger<> {
 public:
  explicit Z407PlayPauseTrigger(Z407Dial *parent) {
    parent->add_on_play_pause_callback([this]() { this->trigger(); });
  }
};

class Z407NextTrackTrigger : public Trigger<> {
 public:
  explicit Z407NextTrackTrigger(Z407Dial *parent) {
    parent->add_on_next_track_callback([this]() { this->trigger(); });
  }
};

class Z407PreviousTrackTrigger : public Trigger<> {
 public:
  explicit Z407PreviousTrackTrigger(Z407Dial *parent) {
    parent->add_on_previous_track_callback([this]() { this->trigger(); });
  }
};

class Z407BassUpTrigger : public Trigger<> {
 public:
  explicit Z407BassUpTrigger(Z407Dial *parent) {
    parent->add_on_bass_up_callback([this]() { this->trigger(); });
  }
};

class Z407BassDownTrigger : public Trigger<> {
 public:
  explicit Z407BassDownTrigger(Z407Dial *parent) {
    parent->add_on_bass_down_callback([this]() { this->trigger(); });
  }
};

class Z407BluetoothPairTrigger : public Trigger<> {
 public:
  explicit Z407BluetoothPairTrigger(Z407Dial *parent) {
    parent->add_on_bluetooth_pair_callback([this]() { this->trigger(); });
  }
};

class Z407InputBluetoothTrigger : public Trigger<> {
 public:
  explicit Z407InputBluetoothTrigger(Z407Dial *parent) {
    parent->add_on_input_bluetooth_callback([this]() { this->trigger(); });
  }
};

class Z407InputAuxTrigger : public Trigger<> {
 public:
  explicit Z407InputAuxTrigger(Z407Dial *parent) {
    parent->add_on_input_aux_callback([this]() { this->trigger(); });
  }
};

class Z407InputUsbTrigger : public Trigger<> {
 public:
  explicit Z407InputUsbTrigger(Z407Dial *parent) {
    parent->add_on_input_usb_callback([this]() { this->trigger(); });
  }
};

class Z407Sound1Trigger : public Trigger<> {
 public:
  explicit Z407Sound1Trigger(Z407Dial *parent) {
    parent->add_on_sound_1_callback([this]() { this->trigger(); });
  }
};

class Z407Sound2Trigger : public Trigger<> {
 public:
  explicit Z407Sound2Trigger(Z407Dial *parent) {
    parent->add_on_sound_2_callback([this]() { this->trigger(); });
  }
};

class Z407Sound3Trigger : public Trigger<> {
 public:
  explicit Z407Sound3Trigger(Z407Dial *parent) {
    parent->add_on_sound_3_callback([this]() { this->trigger(); });
  }
};

class Z407DialCommandTrigger : public Trigger<uint16_t> {
 public:
  explicit Z407DialCommandTrigger(Z407Dial *parent) {
    parent->add_on_command_callback([this](uint16_t cmd) { this->trigger(cmd); });
  }
};

class Z407DialStateTrigger : public Trigger<DialState> {
 public:
  explicit Z407DialStateTrigger(Z407Dial *parent) {
    parent->add_on_state_callback([this](DialState state) { this->trigger(state); });
  }
};

}  // namespace z407_dial
}  // namespace esphome
