#pragma once

#include <cstdint>

/**
 * What the firmware does with an answer of the server. Header-only and without ESP-IDF, so
 * test/host/upload_policy_test.cpp checks it on the PC.
 */
namespace UploadPolicy
{
	/**
	 * Drop measurements only when the server says the upload itself is wrong: retrying the same data gives the same
	 * answer. Everything else is kept and retried at the next upload moment, so a server or proxy problem (wrong
	 * route: 404, token or proxy rule: 401/403, server errors, no connection) does not lose data. The persistent
	 * buffer drops the oldest measurements when it is full, so keeping is bounded.
	 */
	inline bool IsRetryable(int statusCode)
	{
		return !(statusCode == 400 || statusCode == 413 || statusCode == 422);
	}

	/**
	 * The researcher released this device for another participant (needforheat-server-api: device.released_at, upload
	 * answer 410 Gone). Its pairing belongs to the previous participant: the device drops what it still buffers (that
	 * would land with nobody) and forgets its pairing and Wi-Fi, so it shows the provisioning QR code for the next
	 * participant. The activation secret, and so the QR code and label, stay the same.
	 */
	inline bool IsReleased(int statusCode)
	{
		return statusCode == 410;
	}

	/**
	 * The server refuses this device's activation secret (403) or request (401). A device that is not registered
	 * yet, or a server error, gives another code (500 on API v3): then the app may simply not have registered the
	 * device yet, and trying again helps.
	 */
	inline bool IsActivationRefused(int statusCode)
	{
		return statusCode == 401 || statusCode == 403;
	}

	/** After this many refusals in a row the device forgets its Wi-Fi and shows the provisioning QR code again. */
	constexpr uint32_t ACTIVATION_REFUSALS_BEFORE_RESET = 3;

	/** Seconds to wait before activation attempt number failures + 1: 1, 2, 4, ... minutes, at most 30. */
	inline uint32_t ActivationRetryDelay_s(uint32_t failures)
	{
		uint32_t delay = 60;
		for (uint32_t i = 1; i < failures && delay < 30 * 60; i++)
			delay *= 2;
		return delay < 30 * 60 ? delay : 30 * 60;
	}
	/**
	 * On battery the device uploads once per this interval instead of every round (TODO #batch): Wi-Fi costs most of
	 * the energy of a round. It keeps measuring every round; the measurements wait in the persistent buffer. On mains
	 * it uploads every round. A build flag sets it per device type until the server supplies it.
	 */
#ifndef NFH_BATTERY_UPLOAD_INTERVAL_S
#define NFH_BATTERY_UPLOAD_INTERVAL_S (3 * 60 * 60)
#endif
	constexpr int64_t BATTERY_UPLOAD_INTERVAL_S = NFH_BATTERY_UPLOAD_INTERVAL_S;

	/**
	 * Rounds start on the minute grid but the upload ends later in its round: without this margin the round exactly
	 * one interval later would just miss it and the upload would come one round late each time.
	 */
	constexpr int64_t UPLOAD_MARGIN_S = 5 * 60;

	/** Upload anyway when this many measurements wait (about 18 rounds of a living room module are ~100). */
	constexpr uint32_t PENDING_UPLOAD_LIMIT = 600;

	/**
	 * Whether a round on battery uploads. Always when the clock or the last upload is unknown (just flashed or
	 * provisioned), when the clock went back, or when many measurements wait; else once per interval.
	 */
	inline bool IsUploadDue(int64_t now, int64_t lastUpload, uint32_t pending, bool clockSynced)
	{
		if (!clockSynced || lastUpload <= 0 || now < lastUpload)
			return true;
		if (pending >= PENDING_UPLOAD_LIMIT)
			return true;
		return now - lastUpload >= BATTERY_UPLOAD_INTERVAL_S - UPLOAD_MARGIN_S;
	}

	/**
	 * Whether waiting measurements mean trouble (screen: struck-out cloud with the count) rather than the plan
	 * (screen: last upload time): no successful upload for longer than the upload interval plus one measurement
	 * interval (and the margin). Without any upload yet: late as soon as something waits.
	 */
	inline bool IsUploadLate(int64_t now, int64_t lastUpload, int64_t uploadInterval_s, int64_t measurementInterval_s)
	{
		if (lastUpload <= 0 || now < lastUpload)
			return true;
		return now - lastUpload > uploadInterval_s + measurementInterval_s + UPLOAD_MARGIN_S;
	}
} // namespace UploadPolicy
