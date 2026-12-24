#pragma once

#include <util/battery_monitor.hpp>

namespace M5CoreInkSpecific
{
    /**
     * Battery voltage task.
     *
     * Measures the battery voltage and adds it to the secure upload queue (battery_voltage__V), together with the
     * estimated state of charge (battery_soc__0) and, on battery, the estimated hours left (battery_remaining__h).
     * On battery also the resting voltage read at boot (battery_voltage_boot__V).
     * With a BatteryBASE also its cell voltage, charge current and number of charges started (bbase_*).
     */
    void BatteryVoltageTask(void *taskInfo);

    /**
     * Measure the resting voltage at boot, before Wi-Fi is switched on (call once, early in Initialize).
     * On battery the CoreInk switches off between rounds, so this runs every round with the radio still off.
     */
    void BatteryAtBoot();

    /**
     * This round is the last on this charge (BatteryMonitor::SwitchOffDue, decided at boot): it uploads, and then the
     * module switches off without an alarm. False on external power.
     */
    bool LastRoundOnBattery();

    /**
     * The device tried to switch itself off and is still running, with nothing else holding the power on (RTC INT
     * inactive, button released): USB feeds it, also when the voltage stays below the USB threshold. From now until
     * the next start: no hours left, no learning, and a BatteryBASE does not charge while awake.
     */
    void SetExternalPower();

    /**
     * The device firmware has its own charger for the cell (the P1 port on a P1-BASE) and tells whether that one can
     * charge now. Kept in NVS, so the decisions at the next start know it. While true it counts as external power: no
     * hours left, no warning, no switch-off at a low battery, an upload every round, and a BatteryBASE does not charge.
     * The module still switches off between rounds. Call it every round; NVS is only written when it changes.
     */
    void SetOtherCharger(bool canCharge);

    /**
     * Call before GenericESP32Firmware::Initialize when the device firmware will call SetOtherCharger. Until its first
     * call after a full erase nobody knows whether that charger can charge: the hours left are then not uploaded.
     * Without this the first round after pairing said "a few hours left" and the app asked for USB, while the meter had
     * just started to charge (P1-BASE, 23-12-2026).
     */
    void ExpectOtherCharger();

    /** True after SetExternalPower (until the next start). */
    bool ExternalPower();

    /** The latest battery reading (see BatteryMonitor::Reading); false before the first measurement. */
    bool GetBatteryReading(BatteryMonitor::Reading &reading);

    /**
     * Expected energy use per hour on battery (J/h), for the estimate of the hours left. Default 26.2 J/h, from the
     * discharge of December 2026 of a living room module that switches off between rounds (BatteryMonitor::Model). The firmware corrects it while running on battery
     * (BatteryMonitor::Update), so set it only for a device type that clearly uses less or more.
     */
    void SetBatteryUsePerHour(double joulesPerHour);

    /** Beep when the battery becomes nearly empty (level Critical)? Off by default; kept in NVS, set in the device menu. */
    bool GetBatteryBeep();
    void SetBatteryBeep(bool on);

    /**
     * Beep now? True when the beep is on and BatteryMonitor::BeepDue says so at this local hour; the caller beeps, and
     * asks only when the clock is set.
     */
    bool TakeBatteryBeep(int localHour);
} // namespace M5CoreInkSpecific
