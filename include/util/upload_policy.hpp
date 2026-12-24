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
	 * On battery the device uploads at the clock times of the server's upload schedule instead of every round (TODO
	 * #batch): Wi-Fi costs most of the energy of a round. It keeps measuring every round; the measurements wait in the
	 * persistent buffer. On mains it uploads every round. A build flag sets the interval per device type until the
	 * server supplies it (server-api TODO #interval); it must match the data source type's `upload_schedule` (cron
	 * "0 every 3rd hour" for 3 h), which the app reads to tell when the next upload is due.
	 */
#ifndef NFH_BATTERY_UPLOAD_INTERVAL_S
#define NFH_BATTERY_UPLOAD_INTERVAL_S (3 * 60 * 60)
#endif
	constexpr int64_t BATTERY_UPLOAD_INTERVAL_S = NFH_BATTERY_UPLOAD_INTERVAL_S;

	/**
	 * With power from outside (USB, or a device's own charger): 0 (default) uploads every round. A device that measures
	 * more often than its data has to arrive sets an interval here, for example 900 for every quarter of an hour.
	 */
#ifndef NFH_POWER_UPLOAD_INTERVAL_S
#define NFH_POWER_UPLOAD_INTERVAL_S 0
#endif
	constexpr int64_t POWER_UPLOAD_INTERVAL_S = NFH_POWER_UPLOAD_INTERVAL_S;

	/** Longest upload interval (the last entry of the server's interval list). */
	constexpr int64_t MAX_UPLOAD_INTERVAL_S = 24 * 60 * 60;

	/**
	 * Fixed per-device delay of the upload moment after the clock time, to spread the uploads of many devices. It must
	 * stay below the measurement interval: the app counts a slot as missed one measurement interval after its clock
	 * time. 0 for now: the rounds themselves start on the 10-minute grid, so a delay below 10 minutes would only move
	 * the upload to the next round, past the app's grace.
	 */
	constexpr int64_t UPLOAD_OFFSET_S = 0;

	/**
	 * The upload interval to use: whole hours that divide a day (1, 2, 3, 4, 6, 8, 12, 24 h) or whole minutes that divide
	 * an hour (such as 15 or 30 min), so the upload moments are the same clock times every day, like the cron expression;
	 * else the measurement interval (upload every round). Also never shorter than the measurement interval, and a multiple
	 * of it: an upload moment between two rounds would shift to the next round.
	 */
	inline int64_t EffectiveUploadInterval(int64_t wanted_s, int64_t measurementInterval_s)
	{
		if (wanted_s <= measurementInterval_s)
			return measurementInterval_s;
		const bool hours = wanted_s % 3600 == 0 && MAX_UPLOAD_INTERVAL_S % wanted_s == 0;
		const bool minutes = wanted_s % 60 == 0 && 3600 % wanted_s == 0;
		if (wanted_s > MAX_UPLOAD_INTERVAL_S || !(hours || minutes) || wanted_s % measurementInterval_s != 0)
			return measurementInterval_s;
		return wanted_s;
	}

	/** Floor division (also for negative values). */
	inline int64_t FloorDiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

	/**
	 * The upload moment at or before now (Unix time): a local clock time that is a multiple of the interval counted
	 * from local midnight, plus the device offset. utcOffset_s: local time minus UTC (3600 in winter in NL).
	 */
	inline int64_t SlotAtOrBefore(int64_t now, int64_t utcOffset_s, int64_t interval_s, int64_t offset_s = UPLOAD_OFFSET_S)
	{
		int64_t local = now + utcOffset_s - offset_s;
		return FloorDiv(local, interval_s) * interval_s - utcOffset_s + offset_s;
	}

	/** The first upload moment after now. */
	inline int64_t NextSlotAfter(int64_t now, int64_t utcOffset_s, int64_t interval_s, int64_t offset_s = UPLOAD_OFFSET_S)
	{
		return SlotAtOrBefore(now, utcOffset_s, interval_s, offset_s) + interval_s;
	}

	/**
	 * After a failed upload the next try waits 1, 2, 4, 8 ... measurement rounds, but never past the next upload moment.
	 * The rounds start on the grid while the upload ends later in its round: the margin keeps "one round later" from
	 * just missing that round.
	 */
	constexpr int64_t UPLOAD_MARGIN_S = 5 * 60;

	/** Measurement rounds to wait after the given number of failed uploads in a row (1, 2, 4, 8, ... at most 1024). */
	inline int64_t RetryRounds(uint32_t failures)
	{
		if (failures == 0)
			return 0;
		return int64_t{1} << (failures - 1 < 10 ? failures - 1 : 10);
	}

	/** Earliest time of the next try after a failed upload at now. */
	inline int64_t NextRetry(int64_t now, uint32_t failures, int64_t measurementInterval_s, int64_t nextSlot)
	{
		int64_t retry = now + RetryRounds(failures) * measurementInterval_s - UPLOAD_MARGIN_S;
		return retry < nextSlot ? retry : nextSlot;
	}

	/** What the device remembers between rounds (NVS) about its uploads. */
	struct State
	{
		int64_t lastUpload = 0;	// last successful upload (0: none yet)
		uint32_t failures = 0;	// failed upload attempts in a row
		int64_t nextRetry = 0;	// after a failure: no new attempt before this time
	};

	/**
	 * Whether a round on battery uploads.
	 * - After a failed upload: not before the retry time (1, 2, 4, 8 ... rounds, at most up to the next upload moment).
	 *   This also holds for an early upload: a full buffer gives no extra Wi-Fi tries.
	 * - Always when the clock or the last upload is unknown (just flashed or provisioned), or when the clock went back.
	 * - When something cannot wait for the schedule (early): the buffer is half full (long intervals with many
	 *   properties), or the server does not know the current intervals yet.
	 * - Else when there was no successful upload since the last upload moment.
	 */
	inline bool IsUploadDue(int64_t now, const State &state, bool clockSynced, int64_t utcOffset_s, int64_t interval_s,
							bool early)
	{
		if (state.failures > 0 && clockSynced && now < state.nextRetry && state.nextRetry - now <= interval_s)
			return false;
		if (!clockSynced || state.lastUpload <= 0 || now < state.lastUpload)
			return true;
		if (early)
			return true;
		return state.lastUpload < SlotAtOrBefore(now, utcOffset_s, interval_s);
	}

	/** The state after an upload attempt at now. */
	inline State AfterAttempt(State state, bool success, int64_t now, int64_t utcOffset_s, int64_t interval_s,
							  int64_t measurementInterval_s)
	{
		if (success)
		{
			state.lastUpload = now;
			state.failures = 0;
			state.nextRetry = 0;
			return state;
		}
		state.failures++;
		state.nextRetry = NextRetry(now, state.failures, measurementInterval_s, NextSlotAfter(now, utcOffset_s, interval_s));
		return state;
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

	/**
	 * Thinning a filling buffer while uploads fail (TODO #batch): rather lose intermediate values of the troubled period
	 * than everything after it. From 3/4 full every 2nd round is kept, from 7/8 full every 4th; only when the buffer is
	 * full anyway the oldest sector goes. Thinning happens when a measurement is written, so the ring buffer is never
	 * rewritten in the middle. roundIndex: measurement time divided by the measurement interval.
	 */
	inline bool KeepWhenFilling(double bufferFill, bool uploadsFailing, int64_t roundIndex)
	{
		if (!uploadsFailing || bufferFill < 0.75)
			return true;
		int64_t every = bufferFill < 0.875 ? 2 : 4;
		return (roundIndex % every + every) % every == 0;
	}
} // namespace UploadPolicy
