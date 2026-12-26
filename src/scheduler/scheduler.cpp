#include "scheduler.hpp"

#include <cstdio>
#include <vector>
#include <algorithm>

#include <esp_log.h>

#include <freertos/task.h>
#include <freertos/event_groups.h>
#include <freertos/semphr.h>

#include <atomic>

#include <util/delay.hpp>
#include <util/round_trace.hpp>

#ifdef CONFIG_NFH_OTA_FIRMWARE_UPDATE
#include <ota_firmware_updater.hpp>
#endif // CONFIG_NFH_OTA_FIRMWARE_UPDATE

#ifdef ESP32DEV
#include "platform_esp32_dev.hpp"
#endif // ESP32DEV
#if M5STACK_COREINK
#include "platform_m5stack_coreink.hpp"
#endif // M5STACK_COREINK

constexpr const char *TAG = "Scheduler";

constexpr size_t MAX_TASK_AMOUNT = 23; // 23 because there are 24 bits, but one is used for a restart request.
constexpr EventBits_t EVENT_REQUEST_RESTART = 1 << 23;

// Longest time all tasks of one round may take together (an OTA download included). A task that hangs (I2C, Bluetooth,
// a network call) would otherwise keep the device awake and stop all measurements until someone pulls the plug.
// Measurements waiting on flash survive the restart.
constexpr int TASKS_TIMEOUT_S = 10 * 60;

namespace Scheduler
{
	namespace
	{
		static std::vector<Task> s_tasks;

		// An event group has a maximum of 24 bits that can be set.
		// We use 1 bit for restart request (MSB),
		// so the maximum amount of tasks that can be added to the scheduler is 23.
		static EventGroupHandle_t s_tasksEventGroup = xEventGroupCreate();
		static SemaphoreHandle_t s_runNowSignal = xSemaphoreCreateBinary();
		static std::atomic<bool> s_runNowRequested{false};
		static EventBits_t s_startedTaskBits = 0;

		static time_t s_schedulerStartTime = time(nullptr);
		// A round at its scheduled time is stamped with the whole minute (the grid). A round run at once (a start by
		// hand: plugging in, the power button, a reset, a flash, "Nu meten", or a restart in the middle of a round) is
		// stamped with its own second: rounded down it got the minute of a scheduled round in that same minute, and
		// both rounds then had the same timestamp with different values (device 8, 14-12-2026 07:30, USB plugged in
		// right after the round; on 20 to 26-11-2026 restarts in the middle of a round, heartbeat 41 and 1).
		static bool s_roundOnSchedule = true;

		/**
		 * Struct that holds information needed by the TaskWrapper.
		 */
		struct TaskWrapperInfo
		{
			TaskFunction_t function;
			std::string name;
			void *params;
			uint32_t id;
		};

		/**
		 * Wrapper for the real FreeRTOS task.
		 *
		 * When the real FreeRTOS task returns, this task will signal that it is done.
		 */
		void TaskWrapper(void *pvParams)
		{
			auto task = reinterpret_cast<TaskWrapperInfo *>(pvParams);

			// Start the actual task function and pass in the params.
			task->function(pvParams);

			// Signal that the task is done.
			xEventGroupSetBits(s_tasksEventGroup, 1 << task->id);

			ESP_LOGD(task->name.c_str(), "task finished.");

			// Delete the TaskWrapperInfo pointer (only after its last use).
			delete task;

			// Delete this FreeRTOS task.
			vTaskDelete(nullptr);
		}

		/**
		 * Wait until all started tasks have finished; restart the device if that takes longer than TASKS_TIMEOUT_S.
		 *
		 * @return the event bits (including a restart request).
		 */
		EventBits_t WaitForStartedTasks()
		{
			auto bits = xEventGroupWaitBits(s_tasksEventGroup, s_startedTaskBits, pdTRUE, pdTRUE, Delay::Seconds(TASKS_TIMEOUT_S));
			if ((bits & s_startedTaskBits) != s_startedTaskBits)
			{
				bool traced = false;
				for (const auto &task : s_tasks)
					if ((s_startedTaskBits & (1 << task.id)) && !(bits & (1 << task.id)))
					{
						ESP_LOGE(TAG, "Task \"%s\" did not finish within %d s.", task.name.c_str(), TASKS_TIMEOUT_S);
						if (!traced)
							RoundTrace::Mark(RoundTrace::TaskTimeoutBase + task.id); // reported at the next start
						traced = true;
					}
				ESP_LOGE(TAG, "Restarting to recover from a task that hangs.");
				fflush(stdout);
				esp_restart();
			}
			return bits;
		}

		bool (*s_hasPower)() = nullptr; // see SetPowerCheck

		/** The interval of a task that applies now (see SetIntervalWithPower). */
		time_t IntervalNow(const Task &task)
		{
			const time_t withPower = static_cast<time_t>(task.intervalWithPower_s);
			return withPower > 0 && s_hasPower != nullptr && s_hasPower() ? withPower : static_cast<time_t>(task.interval_s);
		}

		/** Whether a task runs in the round at roundTime: its run condition, else its interval. */
		bool TaskDue(const Task &task, time_t roundTime)
		{
			if (task.runsThisRound != nullptr)
				return task.runsThisRound(roundTime);
			return roundTime % IntervalNow(task) == 0;
		}

		/**
		 * Calculates the next time a task has to run.
		 *
		 * @return the next task time.
		 */
		time_t CalculateNextTaskTime()
		{
			time_t currentTaskTime_s = GetCurrentTaskTime();

			std::vector<time_t> nextTaskTimes_s;

			for (const auto &task : s_tasks)
			{
				if (task.runsThisRound != nullptr)
					continue; // runs in rounds of the other tasks
				// Calculate the next time this this task has to run.
				const time_t interval_s = IntervalNow(task);
				time_t nextTaskTime_s = (currentTaskTime_s / interval_s + 1) * interval_s;
				nextTaskTimes_s.push_back(nextTaskTime_s);
			}

			// Sort the vector in ascending order.
			// Element 0 will be the earliest time.
			std::sort(nextTaskTimes_s.begin(), nextTaskTimes_s.end());

			if (!nextTaskTimes_s.empty())
			{
				return nextTaskTimes_s.front();
			}

			ESP_LOGE(TAG, "The scheduler was started without any tasks. Please add tasks or do not start the scheduler.");

			// Something went wrong. Set the time to 0
			// to make sure we do not sleep.
			return 0;
		}

		/**
		 * Wait for the next time tasks have to run.
		 *
		 * This waiting can be done in three different ways,
		 * also depending on the platform:
		 *   - Continue immediately if next task time already passed.
		 *   - Stay on and delay the scheduler until the next interval.
		 *   - Put the ESP32 in deep sleep.
		 *   - Turn the ESP32 off and wake it up using the external RTC (M5STACK_COREINK only).
		 */
		void WaitUntilNextTaskTime()
		{
			// Give other tasks the possibility to run.
			vTaskDelay(Delay::Seconds(1));
			RoundTrace::Mark(RoundTrace::RoundEnded);

			// Calculate next measurement time.
			time_t nextTaskTime_s = CalculateNextTaskTime();

#ifdef ESP32DEV
			ESP32Dev::WaitUntilNextTaskTime(nextTaskTime_s);
#endif // ESP32DEV

#ifdef M5STACK_COREINK
			M5StackCoreInk::WaitUntilNextTaskTime(nextTaskTime_s);
#endif // M5STACK_COREINK
		}

		/**
		 * This task will start all of the other tasks, wait for them to finish
		 * and then call the platform-specific code to wait until the next task time.
		 */
		void SchedulerTask(void *pvParams)
		{
			auto runImmediately = static_cast<int>(reinterpret_cast<int>(pvParams));

			while (true)
			{
				ESP_LOGD(TAG, "Starting scheduler.");
				// "Nu meten" from the device menu: this round runs every task, whatever the interval.
				// Drop a pending "run now" signal before reading the request this round serves. Left behind, it ended
				// the next wait at once, so a start by hand (flash, reset, power button) tried to switch off twice within
				// a second; on the CoreInk the second attempt could see the power button low and keep the module on
				// until the next round (2-12-2026, rc.5 at 17:27). In this order a request that arrives in between
				// keeps its signal and gets its own round.
				xSemaphoreTake(s_runNowSignal, 0);
				const bool runAllNow = runImmediately || s_runNowRequested.exchange(false);
				s_roundOnSchedule = !runAllNow;

				// Reset started task bits and count.
				s_startedTaskBits = 0;
				int startedTasks = 0;

				s_schedulerStartTime = time(nullptr);

				// Loop over every task.
				for (const auto &task : s_tasks)
				{
					// Check if the bootMinute is exactly a multiple of the interval
					// or tasks need to run immediately.
					if (runAllNow || TaskDue(task, GetCurrentTaskTime()))
					{
						ESP_LOGD(TAG, "Starting task \"%s\".", task.name.c_str());

						// Add the task we are about to start to the started task bits.
						s_startedTaskBits |= 1 << task.id;

						// Create information that the TaskWrapper needs.
						// This will be deleted by the TaskWrapper.
						auto info = new TaskWrapperInfo({task.function, task.name, task.params, task.id});

						// Start the FreeRTOS task inside the TaskWrapper.
						// We do not need the handle, so it is nullptr.
						xTaskCreatePinnedToCore(TaskWrapper,
												task.name.c_str(),
												task.stackDepth,
												info,
												task.priority,
												nullptr,
												APP_CPU_NUM);

						startedTasks++;
					}
				}

				if (startedTasks == 0)
				{
					ESP_LOGD(TAG, "No tasks were started at this time.");
					WaitUntilNextTaskTime();
					continue;
				}
				RoundTrace::Mark(RoundTrace::TasksStarted);

				// Wait for all the bits to be set,
				// which means all tasks are done.
				auto bits = WaitForStartedTasks();

				ESP_LOGD(TAG, "All tasks have finished running.");

				if (bits & EVENT_REQUEST_RESTART)
				{
					ESP_LOGI(TAG, "Restart requested. Restarting now.");
					RoundTrace::Mark(RoundTrace::Restarting); // after a firmware update: not reported as a round that broke off
					esp_restart();
				}

#ifdef CONFIG_NFH_OTA_FIRMWARE_UPDATE
				// A new version is kept only after a whole round; not after a wait in which no task had to run.
				OTAFirmwareUpdater::ConfirmUpdate();
#endif // CONFIG_NFH_OTA_FIRMWARE_UPDATE

				WaitUntilNextTaskTime();
			}
		}
	} // namespace

	void AddTask(TaskFunction_t function,
				 std::string &&name,
				 uint32_t stackDepth,
				 void *params,
				 uint32_t priority,
				 Interval interval_s)
	{
		static uint32_t id = 0;

		if (s_tasks.size() >= MAX_TASK_AMOUNT)
		{
			ESP_LOGE(TAG,
					 "Not adding task \"%s\" because the maximum task amount was already reached.",
					 name.c_str());
			return;
		}

		if (GetTask(name) != nullptr)
		{
			// Task is already added. We can skip this.
			ESP_LOGD(TAG, "Task with name \"%s\" was already started. Skipping now.", name.c_str());
			return;
		}

		Task task = {function, name, stackDepth, params, priority, interval_s, id, nullptr};

		s_tasks.push_back(std::move(task));

		id++;
	}

	Task *GetTask(const std::string &name)
	{
		for (auto &task : s_tasks)
		{
			if (task.name == name)
				return &task;
		}

		return nullptr;
	}

	void SetRunCondition(const std::string &name, bool (*runsThisRound)(time_t roundTime))
	{
		auto task = GetTask(name);
		if (task != nullptr)
			task->runsThisRound = runsThisRound;
	}

	void SetIntervalWithPower(const std::string &name, Interval interval_s)
	{
		auto task = GetTask(name);
		if (task != nullptr)
			task->intervalWithPower_s = interval_s;
	}

	void SetPowerCheck(bool (*hasPower)())
	{
		s_hasPower = hasPower;
	}

	bool RunsThisRound(const std::string &name, time_t roundTime)
	{
		for (const auto &task : s_tasks)
			if (task.name == name)
				return TaskDue(task, roundTime);
		return false;
	}

	time_t ShortestInterval()
	{
		time_t shortest = 0;
		for (const auto &task : s_tasks)
			if (task.runsThisRound == nullptr && (shortest == 0 || IntervalNow(task) < shortest))
				shortest = IntervalNow(task);
		return shortest > 0 ? shortest : static_cast<time_t>(Interval::MINUTES_10);
	}

	void ClearTasks()
	{
		s_tasks.clear();
	}

	void Start()
	{
		xTaskCreatePinnedToCore(SchedulerTask,
								"Scheduler task",
								4096,
								reinterpret_cast<void *>(false),
								configMAX_PRIORITIES - 1,
								nullptr,
								APP_CPU_NUM);
	}

	void RunAll()
	{
		s_roundOnSchedule = false;
		s_schedulerStartTime = time(nullptr);

		// Reset started task bits and count.
		s_startedTaskBits = 0;
		int startedTasks = 0;

		// Loop over every task.
		for (const auto &task : s_tasks)
		{
			ESP_LOGD(TAG, "Starting task \"%s\".", task.name.c_str());

			// Add the task we are about to start to the started task bits.
			s_startedTaskBits |= 1 << task.id;

			// Create information that the TaskWrapper needs.
			// This will be deleted by the TaskWrapper.
			auto info = new TaskWrapperInfo({task.function, task.name, task.params, task.id});

			// Start the FreeRTOS task inside the TaskWrapper.
			// We do not need the handle, so it is nullptr.
			xTaskCreatePinnedToCore(TaskWrapper,
									task.name.c_str(),
									task.stackDepth,
									info,
									task.priority,
									nullptr,
									APP_CPU_NUM);

			startedTasks++;
		}

		if (startedTasks == 0)
		{
			ESP_LOGD(TAG, "No tasks were added to the scheduler.");
			return;
		}

		// Wait for all the bits to be set,
		// which means all tasks are done.
		WaitForStartedTasks();

		ESP_LOGD(TAG, "All tasks have finished running.");
	}

	time_t GetCurrentTaskTime()
	{
		// A round run at once keeps its second (see s_roundOnSchedule).
		if (!s_roundOnSchedule)
			return s_schedulerStartTime;

		// Round down the time to full minutes,
		// since the intervals will never be smaller than 1 minute.
		auto currentTime = localtime(&s_schedulerStartTime);

		currentTime->tm_sec = 0;

		return mktime(currentTime);
	}

	std::string GetName(void *&taskInfo)
	{
		if (taskInfo == nullptr)
			return "";

		auto info = reinterpret_cast<TaskWrapperInfo *>(taskInfo);
		return info->name;
	}

	void *GetParams(void *&taskInfo)
	{
		if (taskInfo == nullptr)
			return nullptr;

		auto info = reinterpret_cast<TaskWrapperInfo *>(taskInfo);
		return info->params;
	}

	uint32_t GetID(void *&taskInfo)
	{
		if (taskInfo == nullptr)
			return -1;

		auto info = reinterpret_cast<TaskWrapperInfo *>(taskInfo);
		return info->id;
	}

	void WaitForOtherTasks(uint32_t id)
	{
		// Remove the calling task's ID from the waitbits.
		EventBits_t waitBits = s_startedTaskBits & ~(1 << id);

		// There are no other tasks, so we can return.
		if (waitBits == 0)
			return;

		// Wait for all the other bits to be set,
		// which means all other tasks are done.
		// Do not clear the bits on exit!
		xEventGroupWaitBits(s_tasksEventGroup, waitBits, pdFALSE, pdTRUE, portMAX_DELAY);
	}

	void WaitForOtherTasks(void *&taskInfo)
	{
		if (taskInfo == nullptr)
			return;

		WaitForOtherTasks(GetID(taskInfo));
	}

	void RequestRestart()
	{
		xEventGroupSetBits(s_tasksEventGroup, EVENT_REQUEST_RESTART);
	}

	void RequestRunNow()
	{
		s_runNowRequested = true;
		xSemaphoreGive(s_runNowSignal);
	}

	bool DelayOrRunNow(TickType_t ticks)
	{
		return xSemaphoreTake(s_runNowSignal, ticks) == pdTRUE;
	}

	namespace
	{
		BeforePowerOffHook s_beforePowerOff = nullptr;
	}

	void SetBeforePowerOff(BeforePowerOffHook hook)
	{
		s_beforePowerOff = hook;
	}

	bool RunBeforePowerOff(time_t nextRound)
	{
		return s_beforePowerOff != nullptr && s_beforePowerOff(nextRound);
	}
} // namespace Scheduler
