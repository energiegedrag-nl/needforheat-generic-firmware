#include <phone_sync.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <ctime>
#include <mutex>

#include <esp_bt.h>
#include <esp_log.h>
#include <esp_now.h>
#include <esp_random.h>
#include <esp_wifi.h>
#include <psa/crypto.h>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <control_panel.hpp>
#include <generic_esp_32.hpp>
#include <presence_detection.hpp>
#include <scheduler.hpp>
#include <util/nvs.hpp>
#include <util/strings.hpp>
#include <util/text_parse.hpp>

namespace PhoneSync
{
	namespace
	{
		constexpr const char *TAG = "Phone sync";
		constexpr const char *NVS_NAMESPACE = "nfh_storage";
		constexpr const char *NVS_KEY_LIST = "phone_list";
		constexpr const char *NVS_KEY_HOME_KEY = "home_key";

		constexpr size_t KEY_SIZE = 32;
		// A message: magic and version, ID of the secret, nonce, then encrypted: digest, number of entries, entries.
		constexpr uint8_t MAGIC[4] = {'N', 'F', 'H', 1};
		constexpr size_t KEY_ID_SIZE = 4;
		constexpr size_t HEADER_SIZE = sizeof(MAGIC) + KEY_ID_SIZE;
		constexpr size_t NONCE_SIZE = 12;
		constexpr size_t TAG_SIZE = 16;
		constexpr size_t BODY_HEAD_SIZE = 8 + 1;
		constexpr size_t MESSAGE_MAX = 250; // every version of ESP-NOW
		constexpr size_t BODY_MAX = MESSAGE_MAX - HEADER_SIZE - NONCE_SIZE - TAG_SIZE;

		constexpr uint32_t CALL_EVERY_MS = 300;
		constexpr uint32_t LIST_EVERY_MS = 700;
		constexpr int MAX_LISTS = 8; // per session: enough to agree, and no endless exchange
		constexpr uint32_t TAIL_MS = 1500; // after the upload; Meet() is for the devices that upload at another moment
		constexpr uint32_t MEET_MS = PhoneList::MEET_FOR_S * 1000;
		// Both agree: stop early, but only after the other device had time to hear this one too.
		constexpr uint32_t AGREED_MS = 1500;

		const uint8_t BROADCAST[ESP_NOW_ETH_ALEN] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

		struct Message
		{
			uint8_t size;
			uint8_t data[MESSAGE_MAX];
		};

		std::mutex s_mutex; // the list and the secret in NVS
		bool s_forgotten = false;

		std::atomic<bool> s_running{false};
		std::atomic<bool> s_cancel{false};
		std::atomic<bool> s_radioUsed{false}; // from Begin() until the task has given the radio back
		std::atomic<uint32_t> s_stopFrom{0}; // in ms, 0: the upload still runs
		std::atomic<uint32_t> s_tail{TAIL_MS}; // how long to go on from then
		QueueHandle_t s_received = nullptr;
		SemaphoreHandle_t s_done = nullptr;

		uint32_t NowMs() { return static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS); }

		bool ParseKey(const std::string &hex, uint8_t (&key)[KEY_SIZE])
		{
			if (hex.size() != 2 * KEY_SIZE)
				return false;
			for (size_t i = 0; i < hex.size(); i++)
			{
				const char c = hex[i];
				const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
				if (digit < 0)
					return false;
				key[i / 2] = static_cast<uint8_t>(i % 2 == 0 ? digit << 4 : key[i / 2] | digit);
			}
			return true;
		}

		std::string MacText(const uint8_t *mac)
		{
			char text[18];
			std::snprintf(text, sizeof(text), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
			return text;
		}

		/** The registered smartphones in the older NVS keys, which presence detection and the menu read. */
		PhoneList::List LoadRegistered()
		{
			std::string macs, names;
			NVS::Get(NVS_NAMESPACE, NVS_ONBOARDED_MAC_ADDRESSES_KEY, macs);
			NVS::Get(NVS_NAMESPACE, NVS_ONBOARDED_BT_NAMES_KEY, names);
			const auto macList = Strings::Split(macs, ';');
			const auto nameList = Strings::Split(names, ';');
			PhoneList::List registered;
			for (size_t i = 0; i < macList.size(); i++)
			{
				PhoneList::Entry entry;
				if (!TextParse::ParseMacAddress(macList[i], entry.mac))
					continue;
				entry.name = PhoneList::CleanName(i < nameList.size() ? nameList[i] : "", entry.mac);
				registered.push_back(entry);
			}
			return registered;
		}

		PhoneList::List LoadLocked()
		{
			std::string text;
			NVS::Get(NVS_NAMESPACE, NVS_KEY_LIST, text);
			auto list = PhoneList::Parse(text);
			PhoneList::Reconcile(list, LoadRegistered());
			return list;
		}

		/** The older keys first: when the power goes in between, LoadLocked() finds the change there. */
		void SaveLocked(const PhoneList::List &list)
		{
			std::string macs, names;
			for (const auto &entry : PhoneList::Registered(list))
			{
				macs += (macs.empty() ? "" : ";") + MacText(entry.mac);
				names += (names.empty() ? "" : ";") + entry.name;
			}
			if (macs.empty())
			{
				NVS::Erase(NVS_NAMESPACE, NVS_ONBOARDED_MAC_ADDRESSES_KEY);
				NVS::Erase(NVS_NAMESPACE, NVS_ONBOARDED_BT_NAMES_KEY);
			}
			else
			{
				NVS::Set(NVS_NAMESPACE, NVS_ONBOARDED_BT_NAMES_KEY, names);
				NVS::Set(NVS_NAMESPACE, NVS_ONBOARDED_MAC_ADDRESSES_KEY, macs);
			}
			if (NVS::Set(NVS_NAMESPACE, NVS_KEY_LIST, PhoneList::Serialize(list)) != ESP_OK)
				ESP_LOGE(TAG, "Could not store the list of smartphones.");
		}

		void ForgetPhonesLocked()
		{
			NVS::Erase(NVS_NAMESPACE, NVS_ONBOARDED_MAC_ADDRESSES_KEY);
			NVS::Erase(NVS_NAMESPACE, NVS_ONBOARDED_BT_NAMES_KEY);
			NVS::Erase(NVS_NAMESPACE, NVS_KEY_LIST);
			NVS::Erase(NVS_NAMESPACE, "occ_shown"); // PresenceDetection::LastOccupancy
		}

		void Change(const uint8_t *mac, const std::string &name, bool removed)
		{
			std::lock_guard<std::mutex> lock(s_mutex);
			PhoneList::Entry entry;
			std::copy(mac, mac + PhoneList::MAC_SIZE, entry.mac);
			entry.name = name;
			entry.removed = removed;
			auto list = LoadLocked();
			if (PhoneList::Change(list, entry, static_cast<uint32_t>(time(nullptr))))
				SaveLocked(list);
		}

		/** One session: the secret, and what was heard so far. */
		class Session
		{
		public:
			bool Open(const uint8_t (&key)[KEY_SIZE])
			{
				uint8_t hash[32];
				size_t length = 0;
				uint8_t input[KEY_SIZE + 6] = {'n', 'f', 'h', ' ', 'i', 'd'};
				std::copy(key, key + KEY_SIZE, input + 6);
				if (psa_crypto_init() != PSA_SUCCESS ||
					psa_hash_compute(PSA_ALG_SHA_256, input, sizeof(input), hash, sizeof(hash), &length) != PSA_SUCCESS)
					return false;
				std::copy(MAGIC, MAGIC + sizeof(MAGIC), m_header);
				std::copy(hash, hash + KEY_ID_SIZE, m_header + sizeof(MAGIC));

				psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
				psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_ENCRYPT | PSA_KEY_USAGE_DECRYPT);
				psa_set_key_algorithm(&attributes, PSA_ALG_GCM);
				psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
				psa_set_key_bits(&attributes, KEY_SIZE * 8);
				if (psa_import_key(&attributes, key, KEY_SIZE, &m_key) != PSA_SUCCESS)
					return false;
				m_list = Load();
				m_digest = PhoneList::Digest(m_list);
				return true;
			}

			~Session()
			{
				if (m_key != PSA_KEY_ID_NULL)
					psa_destroy_key(m_key);
			}

			void Call() { Send(0, ""); }

			void SendList()
			{
				std::string entries;
				uint8_t count = 0;
				for (const auto &entry : m_list)
				{
					const auto packed = PhoneList::Pack(entry);
					if (BODY_HEAD_SIZE + entries.size() + packed.size() > BODY_MAX)
					{
						Send(count, entries);
						entries.clear();
						count = 0;
					}
					entries += packed;
					count++;
				}
				if (count > 0)
					Send(count, entries);
			}

			/** A message came in; heard: from a device of this household. differs: it has another list. */
			void Take(const Message &message, bool &heard, bool &differs)
			{
				heard = differs = false;
				if (message.size < HEADER_SIZE + NONCE_SIZE + BODY_HEAD_SIZE + TAG_SIZE ||
					std::memcmp(message.data, m_header, HEADER_SIZE) != 0)
					return; // something else on this channel, or another household
				uint8_t body[BODY_MAX];
				size_t length = 0;
				if (psa_aead_decrypt(m_key, PSA_ALG_GCM, message.data + HEADER_SIZE, NONCE_SIZE, message.data, HEADER_SIZE,
									 message.data + HEADER_SIZE + NONCE_SIZE, message.size - HEADER_SIZE - NONCE_SIZE, body,
									 sizeof(body), &length) != PSA_SUCCESS ||
					length < BODY_HEAD_SIZE)
					return;
				uint64_t digest = 0;
				for (int i = 0; i < 8; i++)
					digest |= static_cast<uint64_t>(body[i]) << (8 * i);
				PhoneList::List entries;
				if (!PhoneList::Unpack(body + BODY_HEAD_SIZE, length - BODY_HEAD_SIZE, body[8], entries))
					return;
				heard = true;
				if (!entries.empty())
					Merge(entries);
				differs = digest != m_digest;
			}

		private:
			void Merge(const PhoneList::List &entries)
			{
				std::lock_guard<std::mutex> lock(s_mutex);
				// Not under the hands of somebody who is choosing a smartphone in the menu: next time.
				if (s_forgotten || s_cancel || ControlPanel::IsOpen())
					return;
				auto list = LoadLocked();
				if (PhoneList::Merge(list, entries))
				{
					SaveLocked(list);
					ESP_LOGI(TAG, "Took changes from another device: %u smartphone(s) now.",
							 static_cast<unsigned>(PhoneList::Registered(list).size()));
				}
				m_list = list;
				m_digest = PhoneList::Digest(list);
			}

			void Send(uint8_t count, const std::string &entries)
			{
				uint8_t body[BODY_MAX];
				for (int i = 0; i < 8; i++)
					body[i] = static_cast<uint8_t>(m_digest >> (8 * i));
				body[8] = count;
				std::copy(entries.begin(), entries.end(), body + BODY_HEAD_SIZE);

				uint8_t message[MESSAGE_MAX];
				std::copy(m_header, m_header + HEADER_SIZE, message);
				esp_fill_random(message + HEADER_SIZE, NONCE_SIZE); // Wi-Fi is on: true random numbers
				size_t length = 0;
				if (psa_aead_encrypt(m_key, PSA_ALG_GCM, message + HEADER_SIZE, NONCE_SIZE, message, HEADER_SIZE, body,
									 BODY_HEAD_SIZE + entries.size(), message + HEADER_SIZE + NONCE_SIZE,
									 sizeof(message) - HEADER_SIZE - NONCE_SIZE, &length) != PSA_SUCCESS)
					return;
				auto err = esp_now_send(BROADCAST, message, HEADER_SIZE + NONCE_SIZE + length);
				if (err != ESP_OK)
					ESP_LOGD(TAG, "Sending failed: %s", esp_err_to_name(err));
			}

			psa_key_id_t m_key = PSA_KEY_ID_NULL;
			uint8_t m_header[HEADER_SIZE] = {};
			PhoneList::List m_list;
			uint64_t m_digest = 0;
		};

		void OnReceive(const esp_now_recv_info_t *, const uint8_t *data, int size)
		{
			// In the Wi-Fi task: only copy. Messages of other devices nearby are dropped here by their first bytes.
			if (s_received == nullptr || size < static_cast<int>(HEADER_SIZE) || size > static_cast<int>(MESSAGE_MAX) ||
				std::memcmp(data, MAGIC, sizeof(MAGIC)) != 0)
				return;
			Message message;
			message.size = static_cast<uint8_t>(size);
			std::memcpy(message.data, data, size);
			xQueueSend(s_received, &message, 0);
		}

		void Run(const uint8_t (&key)[KEY_SIZE])
		{
			Session session;
			if (!session.Open(key))
			{
				ESP_LOGE(TAG, "Could not prepare the encryption.");
				return;
			}
			uint32_t lastCall = 0, lastList = 0, agreedAt = 0;
			bool called = false, listSent = false, sendList = false, heardAny = false, agreed = false;
			int lists = 0;
			while (!s_cancel)
			{
				const uint32_t now = NowMs();
				const uint32_t stopFrom = s_stopFrom;
				if (stopFrom != 0 && (now - stopFrom >= s_tail || (agreed && now - agreedAt >= AGREED_MS)))
					break;
				if (!called || now - lastCall >= CALL_EVERY_MS)
				{
					session.Call();
					called = true;
					lastCall = now;
				}
				if (sendList && lists < MAX_LISTS && (!listSent || now - lastList >= LIST_EVERY_MS))
				{
					session.SendList();
					sendList = false;
					listSent = true;
					lastList = now;
					lists++;
				}
				Message message;
				if (xQueueReceive(s_received, &message, pdMS_TO_TICKS(50)) != pdTRUE)
					continue;
				bool heard = false, differs = false;
				session.Take(message, heard, differs);
				if (!heard)
					continue;
				heardAny = true;
				if (differs)
					sendList = true;
				if (differs || !agreed)
					agreedAt = NowMs();
				agreed = !differs;
			}
			ESP_LOGI(TAG, "%s", !heardAny ? "No other device of this household heard."
								: agreed  ? "Same smartphones as the other device."
										  : "Other device heard, lists not the same yet.");
		}

		void SyncTask(void *)
		{
			std::string hex;
			uint8_t key[KEY_SIZE];
			{
				std::lock_guard<std::mutex> lock(s_mutex);
				NVS::Get(NVS_NAMESPACE, NVS_KEY_HOME_KEY, hex);
			}
			if (ParseKey(hex, key))
			{
				// Without power save: otherwise the radio sleeps between the beacons of the router and misses most messages.
				wifi_ps_type_t powerSave = WIFI_PS_MIN_MODEM;
				esp_wifi_get_ps(&powerSave);
				auto err = esp_now_init();
				if (err == ESP_OK)
				{
					esp_wifi_set_ps(WIFI_PS_NONE);
					esp_now_peer_info_t peer = {};
					std::copy(BROADCAST, BROADCAST + ESP_NOW_ETH_ALEN, peer.peer_addr);
					peer.channel = 0; // the channel of the router
					peer.ifidx = WIFI_IF_STA;
					err = esp_now_add_peer(&peer);
					if (err == ESP_OK)
						err = esp_now_register_recv_cb(OnReceive);
					if (err == ESP_OK)
						Run(key);
					esp_now_unregister_recv_cb();
					esp_now_deinit();
					esp_wifi_set_ps(powerSave);
				}
				if (err != ESP_OK)
					ESP_LOGW(TAG, "Not possible now: %s", esp_err_to_name(err));
			}
			s_radioUsed = false;
			xSemaphoreGive(s_done);
			vTaskDelete(nullptr);
		}
	} // namespace

	PhoneList::List Load()
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		return LoadLocked();
	}

	PhoneList::List Registered() { return PhoneList::Registered(Load()); }

	void Add(const uint8_t *mac, const std::string &name) { Change(mac, name, false); }

	void Remove(const uint8_t *mac) { Change(mac, "", true); }

	void SetHomeKey(const std::string &hex)
	{
		uint8_t key[KEY_SIZE];
		if (!ParseKey(hex, key))
			return;
		std::lock_guard<std::mutex> lock(s_mutex);
		std::string stored;
		NVS::Get(NVS_NAMESPACE, NVS_KEY_HOME_KEY, stored);
		if (stored == hex)
			return; // no write at every upload
		if (!stored.empty())
		{
			ESP_LOGW(TAG, "This device belongs to another account now: forgetting the smartphones.");
			s_cancel = true;
			ForgetPhonesLocked();
		}
		NVS::Set(NVS_NAMESPACE, NVS_KEY_HOME_KEY, hex);
	}

	void Forget()
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		s_forgotten = true;
		s_cancel = true;
		ForgetPhonesLocked();
		NVS::Erase(NVS_NAMESPACE, NVS_KEY_HOME_KEY);
	}

	void Begin()
	{
		// Without power save, Wi-Fi and Bluetooth cannot be on together (ESP-IDF restarts the device then).
		if (s_running || esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED)
			return;
		{
			std::lock_guard<std::mutex> lock(s_mutex);
			std::string hex;
			if (s_forgotten || NVS::Get(NVS_NAMESPACE, NVS_KEY_HOME_KEY, hex) != ESP_OK || hex.empty())
				return; // an older server, or not known before the first upload
		}
		if (s_received == nullptr)
			s_received = xQueueCreate(6, sizeof(Message));
		if (s_done == nullptr)
			s_done = xSemaphoreCreateBinary();
		if (s_received == nullptr || s_done == nullptr)
			return;
		xQueueReset(s_received);
		s_cancel = false;
		s_stopFrom = 0;
		s_tail = TAIL_MS;
		s_running = true;
		s_radioUsed = true;
		if (xTaskCreate(SyncTask, "PhoneSync", 6144, nullptr, 2, nullptr) != pdPASS)
		{
			ESP_LOGW(TAG, "Not enough memory for a task now.");
			s_radioUsed = false;
			s_running = false;
		}
	}

	void Cancel()
	{
		s_cancel = true;
		for (int i = 0; i < 100 && s_radioUsed; i++)
			vTaskDelay(pdMS_TO_TICKS(20));
	}

	void Finish()
	{
		if (!s_running)
			Begin(); // the first upload just brought the secret
		if (!s_running)
			return;
		s_stopFrom = std::max<uint32_t>(NowMs(), 1);
		xSemaphoreTake(s_done, portMAX_DELAY);
		s_running = false;
	}

	void Meet()
	{
		wifi_ap_record_t router = {};
		if (s_running || esp_wifi_sta_get_ap_info(&router) != ESP_OK)
			return; // no upload in this round: Wi-Fi is off
		const int64_t wait_s = PhoneList::SecondsUntilMeeting(time(nullptr), Scheduler::ShortestInterval(),
															  GenericESP32Firmware::HasExternalPower());
		if (wait_s < 0)
			return;
		{
			std::lock_guard<std::mutex> lock(s_mutex);
			std::string hex;
			if (s_forgotten || NVS::Get(NVS_NAMESPACE, NVS_KEY_HOME_KEY, hex) != ESP_OK || hex.empty())
				return;
		}
		ESP_LOGI(TAG, "Meeting the other devices in %d s.", static_cast<int>(wait_s));
		vTaskDelay(pdMS_TO_TICKS(wait_s * 1000)); // Wi-Fi in power save meanwhile
		Begin();
		if (!s_running)
			return;
		s_tail = MEET_MS;
		Finish();
	}
} // namespace PhoneSync
