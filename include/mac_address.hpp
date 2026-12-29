#pragma once
#include <cstdint>

#include <esp_gap_bt_api.h>

namespace MACAddres
{
    /** Register the smartphone that just paired (ESP_BT_GAP_AUTH_CMPL_EVT). */
    void addOnboardedSmartphone(esp_bt_gap_cb_param_t *param);

    /** Remove the smartphone at this place in ControlPanel::getSmartphones(). */
    void deleteOnboardedSmartphone(uint8_t id);
}
