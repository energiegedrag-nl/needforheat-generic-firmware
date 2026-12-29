#include <generic_tasks.hpp>

#include <esp_system.h>

#include <scheduler.hpp>
#include <measurements.hpp>
#include <secure_upload.hpp>
#include <generic_esp_32.hpp>
#include <util/round_trace.hpp>
#include <util/upload_policy.hpp>

#ifdef M5STACK_COREINK
#include <specific_m5coreink/battery_voltage.hpp>
#include "../scheduler/platform_m5stack_coreink.hpp"
#endif // M5STACK_COREINK

#ifdef CONFIG_NFH_PRESENCE_DETECTION
#include <phone_sync.hpp>
#include <presence_detection.hpp>
#endif // CONFIG_NFH_PRESENCE_DETECTION

#ifdef CONFIG_NFH_OTA_FIRMWARE_UPDATE
#include <ota_firmware_updater.hpp>
#endif // CONFIG_NFH_OTA_FIRMWARE_UPDATE

namespace GenericTasks
{
	namespace
	{
		auto secureUploadQueue = SecureUpload::Queue::GetInstance();
	} // namespace

	void UploadTask(void *taskInfo)
	{
		auto taskName = Scheduler::GetName(taskInfo).c_str();

		ESP_LOGD(taskName, "Waiting for the other tasks to finish.");

		// Calling WaitforOtherTasks will block this task
		// until the other tasks have finished.
		Scheduler::WaitForOtherTasks(taskInfo);
		RoundTrace::Mark(RoundTrace::TasksDone);

#ifdef CONFIG_NFH_PRESENCE_DETECTION
		PresenceDetection::WaitIfBluetoothActive();
#endif // CONFIG_NFH_PRESENCE_DETECTION
		RoundTrace::Mark(RoundTrace::BluetoothDone);

		// On battery Wi-Fi stays off in rounds without an upload. A device that stays on (mains since this start, or a
		// round whose power-off failed) can reach an upload moment in a later round: start Wi-Fi for it.
		if (GenericESP32Firmware::UploadDeferred())
			GenericESP32Firmware::RequestWifiAttempt();

		// Here, after the other tasks: they find out whether there is power from outside (a smart meter that charges).
		GenericESP32Firmware::ReportIntervals();

		secureUploadQueue.Upload();
		RoundTrace::Mark(RoundTrace::Uploaded);

#ifdef M5STACK_COREINK
		// The overview was drawn at the measurement, before this upload ("7 niet verstuurd"): show the result.
		GenericESP32Firmware::RefreshStatus();
#endif

#ifdef CONFIG_NFH_PRESENCE_DETECTION
		PhoneSync::Meet(); // after the screen: that is up to date while this waits
#endif // CONFIG_NFH_PRESENCE_DETECTION

#ifdef CONFIG_NFH_OTA_FIRMWARE_UPDATE
		OTAFirmwareUpdater::CheckIfDue(); // last: it may restart the device
#endif // CONFIG_NFH_OTA_FIRMWARE_UPDATE
	}

	void HeartbeatTask(void *taskInfo)
	{
		// Add a measurement formatter for the heartbeat property.
		Measurements::Measurement::AddFormatter("heartbeat", "%d");

		static int heartbeatCounter = 0;
		heartbeatCounter++;

		Measurements::Measurement measurement("heartbeat", heartbeatCounter);
		secureUploadQueue.AddMeasurement(measurement);

		// How far the last NTP sync corrected the clock (TODO #skew), once, in the round after it.
		double skew_s = 0;
		if (GenericESP32Firmware::TakeClockSkew(skew_s))
		{
			Measurements::Measurement::AddFormatter("clock_skew__s", "%.3f");
			Measurements::Measurement skew("clock_skew__s", static_cast<float>(skew_s));
			secureUploadQueue.AddMeasurement(skew);
		}

		// Diagnostics: the previous start did not end its round (hang, crash, task timeout; see RoundTrace::Stage).
		// Once per start, with the first heartbeat.
		if (heartbeatCounter == 1 && RoundTrace::PreviousEndedEarly())
		{
			Measurements::Measurement::AddFormatter("prev_round_stage", "%d");
			Measurements::Measurement previous("prev_round_stage", static_cast<int>(RoundTrace::Previous()));
			secureUploadQueue.AddMeasurement(previous);

			// Why: the reset that ended it, as esp_reset_reason_t, e.g. 4 = crash, 5 to 7 = watchdog, 9 = brownout.
			// 1 = power-on: the power was gone for a moment (or switched on by hand); a deep voltage dip counts as this too.
			Measurements::Measurement::AddFormatter("prev_reset_reason", "%d");
			Measurements::Measurement reason("prev_reset_reason", static_cast<int>(esp_reset_reason()));
			secureUploadQueue.AddMeasurement(reason);
		}

#ifdef M5STACK_COREINK
		// Diagnostics: on battery the device should switch off between rounds (then the heartbeat restarts at 1 every
		// round). Only sent when it failed, so a healthy device uploads nothing extra.
		uint32_t failures = M5StackCoreInk::PowerOffFailures();
		if (failures > 0)
		{
			Measurements::Measurement::AddFormatter("power_off_failures", "%d");
			Measurements::Measurement powerOff("power_off_failures", static_cast<int>(failures));
			secureUploadQueue.AddMeasurement(powerOff);

			// What held the power on at the last failure (TODO battery): RTC status register 2, whether the RTC INT
			// output was active, and how far ahead the alarm was set (should be about the wait, e.g. ~590 s).
			auto diagnostics = M5StackCoreInk::LastPowerOffDiagnostics();
			Measurements::Measurement::AddFormatter("rtc_status2", "%d");
			Measurements::Measurement::AddFormatter("rtc_int", "%d");
			Measurements::Measurement::AddFormatter("rtc_alarm_in__s", "%d");
			Measurements::Measurement status2("rtc_status2", static_cast<int>(diagnostics.rtcStatus2));
			Measurements::Measurement rtcInt("rtc_int", diagnostics.rtcIntActive ? 1 : 0);
			Measurements::Measurement alarmIn("rtc_alarm_in__s", static_cast<int>(diagnostics.alarmIn_s));
			secureUploadQueue.AddMeasurement(status2);
			secureUploadQueue.AddMeasurement(rtcInt);
			secureUploadQueue.AddMeasurement(alarmIn);
		}
#endif
	}

	void TimeSyncTask(void *taskInfo)
	{
		GenericESP32Firmware::InitializeTimeSync();
	}

	void AddTasksToScheduler()
	{
#ifdef M5STACK_COREINK

		Scheduler::AddTask(TimeSyncTask,
						   TIME_SYNC_TASK_NAME,
						   4096,
						   nullptr,
						   1,
						   Scheduler::Interval::HOURS_24);
		Scheduler::SetRunCondition(TIME_SYNC_TASK_NAME, GenericESP32Firmware::TimeSyncDueThisRound);

		Scheduler::AddTask(M5CoreInkSpecific::BatteryVoltageTask,
						   "Battery voltage task",
						   4096,
						   nullptr,
						   1,
						   Scheduler::Interval::MINUTES_10);
#endif // M5STACK_COREINK

#ifdef CONFIG_NFH_PRESENCE_DETECTION
#ifdef CONFIG_NFH_STRESS_TEST
		Scheduler::AddTask(PresenceDetection::PresenceDetectionTask,
						   "Presence detection task",
						   4096,
						   nullptr,
						   1,
						   Scheduler::Interval::MINUTES_1);
#else
		Scheduler::AddTask(PresenceDetection::PresenceDetectionTask,
						   "Presence detection task",
						   4096,
						   nullptr,
						   1,
						   Scheduler::Interval::MINUTES_10);
#endif // CONFIG_NFH_STRESS_TEST
#endif // CONFIG_NFH_PRESENCE_DETECTION

	   // Add tasks to the scheduler. Add the UploadTask as the last task.
		Scheduler::AddTask(HeartbeatTask,
						   "Heartbeat task",
						   4096,
						   nullptr,
						   1,
						   Scheduler::Interval::MINUTES_10);
		// The upload task has its own interval: on battery the upload schedule (TODO #batch), on mains every round. A
		// run condition decides per round (GenericESP32Firmware::UploadDueThisRound); the interval describes it.
		Scheduler::AddTask(UploadTask,
						   UPLOAD_TASK_NAME,
						   4096,
						   nullptr,
						   1,
						   static_cast<Scheduler::Interval>(UploadPolicy::BATTERY_UPLOAD_INTERVAL_S));
		Scheduler::SetRunCondition(UPLOAD_TASK_NAME, GenericESP32Firmware::UploadDueThisRound);
	}
} // namespace GenericTasks
