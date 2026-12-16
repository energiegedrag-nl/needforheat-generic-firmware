#pragma once

namespace GenericTasks
{
    /** Name of the upload task in the scheduler (Scheduler::RunsThisRound). */
    constexpr const char *UPLOAD_TASK_NAME = "Upload task";
    /** Name of the time sync task (a run condition: GenericESP32Firmware::TimeSyncDueThisRound). */
    constexpr const char *TIME_SYNC_TASK_NAME = "Time sync task";

    /**
     * Task that uploads everything on the upload queue.
     */
    void UploadTask(void *taskInfo);

    /**
     * Task to create a heartbeat and put in on the upload queue.
     */
    void HeartbeatTask(void *taskInfo);

    /**
     * Task to sync the current time using NTP.
     */
    void TimeSyncTask(void *taskInfo);

    /**
     * Start the generic tasks by adding them to the scheduler.
     */
    void AddTasksToScheduler();
} // namespace GenericTasks
