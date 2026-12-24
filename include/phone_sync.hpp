#pragma once

#include <string>

#include <util/phone_list.hpp>

/**
 * Keeps the list of registered smartphones the same on all devices of one household, without the server: Bluetooth
 * addresses are personal data and stay in the home.
 *
 * Devices of one account get the same secret from the server (home_key). While it uploads, which is at the
 * same clock times for all of them, and at a fixed time after that (PhoneList::SecondsUntilMeeting), a device calls out a few times per second over its Wi-Fi radio (ESP-NOW, not through the
 * router) that it is there, with a digest of its list, encrypted with that secret. Whoever has another digest sends its
 * list; both merge (PhoneList), so the digests become the same. No answer is normal: most devices are asleep, and the
 * next upload moment is another chance.
 */
namespace PhoneSync
{
	/** All smartphones this device knows, with the removed ones; includes changes made in the older NVS keys. */
	PhoneList::List Load();

	/** The registered smartphones, in the order of the menu. */
	PhoneList::List Registered();

	/** Register or remove a smartphone on this device. */
	void Add(const uint8_t *mac, const std::string &name);
	void Remove(const uint8_t *mac);

	/**
	 * The secret of the household, from the server. Another one than before: this device now belongs to another account,
	 * so the smartphones of the previous household are forgotten.
	 */
	void SetHomeKey(const std::string &hex);

	/** Forget the smartphones and the secret: the device was released for another participant. */
	void Forget();

	/** With Wi-Fi connected: start calling out and listening, while the upload runs. */
	void Begin();

	/** After the upload: go on for a moment, then stop. Returns when the radio is free again. */
	void Finish();

	/** At the end of an upload round: wait for the time at which all devices of the household listen, and exchange. */
	void Meet();

	/** Stop now and wait until the radio is free: Bluetooth is needed. */
	void Cancel();
} // namespace PhoneSync
