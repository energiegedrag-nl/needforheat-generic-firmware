#ifndef OTA_FIRMWARE_UPDATER_HPP
#define OTA_FIRMWARE_UPDATER_HPP

#include <string>

namespace OTAFirmwareUpdater
{
    using update_available_t = std::pair<bool, std::string>;

    /**
     * Set the update check and download location.
     *
     * @param org GitHub organisation name.
     * @param repo GitHub repository name.
     * @param fileName Name of the GitHub release asset to download.
     */
    void SetLocation(const char *org, const char *repo, const char *fileName);

    /**
     * Start the OTAFirmwareUpdater task.
     */
    void Start();

    /**
     * OTA Firmware Updater task.
     *
     * This is the FreeRTOS task that can be started.
     */
    void OTAFirmwareUpdaterTask(void *pvParams);

    /**
     * Check for a new version and install it, at most once per 6 hours; on battery once a day, when it is charged
     * well enough. Waits until that is done; call it at the end of a round, while Wi-Fi is on.
     */
    void CheckIfDue();

    /**
     * The next CheckIfDue() checks whatever the time of the last check, and shows on the screen what came of it ("Nu
     * meten" in the device menu): so a helpdesk can have a device updated while somebody is standing beside it.
     */
    void RequestCheck();

    /**
     * Check for new firmware versions and install if found.
     */
    void Check();

    /**
     * At boot: report the version when it was just installed, or that an update failed (the bootloader went back to the
     * previous version).
     */
    void CheckUpdateFinishedSuccessfully();

    /**
     * Keep a version that was just installed. Called by the scheduler at the end of a round: a new version that crashes,
     * hangs or restarts before that is replaced by the previous one at the next start. Does nothing otherwise.
     */
    void ConfirmUpdate();

    /**
     * Log firmware version to the NeedForHeat server.
     * 
     * @param propertyName The name of the property. Can be "booted_fw" or "new_fw".
     * @param version The version as a string.
     */
    void LogFirmwareToBackend(const std::string propertyName, const std::string &version);
} // namespace OTAFirmwareUpdater

#endif // OTA_FIRMWARE_UPDATER_HPP
