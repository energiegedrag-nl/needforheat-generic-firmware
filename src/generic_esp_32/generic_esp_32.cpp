#include <generic_esp_32.hpp>

#include <esp_log.h>
#include <esp_system.h>
#include <esp_ota_ops.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <lwip/netif.h>
#include <lwip/pbuf.h>
#include <esp_event.h>
#include <esp_wifi.h>
#include <network_provisioning/manager.h>
#include <esp_sntp.h>
#include <esp_app_desc.h>
#include <esp_rom_crc.h>
#include <esp_sleep.h>

#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <freertos/semphr.h>

#include <cJSON.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include <esp_timer.h>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include <cerrno>
#include <fcntl.h>
#include <sys/time.h>
#include <vector>

#include <util/error.hpp>
#include <util/nvs.hpp>
#include <util/format.hpp>
#include <util/delay.hpp>
#include <util/dont_fragment.hpp>
#include <util/buttons.hpp>
#include <util/buzzer.hpp>
#include <util/screen.hpp>
#include <util/provisioning_code.hpp>
#include <util/upload_policy.hpp>
#include <util/local_time.hpp>
#include <util/round_trace.hpp>
#include <specific_m5coreink/powerpin.h>
#include <specific_m5coreink/rtc.h>
#include <specific_m5coreink/battery_voltage.hpp>
#include <specific_m5coreink/battery_base.hpp>
#include <scheduler.hpp>
#include <generic_tasks.hpp>
#include <measurements.hpp>
#include <secure_upload.hpp>
#include <persistent_store.hpp>
#include <ota_firmware_updater.hpp>

#ifdef CONFIG_NFH_PROV_TRANSPORT_BLE
#include <network_provisioning/scheme_ble.h>
#endif // CONFIG_EXAMPLE_PROV_TRANSPORT_BLE

#ifdef CONFIG_NFH_PRESENCE_DETECTION
#include <control_panel.hpp>
#include <phone_sync.hpp>
#include <presence_detection.hpp> // LastOccupancy: the person tile
#endif // CONFIG_NFH_PRESENCE_DETECTION
#if defined(CONFIG_NFH_PRESENCE_DETECTION) || defined(M5STACK_COREINK)
#include <device_menu.hpp> // the CoreInk dial menu, also without presence detection (P1 firmware)
#endif

#ifdef ESP32DEV
#include "platform_esp32_dev.hpp"
#endif // ESP32DEV
#if M5STACK_COREINK
#include "platform_m5stack_coreink.hpp"
#include "../scheduler/platform_m5stack_coreink.hpp"
#include <specific_m5coreink/power_off_timeout.hpp>
#endif // M5STACK_COREINK

#define WIFI_CONNECTED_EVENT BIT0
#define WIFI_DISCONNECTED_EVENT BIT1

// Server selection. The app chooses the server during provisioning (custom endpoint "nfh-config"), so one build
// serves the test and the production server. The device accepts only the built-in server and the alternatives below.
// The built-in server is the default for an app that sends no choice: production, unless a build for another
// deployment sets its own (and then its own alternatives), e.g. in platformio.ini:
//   build_flags = '-D CONFIG_NFH_SERVER_HOSTNAME="api.example.org"'
//                 '-D CONFIG_NFH_ALT_SERVER_HOSTNAMES="api.tst.example.org"'
// (Before 4-12-2026 a build had to set CONFIG_TWOMES_TEST_SERVER or CONFIG_TWOMES_PRODUCTION_SERVER; both are gone.)
#if defined(CONFIG_NFH_SERVER_HOSTNAME)
constexpr const char *NFH_SERVER_HOSTNAME = CONFIG_NFH_SERVER_HOSTNAME;
#else
constexpr const char *NFH_SERVER_HOSTNAME = "api.energiegedrag.nl";
#endif

// Other servers the app may choose during provisioning. Comma-separated host names. Default: the test server next
// to the default production server; none next to a server of your own.
#if defined(CONFIG_NFH_ALT_SERVER_HOSTNAMES)
constexpr const char *NFH_ALT_SERVER_HOSTNAMES = CONFIG_NFH_ALT_SERVER_HOSTNAMES;
#elif defined(CONFIG_NFH_SERVER_HOSTNAME)
constexpr const char *NFH_ALT_SERVER_HOSTNAMES = "";
#else
constexpr const char *NFH_ALT_SERVER_HOSTNAMES = "api.tst.energiegedrag.nl";
#endif
constexpr const char *PROV_CONFIG_ENDPOINT = "nfh-config";

constexpr int WIFI_MAX_CONNECT_TRIES = 10;
constexpr int WIFI_MAX_WAIT_MS = 30 * 1000; // 30 seconds.

constexpr int NTP_MAX_SYNC_TRIES = 10;
constexpr int NTP_MAX_WAIT_MS = 2 * 1000; // 2 seconds.

constexpr const char *TAG = "NFH generic firmware";
constexpr const char *NVS_NAMESPACE = "nfh_storage";
#ifdef M5STACK_COREINK
// Safety alarm at the start (see Initialize): the next multiple of the shortest round interval, when the clock is set.
constexpr time_t SAFETY_ALARM_INTERVAL_S = 10 * 60;
constexpr time_t SAFETY_ALARM_PLAUSIBLE_AFTER_S = 1704067200; // 2024-01-01
// A provisioned start must reach its first round within this time (Wi-Fi, activation); Mark(TasksStarted) re-arms.
constexpr uint32_t START_WATCHDOG_S = 11 * 60;
#endif // M5STACK_COREINK
constexpr const char *DEVICE_SERVICE_NAME_PREFIX = "NFH-";
constexpr const char *QR_CODE_PAYLOAD_TEMPLATE = "{\n\"ver\":\"v1\",\n\"name\":\"%s\",\n\"pop\":\"%s\",\n\"transport\":\"ble\"\n}";
constexpr const char *POST_DEVICE_PAYLOAD_TEMPLATE = "{\n\"name\":\"%s\",\n\"device_type\":\"%s\",\n\"activation_token\":\"%s\"\n}";
constexpr const char *ACTIVATION_POST_REQUEST_TEMPLATE = "{\"name\":\"%s\"}";
// Link on the screen of a device that is not paired and switched off: this, plus the device type hash as in the
// Bluetooth name (e.g. "4F45"). In capitals, so the QR code uses alphanumeric mode: at most 47 characters fit in
// 25x25 modules, as large on the screen as the pairing code. Another deployment sets its own.
#ifndef CONFIG_NFH_DEVICE_INFO_URL
#define CONFIG_NFH_DEVICE_INFO_URL "HTTPS://ENERGIEGEDRAG.NL/NFH/"
#endif
static_assert(sizeof(CONFIG_NFH_DEVICE_INFO_URL) - 1 + 4 <= 47, "CONFIG_NFH_DEVICE_INFO_URL: at most 43 characters");
constexpr const char *POST_PROVISIONING_INFO_TEXT = "  Info? Scan!  ";
constexpr int LONG_BUTTON_PRESS_DURATION = 10 * 2; // Number of half seconds to wait: (10 s * 2 halfseconds)

constexpr int PRE_PROVISIONING_POWER_OFF_TIMEOUT_S = 15 * 60; // 15 minutes.

// Screen and QR definitions
constexpr int SCREEN_WIDTH = 200;
constexpr int SCREEN_HEIGHT = 200;
constexpr int QR_PADDING = 10;

namespace GenericESP32Firmware
{
    namespace
    {
        static std::string s_deviceTypeName;
        static std::string s_shortName; // for people, e.g. "Woonkamer"; empty: none set
        constexpr const char *NVS_KEY_ROOM = "room";
        constexpr const char *NVS_KEY_WIFI_RESET = "wifi_reset"; // a Wi-Fi reset has started and is not finished yet

#ifdef M5STACK_COREINK
        // Pre-provisioning action (SetPreProvisioningAction).
        struct PreProvisioningAction
        {
            std::string title;
            std::string question;
            void (*run)() = nullptr;
        };
        static PreProvisioningAction s_preAction;
        static volatile bool s_provisioningScreen = false; // the provisioning QR is shown and the device is not provisioned
        static volatile bool s_preActionRunning = false;
        static volatile TickType_t s_preConfirmUntil = 0; // confirmation possible until this tick; 0: not asked
        static volatile bool s_preAskShown = false;      // the countdown task of the question is running
        static volatile bool s_dialHintShown = false;    // "Nog niet gekoppeld" is on the screen (dial before pairing)
        constexpr int DIAL_HINT_S = 15;
        static std::string s_provisioningQrPayload;
        constexpr int PRE_ACTION_CONFIRM_S = 30;
#endif // M5STACK_COREINK

        static EventGroupHandle_t s_wifiEventGroup;
        static bool s_wifiInitialized = false;
        static int s_wifiConnectRetries = 0;

        // Wi-Fi after provisioning (21-11). Without this a device that stays on gave up after 10 quick retries when
        // its network went away and never connected again; on battery every boot searched up to 5 minutes and then
        // restarted. Now: on mains power (USB) reconnect in the background with exponential backoff (30 s doubling to
        // 10 min); on battery a short search per boot and, after failures, a search in fewer rounds (1, 2, 4, then
        // every 6th round, about once an hour). Measurements are kept meanwhile; "Nu meten" tries at once.
        constexpr int RECONNECT_FIRST_S = 30;
        constexpr int RECONNECT_MAX_S = 10 * 60;
        constexpr int MAINS_CONNECT_BUDGET_MS = 60 * 1000;
        constexpr int BATTERY_CONNECT_BUDGET_MS = 20 * 1000;
        constexpr uint32_t BATTERY_MAX_SKIP_ROUNDS = 5;
        static std::atomic<bool> s_wifiStarted{false};      // StartWireless ran: provisioned, normal operation
        static std::atomic<bool> s_skipWifiThisRound{false}; // on battery: no search this round (backoff)
        static std::atomic<bool> s_deferUpload{false};       // no upload this round (TODO #batch)
        static std::atomic<bool> s_uploadTried{false};       // an upload was tried since this start
        static std::atomic<int> s_reconnectDelay_s{RECONNECT_FIRST_S};
        static std::atomic<time_t> s_wifiLostAt{0};
        static std::atomic<time_t> s_nextWifiAttemptAt{0};
        static esp_timer_handle_t s_reconnectTimer = nullptr;
        static std::atomic<bool> s_reconnectPending{false}; // a reconnect is scheduled on s_reconnectTimer

        /** On mains power (USB) the device stays on; on battery the CoreInk switches off between rounds. */
        bool OnMains()
        {
#ifdef M5STACK_COREINK
            BatteryMonitor::Reading battery;
            return !M5CoreInkSpecific::GetBatteryReading(battery) || battery.usb;
#else
            return true;
#endif
        }

        void ReconnectNow(void *)
        {
            if (!s_wifiStarted || s_skipWifiThisRound)
                return;
            s_reconnectPending = false;
            ESP_LOGI(TAG, "Wi-Fi: trying to connect again.");
            s_nextWifiAttemptAt = 0;
            s_wifiConnectRetries = 0;
            esp_wifi_connect();
        }

        /** After the quick retries failed: the next attempt after the backoff delay, which then doubles. */
        void ScheduleReconnect()
        {
            if (!s_wifiStarted || s_skipWifiThisRound)
                return;
            if (s_reconnectTimer == nullptr)
            {
                esp_timer_create_args_t args = {};
                args.callback = ReconnectNow;
                args.name = "wifi_reconnect";
                if (esp_timer_create(&args, &s_reconnectTimer) != ESP_OK)
                    return;
            }
            bool expected = false;
            if (!s_reconnectPending.compare_exchange_strong(expected, true))
                return; // already scheduled
            int delay_s = s_reconnectDelay_s;
            if (esp_timer_start_once(s_reconnectTimer, static_cast<uint64_t>(delay_s) * 1000000ULL) != ESP_OK)
            {
                s_reconnectPending = false;
                return;
            }
            s_nextWifiAttemptAt = time(nullptr) + delay_s;
            s_reconnectDelay_s = std::min(delay_s * 2, RECONNECT_MAX_S);
            ESP_LOGI(TAG, "Wi-Fi: next attempt in %d s.", delay_s);
        }

        /** Connected: the backoff starts again at the beginning. */
        void WifiConnected()
        {
            s_reconnectDelay_s = RECONNECT_FIRST_S;
            s_wifiLostAt = 0;
            s_nextWifiAttemptAt = 0;
            if (s_reconnectTimer != nullptr)
                esp_timer_stop(s_reconnectTimer);
            s_reconnectPending = false;
            uint32_t fails = 0;
            if (NVS::Get(NVS_NAMESPACE, "wifi_fail", fails) == ESP_OK && fails > 0)
            {
                NVS::Set(NVS_NAMESPACE, "wifi_fail", static_cast<uint32_t>(0));
                NVS::Set(NVS_NAMESPACE, "wifi_skip", static_cast<uint32_t>(0));
            }
        }

        static bool s_postProvisioningNeeded = false;

        static gpio_num_t s_wifiResetLED = LED_WIFI_RESET;

#ifdef M5STACK_COREINK
        // Not a global reference to Screen::Instance(): that would build the screen (LovyanGFX init, vTaskDelay) during
        // static initialisation, before the FreeRTOS scheduler runs, and crash at boot on ESP-IDF 6.

        void ShowSwitchedOffScreen(); // replaces the provisioning QR code, when that is on the screen
        static M5CoreInkSpecific::PowerOffTimeout s_powerOffTimeout(PRE_PROVISIONING_POWER_OFF_TIMEOUT_S,
                                                                    ShowSwitchedOffScreen);

        static std::string s_provisioningSsid;
        static bool s_appConnectedShown = false; // "1 van 3" shown after the app connected
#endif // M5STACK_COREINK

        // Forward declare.
        std::string GetBearer();
#ifdef M5STACK_COREINK
        void ShowProvisioningQR();
#endif


        /** HTTP status of the last activation attempt (0: none or no connection), for the screen. */
        static int s_lastActivationStatus = 0;

        /** Local time offset from the server (see SetDisplayOffset), loaded from NVS on first use. */
        static std::mutex s_displayOffsetMutex;
        static bool s_displayOffsetLoaded = false;
        static LocalTime::ServerOffset s_displayOffset;

        /** Call with s_displayOffsetMutex held. */
        const LocalTime::ServerOffset &DisplayOffsetLocked()
        {
            if (!s_displayOffsetLoaded)
            {
                std::string text;
                if (NVS::Get(NVS_NAMESPACE, "tz_offset", text) == ESP_OK)
                    LocalTime::Parse(text, s_displayOffset);
                s_displayOffsetLoaded = true;
            }
            return s_displayOffset;
        }

        /** Broken-down local time for the screen. */
        void LocalTimeForScreen(time_t utc, struct tm &local)
        {
            std::lock_guard<std::mutex> lock(s_displayOffsetMutex);
            LocalTime::Local(utc, DisplayOffsetLocked(), local);
        }


#ifdef M5STACK_COREINK
        /** "TEST" for a test server, empty for production; the server name otherwise. */
        std::string ServerBadge()
        {
            auto host = GetServerHostname();
            if (host.find(".tst.") != std::string::npos || host.rfind("tst.", 0) == 0 || host.find("test") != std::string::npos)
                return "TEST";
            return "";
        }

        std::string ServerStepLabel()
        {
            auto badge = ServerBadge();
            return "Server: " + (badge.empty() ? std::string("productie") : badge);
        }

        /** The "Koppelen" steps were shown during this start-up: they stay until the first measurement replaces them. */
        bool s_pairingShown = false;

        /**
         * Provisioning progress on the e-ink screen; stage -1: app connected (Bluetooth), 0: Wi-Fi being tried,
         * 1: Wi-Fi failed, 2: activating.
         */
        void ShowProvisioningProgress(int stage, const std::string &ssid)
        {
            s_pairingShown = true;
            using S = Screen::StepState;
            // Same four steps, in the same order and with the same words, as the app's "Koppelen" timeline
            // (Bluetooth, Server, Wifi, Eerste meting); each side words them from its own point of view.
            std::vector<Screen::Step> steps = {
                {S::Done, "Bluetooth: OK"},
                {stage < 0 ? S::Todo : S::Done, ServerStepLabel()},
                {stage < 0 ? S::Todo : stage == 0 ? S::Active : stage == 1 ? S::Failed : S::Done,
                 stage < 0 ? std::string("Wifi") : "Wifi: " + ssid},
                {stage == 2 ? S::Active : S::Todo, "Eerste meting"},
            };
            // Short texts: the screen fits about 20 characters per line in a readable size.
            const char *message = stage < 0    ? "Kies in de app je wifi-netwerk."
                                : stage == 0 ? "Verbinden met wifi (tot 30 s)..."
                                : stage == 1 ? "Klopt het wachtwoord? Is het 2,4 GHz? De module begint opnieuw."
                                             : "Aanmelden en eerste meting versturen...";
            // The counter follows the rows: the number of the step being worked on.
            Screen::Instance().DisplaySteps("Koppelen", stage == 2 ? "4 van 4" : stage < 0 ? "2 van 4" : "3 van 4", steps, message,
                                  stage == 1 ? "" : "Houd de app open");
        }
#endif // M5STACK_COREINK

#ifdef M5STACK_COREINK
        void PowerOff()
        {
            // Switched off on purpose: no alarm, it stays off until the power button.
            rtc_disable_alarm();

            // Buzz the buzzer 1000ms to signal power off.
            Buzzer::Buzz(1000);

            auto bearer = GetBearer();
            if (!bearer.empty())
            {
                // Device was provisioned and activated.
                Screen::Instance().DisplayInfoQR();
            }
            else if (s_provisioningScreen)
            {
                // Not provisioned: a link to the manual and the app replaces the pairing code.
                ShowSwitchedOffScreen();
            }

            // Let the refresh finish and power the panel down before the power is cut; then off, also on USB (asleep
            // until the power button).
            Screen::Instance().PrepareForPowerOff();
            M5StackCoreInk::SwitchOff();
        }

        // The power button and the button on top. Once the menu runs (after provisioning) they only open it, briefly
        // or held: switching off and a Wi-Fi reset are menu items with a confirmation (Uitzetten, Wifi opnieuw), so a
        // participant who holds a button does not lose the module by accident. Before that there is no menu and the
        // long presses keep their actions: switching off a freshly flashed module, a Wi-Fi reset when activating fails.
        void OpenMenuButton()
        {
            if (DeviceMenu::IsStarted())
                DeviceMenu::Open();
        }

        void OnOffHeld()
        {
            if (DeviceMenu::IsStarted())
            {
                ESP_LOGI(TAG, "Power button held: opening the menu (switch off with Uitzetten).");
                DeviceMenu::Open();
                return;
            }
            PowerOff();
        }

        void TopButtonHeld()
        {
            if (DeviceMenu::IsStarted())
            {
                ESP_LOGI(TAG, "Button on top held: opening the menu (Wi-Fi reset with Wifi opnieuw).");
                DeviceMenu::Open();
                return;
            }
            Buzzer::Buzz(200); // heard before the LED (inside the case) is seen; as "Wifi opnieuw" in the menu
            ResetWireless();
        }
#endif // M5STACK_COREINK

        netif_output_fn s_wifiOutput = nullptr;

        err_t OutputDontFragment(netif *interface, pbuf *packet, const ip4_addr_t *to)
        {
            DontFragment::SetFlag(static_cast<uint8_t *>(packet->payload), packet->len);
            return s_wifiOutput(interface, packet, to);
        }

        /** Sets "don't fragment" on what goes out over Wi-Fi (util/dont_fragment.hpp). lwIP has no setting for it. */
        void SetDontFragment(esp_netif_t *wifi)
        {
            // At each new address: a reconnection sets up the interface again.
            auto interface = static_cast<netif *>(esp_netif_get_netif_impl(wifi));
            if (interface == nullptr || interface->output == OutputDontFragment)
                return;
            s_wifiOutput = interface->output;
            interface->output = OutputDontFragment;
        }

        /**
         * Event handler for WiFi and provisioning events.
         */
        void WifiEventHandler(void *arg, esp_event_base_t eventBase, int32_t eventID, void *eventData)
        {
            if (eventBase == WIFI_EVENT)
            {
                switch (eventID)
                {
                case WIFI_EVENT_STA_START:
                    esp_wifi_start();
                    esp_wifi_connect();
                    break;
                case WIFI_EVENT_STA_DISCONNECTED:
                    if (s_wifiConnectRetries < WIFI_MAX_CONNECT_TRIES)
                    {
                        ESP_LOGI(TAG, "Connect to AP retry.");
                        esp_wifi_connect();
                        s_wifiConnectRetries++;
                    }
                    else
                    {
                        ESP_LOGD(TAG, "Disconnected.");
                        xEventGroupSetBits(s_wifiEventGroup, WIFI_DISCONNECTED_EVENT);
                        if (s_wifiStarted)
                        {
                            time_t expected = 0;
                            s_wifiLostAt.compare_exchange_strong(expected, time(nullptr));
                            ScheduleReconnect();
                        }
                    }
                    break;
#ifdef M5STACK_COREINK
                case WIFI_EVENT_SCAN_DONE:
                    // On the provisioning screen a Wi-Fi scan means the app has connected over Bluetooth (it asks the
                    // device for networks first); ESP-IDF 4.2 has no event for the Bluetooth connection itself.
                    if (s_provisioningScreen && !s_preActionRunning && !s_appConnectedShown)
                    {
                        s_appConnectedShown = true;
                        // A short beep, as when a phone pairs for presence detection: the app is connected.
                        Buzzer::Buzz(200);
                        ShowProvisioningProgress(-1, "");
                    }
                    break;
#endif // M5STACK_COREINK
                default:
                    break;
                }
            }
            else if (eventBase == IP_EVENT)
            {
                switch (eventID)
                {
                case IP_EVENT_STA_GOT_IP:
                    ESP_LOGD(TAG, "Connected with IP Address:" IPSTR,
                             IP2STR(&((ip_event_got_ip_t *)eventData)->ip_info.ip));
                    SetDontFragment(((ip_event_got_ip_t *)eventData)->esp_netif); // before the first request
                    xEventGroupSetBits(s_wifiEventGroup, WIFI_CONNECTED_EVENT);
                    s_wifiConnectRetries = 0;
                    if (s_wifiStarted)
                        WifiConnected();
                    break;
                default:
                    break;
                }
            }
            else if (eventBase == NETWORK_PROV_EVENT)
            {
                switch (eventID)
                {
                case NETWORK_PROV_START:
                    ESP_LOGD(TAG, "Provisioning started");
                    break;
                case NETWORK_PROV_WIFI_CRED_RECV:
                    ESP_LOGD(TAG, "Received Wi-Fi credentials");
#ifdef M5STACK_COREINK
                    s_provisioningSsid = eventData ? std::string(reinterpret_cast<const char *>(static_cast<wifi_sta_config_t *>(eventData)->ssid)) : "";
                    ShowProvisioningProgress(0, s_provisioningSsid);
#endif // M5STACK_COREINK
                    break;
                case NETWORK_PROV_WIFI_CRED_FAIL:
                    ESP_LOGE(TAG,
                             "Provisioning failed!\n\tReason : %s"
                             "\n\tRestarting in 5 seconds and try again...",
                             (*(network_prov_wifi_sta_fail_reason_t *)eventData == NETWORK_PROV_WIFI_STA_AUTH_ERROR) ? "Wi-Fi station authentication failed" : "Wi-Fi access-point not found");
#ifdef M5STACK_COREINK
                    ShowProvisioningProgress(1, s_provisioningSsid);
#endif // M5STACK_COREINK
                    vTaskDelay(Delay::Seconds(5));
                    ResetWireless();
                    break;
                case NETWORK_PROV_WIFI_CRED_SUCCESS:
                    ESP_LOGD(TAG, "Provisioning successful");
#ifdef M5STACK_COREINK
                    ShowProvisioningProgress(2, s_provisioningSsid);
#endif // M5STACK_COREINK
                    break;
                case NETWORK_PROV_END:
                    // De-initialize manager once provisioning is finished.
                    network_prov_mgr_deinit();
                    break;
                default:
                    break;
                }
            }
        }

        /**
         * Activation secret, also the proof of possession for provisioning ("dat"), as decimal text.
         *
         * Devices that already have a 32-bit "dat" in NVS keep it: the server and any running provisioning
         * know that value. New devices get a 64-bit secret ("pop64"), which the QR code v2 has room for.
         */
        std::string GetDat()
        {
            uint32_t legacy;
            auto err = NVS::Get(NVS_NAMESPACE, "dat", legacy);
            if (err == ESP_OK)
                return std::to_string(legacy);
            if (err != ESP_ERR_NVS_NOT_FOUND)
                Error::Check(err, TAG);

            std::string pop;
            err = NVS::Get(NVS_NAMESPACE, "pop64", pop);
            if (err == ESP_OK && !pop.empty())
                return pop;

            ESP_LOGD(TAG, "No activation secret in NVS yet. Creating a 64-bit one.");
            uint64_t value = (static_cast<uint64_t>(esp_random()) << 32) | esp_random();
            if (value == 0)
                value = 1;
            pop = std::to_string(value);
            err = NVS::Set(NVS_NAMESPACE, "pop64", pop);
            Error::Check(err, TAG);
            return pop;
        }

        /** Content of the provisioning QR code: v2 ("NFH:" + Base32) unless the build asks for the old JSON. */
        std::string GetProvisioningQrPayload()
        {
            auto pop = GetDat();
#ifdef CONFIG_NFH_QR_V1_JSON
            return Format::String(QR_CODE_PAYLOAD_TEMPLATE, GetDeviceServiceName().c_str(), pop.c_str());
#else
            uint16_t deviceTypeHash = ~esp_rom_crc16_be((uint16_t)~0x0000, (const uint8_t *)s_deviceTypeName.c_str(), s_deviceTypeName.length());
            uint8_t mac[6] = {};
            esp_wifi_get_mac(WIFI_IF_STA, mac);
            return ProvisioningCode::Make(deviceTypeHash, &mac[3], std::strtoull(pop.c_str(), nullptr, 10));
#endif
        }

        /**
         * Get bearer from NVS.
         *
         * @returns bearer.
         */
        /** Host names this device may upload to: the built-in one first, then the alternatives. */
        std::vector<std::string> AllowedServerHostnames()
        {
            std::vector<std::string> hosts{NFH_SERVER_HOSTNAME};
            std::string alt = NFH_ALT_SERVER_HOSTNAMES;
            size_t start = 0;
            while (start < alt.size())
            {
                size_t comma = alt.find(',', start);
                std::string host = alt.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                if (!host.empty())
                    hosts.push_back(host);
                if (comma == std::string::npos)
                    break;
                start = comma + 1;
            }
            return hosts;
        }

        bool IsAllowedServer(const std::string &host)
        {
            for (const auto &h : AllowedServerHostnames())
                if (h == host)
                    return true;
            return false;
        }

        /**
         * Handler of the provisioning endpoint "nfh-config". The app sends {"server":"<host>"} before it sends the
         * Wi-Fi credentials; the session is already protected by the proof of possession from the QR code.
         * Only host names compiled into the firmware are accepted, so a device cannot be pointed anywhere else.
         * Answers {"ok":true,"server":"<host>"} or {"ok":false,"error":"...","allowed":[...]}.
         */
        esp_err_t ProvConfigHandler(uint32_t sessionId, const uint8_t *inbuf, ssize_t inlen, uint8_t **outbuf,
                                    ssize_t *outlen, void *privData)
        {
            std::string request(reinterpret_cast<const char *>(inbuf), inbuf ? inlen : 0);
            auto json = cJSON_Parse(request.c_str());
            const char *server = json ? cJSON_GetStringValue(cJSON_GetObjectItem(json, "server")) : nullptr;
            auto reply = cJSON_CreateObject();
            if (server != nullptr && IsAllowedServer(server))
            {
                NVS::Set(NVS_NAMESPACE, "server_host", std::string(server));
                cJSON_AddBoolToObject(reply, "ok", true);
                cJSON_AddStringToObject(reply, "server", server);
                ESP_LOGI(TAG, "Server set during provisioning: %s", server);
            }
            else
            {
                cJSON_AddBoolToObject(reply, "ok", false);
                cJSON_AddStringToObject(reply, "error", server ? "server not allowed" : "expected {\"server\":\"<host>\"}");
                auto allowed = cJSON_AddArrayToObject(reply, "allowed");
                for (const auto &h : AllowedServerHostnames())
                    cJSON_AddItemToArray(allowed, cJSON_CreateString(h.c_str()));
                ESP_LOGW(TAG, "Provisioning asked for a server that is not allowed: %s", server ? server : "(none)");
            }
            if (json)
                cJSON_Delete(json);
            char *text = cJSON_PrintUnformatted(reply);
            cJSON_Delete(reply);
            if (text == nullptr)
                return ESP_ERR_NO_MEM;
            *outlen = strlen(text);
            *outbuf = reinterpret_cast<uint8_t *>(strdup(text)); // freed by protocomm
            cJSON_free(text);
            return *outbuf ? ESP_OK : ESP_ERR_NO_MEM;
        }

        std::string GetBearer()
        {
            std::string bearer;
            auto err = NVS::Get(NVS_NAMESPACE, "bearer", bearer);
            if (err == ESP_ERR_NVS_NOT_FOUND)
            {
                // The key does not exist.
                ESP_LOGD(TAG, "The bearer has not been initialized in NVS yet.");
                return bearer;
            }

            if (err != ESP_OK)
            {
                // Something went wrong besides the key not existing.
                Error::Check(err, TAG);
                return bearer;
            }

            return bearer;
        }

        /**
         * Set bearer in NVS.
         *
         * @param bearer Bearer to store in NVS.
         */
        void SetBearer(const std::string &bearer)
        {
            auto err = NVS::Set(NVS_NAMESPACE, "bearer", bearer);
            Error::CheckAppendName(err, TAG, "An error occured when setting bearer");
        }

        /**
         * Get Info URL from NVS.
         *
         * @returns Info URL.
         */
        std::string GetInfoURL()
        {
            std::string infoURL;
            auto err = NVS::Get(NVS_NAMESPACE, "info_url", infoURL);
            if (err == ESP_ERR_NVS_NOT_FOUND)
            {
                // The key does not exist.
                ESP_LOGD(TAG, "The info URL has not been initialized in NVS yet.");
                return infoURL;
            }

            if (err != ESP_OK)
            {
                // Something went wrong besides the key not existing.
                Error::Check(err, TAG);
                return infoURL;
            }

            return infoURL;
        }

        /**
         * Set info URL in NVS.
         *
         * @param infoURL Info URL to store in NVS.
         */
        void SetInfoURL(const std::string &infoURL)
        {
            auto err = NVS::Set(NVS_NAMESPACE, "info_url", infoURL);
            Error::CheckAppendName(err, TAG, "An error occured when setting info URL");
        }

        /** The room the device is in, for the overview ("Slaapkamer 2"); chosen in the app, empty: none. */
        std::string GetRoomName()
        {
            std::string room;
            NVS::Get(NVS_NAMESPACE, NVS_KEY_ROOM, room);
            return room;
        }

        /**
         * Initialize wireless (WiFi).
         * This function does not turn the wireless radio on.
         *
         * @returns ESP error.
         */
        esp_err_t InitializeWireless()
        {
            ESP_LOGD(TAG, "Initializing wireless.");

            s_wifiEventGroup = xEventGroupCreate();

            auto err = esp_netif_init();
            if (Error::CheckAppendName(err, TAG, "An error occured when initializing netif"))
                return err;

            err = esp_event_loop_create_default();
            if (Error::CheckAppendName(err, TAG, "An error occured when creating event loop"))
                return err;

            err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &WifiEventHandler, nullptr);
            if (Error::CheckAppendName(err, TAG, "An error occured when registering WIFI_EVENT handler"))
                return err;
            err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &WifiEventHandler, nullptr);
            if (Error::CheckAppendName(err, TAG, "An error occured when registering IP_EVENT handler"))
                return err;
            err = esp_event_handler_register(NETWORK_PROV_EVENT, ESP_EVENT_ANY_ID, &WifiEventHandler, nullptr);
            if (Error::CheckAppendName(err, TAG, "An error occured when registering NETWORK_PROV_EVENT handler"))
                return err;

            // This function does not return an error.
            esp_netif_create_default_wifi_sta();

#ifdef CONFIG_NFH_PROV_TRANSPORT_SOFTAP
            esp_netif_create_default_wifi_ap();
#endif // CONFIG_NFH_PROV_TRANSPORT_SOFTAP

            wifi_init_config_t wifiInitConfig = WIFI_INIT_CONFIG_DEFAULT();
            err = esp_wifi_init(&wifiInitConfig);
            if (Error::CheckAppendName(err, TAG, "An error occured when initializing wifi"))
                return err;

            err = esp_wifi_set_mode(WIFI_MODE_STA);
            if (Error::CheckAppendName(err, TAG, "An error occured when setting wifi mode"))
                return err;

            return ESP_OK;
        }

        /**
         * Initialize GPIO based on defined platform.
         * Supported platforms:
         *   - ESP32DEV
         *   - M5STACK_COREINK
         *
         * @returns ESP error.
         */
        esp_err_t InitializeGPIO()
        {
#ifndef CONFIG_NFH_CUSTOM_GPIO
            ESP_LOGD(TAG, "Initializing GPIO.");

#ifdef ESP32DEV
            auto err = ESP32Dev::InitializeGPIO();
#endif // ESP32DEV

#ifdef M5STACK_COREINK
            auto err = M5StackCoreInk::InitializeGPIO();

            err = Buttons::ButtonPressHandler::AddButton(BUTTON_ON_OFF, "On-off button", 0, OpenMenuButton, OnOffHeld);
            if (Error::CheckAppendName(err, TAG, "An error occured when adding BUTTON_ON_OFF to handler"))
                return err;
#endif // M5STACK_COREINK
            if (Error::CheckAppendName(err, TAG, "An error occured when initializing GPIO"))
                return err;

#ifdef M5STACK_COREINK
            err = Buttons::ButtonPressHandler::AddButton(BUTTON_WIFI_RESET, "Button on top", 0, OpenMenuButton, TopButtonHeld);
#else
            err = Buttons::ButtonPressHandler::AddButton(BUTTON_WIFI_RESET, "Wi-Fi reset", 0, nullptr, ResetWireless);
#endif // M5STACK_COREINK
            if (Error::CheckAppendName(err, TAG, "An error occured when adding BUTTON_WIFI_RESET to handler"))
                return err;
#endif // CONFIG_NFH_CUSTOM_GPIO

            return ESP_OK;
        }

        /**
         * Before the credentials from the app are stored: allow both ways to derive the WPA3 key (hunting and pecking,
         * and hash-to-element, which some WPA3-only routers demand). Called directly by the provisioning manager, so
         * `data` is the configuration itself; the same event on the event loop only has a copy.
         */
        void ProvisioningCallback(void *, network_prov_cb_event_t event, void *data)
        {
            if (event == NETWORK_PROV_SET_WIFI_STA_CONFIG && data != nullptr)
                static_cast<wifi_config_t *>(data)->sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
        }

        /**
         * Initialize provisioning based on defined configuration.
         *
         * @returns ESP error.
         */
        esp_err_t InitializeProvisioning()
        {
            ESP_LOGD(TAG, "Initializing provisioning.");

            network_prov_mgr_config_t wifiProvConfig = {}; // zero: network_provisioning added fields (e.g. Wi-Fi connection attempts: 0 = default)
#ifdef CONFIG_NFH_PROV_TRANSPORT_BLE
            wifiProvConfig.scheme = network_prov_scheme_ble;
#endif // CONFIG_NFH_PROV_TRANSPORT_SOFTAP
#ifdef CONFIG_NFH_PROV_TRANSPORT_SOFTAP
            wifiProvConfig.scheme = network_prov_scheme_softap;
#endif // CONFIG_NFH_PROV_TRANSPORT_SOFTAP
            wifiProvConfig.scheme_event_handler = NETWORK_PROV_EVENT_HANDLER_NONE;
            wifiProvConfig.app_event_handler = {.event_cb = ProvisioningCallback, .user_data = nullptr};

            auto err = network_prov_mgr_init(wifiProvConfig);
            if (Error::Check(err, TAG))
                return err;

            // Log the QR code.
            auto qrCodePayload = GetProvisioningQrPayload();
            ESP_LOGI(TAG,
                     "QR Code Payload: \n"
                     "\n\n%s\n\n",
                     qrCodePayload.c_str());

            return ESP_OK;
        }

        /**
         * Initialize and set the timezone.
         */
        void InitializeTimezone(const char *timezone)
        {
            ESP_LOGD(TAG, "Initializing timezone.");

            setenv("TZ", timezone, 0);
            tzset();
        }

        // Clock skew (TODO #skew): the clock as it would read without the sync is the wall time at the last
        // reference plus the monotonic time since; the sync's new time minus that is how far it was corrected.
        constexpr const char *NVS_KEY_NTP_AT = "ntp_at";          // UTC s of the last NTP sync
        constexpr const char *NVS_KEY_CLOCK_SKEW = "clk_skew_ms"; // correction of the last sync, not reported yet
        constexpr time_t TIME_SYNC_EVERY_S = 23 * 60 * 60;       // on battery: at the first upload round after this
        int64_t s_skewRefWall_us = 0; // wall clock at the reference (0: not set or not valid)
        int64_t s_skewRefMono_us = 0; // esp_timer at the reference

        void SetSkewReference(int64_t wall_us)
        {
            s_skewRefMono_us = esp_timer_get_time();
            // Only a clock that was set (from the RTC or an earlier sync) has a skew; 1970 is no reading.
            s_skewRefWall_us = wall_us >= static_cast<int64_t>(1704067200) * 1000000 ? wall_us : 0;
        }

        /**
         * Callback that is called when a timesync event happens.
         */
        void TimeSyncNotificationCallback(struct timeval *tv)
        {
            ESP_LOGI(TAG, "Time sync event notification received. The current time is: %s", ctime(&tv->tv_sec));

            const int64_t synced_us = static_cast<int64_t>(tv->tv_sec) * 1000000 + tv->tv_usec;
            if (s_skewRefWall_us != 0)
            {
                const int64_t expected_us = s_skewRefWall_us + (esp_timer_get_time() - s_skewRefMono_us);
                const int64_t skew_ms = (synced_us - expected_us) / 1000;
                if (skew_ms > INT32_MIN && skew_ms < INT32_MAX)
                {
                    NVS::Set(NVS_NAMESPACE, NVS_KEY_CLOCK_SKEW, static_cast<int32_t>(skew_ms));
                    ESP_LOGI(TAG, "Clock corrected by %.3f s.", static_cast<double>(skew_ms) / 1000.0);
                }
            }
            SetSkewReference(synced_us); // on mains SNTP syncs again every hour: the next skew counts from here
            NVS::Set(NVS_NAMESPACE, NVS_KEY_NTP_AT, static_cast<uint32_t>(tv->tv_sec));

#ifdef M5STACK_COREINK
            // Update the RTC time.
            rtc_syncronize_rtc_time();
#endif // M5STACK_COREINK
        }

        /**
         * Determine if post provisioning is needed.
         *
         * This function will restart the ESP if needed.
         *
         * @returns true if post provisionings steps are needed.
         */
        bool PostProvisioningNeeded()
        {
            uint32_t postProvisioningDone = 0;
            NVS::Get(NVS_NAMESPACE, "ppDone", postProvisioningDone);
            if (postProvisioningDone == 0)
            {
                ESP_LOGD(TAG, "Post provisioning needs to happen");
                return true;
            }
            return false;
        }

        /**
         * This function will run only when the device is just provisioned.
         */
        void PostProvisioning()
        {
            // Immediately sync time.
            InitializeTimeSync();

            // Log the booted firmware version to the backend.
            auto appDescription = esp_app_get_description();
            OTAFirmwareUpdater::LogFirmwareToBackend("booted_fw", appDescription->version);

            ESP_LOGD(TAG, "Sending a heartbeat once.");
            // Add a measurement formatter for the heartbeat property.
            Measurements::Measurement::AddFormatter("heartbeat", "%d");

            Measurements::Measurement measurement("heartbeat", 0, time(nullptr));
            SecureUpload::Queue::GetInstance().AddMeasurement(measurement);
            GenericTasks::UploadTask(nullptr);

            // Run all tasks in the scheduler once.
            Scheduler::RunAll();

            uint32_t ppDone = 1;
            auto err = NVS::Set(NVS_NAMESPACE, "ppDone", ppDone);
            Error::CheckAppendName(err, TAG, "An error occurred when setting NVS key ppDone");

            ESP_LOGD(TAG, "Post provisioning tasks ran");
        }

        // Upload schedule on battery (TODO #batch): the attempt state next to the last successful upload, which
        // SecureUpload keeps. Written once per upload attempt (about 8 a day on battery).
        constexpr const char *NVS_KEY_UPLOAD_FAILURES = "up_fail";
        constexpr const char *NVS_KEY_UPLOAD_RETRY = "up_retry";

        bool ClockSynced(time_t now)
        {
            struct tm utc = {};
            gmtime_r(&now, &utc);
            return utc.tm_year + 1900 >= 2024;
        }

        /** Local time minus UTC at utc (server offset, else the Dutch rule), for the clock times of the schedule. */
        int64_t UtcOffsetAt(time_t utc)
        {
            std::lock_guard<std::mutex> lock(s_displayOffsetMutex);
            return LocalTime::Offset_s(utc, DisplayOffsetLocked());
        }

        UploadPolicy::State LoadUploadState()
        {
            UploadPolicy::State state;
            state.lastUpload = SecureUpload::Queue::GetInstance().LastSuccessfulUpload();
            uint32_t value = 0;
            if (NVS::Get(NVS_NAMESPACE, NVS_KEY_UPLOAD_FAILURES, value) == ESP_OK)
                state.failures = value;
            value = 0;
            if (NVS::Get(NVS_NAMESPACE, NVS_KEY_UPLOAD_RETRY, value) == ESP_OK)
                state.nextRetry = value;
            return state;
        }

        /**
         * With a buffer on flash the upload follows a schedule: on battery, and with power from outside when that has an
         * upload interval longer than a round (NFH_POWER_UPLOAD_INTERVAL_S). Else every round; without the buffer the
         * measurements would be lost at the power-off.
         */
        bool UploadFollowsSchedule()
        {
            return SecureUpload::PersistentStore::GetInstance().Available() &&
                   (!OnMains() || ScheduledUploadInterval_s() > Scheduler::ShortestInterval());
        }

        /**
         * The upload interval this device keeps to now: the schedule for battery or for power from outside (USB, or a
         * device's own charger such as a smart meter that charges the P1 reader), else every round.
         */
        int64_t UploadIntervalNow_s()
        {
            return UploadFollowsSchedule() ? ScheduledUploadInterval_s() : Scheduler::ShortestInterval();
        }

        /** "measurement/upload/offset" in seconds, as they apply now (NVS reported_iv holds the last report). */
        std::string IntervalsNow()
        {
            return std::to_string(static_cast<int>(Scheduler::ShortestInterval())) + "/" +
                   std::to_string(static_cast<int>(UploadIntervalNow_s())) + "/" +
                   std::to_string(static_cast<int>(UploadPolicy::UPLOAD_OFFSET_S));
        }

        // Set while a report of the intervals waits for a successful upload, kept across power-offs.
        constexpr const char *NVS_KEY_INTERVALS_WAITING = "iv_waiting";

        /** Whether the server does not know the intervals that apply now: they changed, or their report still waits. */
        bool IntervalsUnknownToServer()
        {
            std::string text;
            if (NVS::Get(NVS_NAMESPACE, NVS_KEY_INTERVALS_WAITING, text) == ESP_OK && text == "1")
                return true;
            return NVS::Get(NVS_NAMESPACE, "reported_iv", text) != ESP_OK || text != IntervalsNow();
        }

        /**
         * Start Wi-Fi.
         *
         * @returns ESP error.
         */
        esp_err_t StartWireless()
        {
            s_wifiStarted = true;
            bool mains = OnMains();
            // Wi-Fi is the cost of a round on battery, and takes from the charge with power: ask the scheduler whether the
            // upload task runs this round. A device without an RTC needs Wi-Fi at every start, for the time.
#ifdef M5STACK_COREINK
            const bool scheduled = UploadFollowsSchedule();
#else
            const bool scheduled = false;
#endif
            if (!s_wifiInitialized && scheduled &&
                !Scheduler::RunsThisRound(GenericTasks::UPLOAD_TASK_NAME, time(nullptr)))
            {
                // Between upload moments, or waiting to retry: no Wi-Fi this round. "Nu meten" lifts it
                // (RequestWifiAttempt).
                s_deferUpload = true;
                s_skipWifiThisRound = true;
                return ESP_OK;
            }
            // With the schedule the upload's own backoff (1, 2, 4, 8 rounds) replaces the Wi-Fi search backoff below.
            if (!s_wifiInitialized && !mains && !scheduled)
            {
                // On battery after failed searches: skip the search in some rounds (kept across boots in NVS).
                uint32_t skip = 0;
                if (NVS::Get(NVS_NAMESPACE, "wifi_skip", skip) == ESP_OK && skip > 0)
                {
                    NVS::Set(NVS_NAMESPACE, "wifi_skip", skip - 1);
                    s_skipWifiThisRound = true;
                    ESP_LOGI(TAG, "On battery without Wi-Fi earlier: no search this round (%u more).",
                             static_cast<unsigned>(skip - 1));
                    return ESP_OK;
                }
            }

            auto err = esp_wifi_start();
            Error::CheckAppendName(err, TAG, "An error occured when starting Wi-Fi.");

            if (s_wifiInitialized)
                return ESP_OK; // just provisioned: already connected

            int budget = mains ? MAINS_CONNECT_BUDGET_MS : BATTERY_CONNECT_BUDGET_MS;
            auto bits = xEventGroupWaitBits(s_wifiEventGroup, WIFI_CONNECTED_EVENT, true, true, Delay::MilliSeconds(budget));
            if (bits & WIFI_CONNECTED_EVENT)
                return err;

            // No restart any more: the device measures on and keeps the measurements until Wi-Fi is back.
            ESP_LOGW(TAG, "No Wi-Fi after %d s (%s); measuring on, uploading later.", budget / 1000,
                     mains ? "mains" : "battery");
            time_t expected = 0;
            s_wifiLostAt.compare_exchange_strong(expected, time(nullptr));
            if (mains)
                ScheduleReconnect();
            else if (scheduled)
                s_skipWifiThisRound = true; // the upload counts this as a failed attempt and backs off
            else
            {
                uint32_t fails = 0;
                NVS::Get(NVS_NAMESPACE, "wifi_fail", fails);
                fails++;
                uint32_t skip = std::min<uint32_t>((1u << std::min<uint32_t>(fails - 1, 5)) - 1, BATTERY_MAX_SKIP_ROUNDS);
                NVS::Set(NVS_NAMESPACE, "wifi_fail", fails);
                NVS::Set(NVS_NAMESPACE, "wifi_skip", skip);
                s_skipWifiThisRound = true; // no more searching in this round (the upload would try again)
            }
            return err;
        }

#if M5STACK_COREINK
        void ShowProvisioningQR()
        {
            Screen::Instance().DisplayProvisioningQR(s_provisioningQrPayload, GetDeviceServiceName(), s_shortName,
                                           esp_app_get_description()->version);
        }

        void ShowSwitchedOffScreen()
        {
            if (s_provisioningScreen)
            {
                // Service name "4F45-979798": the part before the dash is the hash of the device type.
                Screen::Instance().DisplaySwitchedOffQR(CONFIG_NFH_DEVICE_INFO_URL + GetDeviceServiceName().substr(0, 4),
                                                        s_shortName, esp_app_get_description()->version);
            }
        }

        void PreActionTask(void *)
        {
            s_powerOffTimeout.Cancel(); // the action may take long (e.g. half an hour outdoors)
            if (s_preAction.run != nullptr)
                s_preAction.run();
            s_preActionRunning = false;
            if (s_provisioningScreen)
            {
                ShowProvisioningQR();
                s_powerOffTimeout.Start();
            }
            vTaskDelete(nullptr);
        }

        /**
         * The question with its countdown, in its own task. It used to run inside the long-press callback, i.e. in
         * the one task that handles all buttons: for those 30 s no other button event was handled, so the confirming
         * turn down was only seen after the question had already expired, and neither direction did anything (21-11).
         */
        void PreAskTask(void *)
        {
            // USB is a hint, not a refusal: the reading may date from boot (before the cable was pulled), and a full
            // battery just off the charger looks like USB. Indoors the action itself fails on implausible values.
            BatteryMonitor::Reading battery;
            std::vector<std::string> paragraphs{s_preAction.question, "Draai het wieltje omlaag om te bevestigen."};
            if (M5CoreInkSpecific::GetBatteryReading(battery) && battery.usb)
                paragraphs.insert(paragraphs.begin() + 1, "Haal de USB-kabel los, als die er nog in zit.");
            // Count down in steps of 5 s (each step is a fast e-ink refresh); stop as soon as it is confirmed.
            constexpr int STEP_S = 5;
            constexpr int POLL_MS = 100;
            for (int left = PRE_ACTION_CONFIRM_S; left > 0; left -= STEP_S)
            {
                if (s_preConfirmUntil == 0 || s_preActionRunning || !s_provisioningScreen)
                    break;
                Screen::Instance().DisplayMessage(s_preAction.title, paragraphs, "nog " + std::to_string(left) + " s");
                for (int waited = 0; waited < STEP_S * 1000; waited += POLL_MS)
                {
                    if (s_preConfirmUntil == 0 || s_preActionRunning || !s_provisioningScreen)
                        break;
                    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
                }
            }
            if (s_preConfirmUntil != 0 && s_provisioningScreen && !s_preActionRunning)
            {
                s_preConfirmUntil = 0; // not confirmed: back to the provisioning screen
                ShowProvisioningQR();
            }
            s_preAskShown = false;
            vTaskDelete(nullptr);
        }

        /** Dial held pressed for 5 s on the provisioning screen: ask for confirmation (returns at once). */
        void PreActionAsk()
        {
            if (!s_provisioningScreen || s_preActionRunning || s_preAction.run == nullptr)
                return;
            s_preConfirmUntil = xTaskGetTickCount() + pdMS_TO_TICKS(PRE_ACTION_CONFIRM_S * 1000);
            if (s_preAskShown)
                return; // already counting down: the new deadline counts
            s_preAskShown = true;
            if (xTaskCreatePinnedToCore(PreAskTask, "PreProvisioningAsk", 4096, nullptr, 2, nullptr, APP_CPU_NUM) != pdPASS)
            {
                s_preAskShown = false;
                s_preConfirmUntil = 0;
            }
        }

        /** Shows the hint for DIAL_HINT_S, then the provisioning QR code again (unless something else took over). */
        void DialHintTask(void *)
        {
            std::vector<std::string> paragraphs{"Scan eerst de QR-code met de app: die koppelt de module.",
                                                "Daarna opent het wieltje het menu."};
            if (s_preAction.run != nullptr)
                paragraphs.push_back("Of houd het wieltje 5 s ingedrukt: " + s_preAction.title + ".");
            Screen::Instance().DisplayMessage("Nog niet gekoppeld", paragraphs, "");
            constexpr int POLL_MS = 100;
            for (int waited = 0; waited < DIAL_HINT_S * 1000; waited += POLL_MS)
            {
                if (!s_provisioningScreen || s_preActionRunning || s_preAskShown || s_appConnectedShown)
                    break;
                vTaskDelay(pdMS_TO_TICKS(POLL_MS));
            }
            if (s_provisioningScreen && !s_preActionRunning && !s_preAskShown && !s_appConnectedShown)
                ShowProvisioningQR();
            s_dialHintShown = false;
            vTaskDelete(nullptr);
        }

        /**
         * The dial before pairing: it has no menu yet, and before 5-12-2026 turning or pressing it did nothing, which
         * looked like a broken module. Now a short hint, then the QR code again.
         */
        void DialHint()
        {
            if (!s_provisioningScreen || s_preActionRunning || s_preAskShown || s_appConnectedShown || s_dialHintShown)
                return;
            s_dialHintShown = true;
            if (xTaskCreatePinnedToCore(DialHintTask, "DialHint", 4096, nullptr, 2, nullptr, APP_CPU_NUM) != pdPASS)
                s_dialHintShown = false;
        }

        /** Dial turned down: confirms, if asked within the last 30 s; otherwise the hint. */
        void PreActionConfirm()
        {
            if (s_preConfirmUntil == 0)
            {
                DialHint();
                return;
            }
            if (!s_provisioningScreen || s_preActionRunning ||
                static_cast<int32_t>(s_preConfirmUntil - xTaskGetTickCount()) < 0)
                return;
            s_preConfirmUntil = 0;
            s_preActionRunning = true;
            if (xTaskCreatePinnedToCore(PreActionTask, "PreProvisioningAction", 6144, nullptr, 2, nullptr, APP_CPU_NUM) != pdPASS)
                s_preActionRunning = false;
        }

        void StartPreProvisioningButtons()
        {
            for (auto pin : {GPIO_NUM_37, GPIO_NUM_38, GPIO_NUM_39})
            {
                gpio_config_t config = {};
                config.intr_type = GPIO_INTR_NEGEDGE;
                config.mode = GPIO_MODE_INPUT;
                config.pin_bit_mask = 1ULL << pin; // GPIO 38/39: input-only, external pull-ups on the CoreInk
                gpio_config(&config);
            }
            // Any turn or short press shows the hint. With a pre-provisioning action a long press (5 s) asks and a
            // turn down confirms. After provisioning the menu registers these pins again and takes over.
            Buttons::ButtonPressHandler::AddButton(GPIO_NUM_37, "Pre-provisioning hint", 0, DialHint, nullptr);
            Buttons::ButtonPressHandler::AddButton(GPIO_NUM_38, "Pre-provisioning action", 0, DialHint,
                                                   s_preAction.run != nullptr ? PreActionAsk : nullptr, 5);
            Buttons::ButtonPressHandler::AddButton(GPIO_NUM_39, "Pre-provisioning confirm", 0, PreActionConfirm, nullptr);
        }
#endif // M5STACK_COREINK

        /**
         * Start provisioning based on defined configuration.
         *
         * @returns ESP error.
         */
        esp_err_t StartProvisioning()
        {
            ESP_LOGD(TAG, "Starting provisioning.");

            // Prov manager was initialized in InitializeProvisioning().

            bool isProvisioned = false;
            auto err = network_prov_mgr_is_wifi_provisioned(&isProvisioned);
            if (Error::Check(err, TAG))
                return err;

            if (isProvisioned)
            {
                // Manager is no longer needed. De-initialize it.
                network_prov_mgr_deinit();

                ESP_LOGD(TAG, "Device is already provisioned.");

                return ESP_OK;
            }

#if M5STACK_COREINK
            s_provisioningQrPayload = GetProvisioningQrPayload();
            ShowProvisioningQR();
            s_provisioningScreen = true;
            StartPreProvisioningButtons();

            s_powerOffTimeout.Start();
#endif // M5STACK_COREINK

#ifdef CONFIG_NFH_PROV_TRANSPORT_BLE
            /* This step is only useful when scheme is network_prov_scheme_ble. This will
             * set a custom 128 bit UUID which will be included in the BLE advertisement
             * and will correspond to the primary GATT service that provides provisioning
             * endpoints as GATT characteristics. Each GATT characteristic will be
             * formed using the primary service UUID as base, with different auto assigned
             * 12th and 13th bytes (assume counting starts from 0th byte). The client side
             * applications must identify the endpoints by reading the User Characteristic
             * Description descriptor (0x2901) for each characteristic, which contains the
             * endpoint name of the characteristic.
             * LSB <---> MSB */
            uint8_t serviceUUID[] = {0xb4, 0xdf, 0x5a, 0x1c,
                                     0x3f, 0x6b, 0xf4, 0xbf,
                                     0xea, 0x4a, 0x82, 0x03,
                                     0x04, 0x90, 0x1a, 0x02};
            err = network_prov_scheme_ble_set_service_uuid(serviceUUID);
            if (Error::Check(err, TAG))
                return err;
#endif // CONFIG_NFH_PROV_TRANSPORT_BLE

            network_prov_security_t security = NETWORK_PROV_SECURITY_1;
            auto datStr = GetDat();
            auto serviceName = GetDeviceServiceName();
            // Extra endpoint for configuration from the app (which server to use); create before starting.
            err = network_prov_mgr_endpoint_create(PROV_CONFIG_ENDPOINT);
            Error::Check(err, TAG);

            err = network_prov_mgr_start_provisioning(security, datStr.c_str(), serviceName.c_str(), datStr.c_str());
            if (Error::Check(err, TAG))
                return err;

            err = network_prov_mgr_endpoint_register(PROV_CONFIG_ENDPOINT, ProvConfigHandler, nullptr);
            Error::Check(err, TAG);

            // Wait until Wi-Fi connection is made.
            xEventGroupWaitBits(s_wifiEventGroup, WIFI_CONNECTED_EVENT, true, true, portMAX_DELAY);
#if M5STACK_COREINK
            s_provisioningScreen = false; // no pre-provisioning action any more
            s_preConfirmUntil = 0;
#endif // M5STACK_COREINK

            // WiFi was initialized during provisioning.
            s_wifiInitialized = true;

            // Signal that provisioning just happened.
            s_postProvisioningNeeded = true;

            return ESP_OK;
        }

        // ---- Diagnosis of a hotspot over which the server cannot be reached (test branch only, not for main). ----
        // One SYN each (lwIP repeats it after 1.5 s only): how many are answered, with this TTL.
        void NetTestLoss(const char *name, const char *ip, uint16_t port, int ttl)
        {
            constexpr int TRIES = 12;
            int answered = 0;
            std::string times;
            for (int i = 0; i < TRIES; i++)
            {
                sockaddr_in to = {};
                to.sin_family = AF_INET;
                to.sin_addr.s_addr = inet_addr(ip);
                to.sin_port = htons(port);
                const int sock = socket(AF_INET, SOCK_STREAM, 0);
                if (sock < 0)
                    break;
                setsockopt(sock, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl));
                fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
                const int64_t start = esp_timer_get_time();
                connect(sock, reinterpret_cast<const sockaddr *>(&to), sizeof(to));
                fd_set writable;
                FD_ZERO(&writable);
                FD_SET(sock, &writable);
                timeval tv = {1, 0};
                int error = ETIMEDOUT;
                socklen_t length = sizeof(error);
                if (select(sock + 1, nullptr, &writable, nullptr, &tv) > 0)
                    getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &length);
                if (error == 0)
                {
                    answered++;
                    times += " " + std::to_string((esp_timer_get_time() - start) / 1000);
                }
                else
                    times += " -";
                const linger hard = {1, 0};
                setsockopt(sock, SOL_SOCKET, SO_LINGER, &hard, sizeof(hard));
                close(sock);
                vTaskDelay(Delay::MilliSeconds(50));
            }
            ESP_LOGW(TAG, "NETTEST tcp %s ttl %d: %d of %d answered, ms:%s", name, ttl, answered, TRIES, times.c_str());
        }

        // The same with a DNS question over UDP.
        void NetTestUdpLoss(const char *name, const char *ip, int ttl)
        {
            constexpr int TRIES = 12;
            uint8_t question[] = {0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 6, 'g', 'o', 'o', 'g', 'l', 'e', 3, 'c', 'o', 'm', 0, 0, 1, 0, 1};
            int answered = 0;
            for (int i = 0; i < TRIES; i++)
            {
                sockaddr_in to = {};
                to.sin_family = AF_INET;
                to.sin_addr.s_addr = inet_addr(ip);
                to.sin_port = htons(53);
                const int sock = socket(AF_INET, SOCK_DGRAM, 0);
                if (sock < 0)
                    break;
                setsockopt(sock, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl));
                timeval tv = {1, 0};
                setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
                question[1] = i + 1;
                sendto(sock, question, sizeof(question), 0, reinterpret_cast<const sockaddr *>(&to), sizeof(to));
                uint8_t answer[256];
                if (recv(sock, answer, sizeof(answer), 0) > 0)
                    answered++;
                close(sock);
                vTaskDelay(Delay::MilliSeconds(50));
            }
            ESP_LOGW(TAG, "NETTEST udp %s ttl %d: %d of %d answered", name, ttl, answered, TRIES);
        }

        void NetTest()
        {
            auto netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
            esp_netif_ip_info_t ip = {};
            if (netif != nullptr)
                esp_netif_get_ip_info(netif, &ip);
            char phone[16] = {};
            esp_ip4addr_ntoa(&ip.gw, phone, sizeof(phone));
            for (int round = 1; round <= 2; round++)
            {
                ESP_LOGW(TAG, "NETTEST ==== loss, round %d", round);
                NetTestLoss("phone", phone, 53, 64);
                NetTestUdpLoss("phone", phone, 64);
                for (int ttl : {64, 128, 65, 255})
                {
                    NetTestLoss("cloudflare", "1.1.1.1", 443, ttl);
                    NetTestUdpLoss("cloudflare", "1.1.1.1", ttl);
                }
                NetTestLoss("server", "45.83.240.105", 443, 64);
                NetTestLoss("server", "45.83.240.105", 443, 128);
            }
            ESP_LOGW(TAG, "NETTEST ==== done; activating");
        }

        /**
         * Activate the device with the backend server.
         * If a bearer exists, this function returns immediately.
         */
        void ActivateDevice()
        {
            ESP_LOGD(TAG, "Activating device.");

            auto bearer = GetBearer();
            if (!bearer.empty())
            {
                // The bearer already exists.
                ESP_LOGD(TAG, "Existing bearer was found. Device is activated.");
                return;
            }

            NetTest();

            HTTPUtil::buffer_t deviceActivationRequestData = Format::String(ACTIVATION_POST_REQUEST_TEMPLATE, GetDeviceServiceName().c_str());
            HTTPUtil::headers_t headersSend;
            headersSend["Authorization"] = Format::String("Bearer %s", GetDat().c_str());

            HTTPUtil::buffer_t dataReceive;
            HTTPUtil::headers_t headersReceive;
            auto statusCode = PostHTTPSToBackend(ENDPOINT_DEVICE_ACTIVATION,
                                                 deviceActivationRequestData,
                                                 headersSend,
                                                 dataReceive,
                                                 headersReceive,
                                                 false);
            s_lastActivationStatus = statusCode;
            if (statusCode != 200)
            {
                // Statuscode was not 200 (OK). Something went wrong
                ESP_LOGE(TAG, "Statuscode %u was received while attempting device activation.", statusCode);
                return;
            }

            if (dataReceive.empty())
            {
                // No bearer was received as a response.
                ESP_LOGE(TAG, "No bearer was received while attempting device activation.");
                return;
            }

            ESP_LOGD(TAG, "HTTP response:\n%s", dataReceive.c_str());

            auto json = cJSON_Parse(dataReceive.c_str());
            if (json == nullptr)
            {
                ESP_LOGE(TAG, "An error occured when parsing JSON.");
                return;
            }

            auto authorizationToken = cJSON_GetStringValue(cJSON_GetObjectItem(json, "authorization_token"));
            if (authorizationToken == nullptr)
            {
                ESP_LOGE(TAG, "No authorization_token in the activation response.");
                cJSON_Delete(json);
                return;
            }
            SetBearer(authorizationToken);
            NVS::Erase(NVS_NAMESPACE, "act_fail");

            // The campaign's information page (server: the campaign's info_url + "/info/"); older servers leave it out.
            auto infoURL = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(json, "device_type"), "info_url"));
            if (infoURL != nullptr)
                SetInfoURL(infoURL);

#ifdef CONFIG_NFH_PRESENCE_DETECTION
            // Now, before a smartphone is registered: in another household the previous smartphones are forgotten here.
            auto homeKey = cJSON_GetStringValue(cJSON_GetObjectItem(json, "home_key")); // older servers leave it out
            if (homeKey != nullptr)
                PhoneSync::SetHomeKey(homeKey);
#endif // CONFIG_NFH_PRESENCE_DETECTION

            cJSON_Delete(json);
        }

#ifdef M5STACK_COREINK
        /**
         * Fetch the campaign's information page again (POST /device/info) for the "Info" QR code: a device activated
         * before the server sent it, or whose campaign got another page, gets it this way at start-up. Without an
         * answer (older server, no connection) the stored address stays. Written only when it changed.
         */
        void RefreshInfoURL()
        {
            HTTPUtil::buffer_t dataSend = "{}";
            HTTPUtil::headers_t headersSend;
            HTTPUtil::buffer_t dataReceive;
            HTTPUtil::headers_t headersReceive;
            auto statusCode = PostHTTPSToBackend(ENDPOINT_DEVICE_INFO, dataSend, headersSend, dataReceive, headersReceive, true);
            if (statusCode != 200)
            {
                ESP_LOGI(TAG, "No info URL from the server (status %d); keeping the stored one.", statusCode);
                return;
            }

            auto json = cJSON_Parse(dataReceive.c_str());
            if (json == nullptr)
                return;
            auto infoURL = cJSON_GetStringValue(cJSON_GetObjectItem(json, "info_url"));
            if (infoURL != nullptr && GetInfoURL() != infoURL)
                SetInfoURL(infoURL);
            auto room = cJSON_GetStringValue(cJSON_GetObjectItem(json, "room_name")); // older servers leave it out
            if (room != nullptr)
                SetRoomName(room);
            cJSON_Delete(json);
        }
#endif // M5STACK_COREINK

        /**
         * Activation failed (no bearer). Uploads cannot work without one. Either try again later, with a growing
         * pause (1, 2, 4, ... minutes, at most 30, so a server outage does not drain the battery), or, when the
         * server refused this device several times in a row, forget the Wi-Fi network and show the provisioning
         * QR code again, so the participant can simply scan it again. Does not return.
         */
        void HandleActivationFailure()
        {
            uint32_t failures = 0;
            NVS::Get(NVS_NAMESPACE, "act_fail", failures);
            failures++;
            auto err = NVS::Set(NVS_NAMESPACE, "act_fail", failures);
            Error::CheckAppendName(err, TAG, "An error occured when setting NVS key act_fail");

            const int status = s_lastActivationStatus;
            const bool refused = UploadPolicy::IsActivationRefused(status);
            const std::string footer = "code " + std::to_string(status) + "  " + GetServerHostname();

            if (refused && failures >= UploadPolicy::ACTIVATION_REFUSALS_BEFORE_RESET)
            {
                ESP_LOGE(TAG, "The server refused the activation %u times (status %d). Starting provisioning again.",
                         static_cast<unsigned>(failures), status);
#ifdef M5STACK_COREINK
                Screen::Instance().DisplayMessage("Koppelen mislukt",
                                        {"De server weigert deze module.",
                                         "Zo meteen verschijnt de QR-code weer: scan die opnieuw met de app.",
                                         "Lukt het weer niet? Neem contact op met de onderzoeker."},
                                        footer);
#endif // M5STACK_COREINK
                vTaskDelay(Delay::Seconds(30));
                ResetWireless(); // also clears act_fail; restarts
            }

            const uint32_t delay_s = UploadPolicy::ActivationRetryDelay_s(failures);
            ESP_LOGE(TAG, "Device activation failed (status %d, attempt %u); trying again in %u s.", status,
                     static_cast<unsigned>(failures), static_cast<unsigned>(delay_s));
#ifdef M5STACK_COREINK
            const std::string reason = status <= 0 ? "Server niet bereikbaar."
                                       : refused   ? "Server weigert de module."
                                                   : "Server geeft een fout. Staat de module in de app?";
            Screen::Instance().DisplayMessage("Activeren lukt niet",
                                    {reason, "Opnieuw koppelen? Druk op aan en houd dan de knop bovenop 10 s vast."},
                                    "Over " + std::to_string(delay_s / 60) + " min (" + std::to_string(status) + ")"); // next attempt (status)
#endif // M5STACK_COREINK

#ifdef M5STACK_COREINK
            // The button on top only works while the module is awake: after a start by hand, stay so long enough.
            const bool timerWake = esp_reset_reason() == ESP_RST_DEEPSLEEP &&
                                   esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
            if (!rtc_woken_by_alarm() && !timerWake)
                vTaskDelay(Delay::Seconds(30));
#endif // M5STACK_COREINK

            // Radio off while waiting; on battery the CoreInk switches off and its RTC wakes it up.
            esp_wifi_stop();
#ifdef M5STACK_COREINK
            rtc_set_alarm(time(nullptr) + delay_s);
            vTaskDelay(Delay::MilliSeconds(250));
            Screen::Instance().PrepareForPowerOff();
            // Off like after a round (deep sleep, GPIO1 and GPIO12 held low): until 5-12-2026 it stayed awake and gave
            // GPIO1 back to the UART after 500 ms, which could latch the power on through the CH9102 on battery. On
            // battery the RTC alarm switches it on again; on USB the timer wakes it.
            M5StackCoreInk::PowerOffFor(delay_s);
#else
            vTaskDelay(Delay::Seconds(delay_s));
            esp_restart();
#endif // M5STACK_COREINK
        }

        /**
         * The dial: the menu (Status, Batterij, Nu meten, Wifi opnieuw, ...) and, with presence detection, its
         * "Smartphones" list. Once per start: after a wheel wake early, before Wi-Fi; otherwise after activation.
         */
        void StartDial()
        {
            static bool started = false;
            if (started)
                return;
            started = true;
#ifdef M5STACK_COREINK
            DeviceMenu::Start();
#endif // M5STACK_COREINK
#ifdef CONFIG_NFH_PRESENCE_DETECTION
            ControlPanel::initialzeButtons();
#endif // CONFIG_NFH_PRESENCE_DETECTION
        }

        /** The part of a Wi-Fi reset that does not need Wi-Fi to be initialised. */
        void ForgetActivation()
        {
            auto err = NVS::Erase(NVS_NAMESPACE, "bearer");
            Error::CheckAppendName(err, TAG, "An error occured when erasing bearer");

            // Remove key so we do post provisioning steps.
            NVS::Erase(NVS_NAMESPACE, "ppDone");
            NVS::Erase(NVS_NAMESPACE, "act_fail");
            NVS::Erase(NVS_NAMESPACE, NVS_KEY_ROOM); // perhaps another home
        }

        /** The other part: forget the network. Fails before esp_wifi_init(). */
        bool ForgetNetwork()
        {
            auto err = esp_wifi_restore();
            if (Error::CheckAppendName(err, TAG, "An error occured when forgetting the Wi-Fi network"))
                return false;
            NVS::Erase(NVS_NAMESPACE, NVS_KEY_WIFI_RESET);
            return true;
        }

        bool WirelessResetPending()
        {
            int32_t pending = 0;
            return NVS::Get(NVS_NAMESPACE, NVS_KEY_WIFI_RESET, pending) == ESP_OK && pending != 0;
        }
    } // namespace

    void SetShortName(const std::string &shortName)
    {
        s_shortName = shortName;
    }

#ifdef M5STACK_COREINK
    void SetPreProvisioningAction(const std::string &title, const std::string &question, void (*run)())
    {
        s_preAction.title = title;
        s_preAction.question = question;
        s_preAction.run = run;
    }

    void DisplayMessage(const std::string &title, const std::vector<std::string> &paragraphs, const std::string &footer)
    {
        Screen::Instance().DisplayMessage(title, paragraphs, footer);
    }
#endif // M5STACK_COREINK

    void Initialize(const std::string &deviceTypeName)
    {
#ifdef M5STACK_COREINK
        // Switched off on purpose with the power still there: back to sleep, before the power hold below.
        M5StackCoreInk::ContinueSwitchOff();

        // The first thing we need to do is enable battery power,
        // otherwise booting by the RTC signal will not succeed.
        powerpin_set();
#endif // M5STACK_COREINK

        // NVS first: the OTA check below reads and writes it, and NVS::Initialize() copies twomes_storage to
        // nfh_storage once (renamed 4-12-2026), which only works while nfh_storage is still empty.
        NVS::Initialize();

#ifdef CONFIG_NFH_OTA_FIRMWARE_UPDATE
        OTAFirmwareUpdater::CheckUpdateFinishedSuccessfully();
#endif // CONFIG_NFH_OTA_FIRMWARE_UPDATE

        s_deviceTypeName = deviceTypeName;
        Scheduler::SetPowerCheck(OnMains);

        ESP_LOGD(TAG, "Initializing Generic ESP32 Firmware, Version: %s", esp_app_get_description()->version);
        RoundTrace::Begin();

        const bool finishWirelessReset = WirelessResetPending();
        if (finishWirelessReset)
        {
            ESP_LOGW(TAG, "The last Wi-Fi reset did not finish: finishing it.");
            ForgetActivation(); // the network follows once Wi-Fi is initialised
        }

        InitializeTimezone("UTC");

#ifdef M5STACK_COREINK
        rtc_initialize();
        rtc_syncronize_sys_time();

        // Resting voltage before Wi-Fi is on: the best estimate of the charge (BatteryMonitor).
        M5CoreInkSpecific::BatteryAtBoot();
        M5StackCoreInk::CheckWakeFromPowerOff();

        // Safety net on battery. The next round's alarm used to be set only at the end of a round, just before the
        // power-off; a start that hung or restarted before that (a crash, the scheduler's task timeout, a voltage dip)
        // then left the module off with no alarm until someone pressed the power button, while the e-ink screen kept
        // showing the last round (2-12-2026: off from 13:50 to 15:04). Set the next interval's alarm now, and restart a
        // start that does not finish its round: whatever goes wrong, the module is back at the next round. Only for a
        // provisioned module: before pairing it switches off on purpose until the power button.
        if (!GetBearer().empty())
        {
            time_t now = time(nullptr);
            if (now > SAFETY_ALARM_PLAUSIBLE_AFTER_S)
            {
                time_t next = (now / SAFETY_ALARM_INTERVAL_S + 1) * SAFETY_ALARM_INTERVAL_S;
                rtc_set_alarm(next);
                ESP_LOGI(TAG, "Safety alarm set for the next round, in %lld s.", static_cast<long long>(next - now));
            }
            RoundTrace::ArmWatchdog(START_WATCHDOG_S);
        }
        else
        {
            // Not paired: drop the alarm of a round before the Wi-Fi reset. It switched a module on again that had
            // switched itself off because nobody paired it. The wait between activation tries sets its own.
            rtc_disable_alarm();
        }

        // A start by hand of a paired module opens the menu, not a round: on USB turning the wheel up or down, which
        // wakes it from its sleep between rounds, on battery the power button that switches it on (off between rounds). Before
        // 4-12-2026 such a start measured and uploaded at once, and its Bluetooth scan got in the way of pairing a
        // phone; on battery it showed "Opgestart" and measured until 4-12-2026 (evening). Open the menu now, before Wi-Fi and
        // activation: after them it took seconds. "Nu meten" in the menu still measures; the next round comes at its
        // time. A restart by the firmware itself (watchdog, crash, "Wifi opnieuw") is no power-on and still measures.
        const bool provisioned = !GetBearer().empty();
        const esp_sleep_wakeup_cause_t wakeCause = esp_sleep_get_wakeup_cause();
        const bool wheelWake = esp_reset_reason() == ESP_RST_DEEPSLEEP &&
                               (wakeCause == ESP_SLEEP_WAKEUP_EXT0 || wakeCause == ESP_SLEEP_WAKEUP_EXT1) && provisioned;
        const bool buttonPowerOn = esp_reset_reason() == ESP_RST_POWERON && !rtc_woken_by_alarm() && provisioned;
        const bool menuStart = wheelWake || buttonPowerOn;
        if (menuStart)
        {
            ESP_LOGI(TAG, "%s: opening the menu.", wheelWake ? "Woken by the wheel" : "Switched on by hand");
            StartDial();
            DeviceMenu::Open();
        }
#endif // M5STACK_COREINK

        auto err = InitializeWireless();
        Error::CheckAppendName(err, TAG, "An error occured inside GenericFirmware::<unnamed>::InitializeWireless()");

        if (finishWirelessReset && ForgetNetwork())
        {
            RoundTrace::Mark(RoundTrace::Restarting);
            esp_restart(); // once more, so everything starts without the old network
        }

#ifndef CONFIG_NFH_CUSTOM_GPIO
        err = InitializeGPIO();
        Error::CheckAppendName(err, TAG, "An error occured inside GenericFirmware::<unnamed>::InitializeGPIO()");
#endif // CONFIG_NFH_CUSTOM_GPIO

        err = InitializeProvisioning();
        Error::CheckAppendName(err, TAG, "An error occured inside GenericFirmware::<unnamed>::InitializeProvisioning()");

        err = StartProvisioning();
        Error::CheckAppendName(err, TAG, "An error occured inside GenericFirmware::<unnamed>::StartProvisioning()");

#ifdef M5STACK_COREINK
        // Cancel power off timeout since provisioning is done.
        s_powerOffTimeout.Cancel();
#endif // M5STACK_COREINK

        err = StartWireless();
        Error::CheckAppendName(err, TAG, "An error occured inside GenericFirmware::<unnamed>::StartWireless()");
        RoundTrace::Mark(RoundTrace::Wireless);

#ifdef ESP32DEV
        // Sync time immediately because there is no RTC.
        InitializeTimeSync();
#endif

        ActivateDevice();
        if (GetBearer().empty())
            HandleActivationFailure(); // does not return

        StartDial(); // done already after a start by hand (menuStart)

#ifdef M5STACK_COREINK
        // On battery the module is off between rounds and the RTC alarm switches it on for the next one. Such a start
        // changes nothing on the screen (the round's measurement redraws the overview) and costs no extra request.
        // Any other start (power button, reset, flashing, plugging in) fetches the info page and measures at once, so
        // the overview is back within a minute instead of at the next interval (up to 10 minutes of "wait"). Right
        // after pairing the "Koppelen" steps stay until the first measurement, which PostProvisioning sends.
        // On USB the power stays through the power-off and the module sleeps instead; its timer wakes it a few seconds
        // before the next round. That start is a scheduled round too: the scheduler runs it at its time. Counted as a
        // start by hand it ran an extra round right before the real one (4-12-2026).
        const bool timerWake = esp_reset_reason() == ESP_RST_DEEPSLEEP &&
                               esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
        const bool scheduledRound = rtc_woken_by_alarm() || timerWake;
        if (!scheduledRound && !wheelWake)
            RefreshInfoURL(); // also after a power-on by hand: the info page may have changed while it was off
        Screen::Instance().SetInfoQRDetails(GetInfoURL(), QR_PADDING, POST_PROVISIONING_INFO_TEXT);
        if (!s_pairingShown && !scheduledRound && !menuStart)
        {
            Screen::Instance().DisplayMessage(s_shortName.empty() ? std::string("Opgestart") : s_shortName,
                                    {"Opgestart.", "De module meet nu; de metingen verschijnen zo."}, "");
            Scheduler::RequestRunNow(); // the scheduler's first round then runs every task
        }
#endif // M5STACK_COREINK

        if (PostProvisioningNeeded())
            PostProvisioning();

        // booted_fw after every version change. Provisioning and the OTA check send it in their own cases (and store
        // it as reported_fw); a USB flash without new provisioning did not, so the server kept the old version while the
        // screen showed the running one. Devices without the key report once.
        {
            std::string reported;
            std::string running = esp_app_get_description()->version;
            if (NVS::Get(NVS_NAMESPACE, "reported_fw", reported) != ESP_OK || reported != running)
            {
                ESP_LOGI(TAG, "Reporting booted_fw %s (last reported: %s).", running.c_str(),
                         reported.empty() ? "none" : reported.c_str());
                OTAFirmwareUpdater::LogFirmwareToBackend("booted_fw", running);
            }
        }

        RoundTrace::Mark(RoundTrace::Ready);
        ESP_LOGI(TAG, "Finished initialization.");
    }

    std::string GetDeviceServiceName()
    {
        uint16_t deviceTypeHash = ~esp_rom_crc16_be((uint16_t)~0x0000, (const uint8_t *)s_deviceTypeName.c_str(), s_deviceTypeName.length());

        uint8_t eth_mac[6];
        auto err = esp_wifi_get_mac(WIFI_IF_STA, eth_mac);
        Error::CheckAppendName(err, TAG, "An error occured when getting ETH MAC");

        return Format::String("%04X-%02X%02X%02X", deviceTypeHash, eth_mac[3], eth_mac[4], eth_mac[5]);
    }

    void InitializeTimeSync()
    {
        ESP_LOGD(TAG, "Synchronizing time.\n");

        auto now = time(nullptr);
        ESP_LOGD(TAG, "Time before synchronization: %s", ctime(&now));

        if (esp_sntp_enabled())
            return;

        ESP_LOGD(TAG, "Initializing SNTP.");
        {
            struct timeval before = {};
            gettimeofday(&before, nullptr);
            SetSkewReference(static_cast<int64_t>(before.tv_sec) * 1000000 + before.tv_usec);
        }

        esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
        esp_sntp_setservername(0, "pool.ntp.org");
        sntp_set_time_sync_notification_cb(TimeSyncNotificationCallback);
#ifdef CONFIG_SNTP_TIME_SYNC_METHOD_SMOOTH
        sntp_set_sync_mode(SNTP_SYNC_MODE_SMOOTH);
#endif
        esp_sntp_init();

        for (int tries = 1; tries <= NTP_MAX_SYNC_TRIES; tries++)
        {
            if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED)
                break;

            ESP_LOGD(TAG, "Waiting for system time to be set... (%d/%d)",
                     tries,
                     NTP_MAX_SYNC_TRIES);

            vTaskDelay(Delay::MilliSeconds(NTP_MAX_WAIT_MS));
        }
    }

    void SetResetWirelessLED(gpio_num_t gpioNum)
    {
        s_wifiResetLED = gpioNum;
    }

    void ResetWireless()
    {
        // First of all a note in NVS. A round that ends (and on battery switches the module off) or a choice in the menu
        // before Wi-Fi was initialised could stop the reset halfway: activation gone, network still there. The module
        // then did not show its QR code but tried to activate with a new secret, which the server refuses. With the note
        // the next start finishes the reset (Initialize).
        NVS::Set(NVS_NAMESPACE, NVS_KEY_WIFI_RESET, static_cast<int32_t>(1));

        // Blink LED if it is set.
        // When CONFIG_NFH_CUSTOM_GPIO is used, the default value will be GPIO_NUM_MAX.
        if (s_wifiResetLED != GPIO_NUM_MAX)
            BlinkLED(s_wifiResetLED, 5);

        ForgetActivation();
        ForgetNetwork();
        RoundTrace::Mark(RoundTrace::Restarting);
        esp_restart();
    }

    bool EnsureWifi(int maxWaitMs)
    {
        wifi_ap_record_t ap{};
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
            return true;
        if (!s_wifiStarted)
            return false; // still provisioning: the provisioning manager handles Wi-Fi
        if (s_skipWifiThisRound)
            return false; // on battery: not in this round (backoff); "Nu meten" lifts it
        ESP_LOGI(TAG, "Not connected to Wi-Fi before an upload: trying again.");
        esp_wifi_start(); // the radio may not have been started this round
        s_wifiConnectRetries = 0;
        xEventGroupClearBits(s_wifiEventGroup, WIFI_CONNECTED_EVENT | WIFI_DISCONNECTED_EVENT); // no stale bit
        esp_wifi_connect();
        auto bits = xEventGroupWaitBits(s_wifiEventGroup, WIFI_CONNECTED_EVENT | WIFI_DISCONNECTED_EVENT, pdFALSE,
                                        pdFALSE, Delay::MilliSeconds(maxWaitMs));
        bool connected = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
        ESP_LOGI(TAG, "Wi-Fi %s (bits %u).", connected ? "connected again" : "still not connected",
                 static_cast<unsigned>(bits));
        return connected;
    }

    bool HasExternalPower()
    {
        return OnMains();
    }

    bool UploadDeferred()
    {
        return s_deferUpload;
    }

    int64_t ScheduledUploadInterval_s()
    {
        return UploadPolicy::EffectiveUploadInterval(OnMains() ? UploadPolicy::POWER_UPLOAD_INTERVAL_S
                                                               : UploadPolicy::BATTERY_UPLOAD_INTERVAL_S,
                                                      Scheduler::ShortestInterval());
    }

    bool TimeSyncDueThisRound(time_t roundTime)
    {
        if (esp_sntp_enabled())
            return false; // synced this start already; SNTP itself syncs again every hour while the device stays on
        // Only in a round with Wi-Fi: on battery that is an upload round. At a fixed 00:00 UTC (the interval it had)
        // the round had no Wi-Fi on battery, so the clock was never synced there and the sync waited 20 s for nothing.
        if (!Scheduler::RunsThisRound(GenericTasks::UPLOAD_TASK_NAME, roundTime))
            return false;
        uint32_t last = 0;
        if (NVS::Get(NVS_NAMESPACE, NVS_KEY_NTP_AT, last) != ESP_OK || last == 0)
            return true;
        const time_t now = roundTime > 0 ? roundTime : time(nullptr);
        return now < static_cast<time_t>(last) || now - static_cast<time_t>(last) >= TIME_SYNC_EVERY_S;
    }

    bool TakeClockSkew(double &skew_s)
    {
        int32_t skew_ms = 0;
        if (NVS::Get(NVS_NAMESPACE, NVS_KEY_CLOCK_SKEW, skew_ms) != ESP_OK)
            return false;
        NVS::Erase(NVS_NAMESPACE, NVS_KEY_CLOCK_SKEW);
        skew_s = static_cast<double>(skew_ms) / 1000.0;
        return true;
    }

    void ReportIntervals()
    {
        const time_t now = time(nullptr);
        if (!ClockSynced(now))
            return; // the measurements would be dropped as implausible: next round
        const std::string current = IntervalsNow();
        std::string reported;
        if (NVS::Get(NVS_NAMESPACE, "reported_iv", reported) == ESP_OK && reported == current)
            return;
        ESP_LOGI(TAG, "Reporting intervals %s (last reported: %s).", current.c_str(),
                 reported.empty() ? "none" : reported.c_str());
        Measurements::Measurement::AddFormatter("measurement_interval__s", "%d");
        Measurements::Measurement::AddFormatter("upload_interval__s", "%d");
        Measurements::Measurement::AddFormatter("upload_offset__s", "%d");
        auto &queue = SecureUpload::Queue::GetInstance();
        queue.AddMeasurement(Measurements::Measurement("measurement_interval__s",
                                                       static_cast<int>(Scheduler::ShortestInterval()), now));
        queue.AddMeasurement(Measurements::Measurement("upload_interval__s", static_cast<int>(UploadIntervalNow_s()), now));
        queue.AddMeasurement(Measurements::Measurement("upload_offset__s", static_cast<int>(UploadPolicy::UPLOAD_OFFSET_S), now));
        NVS::Set(NVS_NAMESPACE, NVS_KEY_INTERVALS_WAITING, std::string("1"));
        NVS::Set(NVS_NAMESPACE, "reported_iv", current);
    }

    bool UploadDueThisRound(time_t roundTime)
    {
        if (!UploadFollowsSchedule())
            return true; // no schedule with power from outside, or no buffer on flash: every round
#ifdef M5STACK_COREINK
        // A start by hand (power button, reset, flashing) uploads; with power the module may then stay on, so only until
        // the first try. Waking by the timer from the sleep between rounds on USB is no start by hand.
        const bool timerWake = esp_reset_reason() == ESP_RST_DEEPSLEEP &&
                               esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
        if (!rtc_woken_by_alarm() && !timerWake && !s_uploadTried)
            return true;
        if (M5CoreInkSpecific::LastRoundOnBattery())
            return true; // it switches off after this round: send what waits, whatever the schedule or the backoff
#endif
        std::string reported;
        if (NVS::Get(NVS_NAMESPACE, "reported_fw", reported) != ESP_OK || reported != esp_app_get_description()->version)
            return true; // the server has not heard of this version yet (booted_fw, intervals)
        const time_t now = roundTime > 0 ? roundTime : time(nullptr);
        const auto state = LoadUploadState();
        const int64_t interval = ScheduledUploadInterval_s();
        // Changed intervals cannot wait for the schedule: after the power from outside is gone the app would still expect
        // an upload every round, and report missed uploads for hours. After a failure the backoff still applies.
        const bool early = SecureUpload::PersistentStore::GetInstance().Fill() >= 0.5 || IntervalsUnknownToServer();
        const bool due = UploadPolicy::IsUploadDue(now, state, ClockSynced(now), UtcOffsetAt(now), interval, early);
        ESP_LOGI(TAG, "Upload %s (last upload %lld s ago, %u failed, %u waiting).", due ? "now" : "later",
                 static_cast<long long>(state.lastUpload > 0 ? now - state.lastUpload : -1),
                 static_cast<unsigned>(state.failures),
                 static_cast<unsigned>(SecureUpload::PersistentStore::GetInstance().Pending()));
        return due;
    }

    void RecordUploadAttempt(bool success)
    {
        s_uploadTried = true;
        const time_t now = time(nullptr);
        auto before = LoadUploadState();
        auto after = UploadPolicy::AfterAttempt(before, success, now, UtcOffsetAt(now), ScheduledUploadInterval_s(),
                                                Scheduler::ShortestInterval());
        if (after.failures != before.failures)
            NVS::Set(NVS_NAMESPACE, NVS_KEY_UPLOAD_FAILURES, after.failures);
        if (after.nextRetry != before.nextRetry)
            NVS::Set(NVS_NAMESPACE, NVS_KEY_UPLOAD_RETRY, static_cast<uint32_t>(after.nextRetry));
        std::string waiting;
        if (success && NVS::Get(NVS_NAMESPACE, NVS_KEY_INTERVALS_WAITING, waiting) == ESP_OK && waiting == "1")
            NVS::Set(NVS_NAMESPACE, NVS_KEY_INTERVALS_WAITING, std::string("0"));
        if (!success)
            ESP_LOGW(TAG, "Upload failed (%u in a row); next try not before %lld s from now.",
                     static_cast<unsigned>(after.failures), static_cast<long long>(after.nextRetry - now));
    }

    bool UploadsFailing()
    {
        return UploadFailuresInARow() > 0;
    }

    uint32_t UploadFailuresInARow()
    {
        uint32_t failures = 0;
        if (NVS::Get(NVS_NAMESPACE, NVS_KEY_UPLOAD_FAILURES, failures) != ESP_OK)
            return 0;
        return failures;
    }

    time_t NextUploadMoment()
    {
        if (!UploadFollowsSchedule())
            return 0;
        const time_t now = time(nullptr);
        if (!ClockSynced(now))
            return 0;
        auto state = LoadUploadState();
        int64_t next = UploadPolicy::NextSlotAfter(now, UtcOffsetAt(now), ScheduledUploadInterval_s());
        if (state.failures > 0 && state.nextRetry > now && state.nextRetry < next)
            next = state.nextRetry;
        return static_cast<time_t>(next);
    }

    void RequestWifiAttempt()
    {
        s_deferUpload = false;
        s_skipWifiThisRound = false;
        s_reconnectDelay_s = RECONNECT_FIRST_S;
        NVS::Set(NVS_NAMESPACE, "wifi_skip", static_cast<uint32_t>(0));
        if (s_reconnectTimer != nullptr)
            esp_timer_stop(s_reconnectTimer);
        s_reconnectPending = false;
    }

    void BlinkLED(gpio_num_t gpioNum, int amount)
    {
        auto level = gpio_get_level(gpioNum);

        for (int i = 0; i < amount * 2; i++)
        {
            // Flip level
            level ^= 1;

            gpio_set_level(gpioNum, level);
            vTaskDelay(200 / portTICK_PERIOD_MS);
        }
    }

#ifdef M5STACK_COREINK
    namespace
    {
        /** The last overview as the device gave it (before the generic fields are filled in), for RefreshStatus. */
        std::mutex s_lastStatusMutex;
        Screen::Status s_lastStatus;
        time_t s_lastStatusTime = 0; // when the device gave it: the time of the measurement, for the header
        bool s_haveStatus = false;

        void DrawStatus(Screen::Status status, time_t measured);

        // The last overview, kept through deep sleep (on USB the module sleeps between rounds; RTC memory stays). A
        // wake by the wheel does not measure: closing its menu showed "Gekoppeld" instead of the overview, as if
        // the module had just been paired (4-12-2026). Fields joined by SEP. On battery the module is off between
        // rounds and RTC memory is lost, while switching it on by hand opens the menu without measuring (4-12-2026):
        // a copy in NVS gives that menu its overview back too. Written when the text changes, so at most once per
        // measurement: a few hundred bytes every 10 minutes, which the 48 KB NVS partition spreads over its pages.
        constexpr const char *NVS_SAVED_STATUS_KEY = "last_status";
        constexpr const char *NVS_SAVED_STATUS_TIME_KEY = "last_status_t";
        constexpr uint32_t SAVED_STATUS_MAGIC = 0x4E465353; // "NFSS"
        constexpr char SAVED_STATUS_SEP = '\x1e';
        RTC_DATA_ATTR uint32_t s_savedStatusMagic;
        RTC_DATA_ATTR int64_t s_savedStatusTime;
        RTC_DATA_ATTR char s_savedStatus[512];

        void SaveStatus(const Screen::Status &status, time_t measured)
        {
            std::string text;
            auto add = [&text](const std::string &field)
            {
                text += field;
                text += SAVED_STATUS_SEP;
            };
            add(status.date);
            add(status.wifiConnected ? "1" : "0");
            add(status.badge);
            add(status.device);
            add(std::to_string(status.battery));
            add(status.bigLabel);
            add(status.bigValue);
            add(status.bigUnit);
            add(std::to_string(status.tiles.size()));
            for (const auto &tile : status.tiles)
            {
                add(tile.first);
                add(tile.second);
            }
            add(status.footerLeft);
            add(status.footerRight);
            if (text.size() >= sizeof(s_savedStatus))
            {
                s_savedStatusMagic = 0; // too long to keep: closing a menu after a wheel wake shows the fallback text
                return;
            }
            const bool changed = s_savedStatusMagic != SAVED_STATUS_MAGIC || text != s_savedStatus;
            std::memcpy(s_savedStatus, text.c_str(), text.size() + 1);
            s_savedStatusTime = measured;
            s_savedStatusMagic = SAVED_STATUS_MAGIC;
            if (changed)
            {
                NVS::Set(NVS_NAMESPACE, NVS_SAVED_STATUS_KEY, text);
                NVS::Set(NVS_NAMESPACE, NVS_SAVED_STATUS_TIME_KEY, static_cast<uint32_t>(measured));
            }
        }

        bool RestoreStatus(Screen::Status &status, time_t &measured)
        {
            if (s_savedStatusMagic != SAVED_STATUS_MAGIC)
            {
                // After a power-off (battery): the copy in NVS.
                std::string text;
                uint32_t time = 0;
                if (NVS::Get(NVS_NAMESPACE, NVS_SAVED_STATUS_KEY, text) != ESP_OK ||
                    NVS::Get(NVS_NAMESPACE, NVS_SAVED_STATUS_TIME_KEY, time) != ESP_OK || text.empty() ||
                    text.size() >= sizeof(s_savedStatus))
                    return false;
                std::memcpy(s_savedStatus, text.c_str(), text.size() + 1);
                s_savedStatusTime = time;
                s_savedStatusMagic = SAVED_STATUS_MAGIC;
            }
            s_savedStatus[sizeof(s_savedStatus) - 1] = '\0';
            std::vector<std::string> fields;
            std::string field;
            for (const char *c = s_savedStatus; *c; c++)
            {
                if (*c == SAVED_STATUS_SEP)
                {
                    fields.push_back(field);
                    field.clear();
                }
                else
                    field += *c;
            }
            if (fields.size() < 11)
                return false;
            size_t i = 0;
            status.date = fields[i++];
            status.wifiConnected = fields[i++] == "1";
            status.badge = fields[i++];
            status.device = fields[i++];
            status.battery = std::atoi(fields[i++].c_str());
            status.bigLabel = fields[i++];
            status.bigValue = fields[i++];
            status.bigUnit = fields[i++];
            size_t tiles = std::strtoul(fields[i++].c_str(), nullptr, 10);
            if (fields.size() != 11 + 2 * tiles)
                return false;
            status.tiles.clear();
            for (size_t t = 0; t < tiles; t++, i += 2)
                status.tiles.emplace_back(fields[i], fields[i + 1]);
            status.footerLeft = fields[i++];
            status.footerRight = fields[i++];
            measured = static_cast<time_t>(s_savedStatusTime);
            return true;
        }
    } // namespace

    void DisplayStatus(Screen::Status status)
    {
        const time_t now = time(nullptr);
        {
            std::lock_guard<std::mutex> lock(s_lastStatusMutex);
            s_lastStatus = status;
            s_lastStatusTime = now;
            s_haveStatus = true;
            SaveStatus(status, now);
        }
        DrawStatus(status, now);
    }

    bool OverviewShown()
    {
        std::lock_guard<std::mutex> lock(s_lastStatusMutex);
        return s_haveStatus;
    }

    void RefreshStatus()
    {
        Screen::Status status;
        time_t measured = 0;
        bool haveStatus;
        {
            std::lock_guard<std::mutex> lock(s_lastStatusMutex);
            haveStatus = s_haveStatus;
            if (!haveStatus && RestoreStatus(s_lastStatus, s_lastStatusTime))
                haveStatus = s_haveStatus = true; // the overview from before the sleep or power-off (start by hand)
            if (haveStatus)
            {
                status = s_lastStatus;
                measured = s_lastStatusTime;
            }
        }
        if (haveStatus)
        {
            DrawStatus(status, measured);
            return;
        }
#ifdef M5STACK_COREINK
        // No overview yet: still leave the menu, or "terug" seems to do nothing. "Gekoppeld" only right after pairing.
        if (s_pairingShown)
            Screen::Instance().DisplayMessage(s_shortName.empty() ? std::string("Gekoppeld") : s_shortName,
                                    {"Gekoppeld.", "De eerste meting verschijnt hier binnen enkele minuten."}, "");
        else
            Screen::Instance().DisplayMessage(s_shortName.empty() ? std::string("Overzicht") : s_shortName,
                                    {"Het overzicht verschijnt bij de volgende meting."}, "");
#endif // M5STACK_COREINK
    }

    std::vector<std::string> MenuStatusLines()
    {
        std::vector<std::string> lines;
        lines.push_back(GetDeviceServiceName());
        // Compact like the header: "v1.2.0-rc.16" -> "1.2.0r16".
        std::string version = esp_app_get_description()->version;
        if (!version.empty() && version[0] == 'v')
            version.erase(0, 1);
        auto rc = version.find("-rc.");
        if (rc != std::string::npos)
            version.replace(rc, 4, "r");
        lines.push_back("Firmware " + version);
        auto badge = ServerBadge();
        lines.push_back("Server: " + (badge.empty() ? std::string("productie") : badge));
        // The stored network, also when the radio is off between rounds; the signal only when connected now.
        wifi_config_t config{};
        std::string ssid;
        if (esp_wifi_get_config(WIFI_IF_STA, &config) == ESP_OK)
            ssid = reinterpret_cast<const char *>(config.sta.ssid);
        wifi_ap_record_t ap{};
        bool associated = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
        lines.push_back("Wifi: " + (ssid.empty() ? std::string("onbekend") : ssid));
        if (associated)
            lines.push_back("Signaal: " + std::to_string(ap.rssi) + " dBm");
        else
        {
            auto clock = [](time_t t)
            {
                struct tm local;
                LocalTimeForScreen(t, local);
                char text[8];
                std::snprintf(text, sizeof(text), "%02d:%02d", local.tm_hour, local.tm_min);
                return std::string(text);
            };
            if (s_wifiLostAt > 0)
                lines.push_back("Wifi weg sinds " + clock(s_wifiLostAt));
            if (s_nextWifiAttemptAt > 0)
                lines.push_back("Nieuwe poging " + clock(s_nextWifiAttemptAt));
            else if (s_deferUpload && NextUploadMoment() > 0)
                lines.push_back("Volgende upload " + clock(NextUploadMoment()));
            else if (s_deferUpload)
                lines.push_back("Wifi uit tot upload");
            else if (s_skipWifiThisRound)
                lines.push_back("Zoekt minder vaak");
        }
        time_t last = SecureUpload::Queue::GetInstance().LastSuccessfulUpload();
        if (last > 0)
        {
            struct tm sent, today;
            LocalTimeForScreen(last, sent);
            LocalTimeForScreen(time(nullptr), today);
            lines.push_back("Verstuurd: " + LocalTime::SentNl(sent, today, today.tm_year + 1900 >= 2024));
        }
        else
            lines.push_back("Verstuurd: nog niet");
        // The last attempt, also from before a power-off (TODO #stall): when, and the HTTP status or why there was none.
        auto attempt = SecureUpload::Queue::GetInstance().LastAttempt();
        if (attempt.at > 0)
        {
            std::string result;
            if (attempt.status == 200)
                result = "ok";
            else if (attempt.status == SecureUpload::Queue::NO_WIFI)
                result = "geen wifi";
            else if (attempt.status >= 0)
                result = "code " + std::to_string(attempt.status);
            else
            {
                // e.g. ESP_ERR_HTTP_CONNECT -> HTTP_CONNECT: the screen is narrow.
                std::string name = esp_err_to_name(static_cast<esp_err_t>(attempt.error));
                if (name.rfind("ESP_ERR_", 0) == 0)
                    name = name.substr(8);
                result = name;
            }
            struct tm tried, today;
            LocalTimeForScreen(attempt.at, tried);
            LocalTimeForScreen(time(nullptr), today);
            lines.push_back("Poging: " + LocalTime::SentNl(tried, today, today.tm_year + 1900 >= 2024));
            lines.push_back("Resultaat: " + result);
        }
        uint32_t failures = UploadFailuresInARow();
        if (failures > 0)
            lines.push_back("Mislukt op rij: " + std::to_string(failures));
        lines.push_back("Onverzonden: " + std::to_string(SecureUpload::PersistentStore::GetInstance().Pending()));
        return lines;
    }

    void SwitchOff()
    {
        PowerOff();
    }

    std::vector<std::string> MenuBatteryLines()
    {
        BatteryMonitor::Reading battery;
        if (!M5CoreInkSpecific::GetBatteryReading(battery))
            return {"Nog niet gemeten"};
        auto comma = [](std::string text)
        {
            for (auto &c : text)
                if (c == '.')
                    c = ',';
            return text;
        };
        char text[32];
        std::vector<std::string> lines;
        std::snprintf(text, sizeof(text), "Spanning: %.2f V", battery.voltage);
        lines.push_back(comma(text));
        if (battery.soc >= 0)
            lines.push_back("Lading: " + std::to_string(static_cast<int>(battery.soc * 100 + 0.5)) + "%");
        lines.push_back(battery.usb ? "Voeding: ja" : "Voeding: nee");
        if (!battery.usb && battery.hours >= 0)
            lines.push_back("Nog: " + BatteryMonitor::HoursText(battery.hours));
        if (!battery.usb && battery.extraHours >= 0)
            lines.push_back("waarvan AAA: " + BatteryMonitor::HoursText(battery.extraHours));
        auto bbase = M5CoreInkSpecific::BatteryBaseDriver::GetStatus();
        if (bbase.present)
        {
            if (bbase.cells_V >= 0)
            {
                const char *kind = bbase.chemistry == BatteryBase::Chemistry::Alkaline ? "alkaline "
                                   : bbase.chemistry == BatteryBase::Chemistry::NiMH ? "NiMH "
                                                                                      : "";
                std::snprintf(text, sizeof(text), "AAA: %s%.2f V", kind, bbase.cells_V);
                lines.push_back(comma(text));
            }
            if (bbase.left_mAh >= 0)
                lines.push_back("AAA gegeven: " + std::to_string(static_cast<int>(bbase.used_mAh + 0.5)) + " mAh");
            if (bbase.charging)
                lines.push_back("Laadt: " + std::to_string(static_cast<int>(bbase.charge_A * 1000 + 0.5)) + " mA");
            else
                lines.push_back(bbase.action == BatteryBase::Action::Inhibit ? "Laadt: nee (USB)" : "Laadt: nee");
            lines.push_back("Laadbeurten: " + std::to_string(bbase.starts));
        }
        lines.push_back(M5CoreInkSpecific::GetBatteryBeep() ? "Piep bij bijna leeg: aan" : "Piep bij bijna leeg: uit");
        if (M5StackCoreInk::PowerOffFailures() > 0)
        {
            lines.push_back("Uitzetten mislukt: " + std::to_string(M5StackCoreInk::PowerOffFailures()) + "x");
            auto diagnostics = M5StackCoreInk::LastPowerOffDiagnostics();
            std::snprintf(text, sizeof(text), "RTC 0x%02X INT %s%s", diagnostics.rtcStatus2,
                          diagnostics.rtcIntActive ? "aan" : "uit", diagnostics.buttonPressed ? " knop" : "");
            lines.push_back(text);
            std::snprintf(text, sizeof(text), "Alarm over: %li s", static_cast<long>(diagnostics.alarmIn_s));
            lines.push_back(text);
        }
        return lines;
    }

    void ShowInfoQR()
    {
        // The campaign's information page as a QR code, for housemates and visitors. Without one, say so: leaving the
        // screen as it was made "Info" seem to do nothing.
        auto infoURL = GetInfoURL();
        if (infoURL.empty())
        {
            Screen::Instance().DisplayMessage("Info", {"Geen infopagina ingesteld voor dit onderzoek.", "Vraag de bewoner die meedoet."}, "Druk: terug");
            return;
        }
        Screen::Instance().SetInfoQRDetails(infoURL, QR_PADDING, POST_PROVISIONING_INFO_TEXT);
        Screen::Instance().DisplayInfoQR();
    }

    namespace
    {
    /** For "late" on the screen: the measurement interval (the shortest task interval). */
    int64_t MeasurementIntervalForScreen_s()
    {
        return static_cast<int64_t>(Scheduler::ShortestInterval());
    }

    /** The upload interval that applies now. */
    int64_t UploadIntervalForScreen_s()
    {
        return UploadIntervalNow_s();
    }

    void DrawStatus(Screen::Status status, time_t measured)
    {
        // Wi-Fi icon: connected to an access point now, or the last upload succeeded recently. The event bit
        // WIFI_CONNECTED_EVENT is no good here: the connect loops wait for it with clear-on-exit, so it is 0 right
        // after connecting and the icon showed "no Wi-Fi" all the time (20-11). Between uploads the radio is off, hence
        // also the last upload: not late yet (on battery one upload per few hours, TODO #batch) counts as connected.
        {
            wifi_ap_record_t ap{};
            bool associated = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
            time_t last = SecureUpload::Queue::GetInstance().LastSuccessfulUpload();
            time_t nowForWifi = time(nullptr);
            bool recentUpload = last > 0 && !UploadPolicy::IsUploadLate(nowForWifi, last, UploadIntervalForScreen_s(),
                                                                        MeasurementIntervalForScreen_s());
            status.wifiConnected = associated || recentUpload;
        }
        // The header shows the date, not a clock: the screen only refreshes with a measurement, so a time of day there
        // would suggest a live clock. The only time on the screen is that of the last upload, in the footer (18-11).
        time_t now = time(nullptr);
        struct tm today;
        LocalTimeForScreen(now, today); // the clock runs in UTC; people read local time
        bool synchronised = today.tm_year + 1900 >= 2024;

#ifdef CONFIG_NFH_PRESENCE_DETECTION
        // Persons: the smartphones that answered in the last Bluetooth scan, as the third tile (design B, 25-11).
        // Always there with presence detection: "-" before a smartphone is paired (or before the first scan), so the
        // tile does not look like "nobody home". Until 4-12-2026 (evening) it was left out without a paired smartphone, which
        // looked like a missing tile.
        {
            const int persons = PresenceDetection::LastOccupancy();
            const bool hasPersonTile = std::any_of(status.tiles.begin(), status.tiles.end(),
                                                   [](const auto &tile) { return tile.first == "icon:person"; });
            if (!hasPersonTile && status.tiles.size() < 3)
                status.tiles.emplace_back("icon:person", persons >= 0 ? std::to_string(persons) : std::string("-"));
        }
#endif // CONFIG_NFH_PRESENCE_DETECTION

        if (M5CoreInkSpecific::LastRoundOnBattery())
            return; // the last screen comes at the switch-off ("Batterij leeg"): no second refresh now

        // Battery: icon in the header; a warning in the footer when charging is needed soon; a full screen when the
        // battery is nearly or completely empty (e-ink keeps that image when the device stops).
        BatteryMonitor::Reading battery;
        bool haveBattery = M5CoreInkSpecific::GetBatteryReading(battery);
        if (haveBattery)
        {
            if (status.battery < 0)
                status.battery = battery.usb ? 5 : battery.charging ? 6 : battery.bars;
            // If switched on in the menu: a beep series every round while (nearly) empty, not at night (22-12-2026:
            // until then one series, which never came when the battery became nearly empty at night).
            if (synchronised && M5CoreInkSpecific::TakeBatteryBeep(today.tm_hour))
                Buzzer::Buzz(150, 3);
            if (battery.level == BatteryMonitor::Level::Critical)
            {
                Screen::Instance().DisplayMessage("Batterij bijna leeg",
                                        battery.extraHours >= 0
                                            ? std::vector<std::string>{"Vervang de AAA-batterijen", "of sluit de USB-voeding aan."}
                                            : std::vector<std::string>{"Sluit de USB-voeding aan.", "Het apparaat meet daarna gewoon verder."},
                                        "lading " + std::to_string(static_cast<int>(battery.soc * 100 + 0.5)) + "%");
                return;
            }
            if (battery.level == BatteryMonitor::Level::Empty)
            {
                Screen::Instance().DisplayMessage("Batterij leeg",
                                        battery.extraHours >= 0
                                            ? std::vector<std::string>{"Het apparaat stopt met meten.", "Vervang de AAA-batterijen of sluit de USB-voeding aan."}
                                            : std::vector<std::string>{"Het apparaat stopt met meten.", "Sluit de USB-voeding aan; daarna meet het vanzelf verder."},
                                        "");
                return;
            }
        }

        status.device = GetRoomName(); // not in the saved overview: it may change between measurements
        if (status.badge.empty())
            status.badge = ServerBadge().substr(0, 1); // "T": next to date and time the whole word does not fit
        if (status.date.empty() && synchronised)
        {
            // Date and time of the measurement shown (not now: a redraw after the menu keeps the measurement's time).
            struct tm measuredLocal = today;
            if (measured > 0)
                LocalTimeForScreen(measured, measuredLocal);
            // Ruler: "measured" (the header's time is the measurement's, the footer's cloud the upload's).
            status.date = "icon:measured " + LocalTime::MeasuredShortNl(measuredLocal, today, synchronised);
        }
        std::string batteryWarning = haveBattery ? BatteryMonitor::FooterText(battery) : "";
        if (status.footerLeft.empty() && !batteryWarning.empty())
        {
            status.footerLeft = batteryWarning;
            status.footerRight.clear(); // the warning gets the whole footer
        }
        else if (status.footerRight.empty() && M5CoreInkSpecific::BatteryBaseDriver::GetStatus().cellsEmpty)
        {
            // The BatteryBASE's cells are empty but the LiPo still lasts more than a day: a quiet hint, days before
            // the warning above, so there is time to buy cells. No beep, no full screen.
            status.footerRight = "AAA leeg";
        }
        if (status.footerLeft.empty())
        {
            auto pending = SecureUpload::PersistentStore::GetInstance().Pending();
            time_t lastUpload = SecureUpload::Queue::GetInstance().LastSuccessfulUpload();
            bool late = UploadPolicy::IsUploadLate(now, lastUpload, UploadIntervalForScreen_s(),
                                                   MeasurementIntervalForScreen_s());
            if (pending > 0 && late)
            {
                // Cloud with a stroke: the planned upload did not succeed; measurements wait on the device.
                status.footerLeft = "icon:not_uploaded " + std::to_string(pending) + " metingen";
                status.footerRight.clear(); // the warning gets the whole footer
            }
            else if (pending > 0)
            {
                // Measurements wait as planned (on battery: one upload per few hours): when the last upload was.
                struct tm local;
                LocalTimeForScreen(lastUpload, local);
                status.footerLeft = "icon:uploaded " + LocalTime::SentNl(local, today, synchronised);
            }
            else
                status.footerLeft = "icon:uploaded verstuurd"; // everything is on the server
        }
        Screen::Instance().DisplayStatus(status);
    }
    } // namespace
#endif // M5STACK_COREINK

    void SetRoomName(const std::string &room)
    {
        if (GetRoomName() != room) // written only when it changes
            NVS::Set(NVS_NAMESPACE, NVS_KEY_ROOM, room);
    }

    void SetDisplayOffset(const LocalTime::ServerOffset &offset)
    {
        if (!offset.valid)
            return;
        std::lock_guard<std::mutex> lock(s_displayOffsetMutex);
        if (offset == DisplayOffsetLocked())
            return; // unchanged: no NVS write (an upload every 10 minutes)
        s_displayOffset = offset;
        auto err = NVS::Set(NVS_NAMESPACE, "tz_offset", LocalTime::Serialize(offset));
        Error::CheckAppendName(err, TAG, "An error occured when setting NVS key tz_offset");
        ESP_LOGI(TAG, "Local time offset from the server: %s", LocalTime::Serialize(offset).c_str());
    }

    std::string GetServerHostname()
    {
        std::string host;
        if (NVS::Get(NVS_NAMESPACE, "server_host", host) == ESP_OK && !host.empty() && IsAllowedServer(host))
            return host;
        return NFH_SERVER_HOSTNAME;
    }

    int PostHTTPSToBackend(const std::string &endpoint,
                           HTTPUtil::buffer_t &dataSend,
                           HTTPUtil::headers_t &headersSend,
                           HTTPUtil::buffer_t &dataReceive,
                           HTTPUtil::headers_t &headersReceive,
                           bool useBearer = false)
    {
        std::string url = "https://" + GetServerHostname() + endpoint;

        esp_http_client_config_t config{};
        config.url = url.c_str();
        UseTrustedRoots(&config, isrg_root_pem_start);
        config.method = HTTP_METHOD_POST;
        config.transport_type = HTTP_TRANSPORT_OVER_SSL;
        config.is_async = false;
        config.timeout_ms = 60000; // test branch: 5 s by default

        headersSend["accept"] = "*/*";
        headersSend["Content-Type"] = "application/json";
        if (useBearer)
            headersSend["Authorization"] = "Bearer " + GetBearer();

        ESP_LOGD(TAG, "Sending data to backend with length: %d, data:\n%s", dataSend.size(), dataSend.c_str());

        ESP_LOGD(TAG, "Remaining heap space: %u", static_cast<unsigned>(esp_get_free_heap_size()));

        return HTTPUtil::HTTPRequest(config, headersReceive, dataReceive, headersSend, dataSend);
    }
} // namespace GenericESP32Firmware
