// Set ESP_MAC_BT before the controller starts so ADV/connect use a speaker-like
// address. Must run in ESP_SYSTEM_INIT (not Component::setup — BLE is already up).
//
// defines.h is required: ESPHome puts USE_Z407_SPOOF_BT_MAC there, and this .c is
// not force-included the way C++ translation units are.
//
// This TU must export a live symbol: ESPHome builds components into an archive
// and --gc-sections drops objects with only static ESP_SYSTEM_INIT_FN entries.
// __init__.py adds -Wl,--undefined=z407_spoof_bt_mac_force_link when spoofing.

#include "esphome/core/defines.h"

#ifdef USE_Z407_SPOOF_BT_MAC

#include "esp_err.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_private/startup_internal.h"

static const char *const TAG = "z407_spoof";

// Keep this TU linked (see --undefined in __init__.py).
void z407_spoof_bt_mac_force_link(void) {}

ESP_SYSTEM_INIT_FN(z407_spoof_bt_mac, SECONDARY, BIT(0), 120) {
  const uint8_t mac[6] = {
      Z407_SPOOF_BT_MAC_0, Z407_SPOOF_BT_MAC_1, Z407_SPOOF_BT_MAC_2,
      Z407_SPOOF_BT_MAC_3, Z407_SPOOF_BT_MAC_4, Z407_SPOOF_BT_MAC_5,
  };
  // Also set ESP_MAC_BT so esp_read_mac / HA text_sensor match. Advertising
  // still needs esp_ble_gap_set_rand_addr + BLE_ADDR_TYPE_RANDOM (z407_dial.cpp).
  esp_err_t err = esp_iface_mac_addr_set(mac, ESP_MAC_BT);
  if (err != ESP_OK) {
    ESP_EARLY_LOGE(TAG, "esp_iface_mac_addr_set(ESP_MAC_BT) failed: %s", esp_err_to_name(err));
    return err;
  }
  ESP_EARLY_LOGI(TAG, "BT MAC seed → %02X:%02X:%02X:%02X:%02X:%02X (random type applied after BLE up)",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return ESP_OK;
}

#endif  // USE_Z407_SPOOF_BT_MAC
