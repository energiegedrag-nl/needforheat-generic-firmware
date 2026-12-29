#include <util/round_trace.hpp>

#include <cstdio>

#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>

#include <util/nvs.hpp>

namespace RoundTrace
{
    namespace
    {
        constexpr const char *TAG = "RoundTrace";
        constexpr const char *NVS_NAMESPACE = "nfh_storage";
        constexpr const char *NVS_KEY = "rnd_stage";
        // A little longer than the scheduler's own task timeout (10 min), which names the task that hangs.
        constexpr uint32_t ROUND_WATCHDOG_S = 11 * 60;
        // Setting the alarm, putting the screen to sleep and cutting the power take a few seconds.
        constexpr uint32_t POWER_OFF_WATCHDOG_S = 2 * 60;

        int32_t s_previous = None;
        int32_t s_current = None;
        uint32_t s_watchdogTimeout_s = 0;
        esp_timer_handle_t s_watchdog = nullptr;

        void Write(int32_t stage)
        {
            NVS::Set(NVS_NAMESPACE, NVS_KEY, stage);
        }

        void OnWatchdog(void *)
        {
            ESP_LOGE(TAG, "The round did not end within %lu s (last stage %li): restarting.",
                     static_cast<unsigned long>(s_watchdogTimeout_s), static_cast<long>(s_current));
            Write(WatchdogBase + s_current);
            fflush(stdout);
            esp_restart();
        }

        void StopWatchdog()
        {
            if (s_watchdog != nullptr)
                esp_timer_stop(s_watchdog); // ESP_ERR_INVALID_STATE when not running: fine
        }
    } // namespace

    void Begin()
    {
        int32_t previous = None;
        if (NVS::Get(NVS_NAMESPACE, NVS_KEY, previous) == ESP_OK)
            s_previous = previous;
        if (PreviousEndedEarly())
            ESP_LOGW(TAG, "The previous start ended early, at stage %li.", static_cast<long>(s_previous));
        Mark(Boot);
    }

    void Mark(int32_t stage)
    {
        if (stage == TasksStarted)
            ArmWatchdog(ROUND_WATCHDOG_S);
        else if (stage == PoweringOff)
            ArmWatchdog(POWER_OFF_WATCHDOG_S);
        else if (stage == RoundEnded || stage == ExternalPower || stage == SwitchedOff || stage == Restarting)
            StopWatchdog();
        if (stage == s_current)
            return;
        s_current = stage;
        Write(stage);
    }

    void ArmWatchdog(uint32_t timeout_s)
    {
        if (s_watchdog == nullptr)
        {
            esp_timer_create_args_t args = {};
            args.callback = OnWatchdog;
            args.name = "round_watchdog";
            if (esp_timer_create(&args, &s_watchdog) != ESP_OK)
            {
                s_watchdog = nullptr;
                return;
            }
        }
        StopWatchdog();
        s_watchdogTimeout_s = timeout_s;
        esp_timer_start_once(s_watchdog, static_cast<uint64_t>(timeout_s) * 1000000ULL);
    }

    int32_t Previous()
    {
        return s_previous;
    }

    bool PreviousEndedEarly()
    {
        return s_previous != None && s_previous != RoundEnded && s_previous != PoweringOff &&
               s_previous != ExternalPower && s_previous != SwitchedOff && s_previous != Restarting;
    }
} // namespace RoundTrace
