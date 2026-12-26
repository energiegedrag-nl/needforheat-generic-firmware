#pragma once

#include <cstdint>

/**
 * Breadcrumbs and a watchdog for a measurement round, kept in NVS so they survive the power cut.
 *
 * On battery a CoreInk that hangs or restarts in the middle of a round switches off (or stays on, hung): there is no
 * serial log and the screen keeps its last image. Each round writes how far it came; the next start reads it, and the
 * heartbeat reports it (prev_round_stage) when the previous start did not end its round. Values: see Stage. A task
 * that did not finish within the scheduler's timeout is TaskTimeoutBase + its task id; a start that hung elsewhere and
 * was restarted by the round watchdog is WatchdogBase + the stage it hung after.
 */
namespace RoundTrace
{
    enum Stage : int32_t
    {
        None = 0,
        Boot = 1,           // Initialize() started
        Wireless = 2,       // Wi-Fi started (provisioned)
        Ready = 3,          // activated, initialisation done
        TasksStarted = 4,   // the scheduler started this round's tasks
        TasksDone = 5,      // the upload task: all other tasks finished
        BluetoothDone = 6,  // the upload task: Bluetooth (presence detection) finished
        Uploaded = 7,       // the upload returned
        RoundEnded = 8,     // all tasks finished: wait for the next round
        PoweringOff = 9,    // CoreInk: alarm, screen and power switch for the power-off (watchdog armed)
        ExternalPower = 10, // CoreInk: still running after the power-off (USB): waiting for the next round
        AlarmNotSet = 11,   // CoreInk: the RTC alarm read back wrong twice before the power-off
        SwitchedOff = 12,   // CoreInk: switched off on purpose (power button, no pairing in time): not an early end
        Restarting = 13,    // restarted on purpose after a round (firmware update) or from the menu: not an early end
        TaskTimeoutBase = 100,
        WatchdogBase = 200,
    };

    /** Read the previous start's last stage (once, at boot, after NVS::Initialize) and record Boot. */
    void Begin();

    /**
     * Record that this start reached a stage. TasksStarted arms the round watchdog; RoundEnded and ExternalPower disarm
     * it, PoweringOff arms it briefly (the power-off itself must not hang either).
     */
    void Mark(int32_t stage);

    /**
     * Restart the device when the round has not ended within timeout_s: a hang then costs one round instead of the
     * rest of the battery (a hung CoreInk holds its own power on). Re-armed by Mark(TasksStarted).
     */
    void ArmWatchdog(uint32_t timeout_s);

    /** The last stage of the previous start; None when it is unknown. */
    int32_t Previous();

    /** True when the previous start ended somewhere other than at the end of a round. */
    bool PreviousEndedEarly();
} // namespace RoundTrace
