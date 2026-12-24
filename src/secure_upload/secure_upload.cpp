#include <secure_upload.hpp>

#include <esp_log.h>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cJSON.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

#include <generic_esp_32.hpp>
#include <persistent_store.hpp>
#ifdef CONFIG_NFH_PRESENCE_DETECTION
#include <phone_sync.hpp>
#endif // CONFIG_NFH_PRESENCE_DETECTION
#include <scheduler.hpp>
#include <util/http_util.hpp>
#include <util/nvs.hpp>
#include <util/upload_policy.hpp>

constexpr const char *TAG = "Secure upload";

constexpr int UPLOAD_QUEUE_MAX = 50;
// Measurements per upload from the persistent buffer, and batches per upload moment (to catch up after an outage).
constexpr size_t PERSISTENT_BATCH = 100;
// 20 x 100 covers a day of a living room module (upload interval up to 24 h, TODO #batch) plus some catching up.
constexpr int PERSISTENT_BATCHES_PER_UPLOAD = 20;

namespace SecureUpload
{
	Queue &Queue::GetInstance()
	{
		static Queue q;
		return q;
	}

	Queue::Queue()
		: m_measurementQueue(xQueueCreate(UPLOAD_QUEUE_MAX, sizeof(Measurements::Measurement *)))
	{
		ESP_LOGD(TAG, "Queue created.");
	}

	namespace
	{
		constexpr const char *NVS_NAMESPACE = "nfh_storage";
		// Time of the last successful upload, kept across power-offs: on battery the CoreInk switches off between
		// rounds and uploads once per few hours (UploadPolicy::IsUploadDue). One write per upload moment, about 8 a
		// day: next to the per-round NVS writes (round breadcrumbs) this adds about 1 %.
		constexpr const char *NVS_KEY_LAST_UPLOAD = "last_upload";

		/** Time of the last successful upload (0: none yet); read from NVS once (LoadLastUpload). */
		time_t s_lastSuccessfulUpload = 0;
		bool s_lastUploadLoaded = false;

		void LoadLastUpload()
		{
			if (s_lastUploadLoaded)
				return;
			s_lastUploadLoaded = true;
			uint32_t stored = 0;
			if (s_lastSuccessfulUpload == 0 && NVS::Get(NVS_NAMESPACE, NVS_KEY_LAST_UPLOAD, stored) == ESP_OK)
				s_lastSuccessfulUpload = static_cast<time_t>(stored);
		}
		volatile int s_lastStatusCode = 0;

		// The last upload attempt "time,status,error" (Queue::Attempt), kept across power-offs for the device menu
		// (TODO #stall: uploads stopped for hours while Wi-Fi and server were fine, and nothing on the device said
		// why). Written once per upload moment, as last_upload.
		constexpr const char *NVS_KEY_LAST_ATTEMPT = "upload_try";
		Queue::Attempt s_lastAttempt;
		bool s_lastAttemptLoaded = false;

		void LoadLastAttempt()
		{
			if (s_lastAttemptLoaded)
				return;
			s_lastAttemptLoaded = true;
			std::string text;
			long long at = 0;
			int status = 0, error = 0;
			if (s_lastAttempt.at == 0 && NVS::Get(NVS_NAMESPACE, NVS_KEY_LAST_ATTEMPT, text) == ESP_OK &&
				std::sscanf(text.c_str(), "%lld,%d,%d", &at, &status, &error) == 3)
			{
				s_lastAttempt.at = static_cast<time_t>(at);
				s_lastAttempt.status = status;
				s_lastAttempt.error = error;
			}
		}

		void NoteAttempt(int status, int error)
		{
			s_lastAttemptLoaded = true; // this one is newer than what NVS holds
			s_lastAttempt.at = time(nullptr);
			s_lastAttempt.status = status;
			s_lastAttempt.error = error;
		}

		void SaveLastAttempt()
		{
			char text[40];
			std::snprintf(text, sizeof(text), "%lld,%d,%d", static_cast<long long>(s_lastAttempt.at), s_lastAttempt.status,
						  s_lastAttempt.error);
			auto err = NVS::Set(NVS_NAMESPACE, NVS_KEY_LAST_ATTEMPT, std::string(text));
			if (err != ESP_OK)
				ESP_LOGW(TAG, "Could not store the last upload attempt: %s", esp_err_to_name(err));
		}

		// This upload moment: whether something was posted, and whether a post failed in a way worth retrying.
		bool s_attempted = false;
		bool s_attemptFailed = false;

		/**
		 * Kept even when a filling buffer is thinned (TODO #batch): rare diagnostics and what the device reports
		 * about itself.
		 */
		bool AlwaysKeep(const std::string &property)
		{
			for (const char *name : {"booted_fw", "new_fw", "prev_round_stage", "power_off_failures", "rtc_status2",
									 "rtc_int", "rtc_alarm_in__s", "measurement_interval__s", "upload_interval__s",
									 "upload_offset__s"})
				if (property == name)
					return true;
			return false;
		}

		/**
		 * A timestamp is plausible if its year lies between the firmware build year - 1 and + 10.
		 * Measurements taken before the first NTP sync (1970) or with a garbage RTC value (e.g. 2036)
		 * are not uploaded: they would end up as wrong data in the analysis.
		 */
		bool IsPlausibleTime(time_t timestamp)
		{
			static const int buildYear = std::atoi(&__DATE__[7]); // __DATE__ = "Mmm dd yyyy"
			struct tm utc = {};
			gmtime_r(&timestamp, &utc);
			int year = utc.tm_year + 1900;
			return year >= buildYear - 1 && year <= buildYear + 10;
		}

		/**
		 * Take what is for the screen from an upload response: the local time offset (API: utc_offset_s,
		 * next_offset_change, next_utc_offset_s) and the room (room_name). Older servers do not send it: nothing changes then.
		 */
		void TakeScreenInfo(const HTTPUtil::buffer_t &response)
		{
			auto json = cJSON_Parse(response.c_str());
			if (json == nullptr)
				return;
			auto offset = cJSON_GetObjectItem(json, "utc_offset_s");
			auto nextChange = cJSON_GetObjectItem(json, "next_offset_change");
			auto nextOffset = cJSON_GetObjectItem(json, "next_utc_offset_s");
			if (cJSON_IsNumber(offset) && LocalTime::PlausibleOffset(static_cast<int64_t>(offset->valuedouble)))
			{
				LocalTime::ServerOffset s;
				s.valid = true;
				s.offset_s = static_cast<int32_t>(offset->valuedouble);
				s.nextOffset_s = s.offset_s;
				if (cJSON_IsNumber(nextChange) && cJSON_IsNumber(nextOffset) && nextChange->valuedouble > 0 &&
					LocalTime::PlausibleOffset(static_cast<int64_t>(nextOffset->valuedouble)))
				{
					s.nextChange = static_cast<int64_t>(nextChange->valuedouble);
					s.nextOffset_s = static_cast<int32_t>(nextOffset->valuedouble);
				}
				GenericESP32Firmware::SetDisplayOffset(s);
			}
			auto room = cJSON_GetStringValue(cJSON_GetObjectItem(json, "room_name")); // absent: an older server
			if (room != nullptr)
				GenericESP32Firmware::SetRoomName(room);
#ifdef CONFIG_NFH_PRESENCE_DETECTION
			auto homeKey = cJSON_GetStringValue(cJSON_GetObjectItem(json, "home_key")); // absent: an older server
			if (homeKey != nullptr)
				PhoneSync::SetHomeKey(homeKey);
#endif // CONFIG_NFH_PRESENCE_DETECTION
			cJSON_Delete(json);
		}

		/**
		 * The server answered 410: the researcher released this device for another participant. Drop the persistent
		 * buffer (those measurements would land with nobody), forget the pairing and Wi-Fi and restart: the device then
		 * shows the provisioning QR code. See UploadPolicy::IsReleased.
		 */
		[[noreturn]] void ForgetPairing()
		{
			ESP_LOGW(TAG, "Device released for another participant (410): forgetting pairing and buffered measurements.");
#ifdef CONFIG_NFH_PRESENCE_DETECTION
			PhoneSync::Forget(); // the smartphones of the previous household
#endif // CONFIG_NFH_PRESENCE_DETECTION
			auto &store = PersistentStore::GetInstance();
			if (store.Available())
			{
				std::vector<FlashLog::Record> records;
				std::vector<Measurements::Measurement> measurements;
				while (store.Peek(64, records, measurements) > 0)
				{
					store.Consume(records);
					records.clear();
					measurements.clear();
				}
			}
			GenericESP32Firmware::ResetWireless(); // erases the bearer and Wi-Fi, restarts
			while (true)
				;
		}

		/**
		 * Post measurements to the backend in one upload. Returns the HTTP status code (<= 0: no connection).
		 */
		int PostMeasurements(const std::vector<Measurements::Measurement *> &items)
		{
			auto uploadObject = cJSON_CreateObject();
			cJSON_AddItemToObject(uploadObject, "device_time", cJSON_CreateNumber(time(nullptr)));
			auto measurements = cJSON_CreateArray();
			cJSON_AddItemToObject(uploadObject, "measurements", measurements);
			for (auto measurement : items)
				cJSON_AddItemToArray(measurements, measurement->GetJSON());

			// Compact JSON (smaller upload); cJSON allocates the string, so it must be freed.
			char *json = cJSON_PrintUnformatted(uploadObject);
			cJSON_Delete(uploadObject);
			if (json == nullptr)
				return -1;

			HTTPUtil::buffer_t dataSend(json);
			cJSON_free(json);
			HTTPUtil::buffer_t dataReceive;
			HTTPUtil::headers_t headersSend;
			HTTPUtil::headers_t headersReceive;
			int statusCode = GenericESP32Firmware::PostHTTPSToBackend(ENDPOINT_VARIABLE_UPLOAD, dataSend, headersSend, dataReceive, headersReceive, true);
			s_lastStatusCode = statusCode;
			NoteAttempt(statusCode >= 0 ? statusCode : Queue::TRANSPORT_ERROR,
						statusCode >= 0 ? 0 : static_cast<int>(HTTPUtil::LastTransportError()));
			s_attempted = true;
			if (statusCode != 200 && UploadPolicy::IsRetryable(statusCode))
				s_attemptFailed = true;
			if (UploadPolicy::IsReleased(statusCode))
				ForgetPairing(); // does not return
			if (statusCode != 200)
				ESP_LOGE(TAG, "Posting to backend returned statuscode %d. Response: %s", statusCode, dataReceive.c_str());
			else
			{
				s_lastSuccessfulUpload = time(nullptr);
				TakeScreenInfo(dataReceive);
			}
			return statusCode;
		}
	} // namespace

	void Queue::AddMeasurement(const Measurements::Measurement &measurement)
	{
		if (!IsPlausibleTime(measurement.GetTimestamp()))
		{
			ESP_LOGW(TAG, "Measurement with implausible timestamp %lld skipped (clock not synced yet?).",
					 static_cast<long long>(measurement.GetTimestamp()));
			return;
		}

		auto &store = PersistentStore::GetInstance();
		// While uploads fail and the buffer fills up: keep every 2nd, later every 4th round, rather than losing
		// everything after the trouble (the ring buffer drops its oldest sector only when it is full anyway).
		if (store.Available())
		{
			double fill = store.Fill();
			if (fill >= 0.75 && !AlwaysKeep(measurement.GetProperty()))
			{
				int64_t round = static_cast<int64_t>(measurement.GetTimestamp()) /
								static_cast<int64_t>(Scheduler::ShortestInterval());
				if (!UploadPolicy::KeepWhenFilling(fill, GenericESP32Firmware::UploadsFailing(), round))
				{
					ESP_LOGW(TAG, "Buffer %d %% full while uploads fail: \"%s\" of this round not kept.",
							 static_cast<int>(fill * 100), measurement.GetProperty().c_str());
					return;
				}
			}
		}

		// On flash if the device has a buffer partition: survives reboots, power loss and long outages.
		if (store.Add(measurement))
			return;

		auto measurementPtr = new Measurements::Measurement(std::move(measurement));

		auto err = xQueueSend(m_measurementQueue, &measurementPtr, 0);
		if (err != pdTRUE)
			ESP_LOGE(TAG, "An error occured when adding an item to the queue: no space.");
	}

	int Queue::LastStatusCode() const
	{
		return s_lastStatusCode;
	}

	Queue::Attempt Queue::LastAttempt() const
	{
		LoadLastAttempt();
		return s_lastAttempt;
	}

	time_t Queue::LastSuccessfulUpload() const
	{
		LoadLastUpload();
		return s_lastSuccessfulUpload;
	}

	void Queue::Upload()
	{
		// On battery between upload moments: the measurements wait in the persistent buffer (TODO #batch).
		if (GenericESP32Firmware::UploadDeferred())
		{
			ESP_LOGI(TAG, "No upload this round (on battery, next upload moment later); %u waiting.",
					 static_cast<unsigned>(PersistentStore::GetInstance().Pending()));
			return;
		}
		LoadLastUpload();
		time_t before = s_lastSuccessfulUpload;
		s_attempted = false;
		s_attemptFailed = false;
		// After a Wi-Fi outage a device that stays on has to connect again itself (it gave up after 10 retries).
		if (!GenericESP32Firmware::EnsureWifi())
		{
			// No network: posting would only fail. Counts as a failed attempt for the backoff (TODO #batch).
			if (PersistentStore::GetInstance().Pending() > 0 || uxQueueMessagesWaiting(m_measurementQueue) > 0)
			{
				NoteAttempt(NO_WIFI, 0);
				SaveLastAttempt();
				GenericESP32Firmware::RecordUploadAttempt(false);
			}
			ESP_LOGW(TAG, "No Wi-Fi: no upload this round.");
			return;
		}
#ifdef CONFIG_NFH_PRESENCE_DETECTION
		PhoneSync::Begin(); // the other devices of this household are awake now too
#endif // CONFIG_NFH_PRESENCE_DETECTION
		UploadPersistent();
		UploadMemory();
#ifdef CONFIG_NFH_PRESENCE_DETECTION
		PhoneSync::Finish();
#endif // CONFIG_NFH_PRESENCE_DETECTION
		if (s_lastSuccessfulUpload != before && s_lastSuccessfulUpload > 0)
			NVS::Set(NVS_NAMESPACE, NVS_KEY_LAST_UPLOAD, static_cast<uint32_t>(s_lastSuccessfulUpload));
		// For the retry backoff on battery (TODO #batch): a failure waits 1, 2, 4, 8 ... rounds before the next try.
		if (s_attempted)
		{
			SaveLastAttempt();
			GenericESP32Firmware::RecordUploadAttempt(!s_attemptFailed);
		}
	}

	void Queue::UploadPersistent()
	{
		auto &store = PersistentStore::GetInstance();
		if (!store.Available())
			return;
		for (int batch = 0; batch < PERSISTENT_BATCHES_PER_UPLOAD; batch++)
		{
			std::vector<FlashLog::Record> records;
			std::vector<Measurements::Measurement> measurements;
			if (store.Peek(PERSISTENT_BATCH, records, measurements) == 0)
				return;
			std::vector<Measurements::Measurement *> items;
			for (auto &m : measurements)
				items.push_back(&m);

			int statusCode = PostMeasurements(items);
			if (statusCode == 200)
			{
				store.Consume(records);
				ESP_LOGD(TAG, "Uploaded %u measurements from the persistent buffer; %u waiting.",
						 static_cast<unsigned>(items.size()), static_cast<unsigned>(store.Pending()));
				continue;
			}
			if (!UploadPolicy::IsRetryable(statusCode))
			{
				ESP_LOGE(TAG, "Not retryable: %u measurements dropped.", static_cast<unsigned>(items.size()));
				store.Consume(records);
				continue;
			}
			ESP_LOGW(TAG, "Upload failed; %u measurements stay in the persistent buffer.",
					 static_cast<unsigned>(store.Pending()));
			return;
		}
	}

	void Queue::UploadMemory()
	{
		// Take everything that is queued now; new measurements may be added while we upload.
		std::vector<Measurements::Measurement *> items;
		Measurements::Measurement *item = nullptr;
		while (xQueueReceive(m_measurementQueue, &item, 0) == pdTRUE)
			items.push_back(item);

		if (items.empty())
		{
			ESP_LOGD(TAG, "There were no measurements in the upload queue.");
			return;
		}

		int statusCode = PostMeasurements(items);
		if (statusCode == 200)
		{
			ESP_LOGD(TAG, "Uploaded %u measurements.", static_cast<unsigned>(items.size()));
			for (auto measurement : items)
				delete measurement;
			return;
		}

		if (!UploadPolicy::IsRetryable(statusCode))
		{
			ESP_LOGE(TAG, "Not retryable: %u measurements dropped.", static_cast<unsigned>(items.size()));
			for (auto measurement : items)
				delete measurement;
			return;
		}

		// Put the measurements back in front of the queue (keeping their order), for the next upload.
		// If the queue is full, the oldest ones are dropped.
		unsigned dropped = 0;
		for (auto it = items.rbegin(); it != items.rend(); ++it)
		{
			Measurements::Measurement *measurement = *it;
			if (xQueueSendToFront(m_measurementQueue, &measurement, 0) != pdTRUE)
			{
				delete measurement;
				dropped++;
			}
		}
		ESP_LOGW(TAG, "Kept %u measurements for the next upload, dropped %u (queue full).",
				 static_cast<unsigned>(items.size()) - dropped, dropped);
	}
} // namespace SecureUpload
