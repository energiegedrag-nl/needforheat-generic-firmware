#pragma once
#include <cstdint>

#include <ctime>
#include <string>

#include <freertos/FreeRTOS.h>

namespace Scheduler
{
	/**
	 * Intervals that are supported by the scheduler.
	 * The scheduler will make sure that the task
	 * will run according to this interval_s.
	 *
	 * The underlying value of this enum is a time_t in seconds.
	 */
	enum class Interval : time_t
	{
		MINUTES_1 = 60, // seconds
		MINUTES_2 = 2 * MINUTES_1,
		MINUTES_5 = 5 * MINUTES_1,
		MINUTES_10 = 10 * MINUTES_1,
		MINUTES_15 = 15 * MINUTES_1,
		MINUTES_30 = 30 * MINUTES_1,
		HOURS_1 = 60 * MINUTES_1,
		HOURS_2 = 2 * HOURS_1,
		HOURS_6 = 6 * HOURS_1,
		HOURS_12 = 12 * HOURS_1,
		HOURS_24 = 24 * HOURS_1,
		HOURS_48 = 48 * HOURS_1,
		WEEK_1 = 7 * HOURS_24,
	};

	struct Task
	{
		TaskFunction_t function;
		std::string name;
		uint32_t stackDepth;
		void *params;
		uint32_t priority;
		Interval interval_s;
		uint32_t id;
		/** Optional: decides per round whether the task runs, instead of the interval (see SetRunCondition). */
		bool (*runsThisRound)(time_t roundTime) = nullptr;
		/** Optional: the interval with power from outside (see SetIntervalWithPower); 0 seconds: interval_s. */
		Interval intervalWithPower_s = static_cast<Interval>(0);
	};

	/**
	 * Add a task to the scheduler.
	 *
	 * Call Scheduler::Start() to start the added tasks.
	 *
	 * @param function The task function. This is a FreeRTOS task that MUST return.
	 * @param name The name of the FreeRTOS task.
	 * @param stackDepth The size of the FreeRTOS task stack.
	 * @param params Parameters passed to the FreeRTOS task.
	 * @param priority The priority of the FreeRTOS task.
	 * @param interval_s The interval with which the task should run.
	 */
	void AddTask(TaskFunction_t function,
				 std::string &&name,
				 uint32_t stackDepth,
				 void *params,
				 uint32_t priority,
				 Interval interval_s);

	/**
	 * Get a task that was added to the scheduler.
	 * This can be used to edit a task.
	 * 
	 * DO NOT CALL THIS OR USE THE POINTER AFTER CALLING Scheduler::Start()!
	 * 
	 * @param name The task name.
	 * 
	 * @returns A pointer to the added task. nullptr if the task name was not found.
	 */
	Task *GetTask(const std::string &name);

	/**
	 * Let a function decide per round whether a task runs, instead of its interval: for the upload task, which on
	 * battery runs at the clock times of the upload schedule plus some extra rounds (a retry, a new firmware version),
	 * and on mains every round. The task's interval then only describes it. "Run now" still runs it. Call before
	 * Scheduler::Start().
	 */
	void SetRunCondition(const std::string &name, bool (*runsThisRound)(time_t roundTime));

	/**
	 * Another interval for a task while there is power from outside (USB, or a device's own charger): for example more
	 * measurements than on battery. Follows the power within a round. Call before GenericESP32Firmware::Initialize().
	 */
	void SetIntervalWithPower(const std::string &name, Interval interval_s);

	/** Set by the generic firmware: tells whether there is power from outside now. */
	void SetPowerCheck(bool (*hasPower)());

	/**
	 * Whether the task runs in the round at roundTime (its condition or its interval). Lets code that runs before the
	 * round (Wi-Fi start) ask whether the upload task will run.
	 */
	bool RunsThisRound(const std::string &name, time_t roundTime);

	/** The shortest interval of the tasks without a run condition: the measurement interval (600 s if none). */
	time_t ShortestInterval();

	/**
	 * Clear all tasks that were added to the scheduler.
	 */
	void ClearTasks();

	/**
	 * Start the scheduler.
	 *
	 * This will start the tasks according to their scheduled interval.
	 */
	void Start();

	/**
	 * Immediately run all the tasks that were added to the scheduler once
	 * and wait for them to finish.
	 */
	void RunAll();

	/**
	 * Get the current task time.
	 *
	 * This is the time when this task interval was started: the whole minute for a round at its scheduled time, the
	 * second it started for a round run at once (a start by hand, "Nu meten", RunAll()).
	 *
	 * @returns the currentTaskTime.
	 */
	time_t GetCurrentTaskTime();

	/**
	 * Get the name of the current task.
	 *
	 * @param taskInfo Parameters that were injected by the TaskWrapper.
	 */
	std::string GetName(void *&taskInfo);

	/**
	 * Get the task parameters for the current task.
	 *
	 * @param taskInfo Parameters that were injected by the TaskWrapper.
	 */
	void *GetParams(void *&taskInfo);

	/**
	 * Get the task parameters for the current task and immediately cast it to a specific type.
	 *
	 * @param taskInfo Parameters that were injected by the TaskWrapper.
	 * @tparam T type to cast to.
	 */
	template <typename T>
	T GetParams(void *&taskInfo)
	{
		return reinterpret_cast<T>(GetParams(taskInfo));
	}

	/**
	 * Get the ID of the current task.
	 *
	 * @param taskInfo Parameters that were injected by the TaskWrapper.
	 */
	uint32_t GetID(void *&taskInfo);

	/**
	 * Block until all the other tasks that were started by the scheduler are finished.
	 *
	 * @param id ID of the calling tasks.
	 */
	void WaitForOtherTasks(uint32_t id);

	/**
	 * Block until all the other tasks that were started by the scheduler are finished.
	 *
	 * @param taskInfo taskInfo of the calling task
	 */
	void WaitForOtherTasks(void *&taskInfo);

	/**
	 * Request a restart.
	 *
	 * This will immediately restart the ESP32 when all tasks are done.
	 */
	void RequestRestart();

	/**
	 * Run all tasks now (measure and upload), without waiting for the next interval; e.g. from the device menu
	 * ("Nu meten"). If a round is running, the next round starts right after it.
	 */
	void RequestRunNow();

	/**
	 * Wait for the given time, or less when RequestRunNow() is called meanwhile (used by the platform code between
	 * rounds). Returns true when woken by RequestRunNow().
	 */
	bool DelayOrRunNow(TickType_t ticks);

	/**
	 * Device firmware can keep a CoreInk on after a round, for example to charge its cell from the P1 port. The hook
	 * runs in the scheduler task when all tasks have finished (so after the upload) and before the module switches off;
	 * nextRound: when the next round starts. Wait in it with DelayOrRunNow and return true when that returns true (a
	 * round has to start now), else false. Not called in the last round before a switch-off at a low battery.
	 */
	using BeforePowerOffHook = bool (*)(time_t nextRound);
	void SetBeforePowerOff(BeforePowerOffHook hook);

	/** Runs the hook, if any; true: do not switch off, a round starts now. Used by the platform code. */
	bool RunBeforePowerOff(time_t nextRound);
} // namespace Scheduler
