#pragma once
// -----------------------------------------------------------------------------
//  WiFi + Bluetooth share one radio.  ESP-IDF refuses to run with WiFi modem sleep
//  OFF while the Bluetooth controller is on, and aborts the sketch:
//      "Should enable WiFi modem sleep when both WiFi and Bluetooth are enabled!!!"
//  So the WiFi power-save setting must never turn modem sleep off when BLE is up
//  (BleTransport, or MultiTransport with a BLE entry).
// -----------------------------------------------------------------------------
#if defined(__has_include)
#  if __has_include("esp_bt.h")
#    include "esp_bt.h"
#    define GFX_HAVE_ESP_BT 1
#  endif
#endif

// True while the Bluetooth controller is initialised or enabled.
static inline bool gfxBluetoothActive()
{
#ifdef GFX_HAVE_ESP_BT
    return esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_IDLE;
#else
    return false;
#endif
}
