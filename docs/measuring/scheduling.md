# Scheduling

The scheduler runs the tasks of your firmware in *rounds*: at each task time it starts every task that is due, waits until they are all done, and then waits for the next task time, switching the device off in between when that saves energy.

## Task time

Task times are whole multiples of a task's interval in Unix time, so a task with a 10-minute interval runs at minute 0, 10, 20, … of every hour, on every device at the same clock times. A round's task time is the *current task time*: [measurements](measuring.md#creating-and-timestamping-a-measurement) get it as their timestamp. `Scheduler::GetCurrentTaskTime()` returns it.

## Intervals

| Interval | Name |
|---|---|
| 1 minute | `MINUTES_1` |
| 2 minutes | `MINUTES_2` |
| 5 minutes | `MINUTES_5` |
| 10 minutes | `MINUTES_10` |
| 15 minutes | `MINUTES_15` |
| 30 minutes | `MINUTES_30` |
| 1 hour | `HOURS_1` |
| 2 hours | `HOURS_2` |
| 6 hours | `HOURS_6` |
| 12 hours | `HOURS_12` |
| 24 hours | `HOURS_24` |
| 48 hours | `HOURS_48` |
| 1 week | `WEEK_1` |

The shortest interval of the tasks without a [run condition](#run-conditions) is the device's *measurement interval* (`Scheduler::ShortestInterval()`, 600 s for the living room module). The device reports it as `measurement_interval__s`.

Shorter intervals cost more energy: on battery, every round wakes the device, and its sensors need time to measure.

## Adding tasks and starting the scheduler

```cpp title="Adding a task and starting the scheduler"
#include <scheduler.hpp>

Scheduler::AddTask(ExampleTask,      // (1)!
                   "Example task",   // (2)!
                   4096,             // (3)!
                   nullptr,          // (4)!
                   1,                // (5)!
                   Scheduler::Interval::MINUTES_10); // (6)!

GenericESP32Firmware::Initialize(DEVICE_TYPE_NAME);
Scheduler::Start();
```

1. Task function (see [measurement tasks](running-tasks.md)).
2. Task name: unique; also used by `GetTask` and `SetRunCondition`.
3. Stack size in bytes.
4. Parameters for the task (`Scheduler::GetParams(taskInfo)`).
5. FreeRTOS priority.
6. Interval.

Add all tasks before `Scheduler::Start()`. On the CoreInk, the device measures at once after the power button, a reset or flashing, and then follows the task times.

## Run conditions

A task can get a function that decides per round whether it runs, instead of its interval:

```cpp
Scheduler::SetRunCondition("Upload task", GenericESP32Firmware::UploadDueThisRound);
```

The generic upload task uses this to upload at the clock times of the upload schedule on battery and every round on mains power (see [Uploading](uploading.md#when-the-device-uploads)). `Scheduler::RunsThisRound(name, time)` tells whether a task will run in a round, so that code before the round (such as starting Wi-Fi) can skip work that is not needed.

## Measuring now

`Scheduler::RequestRunNow()` runs all tasks at once, without waiting for the next task time; the CoreInk's device menu uses it for *Nu meten*. If a round is running, the next round starts right after it. The regular task times do not change.

## Between rounds

What the device does until the next task time depends on the board:

* **ESP32DEV**: it stays on and waits.
* **M5Stack CoreInk** (`M5STACK_COREINK`): when the next round is more than about 10 seconds away, it sets the alarm of its real-time clock (BM8563) to the next task time, lets the screen finish, and cuts its own power (GPIO12 low). On battery the device is then really off and draws almost nothing; the clock alarm switches it on again for the next round. When something keeps the power on (USB), the ESP32 goes into deep sleep instead: a timer wakes it shortly before the next round, and a press on the dial wakes it to open the device menu.

The CoreInk also guards its rounds: a safety alarm is set at the start of each round, so a hang cannot leave it off for good, and a round that does not finish in time restarts the device, which then reports the stage it got stuck in as `prev_round_stage`.

## Scheduler API

| Function | Use |
|---|---|
| `Scheduler::GetName(taskInfo)` | name of the running task |
| `Scheduler::GetParams(taskInfo)`, `GetParams<T>(taskInfo)` | parameters given to `AddTask` |
| `Scheduler::GetID(taskInfo)` | id of the running task |
| `Scheduler::WaitForOtherTasks(taskInfo)` | block until the other tasks of this round are done (the upload task uses this to upload last) |
| `Scheduler::RequestRestart()` | restart once the round is done |
| `Scheduler::RunAll()` | run all tasks once and wait (tests) |
