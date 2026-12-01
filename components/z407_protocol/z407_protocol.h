#pragma once

#include <cstdint>

namespace esphome {
namespace z407_protocol {

// Z407 GATT UUIDs (speaker is GATT server, dial/remote is GATT client).
// Advertising also carries 0xFFC0 + Logitech manufacturer data (0x01DA); control I/O is on FDC2.
static const char *const SERVICE_UUID = "0000fdc2-0000-1000-8000-00805f9b34fb";
static const char *const COMMAND_UUID = "c2e758b9-0e78-41e0-b0cb-98a593193fc5";
static const char *const RESPONSE_UUID = "b84ac9c6-29c5-46d4-bba1-9d534784330f";
static constexpr uint16_t ADVERTISED_COMPANION_UUID = 0xFFC0;
static constexpr uint16_t LOGITECH_COMPANY_ID = 0x01DA;

enum class Command : uint16_t {
  BASS_UP = 0x8000,
  BASS_DOWN = 0x8001,
  VOLUME_UP = 0x8002,
  VOLUME_DOWN = 0x8003,
  PLAY_PAUSE = 0x8004,
  NEXT_TRACK = 0x8005,
  PREVIOUS_TRACK = 0x8006,
  INPUT_BLUETOOTH = 0x8101,
  INPUT_AUX = 0x8102,
  INPUT_USB = 0x8103,
  BLUETOOTH_PAIR = 0x8200,
  FACTORY_RESET = 0x8300,
  PAIRING_ACKNOWLEDGE = 0x8400,
  PAIRING_INITIATE = 0x8405,
  SOUND_1 = 0x8501,
  SOUND_2 = 0x8502,
  SOUND_3 = 0x8503,
  UNKNOWN_1 = 0x8500,
};

// Command confirmations flip the top nibble of the high byte (0x80→0xC0, 0x81→0xC1, …)
inline uint16_t command_confirmation(uint16_t command) {
  return static_cast<uint16_t>(((command >> 8) | 0x40) << 8 | (command & 0xFF));
}

}  // namespace z407_protocol
}  // namespace esphome
