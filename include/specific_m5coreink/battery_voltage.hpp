#pragma once

#include <util/battery_monitor.hpp>

namespace M5CoreInkSpecific
{
    /**
     * Battery voltage task.
     *
     * Measures the battery voltage and adds it to the secure upload queue (battery_voltage__V), together with the
     * estimated state of charge (battery_soc__0) and, on battery, the estimated hours left (battery_runtime__h).
     */
    void BatteryVoltageTask(void *taskInfo);

    /**
     * Measure the resting voltage at boot, before Wi-Fi is switched on (call once, early in Initialize).
     * On battery the CoreInk switches off between rounds, so this runs every round with the radio still off.
     */
    void BatteryAtBoot();

    /** The latest battery reading (see BatteryMonitor::Reading); false before the first measurement. */
    bool GetBatteryReading(BatteryMonitor::Reading &reading);

    /**
     * Expected energy use per hour on battery (J/h), for the estimate of the hours left. Default 34 J/h, from the
     * Brains4Buildings test of a living room module that switches off between rounds (BatteryMonitor::Model). The firmware corrects it while running on battery
     * (BatteryMonitor::Update), so set it only for a device type that clearly uses less or more.
     */
    void SetBatteryUsePerHour(double joulesPerHour);

    /** Beep when the battery becomes nearly empty (level Critical)? Off by default; kept in NVS, set in the device menu. */
    bool GetBatteryBeep();
    void SetBatteryBeep(bool on);

    /**
     * True once after the battery became nearly empty (level Critical), when the beep is on. The caller beeps, and
     * decides whether it is a good moment (not at night).
     */
    bool TakeBatteryBeep();
} // namespace M5CoreInkSpecific
