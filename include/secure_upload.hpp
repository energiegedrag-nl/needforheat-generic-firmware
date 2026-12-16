#pragma once

#include <ctime>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <measurements.hpp>

namespace SecureUpload
{
    /**
     * A queue that holds measurement data.
     *
     * Use Queue::AddMeasurement(measurement) to add a measurement to the queue.
     * Use Queue::Upload() to upload the queue's contents to the server.
     */
    class Queue
    {
    public:
        /**
         * Get an instance of the queue. This is a singleton.
         *
         * @returns an instance of the queue.
         */
        static Queue &GetInstance();

        /**
         * Add a measurement to the queue. The measurements will be sent when Queue::Upload() is called.
         *
         * @param measurement The measurement to add to the queue.
         *
         */
        void AddMeasurement(const Measurements::Measurement &measurement);

        /**
         * Upload all measurements on the queue to the server API.
         */
        void Upload();

        /** Time of the last successful upload in this boot (0: none yet), e.g. for the screen. */
        time_t LastSuccessfulUpload() const;

        /** HTTP status of the last upload attempt in this boot (0: none yet; negative: no connection). */
        int LastStatusCode() const;

        /** The last upload attempt, kept across power-offs (TODO #stall): when, and what came of it. */
        struct Attempt
        {
            time_t at = 0;	 // 0: none yet
            int status = 0;	 // HTTP status; TRANSPORT_ERROR: no answer (see error); NO_WIFI: no network
            int error = 0;	 // with TRANSPORT_ERROR: the esp_err_t of the step that failed
        };
        static constexpr int TRANSPORT_ERROR = -1;
        static constexpr int NO_WIFI = -2;

        Attempt LastAttempt() const;

    private:
        /**
         * Create a new queue.
         */
        Queue();

        /** Upload from the persistent buffer on flash (if the device has one), in batches. */
        void UploadPersistent();

        /** Upload what is buffered in RAM. */
        void UploadMemory();

        /**
         * Queue of measurements to upload.
         */
        QueueHandle_t m_measurementQueue;
    };
} // namespace Upload
