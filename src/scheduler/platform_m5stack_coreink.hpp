#pragma once

#include <cstdint>
#include <ctime>

#include <esp_err.h>

namespace M5StackCoreInk
{
    /**
     * Wait for the next measurement interval for platform M5STACK_COREINK.
     */
    void WaitUntilNextTaskTime(time_t nextTaskTime_s);

    /**
     * How often the device tried to switch itself off between rounds and was still running afterwards while the RTC INT
     * output or the power button held the power on (since the last start). Should stay 0: a device that does not switch
     * off uses about 14 times more. Still running with neither of these counts as USB power
     * (M5CoreInkSpecific::SetExternalPower), so a CoreInk that does not switch off for another reason (such as the
     * CH9102 batches before the GPIO1 fix) shows up as USB, not here.
     */
    uint32_t PowerOffFailures();

    /**
     * What held the power on at the last failed power-off (diagnostics, valid when PowerOffFailures() > 0).
     * The CoreInk power switch stays on while GPIO12 is high, USB is connected, the power button is pressed or the
     * BM8563 INT output is low (alarm or timer flag with its interrupt enabled).
     */
    struct PowerOffDiagnostics
    {
        uint8_t rtcStatus2 = 0;      // BM8563 control/status register 2 (AF 0x08, TF 0x04, AIE 0x02, TIE 0x01)
        bool rtcIntActive = false;   // INT low, read on GPIO19 (pulled up, diode to INT)
        bool buttonPressed = false;  // power button low on GPIO27
        int32_t alarmIn_s = -1;      // seconds from RTC time to the alarm's hour:minute; see rtc_alarm_in_seconds()
    };
    PowerOffDiagnostics LastPowerOffDiagnostics();

    /**
     * Call early at start, after the RTC and the battery reading: a wake from the deep sleep that follows a power-off
     * means the power stayed on (USB: M5CoreInkSpecific::SetExternalPower; RTC INT or power button: PowerOffFailures).
     */
    void CheckWakeFromPowerOff();
} // namespace M5StackCoreInk
