#include <specific_m5coreink/power_off_timeout.hpp>

#include <esp_log.h>

#include <specific_m5coreink/powerpin.h>
#include <util/delay.hpp>
#include <util/screen.hpp>
#include "../scheduler/platform_m5stack_coreink.hpp"

constexpr const char *TAG = "PowerOffTimeout";

namespace M5CoreInkSpecific
{
    namespace
    {
        void TimoutFunction(void *pvParams)
        {
            auto timeout = static_cast<const PowerOffTimeout *>(pvParams);

            vTaskDelay(Delay::Seconds(timeout->TimeoutSeconds()));

            ESP_LOGD(TAG, "PowerOffTimeout");
            // The screen of a switched-off module: until 4-12-2026 it kept "Scan met app · Aan" while it was off.
            Screen::Instance().NextImageStays();
            timeout->BeforePowerOff();
            // Let the screen finish its refresh and put the panel to sleep, so the provisioning QR code stays
            // sharp after the power is cut.
            Screen::Instance().PrepareForPowerOff();

            // Power off the M5CoreINK: off until the power button, also on USB (asleep). Does not return.
            M5StackCoreInk::SwitchOff();
        }
    } // namespace

    PowerOffTimeout::PowerOffTimeout(int timeout_s, void (*beforePowerOff)())
        : m_timeout_s(timeout_s), m_beforePowerOff(beforePowerOff), m_taskHandle(nullptr) {}

    void PowerOffTimeout::Start()
    {
        auto err = xTaskCreatePinnedToCore(TimoutFunction,
                                           "PowerOffTimeout",
                                           4096,
                                           const_cast<PowerOffTimeout *>(this),
                                           1,
                                           &m_taskHandle,
                                           APP_CPU_NUM);

        if (err != pdPASS)
        {
            ESP_LOGE(TAG, "PowerOffTimeout task failed to start.");
        } else {
            ESP_LOGD(TAG, "PowerOffTimeout task started; timeout= %u s.", m_timeout_s);
        }
    }

    void PowerOffTimeout::Cancel()
    {
        if (m_taskHandle == nullptr)
        {
            return;
        }

        vTaskDelete(m_taskHandle);
    }
} // namespace M5CoreInkSpecific
