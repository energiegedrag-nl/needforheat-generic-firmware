#include <mac_address.hpp>

#include <esp_log.h>

#include <phone_sync.hpp>

constexpr const char *TAG = "MAC Address";

namespace MACAddres
{
    void addOnboardedSmartphone(esp_bt_gap_cb_param_t *param)
    {
        // Not logged: the address and the name of a smartphone are personal data.
        if (param->auth_cmpl.stat != ESP_BT_STATUS_SUCCESS)
        {
            ESP_LOGW(TAG, "Pairing with a smartphone failed (status %d).", static_cast<int>(param->auth_cmpl.stat));
            return;
        }
        PhoneSync::Add(param->auth_cmpl.bda, reinterpret_cast<const char *>(param->auth_cmpl.device_name));
        ESP_LOGI(TAG, "Smartphone registered.");
    }

    void deleteOnboardedSmartphone(uint8_t id)
    {
        const auto phones = PhoneSync::Registered();
        if (id < phones.size())
            PhoneSync::Remove(phones[id].mac);
    }
}
