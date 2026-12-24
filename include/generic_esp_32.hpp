#pragma once

#include <string>
#include <vector>
#include <util/local_time.hpp>

#include <driver/gpio.h>

#include <util/http_util.hpp>
#ifdef M5STACK_COREINK
#include <util/screen.hpp>
#endif

// API path prefix of the NeedForHeat server. Default "/v3", the current server API.
// Servers that still publish the device endpoints under /v2 can be reached with:
//   build_flags = '-D CONFIG_NFH_API_PREFIX="/v2"'
#ifndef CONFIG_NFH_API_PREFIX
#define CONFIG_NFH_API_PREFIX "/v3"
#endif
constexpr const char *ENDPOINT_VARIABLE_UPLOAD = CONFIG_NFH_API_PREFIX "/upload";
constexpr const char *ENDPOINT_FIXED_INTERVAL_UPLOAD = CONFIG_NFH_API_PREFIX "/device/measurements/fixed-interval"; // Deprecated.
constexpr const char *ENDPOINT_DEVICE_ACTIVATION = CONFIG_NFH_API_PREFIX "/device/activate";
// The campaign's information page for the "Info" QR code (server: POST /device/info with the device token).
constexpr const char *ENDPOINT_DEVICE_INFO = CONFIG_NFH_API_PREFIX "/device/info";

namespace GenericESP32Firmware
{
    /**
     * Initialize generic ESP32 firmware.
     *
     * The firmware enables provisioning with the 'warmtewachter' app
     * and sending measurement data to the NeedForHeat server API.
     *
     * @param deviceTypeName Name of a valid device type.
     */
    void Initialize(const std::string &deviceTypeName);

    /**
     * Short name of the device for people, e.g. "Woonkamer" or "P1-lezer": at most about 9 characters, shown in the
     * header of the provisioning screen next to the firmware version (a box can hold several CoreInks, each for its
     * own sensor or BASE). The same short name as in needforheat-manuals (devices/<type>/short_names.json). Dutch, the
     * default language of campaigns: before activation the device does not know its campaign. Call before Initialize.
     */
    void SetShortName(const std::string &shortName);

    /** Deprecated: use SetShortName. */
    inline void SetDisplayName(const std::string &displayName) { SetShortName(displayName); }

    /**
     * Get the device's service name; prefixe and last 3 octets of Wi-Fi MAC-address.
     *
     * @returns The device's service name.
     */
    std::string GetDeviceServiceName();

    /**
     * Initialize time synchronization via NTP and sync with internal clock.
     *
     * This will sync every hour by default, controlled by CONFIG_LWIP_SNTP_UPDATE_DELAY.
     */
    void InitializeTimeSync();

    /**
     * Configure the LED to blink when ResetWireless() is called.
     * 
     * This function only needs to be called when using CONFIG_NFH_CUSTOM_GPIO.
     * The GPIO will NOT be configured for you.
     * 
     * @param gpioNum LED GPIO.
     */
    void SetResetWirelessLED(gpio_num_t gpioNum);

    /**
     * Reset wireless settings and delete the bearer to force re-activation.
     */
    void ResetWireless();

    /**
     * Make sure Wi-Fi is connected before an upload: when it is not, try to connect again (a fresh round of retries)
     * and wait up to maxWaitMs. Returns whether it is connected. Without this a device that stays on (USB power)
     * gave up after 10 quick retries when its network went away, and never connected again until a restart (21-11).
     */
    bool EnsureWifi(int maxWaitMs = 20 * 1000);

    /** "Nu meten" in the device menu: try Wi-Fi in this round even when the battery backoff would skip it. */
    void RequestWifiAttempt();

    /**
     * True in a round on battery between upload moments (TODO #batch): no Wi-Fi, no upload; the measurements wait in
     * the persistent buffer. RequestWifiAttempt ("Nu meten") ends it.
     */
    bool UploadDeferred();

    /** Whether there is power from outside (USB, or a device's own charger). */
    bool HasExternalPower();

    /**
     * Queue measurement_interval__s, upload_interval__s and upload_offset__s when they differ from the last report: at the
     * first start, and when the upload interval changes because power from outside comes or goes. Called before an upload.
     */
    void ReportIntervals();

    /**
     * Run condition of the upload task (Scheduler::SetRunCondition). With power from outside every round, or at the
     * clock times of NFH_POWER_UPLOAD_INTERVAL_S. On battery at the clock
     * times of the upload schedule (UploadPolicy), plus: a start by hand, a firmware version the server has not heard
     * of, a buffer half full; after a failed upload a retry after 1, 2, 4, 8 ... rounds, at most up to the next upload
     * moment.
     */
    bool UploadDueThisRound(time_t roundTime);

    /**
     * Run condition of the time sync task: once per start in a round with Wi-Fi (on battery an upload round), and on
     * battery at most once every 23 hours (the RTC keeps the time between rounds).
     */
    bool TimeSyncDueThisRound(time_t roundTime);

    /**
     * The correction (s, positive: the clock was behind) of the last NTP sync that was not reported yet, as property
     * clock_skew__s; false when there is none. Clears it.
     */
    bool TakeClockSkew(double &skew_s);

    /** The upload task tried to upload: keep the result for the retry backoff (NVS). */
    void RecordUploadAttempt(bool success);

    /** True after a failed upload until the next successful one. */
    bool UploadsFailing();

    /** Failed upload attempts since the last successful one (kept in NVS). */
    uint32_t UploadFailuresInARow();

    /** The upload interval of the schedule, for battery or for power from outside as it is now (TODO #batch), checked against the measurement interval. */
    int64_t ScheduledUploadInterval_s();

    /** When the next upload is planned (0: every round, or the clock is not known), for the screen. */
    time_t NextUploadMoment();

    /**
     * Blink an LED on the device.
     *
     * @param gpioNum GPIO number where LED is connected.
     * @param amount Amount of times to flash the LED.
     */
    void BlinkLED(gpio_num_t gpioNum, int amount);

    /**
     * Host name of the server this device uploads to: the one chosen during provisioning (if allowed),
     * else the one built into the firmware.
     */
    std::string GetServerHostname();

    /**
     * Local time offset for what the screen shows, as the server sent it with the last upload. Stored in NVS only
     * when it changed. Until the first one arrives, the built-in Dutch rule applies (LocalTime).
     */
    void SetDisplayOffset(const LocalTime::ServerOffset &offset);

    /** The room the device is in, from the server, for the overview; empty: none. Stored in NVS when it changes. */
    void SetRoomName(const std::string &room);

#ifdef M5STACK_COREINK
    /**
     * Show the overview screen on the e-ink display (see Screen::Status), e.g. after each measurement.
     * Fills in what the generic firmware knows: Wi-Fi state, the date, a TEST badge for a test server and,
     * when footerLeft is empty, the time of the last upload or the number of measurements not sent yet.
     */
    void DisplayStatus(Screen::Status status);

    /** A message screen (title, wrapped paragraphs, footer), e.g. for progress of a device action. */
    void DisplayMessage(const std::string &title, const std::vector<std::string> &paragraphs, const std::string &footer);

    /**
     * A deliberate action that is only possible **before provisioning**, e.g. calibrating a sensor outdoors.
     * On the provisioning screen: hold the dial pressed for 5 s (GPIO 38), read the question, and turn the dial down
     * (GPIO 39) within 30 s to confirm. A hint to unplug on (apparent) USB power (the action is meant for battery power, e.g. in a box
     * outdoors, not at a computer). During the action the provisioning power-off timeout is paused; afterwards the
     * provisioning screen returns. run() is called in its own task and may take long (it shows its own progress with
     * DisplayMessage). Not shown on the screen: participants receive provisioned devices and cannot reach it.
     * Call before Initialize.
     */
    void SetPreProvisioningAction(const std::string &title, const std::string &question, void (*run)());

    /** Draw the last overview again with fresh upload state (called after each upload); nothing before the first. */
    void RefreshStatus();

    /** The device gave an overview in this start (DisplayStatus): RefreshStatus then redraws it, not a message. */
    bool OverviewShown();

    /** Lines of the Status page of the device menu (DeviceMenu): name, firmware, server, Wi-Fi, uploads. */
    std::vector<std::string> MenuStatusLines();

    /** Lines of the Batterij page of the device menu: voltage, charge, power supply, hours left. */
    std::vector<std::string> MenuBatteryLines();

    /** The info QR code (link to the manual) on the screen, for "Info" in the device menu. */
    void ShowInfoQR();

    /**
     * Switch off on purpose, for "Uitzetten" in the device menu: no RTC alarm, a long beep, the info QR code; the module
     * stays off until the power button is pressed, also on USB. Does not return.
     */
    void SwitchOff();
#endif

    /**
     * Send an HTTPS POST request to the backend API.
     *
     * @param endpoint API endpoint.
     * @param dataSend Data to send in the POST request.
     * @param headersSend Headers to send in the POST request.
     * @param dataReceive Response data from the POST request.
     * @param headersReceive Response headers from the POST request.
     * @param useBearer Optional parameter (default true) to use bearer or not.
     *
     * @returns HTTP status code.
     */
    int PostHTTPSToBackend(const std::string &endpoint,
                           HTTPUtil::buffer_t &dataSend,
                           HTTPUtil::headers_t &headersSend,
                           HTTPUtil::buffer_t &dataReceive,
                           HTTPUtil::headers_t &headersReceive,
                           bool useBearer);
} // namespace GenericESP32Firmware
