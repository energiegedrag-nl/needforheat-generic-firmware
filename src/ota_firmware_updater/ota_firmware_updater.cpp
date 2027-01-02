#include <ota_firmware_updater.hpp>

#include <atomic>
#include <vector>
#include <map>
#include <iterator>
#include <algorithm>
#include <util/text_parse.hpp>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <utility>

#include <util/http_util.hpp>
#include <util/semantic_version.hpp>
#include <util/error.hpp>
#include <util/delay.hpp>
#include <util/nvs.hpp>
#include <util/format.hpp>
#include <secure_upload.hpp>
#include <scheduler.hpp>
#ifdef M5STACK_COREINK
#include <device_menu.hpp>
#include <specific_m5coreink/battery_voltage.hpp>
#endif // M5STACK_COREINK
#include <measurements.hpp>

#include <esp_log.h>
#include <esp_http_client.h>
#include <esp_wifi.h>
#include <generic_esp_32.hpp>
#include <esp_ota_ops.h>
#include <esp_app_desc.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

#define UPDATE_CHECK_URL "https://api.github.com/repos/%s/%s/releases"
#define LATEST_RELEASE "/latest"               // pre-releases are not in it
#define LATEST_WITH_PRERELEASES "?per_page=1" // drafts are not in it
#define UPDATE_DOWNLOAD_URL "https://github.com/%s/%s/releases/download/%s/%s"

// Set the user-agent to the repository, so GitHub can reach out if necessary.
#define USER_AGENT_VALUE "https://github.com/energiegedrag-nl/needforheat-generic-firmware"

#define TASK_STACK_DEPTH 16384

#define MAX_INSTALL_TRIES 10
#ifdef CONFIG_NFH_OTA_CHECK_EVERY_ROUND // for a test
#define CHECK_INTERVAL_S 0
#define CHECK_INTERVAL_BATTERY_S 0
#else
#define CHECK_INTERVAL_S (6 * 60 * 60) // GitHub allows 60 requests per hour per home
#define CHECK_INTERVAL_BATTERY_S (23 * 60 * 60) // once a day, at an upload moment (every 3 hours)
#endif
#define OTA_RECEIVE_TIMEOUT_MS 10000 // 10 seconds
#define MIN_BATTERY_V 3.75           // resting; well above the switch-off at 3.60 to 3.65 V

namespace OTAFirmwareUpdater
{
    namespace
    {
        const char *TAG = "OTA Firmware Updater";

        SemaphoreHandle_t s_checked = xSemaphoreCreateBinary();
        std::string updateCheckURL("");
        std::string updateDownloadURL("");

        auto secureUploadQueue = SecureUpload::Queue::GetInstance();

        std::atomic<bool> s_requested{false}; // RequestCheck(): "Nu meten" in the device menu
        bool s_tell = false;                  // this check was asked for: say on the screen what came of it
        bool s_mayInstall = true;             // false: battery too low for a download

        /**
         * Tell whoever chose "Nu meten" what came of the check; nothing for the checks the device does by itself, and
         * nothing over a menu that is open again. `stay`: leave it on the screen (the download runs meanwhile).
         */
        void Tell(const std::vector<std::string> &paragraphs, bool stay = false)
        {
#ifdef M5STACK_COREINK
            if (!s_tell || DeviceMenu::IsOpen())
                return;
            GenericESP32Firmware::DisplayMessage("Firmware", paragraphs, "");
            if (stay)
                return;
            vTaskDelay(Delay::Seconds(5));
            if (!DeviceMenu::IsOpen())
                GenericESP32Firmware::RefreshStatus();
#endif // M5STACK_COREINK
        }

        /** Found a newer version (true, its name), none (false, the latest name), or the check failed (false, ""). */
        update_available_t FindUpdates()
        {
            ESP_LOGI(TAG, "Checking for available updates.");

            // A device on a pre-release follows the pre-releases, a device on a release only the releases. A build
            // without a version tag (a test build) stays what it is.
            SemanticVersion currentVersion(esp_app_get_description()->version);
            if (updateCheckURL.empty() || !currentVersion.IsValid())
            {
                ESP_LOGI(TAG, "No updates for this build.");
                Tell({"Dit is een testversie. Die werkt zichzelf niet bij."});
                s_tell = false; // told
                return std::make_pair(false, "");
            }
            const std::string url = updateCheckURL + (currentVersion.IsPreRelease() ? LATEST_WITH_PRERELEASES : LATEST_RELEASE);

            esp_http_client_config_t config{};
            config.url = url.c_str();
            UseTrustedRoots(&config, github_root_pem_start);
            config.transport_type = HTTP_TRANSPORT_OVER_SSL;
            config.is_async = false;

            HTTPUtil::headers_t headers;
            headers["user-agent"] = USER_AGENT_VALUE;
            headers["accept"] = "*/*";

            HTTPUtil::buffer_t response;

            auto statusCode = HTTPUtil::HTTPRequest(config, headers, response);
            if (statusCode != 200)
            {
                ESP_LOGE(TAG, "Status code of request was not 200 but %d", statusCode);

                if (statusCode == 404)
                {
                    ESP_LOGE(TAG, "Status code was 404. This can mean there were no releases found, or there was another error.");
                }

                return std::make_pair(false, "");
            }

            ESP_LOGD(TAG, "Response when checking for new releases:\n%s", response.data());

            std::string responseString(response.begin(), response.end());

            std::string tagName;
            if (!TextParse::FindJsonString(responseString, "tag_name", tagName))
            {
                ESP_LOGE(TAG, "No version number found in response.");
                return std::make_pair(false, "");
            }

            ESP_LOGI(TAG, "Latest release on GitHub: %s", tagName.c_str());

            SemanticVersion foundVersion(tagName);

            if (foundVersion > currentVersion)
            {
                return std::make_pair(true, foundVersion.String());
            }

            return std::make_pair(false, foundVersion.String());
        }

        void InstallUpdate(const std::string &downloadURL)
        {
            esp_err_t err = ESP_OK;

            esp_http_client_config_t config{};
            config.url = downloadURL.c_str();
            UseTrustedRoots(&config, github_root_pem_start);
            config.timeout_ms = OTA_RECEIVE_TIMEOUT_MS;
            config.transport_type = HTTP_TRANSPORT_OVER_SSL;
            config.buffer_size = 4096;
            config.buffer_size_tx = 4096; // GitHub redirects to a signed URL of about 1 KB
            config.is_async = false;

            esp_https_ota_config_t otaConfig{};
            otaConfig.http_config = &config;
            err = esp_https_ota(&otaConfig);
            if (Error::CheckAppendName(err, TAG, "An error occured while performing HTTP OTA-update"))
            {
                Tell({"Het bijwerken is niet gelukt.", "De module werkt verder met de versie die hij had."});
                return;
            }

            ESP_LOGI(TAG, "OTA firmware update was successful. New firmware will be booted after reboot.");

            Scheduler::RequestRestart();
        }
    } // namespace

    void SetLocation(const char *org, const char *repo, const char *fileName)
    {
        updateCheckURL = Format::String(UPDATE_CHECK_URL, org, repo, fileName);
        updateDownloadURL = Format::String(UPDATE_DOWNLOAD_URL, org, repo, "%s", fileName);
        ESP_LOGD(TAG, "Set update check URL to: %s\nSet update download URL to: %s", updateCheckURL.c_str(), updateDownloadURL.c_str());
    }

    void Start()
    {
        BaseType_t status = xTaskCreatePinnedToCore(OTAFirmwareUpdaterTask, "ota_firmware_updater_task", TASK_STACK_DEPTH, nullptr, 1, nullptr, APP_CPU_NUM);
        if (status != pdPASS)
        {
            ESP_LOGE(TAG, "The OTA Firmware Updater Task failed to start with error code: %d", status);
            xSemaphoreGive(s_checked);
        }
    }

    void OTAFirmwareUpdaterTask(void *pvParams)
    {
        // Initialize Measurement formatters.
        Measurements::Measurement::AddFormatter("booted_fw", "%s");
        Measurements::Measurement::AddFormatter("new_fw", "%s");

        Check();
        xSemaphoreGive(s_checked);
        vTaskDelete(nullptr);
    }

    namespace
    {
        /**
         * Enough charge for a download on battery? About 2 MB with Wi-Fi on for a minute or so: roughly 2 mAh (estimate),
         * as much as an hour of measuring. Stopped halfway it does no harm, the running version stays.
         */
        bool BatteryAllowsUpdate()
        {
#ifdef M5STACK_COREINK
            BatteryMonitor::Reading reading;
            return M5CoreInkSpecific::GetBatteryReading(reading) && reading.voltage >= MIN_BATTERY_V;
#else
            return false;
#endif // M5STACK_COREINK
        }
    } // namespace

    void RequestCheck()
    {
        s_requested = true;
    }

    void CheckIfDue()
    {
        // On battery Wi-Fi is only on in upload rounds, so this never switches it on for an update.
        wifi_ap_record_t router = {};
        const bool onBattery = !GenericESP32Firmware::HasExternalPower();
        // Asked for ("Nu meten"): whatever the time of the last check, and with a low battery only look, not install.
        const bool requested = s_requested.exchange(false);
        s_mayInstall = !onBattery || BatteryAllowsUpdate();
        if (updateCheckURL.empty() || (!s_mayInstall && !requested) || esp_wifi_sta_get_ap_info(&router) != ESP_OK)
            return;
        const int64_t now = time(nullptr);
        std::string stored;
        NVS::Get("nfh_storage", "ota_checked", stored);
        const int64_t last = std::strtoll(stored.c_str(), nullptr, 10);
        if (!requested && now >= last && now - last < (onBattery ? CHECK_INTERVAL_BATTERY_S : CHECK_INTERVAL_S))
            return;
        // Before the check: a firmware that fails and rolls back must not try again at every start.
        if (NVS::Set("nfh_storage", "ota_checked", std::to_string(now)) != ESP_OK)
            return;
        s_tell = requested;
        Start(); // TLS needs a larger stack than the upload task has
        xSemaphoreTake(s_checked, portMAX_DELAY); // the round has a time limit (Scheduler)
    }

    void Check()
    {
        bool updateFound;
        std::string version;
        std::tie(updateFound, version) = FindUpdates();

        if (!updateFound)
        {
            ESP_LOGD(TAG, "No new update was found.");
            if (version.empty())
                Tell({"Zoeken naar nieuwe firmware is niet gelukt.", "Probeer het later nog eens met Nu meten."});
            else
                Tell({"De module heeft de nieuwste versie:", esp_app_get_description()->version});
            return;
        }

        if (!s_mayInstall)
        {
            Tell({"Er is een nieuwe versie: " + version, "De batterij is te leeg om bij te werken. Sluit USB aan en kies nog eens Nu meten."});
            return;
        }

        std::string storedNewFirmware;
        auto err = NVS::GetOrInit("nfh_storage", "new_fw", storedNewFirmware);
        if (err == ESP_OK)
        {
            SemanticVersion storedNew(storedNewFirmware);
            SemanticVersion foundNew(version);

            if (storedNew == foundNew)
            {
                // This version was found before.
                int installCount = 12;
                NVS::GetOrInit("nfh_storage", "install_count", installCount);
                if (installCount >= MAX_INSTALL_TRIES && !s_tell) // somebody who asks for it gets another try
                {
                    ESP_LOGE(TAG, "Installation of firmware update %s was already tried %d times. Skipping install.", version.c_str(), installCount);
                    return;
                }
                ESP_LOGD(TAG, "Installation of version %s was already tried %d times.", version.c_str(), installCount);
            }
            else
            {
                // Reset install_count.
                err = NVS::Set("nfh_storage", "install_count", 0);
                Error::CheckAppendName(err, TAG, "An error occured when resetting install_count");
            }
        }
        else
        {
            ESP_LOGD(TAG, "Key \"new_fw\" was not set in NVS yet.");
        }

        err = NVS::Set("nfh_storage", "new_fw", version);
        Error::CheckAppendName(err, TAG, "An error occured when writing new_fm in NVS");

        err = NVS::Increment<int32_t>("nfh_storage", "install_count");
        Error::CheckAppendName(err, TAG, "An error occured when incrementing install_count in NVS");

        ESP_LOGI(TAG, "Newer firmware version was found: %s", version.c_str());

        LogFirmwareToBackend("new_fw", version);

        Tell({"Nieuwe versie: " + version, "De module haalt hem op en start daarna vanzelf opnieuw. Dat duurt enkele minuten. Zet hem niet uit."}, true);

        // Insert version number into the URL.
        auto downloadURL = Format::String(updateDownloadURL, version.c_str());

        InstallUpdate(downloadURL);
    }

    void CheckUpdateFinishedSuccessfully()
    {
        esp_err_t err;

        auto partition = esp_ota_get_running_partition();
        esp_ota_img_states_t state;

        err = esp_ota_get_state_partition(partition, &state);
        if (Error::CheckAppendName(err, TAG, "An error occured when checking the state of the running parition"))
            return;

        if (state == ESP_OTA_IMG_VALID)
        {
            ESP_LOGD(TAG, "OTA partition is valid. This partition is not pending verification after an OTA firmware update.");

            std::string storedNewFirmware;
            err = NVS::GetOrInit("nfh_storage", "new_fw", storedNewFirmware);
            if (Error::CheckAppendName(err, TAG, "An error occured when reading new_fw from NVS"))
                return;

            SemanticVersion storedNew(storedNewFirmware);
            std::string currentVersionString = esp_app_get_description()->version;
            SemanticVersion currentVersion(currentVersionString);

            if (storedNew > currentVersion) // Installation of newer version was attempted, but failed.
            {
                // Once per version: this runs at every start. new_fw stays, so the count of the tries does too.
                std::string failed;
                NVS::Get("nfh_storage", "ota_failed", failed);
                if (failed != storedNewFirmware)
                {
                    ESP_LOGW(TAG, "It looks like a previously attempted update installation failed.");
                    LogFirmwareToBackend("booted_fw", currentVersionString);
                    NVS::Set("nfh_storage", "ota_failed", storedNewFirmware);
                }
            }

            return;
        }
        else if (state == ESP_OTA_IMG_UNDEFINED)
        {
            ESP_LOGW(TAG, "Rollback is not enabled. Skipping check.");
            return;
        }

        ESP_LOGD(TAG, "OTA partition is pending verification.");

        auto appDescription = esp_app_get_description();
        LogFirmwareToBackend("booted_fw", appDescription->version);

        // Not confirmed here: until 26-12-2026 this start-up check marked the new version valid at once, so a version
        // that crashed later in its first round was kept. ConfirmUpdate() does it at the end of the first round.
    }

    void ConfirmUpdate()
    {
        static bool s_confirmed = false; // once per start
        if (s_confirmed)
            return;
        s_confirmed = true;

        esp_ota_img_states_t state;
        if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK || state != ESP_OTA_IMG_PENDING_VERIFY)
            return;

        auto err = esp_ota_mark_app_valid_cancel_rollback();
        if (Error::CheckAppendName(err, TAG, "An error occured when cancelling rollback"))
            esp_ota_mark_app_invalid_rollback_and_reboot();
        ESP_LOGI(TAG, "The new version finished a round: it stays.");
    }

    void LogFirmwareToBackend(const std::string propertyName, const std::string &version)
    {
        // Initialize Measurement formatter.
        Measurements::Measurement::AddFormatter(propertyName, "%s");

        Measurements::Measurement measurement(propertyName, version.c_str(), time(nullptr));
        secureUploadQueue.AddMeasurement(measurement);

        // Remember what the server was told, so a version change without provisioning or OTA (a USB flash) is reported
        // at the next start (GenericESP32Firmware::Initialize).
        if (propertyName == "booted_fw")
            NVS::Set("nfh_storage", "reported_fw", version);
    }
} // namespace OTAFirmwareUpdater
