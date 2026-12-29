#include <specific_m5coreink/battery_base.hpp>

#include <cstdint>
#include <ctime>
#include <mutex>
#include <string>

#include <i2c_hal.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <measurements.hpp>
#include <secure_upload.hpp>
#include <util/nvs.hpp>

namespace M5CoreInkSpecific
{
    namespace BatteryBaseDriver
    {
        namespace
        {
            constexpr const char *TAG = "BatteryBASE";
            constexpr const char *NVS_NAMESPACE = "nfh_storage";
            constexpr const char *NVS_KEY_STARTS = "bbase_starts";
            constexpr const char *NVS_KEY_CELLS = "bbase_cells"; // BatteryBase::Serialize(CellsState)
            constexpr time_t CLOCK_SET_AFTER = 1704067200;       // 2024: before that the clock is not set yet

            constexpr uint8_t ADS1115_ADDRESS = 0x48;
            constexpr uint8_t PCA9536_ADDRESS = 0x41;

            // PCA9536 registers and pins.
            constexpr uint8_t PCA_OUTPUT = 0x01;
            constexpr uint8_t PCA_CONFIG = 0x03;
            constexpr uint8_t PIN_INHIBIT = 0x01; // IO0
            constexpr uint8_t PIN_FORCE = 0x02;   // IO1
            constexpr uint8_t PCA_CONFIG_OUTPUTS = 0xFC; // IO0 and IO1 outputs (0), IO2 and IO3 inputs
            constexpr int FORCE_PULSE_MS = 400;   // design: at least 300 ms (C5 charges through R13)
            constexpr int INHIBIT_STOP_MS = 300;  // design: at least 300 ms to stop a running charge

            // ADS1115: single shot, PGA ±4.096 V (125 µV per step), 128 SPS, comparator off.
            constexpr uint8_t ADS_CONVERSION = 0x00;
            constexpr uint8_t ADS_CONFIG = 0x01;
            constexpr uint16_t ADS_SINGLE_AIN0 = 0xC383; // OS=1, MUX=100 (AIN0-GND), PGA=001, MODE=1, DR=100, COMP_QUE=11
            constexpr uint16_t ADS_SINGLE_AIN1 = 0xD383; // MUX=101 (AIN1-GND)
            constexpr double ADS_LSB_V = 4.096 / 32768.0;

            constexpr const char *CELLS_PROPERTY = "bbase_cells__V";
            constexpr const char *CHARGE_PROPERTY = "bbase_charge__A";
            constexpr const char *STARTS_PROPERTY = "bbase_starts";
            constexpr const char *USED_PROPERTY = "bbase_used__mAh";
            constexpr const char *TYPE_PROPERTY = "bbase_cells_type";
            constexpr const char *FORCE_FAILED_PROPERTY = "bbase_force_failed";
            // The charge current read at boot, before the sensors, the screen and Wi-Fi: with the round's current
            // (CHARGE_PROPERTY, read later) it shows how much of an awake reading is the CoreInk's own load. A charge
            // ended at about 29 mA when read late in the round, where the TP4056 stops at 6 mA (16-12-2026): if the
            // awake load passes through the charger, the boot reading is lower in the tail of a charge, and the count
            // (bbase_used__mAh) is too high there.
            constexpr const char *CHARGE_BOOT_PROPERTY = "bbase_charge_boot__A";

            std::mutex s_mutex;
            Status s_status;
            BatteryBase::CellsState s_cells;
            uint8_t s_output = 0; // PCA9536 output register as written
            double s_ranAt_A = 0;       // charge current seen earlier in this boot (Probe, a start, the last round); 0: none
            double s_bootLipo_V = -1;   // the LiPo's voltage at boot (Act)
            double s_bootCharge_A = -1; // charge current read by Probe() at this boot; -1: none, or already reported

            auto secureUploadQueue = SecureUpload::Queue::GetInstance();

            /** data[0] is the register, the rest its value. */
            esp_err_t Write(uint8_t address, const uint8_t *data, size_t size)
            {
                return i2c_hal_write(nullptr, address, data[0], data + 1, static_cast<uint16_t>(size - 1));
            }

            esp_err_t ReadRegister(uint8_t address, uint8_t reg, uint8_t *data, size_t size)
            {
                return i2c_hal_read(nullptr, address, reg, data, static_cast<uint16_t>(size));
            }

            bool Answers(uint8_t address)
            {
                return i2c_hal_probe(address);
            }

            esp_err_t SetOutput(uint8_t value)
            {
                uint8_t data[2] = {PCA_OUTPUT, value};
                esp_err_t err = Write(PCA9536_ADDRESS, data, sizeof(data));
                if (err == ESP_OK)
                    s_output = value;
                return err;
            }

            /** One single-shot conversion in V; negative on an error. */
            double ReadAds(uint16_t config)
            {
                uint8_t data[3] = {ADS_CONFIG, static_cast<uint8_t>(config >> 8), static_cast<uint8_t>(config & 0xFF)};
                if (Write(ADS1115_ADDRESS, data, sizeof(data)) != ESP_OK)
                    return -1;
                // 128 SPS: 7.8 ms per conversion; wait for OS (bit 15) to go back to 1.
                for (int i = 0; i < 10; i++)
                {
                    vTaskDelay(pdMS_TO_TICKS(10));
                    uint8_t reg[2] = {0, 0};
                    if (ReadRegister(ADS1115_ADDRESS, ADS_CONFIG, reg, sizeof(reg)) != ESP_OK)
                        return -1;
                    if (reg[0] & 0x80)
                    {
                        uint8_t value[2] = {0, 0};
                        if (ReadRegister(ADS1115_ADDRESS, ADS_CONVERSION, value, sizeof(value)) != ESP_OK)
                            return -1;
                        int16_t raw = static_cast<int16_t>((value[0] << 8) | value[1]);
                        return raw * ADS_LSB_V;
                    }
                }
                return -1;
            }

            /** ReadAds, once more after a failed reading (I2C or a conversion that did not finish). */
            double ReadAdsRetry(uint16_t config)
            {
                double v = ReadAds(config);
                if (v <= -1) // ReadAds's error value; a reading near 0 V can be a little negative
                {
                    vTaskDelay(pdMS_TO_TICKS(20));
                    v = ReadAds(config);
                }
                return v;
            }

            /** Read the cells and the charge current into s_status; the caller holds s_mutex. */
            void MeasureLocked()
            {
                // 6 of 1430 rounds on device 8 (6 to 16-12-2026) had no bbase_cells__V while the current was read: a
                // failed first conversion. Retried once now.
                double ain0 = ReadAdsRetry(ADS_SINGLE_AIN0);
                double ain1 = ReadAdsRetry(ADS_SINGLE_AIN1);
                s_status.cells_V = ain0 >= 0 ? BatteryBase::CellsFromAin0(ain0) : -1;
                s_status.charge_A = ain1 >= -0.01 ? BatteryBase::ChargeCurrentFromAin1(ain1) : -1;
                s_status.charging = s_status.charge_A > BatteryBase::Policy().chargingAbove_A;
            }

            /** Copy the cell estimate into s_status; the caller holds s_mutex. */
            void UpdateCellsStatusLocked()
            {
                s_status.chemistry = s_cells.chemistry;
                s_status.used_mAh = s_cells.used_mAh;
                s_status.left_mAh = BatteryBase::Left_mAh(s_cells);
                s_status.cellsEmpty = s_status.left_mAh == 0;
            }

            void SaveCellsLocked()
            {
                auto err = NVS::Set(NVS_NAMESPACE, NVS_KEY_CELLS, BatteryBase::Serialize(s_cells));
                if (err != ESP_OK)
                    ESP_LOGW(TAG, "Could not store the cell estimate: %s", esp_err_to_name(err));
            }

            void InhibitLocked()
            {
                s_ranAt_A = 0; // a charge that ends now ends because of the external power, not because the cells are empty
                if (s_output & PIN_INHIBIT)
                    return;
                bool wasCharging = s_status.charging;
                if (SetOutput(PIN_INHIBIT) != ESP_OK)
                {
                    ESP_LOGW(TAG, "Could not set INHIBIT.");
                    return;
                }
                if (wasCharging)
                    vTaskDelay(pdMS_TO_TICKS(INHIBIT_STOP_MS));
                s_status.action = BatteryBase::Action::Inhibit;
                ESP_LOGI(TAG, "INHIBIT: charging off while on external power.");
            }
        } // namespace

        bool Probe()
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_status = Status();
            if (!Answers(ADS1115_ADDRESS) || !Answers(PCA9536_ADDRESS))
                return false;

            // Output register first (it powers up as 1, which would be FORCE and INHIBIT high), then the pins as outputs.
            uint8_t config[2] = {PCA_CONFIG, PCA_CONFIG_OUTPUTS};
            if (SetOutput(0) != ESP_OK || Write(PCA9536_ADDRESS, config, sizeof(config)) != ESP_OK)
            {
                ESP_LOGW(TAG, "Found at 0x48/0x41, but could not set up the PCA9536.");
                return false;
            }
            s_status.present = true;

            uint32_t starts = 0;
            if (NVS::Get(NVS_NAMESPACE, NVS_KEY_STARTS, starts) == ESP_OK)
                s_status.starts = starts;

            std::string cells;
            s_cells = BatteryBase::CellsState();
            if (NVS::Get(NVS_NAMESPACE, NVS_KEY_CELLS, cells) == ESP_OK && !BatteryBase::Parse(cells, s_cells))
                ESP_LOGW(TAG, "Ignoring unreadable cell estimate in NVS: %s", cells.c_str());

            MeasureLocked();
            s_bootCharge_A = s_status.charge_A;
            s_ranAt_A = s_status.charging ? s_status.charge_A : 0;
            // At rest (no charge running): other cells put in, or this set a little lower.
            if (!s_status.charging && s_status.cells_V > 0)
            {
                time_t now = time(nullptr);
                bool newSet = false;
                if (BatteryBase::OnRest(s_cells, s_status.cells_V, now >= CLOCK_SET_AFTER ? static_cast<int64_t>(now) : 0,
                                        BatteryBase::CellsModel(), &newSet))
                {
                    SaveCellsLocked();
                    if (newSet)
                        ESP_LOGI(TAG, "New cells: %s, %.3f V at rest, %.0f mAh expected.",
                                 s_cells.chemistry == BatteryBase::Chemistry::Alkaline ? "alkaline" : "NiMH", s_status.cells_V,
                                 BatteryBase::Capacity_mAh(s_cells));
                }
            }
            UpdateCellsStatusLocked();
            ESP_LOGI(TAG, "Cells %.3f V, charge %.1f mA%s, %u charges started, %.0f mAh used, %.0f mAh left.",
                     s_status.cells_V, s_status.charge_A * 1000, s_status.charging ? " (charging)" : "",
                     static_cast<unsigned>(s_status.starts), s_cells.used_mAh, s_status.left_mAh);
            return true;
        }

        void Act(double lipo_V, bool externalPower)
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (!s_status.present)
                return;
            s_bootLipo_V = lipo_V;
            // A charge that ran at the last round and has ended since: cut by U4 (the cells are empty) or a normal end.
            if (!externalPower && !s_status.charging && BatteryBase::OnChargeEnded(s_cells, lipo_V))
            {
                SaveCellsLocked();
                UpdateCellsStatusLocked();
                if (s_cells.exhausted)
                    ESP_LOGW(TAG, "The last charge stopped at %.1f mA with the LiPo at %.2f V: cells empty, no more charges.",
                             s_cells.lastCharge_A * 1000, lipo_V);
                else
                    ESP_LOGI(TAG, "The last charge ended with the LiPo full (%.2f V): the cells are not empty after all.", lipo_V);
            }
            BatteryBase::Action action =
                BatteryBase::Decide(lipo_V, s_status.cells_V, s_status.charge_A, externalPower, s_cells.exhausted);
            switch (action)
            {
            case BatteryBase::Action::Inhibit:
                InhibitLocked();
                break;
            case BatteryBase::Action::Start:
                if (SetOutput(PIN_FORCE) != ESP_OK)
                {
                    ESP_LOGW(TAG, "Could not set FORCE.");
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(FORCE_PULSE_MS));
                SetOutput(0);
                s_status.action = action;
                s_status.starts++;
                {
                    auto err = NVS::Set(NVS_NAMESPACE, NVS_KEY_STARTS, s_status.starts);
                    if (err != ESP_OK)
                        ESP_LOGW(TAG, "Could not store the charge count: %s", esp_err_to_name(err));
                }
                vTaskDelay(pdMS_TO_TICKS(100)); // let the boost and the TP4056 start before reading the current
                MeasureLocked();
                ESP_LOGI(TAG, "Charge started at LiPo %.2f V, cells %.3f V: now %.1f mA.", lipo_V, s_status.cells_V,
                         s_status.charge_A * 1000);
                s_ranAt_A = s_status.charging ? s_status.charge_A : 0;
                if (!s_status.charging)
                {
                    s_status.forceFailed = true;
                    ESP_LOGW(TAG, "No charge current after FORCE.");
                    // A reading of no current (not a failed reading): the cells sag below U4's 2.8 V at once.
                    if (s_status.charge_A >= 0 && BatteryBase::OnStartFailed(s_cells))
                    {
                        SaveCellsLocked();
                        UpdateCellsStatusLocked();
                        ESP_LOGW(TAG, "Cells empty: no more charges until other cells are put in.");
                    }
                }
                break;
            case BatteryBase::Action::None:
                break;
            }
        }

        void Inhibit()
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (s_status.present)
                InhibitLocked();
        }

        bool CellsIn()
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            return s_status.present && BatteryBase::CellsIn(s_status.cells_V);
        }

        double CellsLeft_J()
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (!s_status.present || s_cells.lowestRest_V < 0)
                return -1;
            return BatteryBase::Left_J(s_cells);
        }

        Status GetStatus()
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            return s_status;
        }

        void AddMeasurements(bool externalPower)
        {
            Status status;
            double bootCharge_A = -1;
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                if (!s_status.present)
                    return;
                // Only while a charge ran at boot, once per boot (on USB the CoreInk stays on: no later boot reading).
                if (s_bootCharge_A > BatteryBase::Policy().chargingAbove_A)
                    bootCharge_A = s_bootCharge_A;
                s_bootCharge_A = -1;
                // Fresh values each round (the CoreInk stays on while on USB or with rounds close together).
                MeasureLocked();
                if (!externalPower && BatteryBase::OnCutInRound(s_cells, s_ranAt_A, s_status.charge_A, s_bootLipo_V))
                {
                    SaveCellsLocked();
                    ESP_LOGW(TAG, "The charge at %.1f mA stopped within this round: cells empty, no more charges.",
                             s_ranAt_A * 1000);
                }
                if (s_status.charge_A >= 0)
                    s_ranAt_A = s_status.charging ? s_status.charge_A : 0;
                time_t now = time(nullptr);
                if (now >= CLOCK_SET_AFTER && s_status.charge_A >= 0 &&
                    BatteryBase::CountCharge(s_cells, s_status.charge_A, static_cast<int64_t>(now)))
                    SaveCellsLocked();
                UpdateCellsStatusLocked();
                status = s_status;
            }
            Measurements::Measurement::AddFormatter(CELLS_PROPERTY, "%.3f");
            Measurements::Measurement::AddFormatter(CHARGE_PROPERTY, "%.4f");
            Measurements::Measurement::AddFormatter(STARTS_PROPERTY, "%d");
            Measurements::Measurement::AddFormatter(USED_PROPERTY, "%.1f");
            Measurements::Measurement::AddFormatter(TYPE_PROPERTY, "%d");
            Measurements::Measurement::AddFormatter(FORCE_FAILED_PROPERTY, "%d");
            if (status.cells_V >= 0)
            {
                Measurements::Measurement cells(CELLS_PROPERTY, static_cast<float>(status.cells_V));
                secureUploadQueue.AddMeasurement(cells);
            }
            if (status.charge_A >= 0)
            {
                Measurements::Measurement charge(CHARGE_PROPERTY, static_cast<float>(status.charge_A));
                secureUploadQueue.AddMeasurement(charge);
            }
            if (bootCharge_A >= 0)
            {
                Measurements::Measurement::AddFormatter(CHARGE_BOOT_PROPERTY, "%.4f");
                Measurements::Measurement chargeAtBoot(CHARGE_BOOT_PROPERTY, static_cast<float>(bootCharge_A));
                secureUploadQueue.AddMeasurement(chargeAtBoot);
            }
            Measurements::Measurement starts(STARTS_PROPERTY, static_cast<int>(status.starts));
            secureUploadQueue.AddMeasurement(starts);
            if (status.chemistry != BatteryBase::Chemistry::Unknown)
            {
                Measurements::Measurement used(USED_PROPERTY, static_cast<float>(status.used_mAh));
                secureUploadQueue.AddMeasurement(used);
                Measurements::Measurement type(TYPE_PROPERTY, static_cast<int>(status.chemistry));
                secureUploadQueue.AddMeasurement(type);
            }
            if (status.forceFailed)
            {
                Measurements::Measurement failed(FORCE_FAILED_PROPERTY, 1);
                secureUploadQueue.AddMeasurement(failed);
            }
        }
    } // namespace BatteryBaseDriver
} // namespace M5CoreInkSpecific
