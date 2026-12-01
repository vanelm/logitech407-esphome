// Set ESP_MAC_BT before the controller starts so ADV/connect use a speaker-like
// address. Must run in ESP_SYSTEM_INIT (not Component::setup — BLE is already up).

#ifdef USE_Z407_SPOOF_BT_MAC

#include "esp_err.h"
#include "esp_mac.h"
#include "esp_private/startup_internal.h"

ESP_SYSTEM_INIT_FN(z407_spoof_bt_mac, SECONDARY, BIT(0), 200) {
  const uint8_t mac[6] = {
      Z407_SPOOF_BT_MAC_0, Z407_SPOOF_BT_MAC_1, Z407_SPOOF_BT_MAC_2,
      Z407_SPOOF_BT_MAC_3, Z407_SPOOF_BT_MAC_4, Z407_SPOOF_BT_MAC_5,
  };
  // Independent of WiFi base MAC — only the Bluetooth public address changes.
  return esp_iface_mac_addr_set(mac, ESP_MAC_BT);
}

#endif  // USE_Z407_SPOOF_BT_MAC
