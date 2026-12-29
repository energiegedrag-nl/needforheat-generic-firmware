#include "platform_m5stack_coreink.hpp"

#include <ctime>

#include <esp_log.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_attr.h>
#include <esp_bt.h>
#include <esp_bt_main.h>
#include <esp_wifi.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <driver/uart.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <util/delay.hpp>
#include <specific_m5coreink/battery_base.hpp>
#include <specific_m5coreink/battery_voltage.hpp>
#include <specific_m5coreink/powerpin.h>
#include <specific_m5coreink/rtc.h>
#include <util/screen.hpp>
#include <scheduler.hpp>
#include <device_menu.hpp>
#include <util/round_trace.hpp>

constexpr const char *TAG = "Scheduler";

constexpr double BOOT_ENERGY_mJ = 2.54e2;
constexpr double BOOT_DURATION_s = 1.523;
constexpr double SETUP_ENERGY_mJ = 9.91e2;
constexpr double SETUP_DURATION_s = 4.437;
constexpr double BOOT_SETUP_ENERGY_mJ = BOOT_ENERGY_mJ + SETUP_ENERGY_mJ;
constexpr double BOOT_SETUP_DURATION_s = BOOT_DURATION_s + SETUP_DURATION_s;
constexpr double POWER_OFF_mW = 2.33e-3;
constexpr double LIGHT_SLEEP_mW = 1.15e1;
constexpr double POWER_OFF_THRESHOLD_s = (BOOT_SETUP_ENERGY_mJ - POWER_OFF_mW * BOOT_SETUP_DURATION_s) / (LIGHT_SLEEP_mW - POWER_OFF_mW);

// TODO: how to calculate this value?
// And is POWER_OFF_THRESHOLD_s correct?
constexpr double LIGHT_SLEEP_THRESHOLD_s = 10;

constexpr uint64_t FACTOR_s_TO_uS = 1000000;

// Deep sleep after a power-off (see WaitUntilNextTaskTime): wake this much before the next round when the power stayed.
constexpr int64_t DEEP_SLEEP_EARLY_s = 5;
constexpr uint32_t DEEP_SLEEP_MAGIC = 0x4E464844; // "NFHD"

// SwitchOff(): a short deep sleep to see whether the power went; then, on external power, asleep until the power button.
constexpr uint64_t SWITCH_OFF_CHECK_s = 2;
constexpr uint32_t SWITCH_OFF_CHECK_MAGIC = 0x4E46534F; // "NFSO"
constexpr uint32_t SWITCH_OFF_ASLEEP_MAGIC = 0x4E465341; // "NFSA"

// Dial in use: stay on until DeviceMenu::IdleBeforePowerOff_s() after the last turn or press (30 s, 2 min in the
// smartphones list), then the overview and the power-off.

namespace
{
    // Survives deep sleep, not a power cut: set just before the deep sleep that follows a power-off.
    RTC_NOINIT_ATTR uint32_t s_deepSleepMagic;
    RTC_NOINIT_ATTR uint32_t s_switchOffMagic;

    /** Deep sleep with GPIO1 and GPIO12 held low (no power hold, no TX into the CH9102). */
    [[noreturn]] void SleepWithPowerReleased(uint64_t timer_s, bool powerButtonWakes)
    {
        gpio_hold_en(GPIO_NUM_1);
        gpio_hold_en(GPIO_NUM_12);
        gpio_deep_sleep_hold_en();
        if (timer_s > 0)
            esp_sleep_enable_timer_wakeup(timer_s * FACTOR_s_TO_uS);
        if (powerButtonWakes)
        {
            // Only once the power is known to stay: a pull-up while the rail collapses can look like a press to the
            // power switch (powerpin.c, buttons_float).
            rtc_gpio_pullup_en(GPIO_NUM_27);
            rtc_gpio_pulldown_dis(GPIO_NUM_27);
            esp_sleep_enable_ext0_wakeup(GPIO_NUM_27, 0);
        }
        esp_deep_sleep_start();
    }

    uint32_t s_powerOffFailures = 0;
    M5StackCoreInk::PowerOffDiagnostics s_lastDiagnostics;

    // GPIO19 reads the RTC INT line (external pull-up R37, diode D12 to INT): low while INT is active.
    bool RtcIntActive()
    {
        static bool configured = false;
        if (!configured)
        {
            gpio_config_t config = {};
            config.pin_bit_mask = 1ULL << GPIO_NUM_19;
            config.mode = GPIO_MODE_INPUT;
            config.pull_up_en = GPIO_PULLUP_DISABLE;
            config.pull_down_en = GPIO_PULLDOWN_DISABLE;
            config.intr_type = GPIO_INTR_DISABLE;
            gpio_config(&config);
            configured = true;
        }
        return gpio_get_level(GPIO_NUM_19) == 0;
    }
}

namespace M5StackCoreInk
{
    uint32_t PowerOffFailures()
    {
        return s_powerOffFailures;
    }

    PowerOffDiagnostics LastPowerOffDiagnostics()
    {
        return s_lastDiagnostics;
    }

    void CheckWakeFromPowerOff()
    {
        bool fromPowerOff = s_deepSleepMagic == DEEP_SLEEP_MAGIC && esp_reset_reason() == ESP_RST_DEEPSLEEP;
        s_deepSleepMagic = 0;
        if (!fromPowerOff)
            return;

        // The power stayed through the power-off. USB, unless the RTC INT output (alarm flag at this start, while the
        // timer wakes before the alarm) or the power button held it.
        PowerOffDiagnostics diagnostics;
        diagnostics.rtcStatus2 = rtc_control_status2();
        diagnostics.rtcIntActive = rtc_woken_by_alarm() || RtcIntActive();
        diagnostics.buttonPressed = gpio_get_level(GPIO_NUM_27) == 0;
        if (diagnostics.rtcIntActive || diagnostics.buttonPressed)
        {
            diagnostics.alarmIn_s = rtc_alarm_in_seconds();
            s_lastDiagnostics = diagnostics;
            s_powerOffFailures++;
            ESP_LOGW(TAG, "Woke from deep sleep after a power-off: power held (RTC INT %s, button %s).",
                     diagnostics.rtcIntActive ? "active" : "inactive", diagnostics.buttonPressed ? "pressed" : "released");
        }
        else
        {
            ESP_LOGI(TAG, "Woke from deep sleep after a power-off (cause %d): external power.",
                     static_cast<int>(esp_sleep_get_wakeup_cause()));
            M5CoreInkSpecific::SetExternalPower();
        }
    }

    /**
     * Before a power-off: wait while the dial is in use, until DeviceMenu::IdleBeforePowerOff_s() after the last turn or press (each one
     * extends it), then close the menu so the overview is on the screen. Before 4-12-2026 the module switched off right
     * after its round, also with the menu open: it was gone halfway the menu, with the menu left on the e-ink.
     *
     * @returns true when there is no power-off now: "Nu meten" was chosen meanwhile, or the dial was still in use
     * when the next round was due. The scheduler then runs a round; after it this waits again.
     */
    void SwitchOff()
    {
        ESP_LOGI(TAG, "Switching off until the power button.");
        // Recorded as an end, so the next start does not report the previous round as ended early (prev_round_stage).
        RoundTrace::Mark(RoundTrace::SwitchedOff);
        powerpin_reset();
        s_switchOffMagic = SWITCH_OFF_CHECK_MAGIC;
        SleepWithPowerReleased(SWITCH_OFF_CHECK_s, false);
    }

    /**
     * After the last round on this charge: the final screen, no alarm, off. It stays off until the power button or USB.
     * When the power is still there (USB plugged in meanwhile), the short timer restarts it and CheckWakeFromPowerOff
     * finds the external power, so it measures on.
     */
    [[noreturn]] void SwitchOffBatteryEmpty()
    {
        ESP_LOGW(TAG, "Battery empty: switching off until USB or the power button.");
        rtc_disable_alarm(); // the safety alarm of this start
        Screen::Instance().NextImageStays();
        Screen::Instance().DisplayMessage(
            "Batterij leeg",
            M5CoreInkSpecific::BatteryBaseDriver::GetStatus().present
                ? std::vector<std::string>{"De module is uit.",
                                           "Plaats nieuwe AAA-batterijen en druk op de aan-uitknop, of sluit USB aan."}
                : std::vector<std::string>{"De module is uit.", "Sluit de USB-voeding aan; daarna meet de module weer."},
            "");
        Screen::Instance().PrepareForPowerOff();
        RoundTrace::Mark(RoundTrace::SwitchedOff);
        powerpin_reset();
        s_deepSleepMagic = DEEP_SLEEP_MAGIC;
        SleepWithPowerReleased(SWITCH_OFF_CHECK_s, false);
    }

    void PowerOffFor(uint32_t delay_s)
    {
        ESP_LOGI(TAG, "Powering off for %lu s.", static_cast<unsigned long>(delay_s));
        RoundTrace::Mark(RoundTrace::PoweringOff);
        powerpin_reset();
        SleepWithPowerReleased(delay_s, false);
    }

    void ContinueSwitchOff()
    {
        const uint32_t magic = s_switchOffMagic;
        s_switchOffMagic = 0;
        if (esp_reset_reason() != ESP_RST_DEEPSLEEP)
            return;
        if (magic == SWITCH_OFF_ASLEEP_MAGIC)
        {
            ESP_LOGI(TAG, "Switched on by the power button (was asleep on external power).");
            return;
        }
        if (magic != SWITCH_OFF_CHECK_MAGIC)
            return;

        // Still powered after SwitchOff(). GPIO1 and GPIO12 are still held low from the sleep.
        gpio_config_t config = {};
        config.pin_bit_mask = 1ULL << GPIO_NUM_27;
        config.mode = GPIO_MODE_INPUT;
        config.pull_up_en = GPIO_PULLUP_ENABLE;
        config.pull_down_en = GPIO_PULLDOWN_DISABLE;
        config.intr_type = GPIO_INTR_DISABLE;
        gpio_config(&config);
        vTaskDelay(Delay::MilliSeconds(5));
        const bool held = gpio_get_level(GPIO_NUM_27) == 0;
        gpio_set_pull_mode(GPIO_NUM_27, GPIO_FLOATING);
        if (held)
        {
            // The power button is still held, which holds the power: check again shortly; letting go cuts it.
            s_switchOffMagic = SWITCH_OFF_CHECK_MAGIC;
            SleepWithPowerReleased(1, false);
        }
        ESP_LOGI(TAG, "Switched off on external power: asleep until the power button.");
        s_switchOffMagic = SWITCH_OFF_ASLEEP_MAGIC;
        SleepWithPowerReleased(0, true);
    }

    bool WaitWhileDialInUse(time_t nextTaskTime_s)
    {
        while (true)
        {
            const int idle_s = DeviceMenu::IdleBeforePowerOff_s();
            int since_s = DeviceMenu::SecondsSinceInput();
            if (since_s >= idle_s)
                break;
            time_t untilNext_s = nextTaskTime_s - time(nullptr);
            if (untilNext_s <= idle_s - since_s)
            {
                // The next round comes first: stay on until it (menu as it is), it waits again after its tasks.
                if (untilNext_s > 0)
                    Scheduler::DelayOrRunNow(Delay::Seconds(untilNext_s));
                return true;
            }
            ESP_LOGI(TAG, "Dial used %d s ago: switching off in %d s at the earliest.", since_s, idle_s - since_s);
            if (Scheduler::DelayOrRunNow(Delay::Seconds(idle_s - since_s)))
                return true;
        }
        if (DeviceMenu::IsOpen())
        {
            ESP_LOGI(TAG, "Closing the menu before switching off.");
            DeviceMenu::Close();
            for (int i = 0; i < 100 && DeviceMenu::IsOpen(); i++)
                vTaskDelay(Delay::MilliSeconds(100)); // the menu task draws the overview, then clears IsOpen()
        }
        return false;
    }

    void WaitUntilNextTaskTime(time_t nextTaskTime_s)
    {
        if (WaitWhileDialInUse(nextTaskTime_s))
            return;

        if (M5CoreInkSpecific::LastRoundOnBattery())
            SwitchOffBatteryEmpty(); // does not return

        // The device firmware may want to stay on a while (charging from the P1 port). The menu may be opened meanwhile.
        if (Scheduler::RunBeforePowerOff(nextTaskTime_s) || WaitWhileDialInUse(nextTaskTime_s))
            return;

        // Calculate remaining time until nextTaskTime_s.
        time_t inactiveTime_s = nextTaskTime_s - time(nullptr);

        if (inactiveTime_s <= 0)
        {
            ESP_LOGD(TAG, "We already passed the nextTaskTime_s. Continueing immediately.");

            // We already passed the next task time. Continue immediately.
            return;
        }
        else if (inactiveTime_s < LIGHT_SLEEP_THRESHOLD_s)
        {
            ESP_LOGD(TAG, "Delaying for %li seconds", inactiveTime_s);

            // Delay until the next task time (or less: "Nu meten" in the device menu).
            Scheduler::DelayOrRunNow(Delay::Seconds(inactiveTime_s));
            return;
        }
        else if (/*inactiveTime_s >= LIGHT_SLEEP_THRESHOLD_s && inactiveTime_s < POWER_OFF_THRESHOLD_s*/ false)
        {
            // TODO: Make light sleep work. At this time, the following crash happens:
            // abort() was called at PC 0x4008331e on core 1
            // Backtrace:0x400906bb:0x3ffdc1d0 0x40090d59:0x3ffdc1f0 0x400979d2:0x3ffdc210 0x4008331e:0x3ffdc280 0x40083441:0x3ffdc2b0 0x401d4b66:0x3ffdc2d0 0x401d7bc5:0x3ffdc5e0 0x401e3f49:0x3ffdc610 0x40094aa5:0x3ffdc640 0x400dba69:0x3ffdc690 0x400dbd50:0x3ffdc6d0 0x400d4c2f:0x3ffdc710 0x400d4794:0x3ffdc740 0x400d4867:0x3ffdc760 0x40090d61:0x3ffdc790
            //   #0  0x400906bb:0x3ffdc1d0 in panic_abort at /home/vscode/.platformio/packages/framework-espidf/components/esp_system/panic.c:330
            //   #1  0x40090d59:0x3ffdc1f0 in esp_system_abort at /home/vscode/.platformio/packages/framework-espidf/components/esp_system/system_api.c:106
            //   #2  0x400979d2:0x3ffdc210 in abort at /home/vscode/.platformio/packages/framework-espidf/components/newlib/abort.c:46
            //   #3  0x4008331e:0x3ffdc280 in lock_acquire_generic at /home/vscode/.platformio/packages/framework-espidf/components/newlib/locks.c:142
            //   #4  0x40083441:0x3ffdc2b0 in _lock_acquire_recursive at /home/vscode/.platformio/packages/framework-espidf/components/newlib/locks.c:170
            //   #5  0x401d4b66:0x3ffdc2d0 in _vfprintf_r at /builds/idf/crosstool-NG/.build/xtensa-esp32-elf/src/newlib/newlib/libc/stdio/vfprintf.c:853 (discriminator 2)
            //   #6  0x401d7bc5:0x3ffdc5e0 in vprintf at /builds/idf/crosstool-NG/.build/xtensa-esp32-elf/src/newlib/newlib/libc/stdio/vprintf.c:34 (discriminator 5)
            //   #7  0x401e3f49:0x3ffdc610 in esp_log_writev at /home/vscode/.platformio/packages/framework-espidf/components/log/log.c:189
            //   #8  0x40094aa5:0x3ffdc640 in esp_log_write at /home/vscode/.platformio/packages/framework-espidf/components/log/log.c:199
            //   #9  0x400dba69:0x3ffdc690 in get_power_down_flags at /home/vscode/.platformio/packages/framework-espidf/components/esp32/sleep_modes.c:677
            //   #10 0x400dbd50:0x3ffdc6d0 in esp_light_sleep_start at /home/vscode/.platformio/packages/framework-espidf/components/esp32/sleep_modes.c:294
            //   #11 0x400d4c2f:0x3ffdc710 in M5StackCoreInk::WaitUntilNextTaskTime(long) at lib/scheduler/platform_m5stack_coreink.cpp:73 (discriminator 5)
            //   #12 0x400d4794:0x3ffdc740 in Scheduler::(anonymous namespace)::WaitUntilNextTaskTime() at lib/scheduler/scheduler.cpp:121
            //   #13 0x400d4867:0x3ffdc760 in Scheduler::(anonymous namespace)::SchedulerTask(void*) at lib/scheduler/scheduler.cpp:181
            //   #14 0x40090d61:0x3ffdc790 in vPortTaskWrapper at /home/vscode/.platformio/packages/framework-espidf/components/freertos/xtensa/port.c:143

            // Use light sleep.
            ESP_LOGD(TAG, "Entering light sleep for %li seconds", inactiveTime_s);
            uint64_t inactiveTime_us = uint64_t(inactiveTime_s) * FACTOR_s_TO_uS;

            esp_sleep_enable_timer_wakeup(inactiveTime_us);

            // Disable Bluetooth and Wi-Fi.
            esp_bluedroid_disable();
            esp_bt_controller_disable();
            esp_wifi_stop();

            esp_light_sleep_start();
            return;
        }
        else
        {
            // Turn off the ESP32 and wake it up using the extenal RTC.
            ESP_LOGD(TAG, "Powering off for %li seconds", inactiveTime_s);
            RoundTrace::Mark(RoundTrace::PoweringOff);
            rtc_set_alarm(nextTaskTime_s);

            // Read the alarm back: switching off without a valid alarm means off until the power button. Retry once;
            // still wrong is recorded (AlarmNotSet), so the next start reports it if the module ever comes back.
            for (int attempt = 0; attempt < 2; attempt++)
            {
                int32_t alarmIn_s = rtc_alarm_in_seconds();
                int32_t expected_s = static_cast<int32_t>(nextTaskTime_s - time(nullptr));
                if (alarmIn_s >= 0 && alarmIn_s >= expected_s - 90 && alarmIn_s <= expected_s + 90)
                    break;
                ESP_LOGE(TAG, "RTC alarm in %li s, expected about %li s (attempt %d).", static_cast<long>(alarmIn_s),
                         static_cast<long>(expected_s), attempt + 1);
                if (attempt == 0)
                    rtc_set_alarm(nextTaskTime_s);
                else
                    RoundTrace::Mark(RoundTrace::AlarmNotSet);
            }
            vTaskDelay(Delay::MilliSeconds(250));

            // Let the screen finish its refresh and put the panel to sleep before the power is cut.
            Screen::Instance().PrepareForPowerOff();
            powerpin_reset();

            // Land in deep sleep at once, with GPIO1 and GPIO12 held low. A running ESP32 on the collapsing rail
            // browned out and restarted; its ROM then drove TX (GPIO1) high, which powers the CH9102 and through it the
            // power switch, and sometimes left the CoreInk latched on with the ESP32 held in reset (3-12-2026: 3.23 V
            // on 3V3, RST and the power button without effect, only USB brought it back; overnight 2/3-12 the battery
            // drained in 10 h). Asleep the ESP32 draws microamps, does not brown out and cannot restart: on battery the
            // power simply goes and the RTC alarm switches the module on for the next round.
            // When the power stays (USB, or something else holds it) the timer wakes it shortly before the next round,
            // or turning the wheel up (GPIO37, ext0) or down (GPIO39, ext1) for the menu; the start then sees the
            // deep-sleep wake (CheckWakeFromPowerOff). Turning, not pressing (until 4-12-2026: the press, GPIO38): the
            // menu opens the same way awake and asleep, and the power button switches a module that is off on.
            // The ESP32 has two such wake sources for low levels, so the press no longer wakes it.
            int64_t sleep_s = inactiveTime_s > 2 * DEEP_SLEEP_EARLY_s ? inactiveTime_s - DEEP_SLEEP_EARLY_s : inactiveTime_s;
            s_deepSleepMagic = DEEP_SLEEP_MAGIC;
            gpio_hold_en(GPIO_NUM_1);
            gpio_hold_en(GPIO_NUM_12);
            gpio_deep_sleep_hold_en();
            esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(sleep_s) * FACTOR_s_TO_uS);
            esp_sleep_enable_ext0_wakeup(GPIO_NUM_37, 0);
            esp_sleep_enable_ext1_wakeup(1ULL << GPIO_NUM_39, ESP_EXT1_WAKEUP_ALL_LOW); // one pin: low wakes (ESP32: no ANY_LOW)
            esp_deep_sleep_start();
        }
    }
} // namespace M5StackCoreInk
