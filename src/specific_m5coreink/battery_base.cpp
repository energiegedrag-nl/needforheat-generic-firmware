#include <specific_m5coreink/battery_base.hpp>

#include <cstdint>
#include <mutex>

#include <driver/i2c.h>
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
            constexpr const char *NVS_NAMESPACE = "twomes_storage";
            constexpr const char *NVS_KEY_STARTS = "bbase_starts";

            constexpr i2c_port_t PORT = I2C_NUM_0; // G21/G22, installed by rtc_initialize (i2c_hal_init)
            constexpr uint8_t ADS1115_ADDRESS = 0x48;
            constexpr uint8_t PCA9536_ADDRESS = 0x41;
            constexpr TickType_t I2C_TIMEOUT = pdMS_TO_TICKS(50);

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

            std::mutex s_mutex;
            Status s_status;
            uint8_t s_output = 0; // PCA9536 output register as written

            auto secureUploadQueue = SecureUpload::Queue::GetInstance();

            esp_err_t Write(uint8_t address, const uint8_t *data, size_t size)
            {
                i2c_cmd_handle_t cmd = i2c_cmd_link_create();
                i2c_master_start(cmd);
                i2c_master_write_byte(cmd, (address << 1) | I2C_MASTER_WRITE, true);
                if (size > 0)
                    i2c_master_write(cmd, const_cast<uint8_t *>(data), size, true);
                i2c_master_stop(cmd);
                esp_err_t err = i2c_master_cmd_begin(PORT, cmd, I2C_TIMEOUT);
                i2c_cmd_link_delete(cmd);
                return err;
            }

            esp_err_t ReadRegister(uint8_t address, uint8_t reg, uint8_t *data, size_t size)
            {
                i2c_cmd_handle_t cmd = i2c_cmd_link_create();
                i2c_master_start(cmd);
                i2c_master_write_byte(cmd, (address << 1) | I2C_MASTER_WRITE, true);
                i2c_master_write_byte(cmd, reg, true);
                i2c_master_start(cmd);
                i2c_master_write_byte(cmd, (address << 1) | I2C_MASTER_READ, true);
                i2c_master_read(cmd, data, size, I2C_MASTER_LAST_NACK);
                i2c_master_stop(cmd);
                esp_err_t err = i2c_master_cmd_begin(PORT, cmd, I2C_TIMEOUT);
                i2c_cmd_link_delete(cmd);
                return err;
            }

            bool Answers(uint8_t address)
            {
                return Write(address, nullptr, 0) == ESP_OK;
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

            /** Read the cells and the charge current into s_status; the caller holds s_mutex. */
            void MeasureLocked()
            {
                double ain0 = ReadAds(ADS_SINGLE_AIN0);
                double ain1 = ReadAds(ADS_SINGLE_AIN1);
                s_status.cells_V = ain0 >= 0 ? BatteryBase::CellsFromAin0(ain0) : -1;
                s_status.charge_A = ain1 >= -0.01 ? BatteryBase::ChargeCurrentFromAin1(ain1) : -1;
                s_status.charging = s_status.charge_A > BatteryBase::Policy().chargingAbove_A;
            }

            void InhibitLocked()
            {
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

            MeasureLocked();
            ESP_LOGI(TAG, "Cells %.3f V, charge %.1f mA%s, %u charges started.", s_status.cells_V,
                     s_status.charge_A * 1000, s_status.charging ? " (charging)" : "", static_cast<unsigned>(s_status.starts));
            return true;
        }

        void Act(double lipo_V, bool externalPower)
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            if (!s_status.present)
                return;
            BatteryBase::Action action = BatteryBase::Decide(lipo_V, s_status.cells_V, s_status.charge_A, externalPower);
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
                if (!s_status.charging)
                    ESP_LOGW(TAG, "No charge current after FORCE.");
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

        Status GetStatus()
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            return s_status;
        }

        void AddMeasurements()
        {
            Status status;
            {
                std::lock_guard<std::mutex> lock(s_mutex);
                if (!s_status.present)
                    return;
                // Fresh values each round (the CoreInk stays on while on USB or with rounds close together).
                MeasureLocked();
                status = s_status;
            }
            Measurements::Measurement::AddFormatter(CELLS_PROPERTY, "%.3f");
            Measurements::Measurement::AddFormatter(CHARGE_PROPERTY, "%.4f");
            Measurements::Measurement::AddFormatter(STARTS_PROPERTY, "%d");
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
            Measurements::Measurement starts(STARTS_PROPERTY, static_cast<int>(status.starts));
            secureUploadQueue.AddMeasurement(starts);
        }
    } // namespace BatteryBaseDriver
} // namespace M5CoreInkSpecific
