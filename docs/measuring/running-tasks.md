# Measurement tasks

The [scheduler](scheduling.md) runs *tasks*. The library brings generic tasks; your firmware adds a task per sensor.

## Generic tasks

`GenericTasks::AddTasksToScheduler()` adds:

| Task | Interval | What it measures or does |
|---|---|---|
| Heartbeat | 10 minutes | `heartbeat`: a counter that counts up within one start of the ESP32 |
| Battery voltage (CoreInk only) | 10 minutes | `battery_voltage__V`, `battery_soc__0` and, on battery, `battery_remaining__h`; with a BatteryBASE also `bbase_cells__V`, `bbase_charge__A`, `bbase_starts` |
| Time sync (CoreInk only) | 24 hours | sets the clock and the real-time clock chip over NTP |
| Presence detection (if enabled) | 10 minutes | `occupancy__p` and `onboarded__p`, see [Presence detection](../deploying/presence-detection.md) |
| OTA firmware update (if enabled) | 6 hours; on battery once a day, above 3.75 V; on the CoreInk also with *Nu meten* in the device menu, which then shows the result | checks the device repository's latest GitHub release and installs a newer version; reports `new_fw` |
| Upload | its own [run condition](scheduling.md#run-conditions) | sends the queue to the server, after all other tasks of the round; see [Uploading](uploading.md) |

Besides these tasks the library itself adds, at the right moments:

* `booted_fw` (the firmware version) at the first start of a new version, after a USB flash and after an over-the-air update;
* `measurement_interval__s`, `upload_interval__s` and `upload_offset__s` at the first start and whenever they change (the upload interval also when power from outside comes or goes), so that the server and the app know what to expect from this device;
* on the CoreInk, diagnostics only when something went wrong: `prev_round_stage` (where an earlier round got stuck), `prev_reset_reason` (the reset that ended it, as ESP-IDF's `esp_reset_reason_t`: 1 power-on, 3 restart by the firmware, 4 crash, 5 to 7 watchdog, 9 brownout), `power_off_failures` (the power stayed on when the device tried to switch off) and `rtc_status2`, `rtc_int`, `rtc_alarm_in__s` (the state of the real-time clock alarm).

### Heartbeat

On a device that switches off between rounds, every round is a new start, so `heartbeat` is 1 in every round. A heartbeat that counts up on battery means the device did not switch off; on mains power (USB) it counts up as long as the device runs.

### Battery

The CoreInk's battery task derives the state of charge from the voltage with a table measured on the CoreInk's own battery, and the hours left from the energy use per hour of the firmware. The screen and the device menu (*Batterij*) show warnings before the battery runs out, and, if the participant turns on *Batterijpiep* in the menu, the device also beeps every round while the battery is nearly empty (from about 3.65 V), between 8 and 21 h local time. With an M5Stack BatteryBASE attached the task also reports its cell voltage and charge current.

## Writing a task

A task is a FreeRTOS task with these rules:

1. It takes `void *taskInfo` and returns nothing. `taskInfo` is not the parameter you gave to `AddTask`: get that with `Scheduler::GetParams(taskInfo)`.
2. It must return: no endless loops. The round ends when all its tasks returned, and on battery the device can only switch off then.
3. It should be short. Every second it runs costs battery. A sensor that needs a warm-up should be started early in the task and read as late as possible, rather than kept on between rounds.
4. It must not depend on Wi-Fi: on battery most rounds have no Wi-Fi at all (see [Uploading](uploading.md)).

```cpp title="Example: a task that measures a counter"
#include <scheduler.hpp>
#include <measurements.hpp>
#include <secure_upload.hpp>

void ExampleTask(void *taskInfo)
{
    Measurements::Measurement::AddFormatter("example", "%d");

    static int exampleValue = 0;
    exampleValue++;

    // No timestamp: the measurement gets the current task time.
    Measurements::Measurement exampleMeasurement("example", exampleValue);
    SecureUpload::Queue::GetInstance().AddMeasurement(exampleMeasurement);
}
```

Add it in `app_main()` before `GenericESP32Firmware::Initialize()`:

```cpp
Scheduler::AddTask(ExampleTask, "Example task", 4096, nullptr, 1, Scheduler::Interval::MINUTES_10);
GenericTasks::AddTasksToScheduler();
```

The `SCD41Task` of the [living room module](https://github.com/energiegedrag-nl/needforheat-living-room-module-firmware) is a complete example with a real sensor (single-shot measurement, error handling, three properties).

## Device menu (CoreInk)

On the CoreInk the dial opens a menu: *Status*, *Batterij*, *Batterijpiep*, *Nu meten*, *Scherm verversen*, *Info*, *Wifi opnieuw*, *Uitzetten*, *Herstarten*, and *Smartphones* with presence detection. Once the menu runs, the power button and the button on top only open it (also when held); before provisioning, without a menu, the power button held for 10 s switches off and the button on top held for 10 s resets Wi-Fi. Your firmware can add lines to the *Status* page with `DeviceMenu::AddStatusLine()`, and a deliberate action that is only possible before provisioning (such as calibrating a sensor outdoors) with `GenericESP32Firmware::SetPreProvisioningAction()`.
