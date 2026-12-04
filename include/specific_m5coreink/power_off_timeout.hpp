#pragma once

#include <string>

#include <esp_err.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace M5CoreInkSpecific
{
    /**
     * PowerOffTimeout will power off the M5CoreInk after a specified timeout.
     */
    class PowerOffTimeout
    {
    public:
        PowerOffTimeout() = delete;
        PowerOffTimeout(const PowerOffTimeout &) = delete;
        PowerOffTimeout(PowerOffTimeout &&) = delete;

        /**
         * Create a new PowerOffTimeout object.
         * The device will power off after the timeout.
         *
         * @param timeout_s Timout in seconds.
         * @param beforePowerOff Optional: draws the screen for the switched-off module (e.g. the QR code marked "Uit").
         */
        PowerOffTimeout(int timeout_s, void (*beforePowerOff)() = nullptr);

        /**
         * Start the timout.
         * When the timeout ends before it is canceled,
         * the device will be powered off.
         *
         * When start is called more than once, the timer keeps running. It is not reset.
         */
        void Start();

        /**
         * Cancel the timout.
         *
         * If the timout is not running, nothing will happen.
         */
        void Cancel();

        /** For the timeout task. */
        int TimeoutSeconds() const { return m_timeout_s; }
        void BeforePowerOff() const
        {
            if (m_beforePowerOff != nullptr)
                m_beforePowerOff();
        }

    private:
        int m_timeout_s;
        void (*m_beforePowerOff)();

        TaskHandle_t m_taskHandle;
    };
} // namespace M5CoreInkSpecific
