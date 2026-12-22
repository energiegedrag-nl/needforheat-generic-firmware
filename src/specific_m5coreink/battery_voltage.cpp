#include <specific_m5coreink/battery_voltage.hpp>
#include <specific_m5coreink/battery_base.hpp>
#include <specific_m5coreink/rtc.h>

#include <ctime>
#include <mutex>
#include <string>

#include <adc1_shared.h>
#include <esp_log.h>
#include <esp_timer.h>

#include <secure_upload.hpp>
#include <measurements.hpp>
#include <util/nvs.hpp>

constexpr const char *BATTERY_MEASUREMENT_PROPERTY_NAME = "battery_voltage__V";
constexpr const char *BATTERY_SOC_PROPERTY_NAME = "battery_soc__0";		 // 0..1, like rel_humidity__0
constexpr const char *BATTERY_REMAINING_PROPERTY_NAME = "battery_remaining__h"; // only on battery (was battery_runtime__h)

namespace M5CoreInkSpecific
{
    namespace
    {
        constexpr const char *TAG = "Battery";
        constexpr const char *NVS_NAMESPACE = "nfh_storage";
        // BatteryMonitor::Serialize; written rarely (see Update). "battery3": the states of earlier models ("battery":
        // 18 J/h; "battery2": 490 J/h and the table of a device that did not switch off) are not carried over, their
        // learning points and factors would be wrong for the Brains4Buildings model.
        constexpr const char *NVS_KEY = "battery3";
        constexpr const char *NVS_KEY_BEEP = "battery_beep"; // "1": beep when nearly empty
        constexpr const char *NVS_KEY_BEEP_WAITS = "beep_waits"; // "1": a beep held back at night (RAM is lost between rounds)
        constexpr int64_t BOOT_READING_VALID_US = 120 * 1000000LL;

        static bool s_initialized = false;
        static adc_oneshot_unit_handle_t s_adcUnit = nullptr;

        std::mutex s_mutex;
        BatteryMonitor::Model s_model;
        BatteryMonitor::State s_state;
        bool s_stateLoaded = false;
        BatteryMonitor::Reading s_reading;
        bool s_haveReading = false;
        int64_t s_bootReadingUs = -1; // esp_timer time of the reading at boot; -1: none
        bool s_beepPending = false;   // became Critical or Empty; TakeBatteryBeep clears it
        int64_t s_beepUs = -1;        // esp_timer time of the last beep in this boot; -1: none
        bool s_beepStored = false;    // what NVS_KEY_BEEP_WAITS says, to write only changes
        bool s_knownOnBattery = false; // this boot: the RTC alarm switched the device on (so it was off, on battery)
        bool s_externalPower = false;  // a power-off did not happen: USB holds the power on (until the next start)
        bool s_bbaseCharging = false;  // this boot: a BatteryBASE charges the LiPo (its voltage is not a resting one)

        auto secureUploadQueue = SecureUpload::Queue::GetInstance();

        void InitializeADC()
        {
            if (s_initialized)
                return;

            // ADC1 channel 7 (GPIO35), 12 dB attenuation (up to about 3.1 V), 12 bits. ADC1 is shared with the device
            // firmware (adc1_shared.h); eFuse calibration as the legacy esp_adc_cal did: check the voltage against a
            // multimeter after the upgrade (the OCV table depends on it).
            s_adcUnit = adc1_shared_unit();
            if (s_adcUnit != nullptr)
            {
                adc_oneshot_chan_cfg_t channelConfig = {};
                channelConfig.atten = ADC_ATTEN_DB_12;
                channelConfig.bitwidth = ADC_BITWIDTH_12;
                ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adcUnit, ADC_CHANNEL_7, &channelConfig));
            }

            // Add formatters for the battery properties.
            Measurements::Measurement::AddFormatter(BATTERY_MEASUREMENT_PROPERTY_NAME, "%.2f");
            Measurements::Measurement::AddFormatter(BATTERY_SOC_PROPERTY_NAME, "%.2f");
            Measurements::Measurement::AddFormatter(BATTERY_REMAINING_PROPERTY_NAME, "%.1f");

            s_initialized = true;
        }

        /** Battery voltage in V; the average of a few ADC readings (the ADC of the ESP32 is noisy). */
        float ReadVoltage()
        {
            InitializeADC();
            constexpr int SAMPLES = 8;
            uint32_t sum_mV = 0;
            int count = 0;
            for (int i = 0; i < SAMPLES; i++)
            {
                int raw = 0;
                if (s_adcUnit == nullptr || adc_oneshot_read(s_adcUnit, ADC_CHANNEL_7, &raw) != ESP_OK)
                    continue;
                int mV = adc1_shared_raw_to_mv(raw);
                sum_mV += static_cast<uint32_t>(mV);
                count++;
            }
            if (count == 0)
                return 0;
            // Voltage divider on the CoreInk: 20.0k over 5.1k.
            return static_cast<float>(sum_mV) / count * 25.1f / 5.1f / 1000.0f;
        }

        /** Keep a held-back beep for the next rounds; writes only changes. The caller holds s_mutex. */
        void StoreBeepWaits(bool waits)
        {
            if (waits == s_beepStored)
                return;
            auto err = NVS::Set(NVS_NAMESPACE, NVS_KEY_BEEP_WAITS, std::string(waits ? "1" : "0"));
            if (err != ESP_OK)
                ESP_LOGW(TAG, "Could not store the waiting beep: %s", esp_err_to_name(err));
            else
                s_beepStored = waits;
        }

        /** Update the monitor with a voltage; the caller holds s_mutex. */
        void UpdateLocked(double voltage)
        {
            if (!s_stateLoaded)
            {
                std::string text;
                if (NVS::Get(NVS_NAMESPACE, NVS_KEY, text) == ESP_OK && !BatteryMonitor::Parse(text, s_state))
                    ESP_LOGW(TAG, "Ignoring unreadable battery state in NVS: %s", text.c_str());
                std::string waits;
                s_beepStored = NVS::Get(NVS_NAMESPACE, NVS_KEY_BEEP_WAITS, waits) == ESP_OK && waits == "1";
                s_beepPending = s_beepStored;
                s_stateLoaded = true;
            }

            const BatteryMonitor::Level before = s_state.level;
            time_t now = time(nullptr);
            // A BatteryBASE's cells will refill the LiPo: their energy adds to the hours left (-1: none).
            const double cells_J = BatteryBaseDriver::CellsLeft_J();
            bool dirty = false;
            if (now < 1704067200) // before 2024: the clock is not set yet, so do not learn (or store) anything
            {
                BatteryMonitor::State copy = s_state;
                s_reading = BatteryMonitor::Update(copy, voltage, 0, s_model, dirty, s_knownOnBattery,
                                                   s_externalPower, cells_J, s_bbaseCharging);
                dirty = false;
            }
            else
                s_reading = BatteryMonitor::Update(s_state, voltage, now, s_model, dirty, s_knownOnBattery,
                                                   s_externalPower, cells_J, s_bbaseCharging);
            s_haveReading = true;
            s_beepPending = BatteryMonitor::BeepWaits(before, s_reading.level, s_beepPending);
            if (!s_beepPending)
                StoreBeepWaits(false); // charged before the beep came

            if (dirty)
            {
                auto err = NVS::Set(NVS_NAMESPACE, NVS_KEY, BatteryMonitor::Serialize(s_state));
                if (err != ESP_OK)
                    ESP_LOGW(TAG, "Could not store the battery state: %s", esp_err_to_name(err));
            }
            ESP_LOGD(TAG, "%.3f V, charge %.0f%%, %s, %.1f h left, level %d, factor %.2f", voltage, s_reading.soc * 100,
                     s_reading.usb ? "USB" : s_reading.charging ? "battery, BatteryBASE charging" : "battery", s_reading.hours, static_cast<int>(s_reading.level), s_state.factor);
        }

        /**
         * The BatteryBASE started a charge in this boot, after the resting reading: keep that reading's hours left, to
         * count them down while it charges (written once per charge). The rest of this boot counts as charging too.
         */
        void NoteChargeStarted()
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_bbaseCharging = true;
            // This boot's reading is the screen's too: show the charge icon from this round on, not only from the next
            // (16-12-2026: the header still showed bars in the round the charge started).
            s_reading.charging = true;
            time_t now = time(nullptr);
            if (now < 1704067200 || !s_haveReading || s_reading.usb)
                return; // no clock yet, or no resting reading to start from: the hours stay unknown while it charges
            BatteryMonitor::NoteChargeStart(s_state, now, s_reading.hours);
            auto err = NVS::Set(NVS_NAMESPACE, NVS_KEY, BatteryMonitor::Serialize(s_state));
            if (err != ESP_OK)
                ESP_LOGW(TAG, "Could not store the battery state: %s", esp_err_to_name(err));
            ESP_LOGI(TAG, "BatteryBASE charge started with %.1f h left: counting down while it charges.", s_reading.hours);
        }
    } // namespace

    void BatteryAtBoot()
    {
        float voltage = ReadVoltage();

        // BatteryBASE (if any) on the RTC's I²C bus; rtc_initialize() runs before this.
        bool bbase = BatteryBaseDriver::Probe();
        bool bbaseCharging = bbase && BatteryBaseDriver::GetStatus().charging;

        bool usb = false;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_knownOnBattery = rtc_woken_by_alarm();
            s_bbaseCharging = bbaseCharging;
            UpdateLocked(voltage);
            s_bootReadingUs = esp_timer_get_time();
            usb = s_reading.usb && !bbaseCharging; // while the BatteryBASE charges, the voltage cannot tell USB
        }
        if (bbase)
        {
            const bool emptyBefore = BatteryBaseDriver::GetStatus().cellsEmpty;
            BatteryBaseDriver::Act(voltage, usb);
            if (!bbaseCharging && BatteryBaseDriver::GetStatus().charging)
                NoteChargeStarted();
            if (BatteryBaseDriver::GetStatus().cellsEmpty != emptyBefore)
            {
                // Act found the cells empty (a cut charge, a failed start) or full after all: the hours left of this
                // boot's reading still counted them. Same voltage and time again: no new learning point.
                std::lock_guard<std::mutex> lock(s_mutex);
                UpdateLocked(voltage);
            }
        }
    }

    void SetExternalPower()
    {
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (!s_externalPower)
            {
                ESP_LOGI(TAG, "Still on after switching off: external power (USB).");
                s_externalPower = true;
                s_knownOnBattery = false;
                if (s_haveReading)
                    UpdateLocked(s_reading.voltage); // no hours left on USB, learning restarts
            }
        }
        BatteryBaseDriver::Inhibit();
    }

    bool ExternalPower()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_externalPower;
    }

    bool GetBatteryReading(BatteryMonitor::Reading &reading)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!s_haveReading)
            return false;
        reading = s_reading;
        return true;
    }

    void SetBatteryUsePerHour(double joulesPerHour)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (joulesPerHour > 0)
            s_model.perHour_J = joulesPerHour;
    }

    bool GetBatteryBeep()
    {
        std::string text;
        return NVS::Get(NVS_NAMESPACE, NVS_KEY_BEEP, text) == ESP_OK && text == "1";
    }

    void SetBatteryBeep(bool on)
    {
        auto err = NVS::Set(NVS_NAMESPACE, NVS_KEY_BEEP, std::string(on ? "1" : "0"));
        if (err != ESP_OK)
            ESP_LOGW(TAG, "Could not store the beep setting: %s", esp_err_to_name(err));
    }

    bool TakeBatteryBeep(bool goodMoment)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        const double sinceLast_s = s_beepUs < 0 ? -1 : (esp_timer_get_time() - s_beepUs) / 1e6;
        const bool again = s_haveReading && BatteryMonitor::BeepAgain(s_reading.level, sinceLast_s);
        if (!s_beepPending && !again)
            return false;
        const bool on = GetBatteryBeep();
        if (on && !goodMoment)
        {
            StoreBeepWaits(true);
            return false;
        }
        s_beepPending = false;
        StoreBeepWaits(false);
        if (on)
            s_beepUs = esp_timer_get_time();
        return on;
    }

    void BatteryVoltageTask(void *taskInfo)
    {
        // Measure battery voltage (with the radio on: a little lower than at rest).
        float batteryVoltage = ReadVoltage();

        BatteryMonitor::Reading reading;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            // A device that stays on (USB power, or rounds too close together to switch off) has no fresh resting
            // voltage from the boot: use this one then.
            if (s_bootReadingUs < 0 || esp_timer_get_time() - s_bootReadingUs > BOOT_READING_VALID_US)
                UpdateLocked(batteryVoltage);
            reading = s_reading;
        }

        // Send data to queue.
        Measurements::Measurement batteryVoltageMeasurement(BATTERY_MEASUREMENT_PROPERTY_NAME, batteryVoltage);
        secureUploadQueue.AddMeasurement(batteryVoltageMeasurement);

        Measurements::Measurement socMeasurement(BATTERY_SOC_PROPERTY_NAME, static_cast<float>(reading.soc));
        secureUploadQueue.AddMeasurement(socMeasurement);

        if (!reading.usb && reading.hours >= 0)
        {
            Measurements::Measurement remainingMeasurement(BATTERY_REMAINING_PROPERTY_NAME, static_cast<float>(reading.hours));
            secureUploadQueue.AddMeasurement(remainingMeasurement);
        }

        BatteryBaseDriver::AddMeasurements();
    }
} // namespace M5CoreInkSpecific
