// Host tests of include/util/upload_policy.hpp and include/util/local_time.hpp.
#include <util/local_time.hpp>
#include <util/upload_policy.hpp>

#include <cstdio>
#include <string>

namespace
{
	int failures = 0;

	void Check(bool ok, const std::string &what)
	{
		if (!ok)
		{
			std::printf("FAIL %s\n", what.c_str());
			failures++;
		}
	}

	std::string Local(time_t utc)
	{
		struct tm local = {};
		LocalTime::Netherlands(utc, local);
		char text[20];
		std::strftime(text, sizeof text, "%Y-%m-%d %H:%M", &local);
		return text;
	}

	// UTC epoch seconds of a date and time, independent of the PC's time zone.
	time_t Utc(int y, unsigned m, unsigned d, int hh, int mm)
	{
		return static_cast<time_t>(LocalTime::DaysFromCivil(y, m, d) * 86400 + hh * 3600 + mm * 60);
	}
} // namespace

int main()
{
	// Upload answers: keep data unless the upload itself is wrong.
	for (int code : {-1, 0, 401, 403, 404, 408, 429, 500, 502, 503})
		Check(UploadPolicy::IsRetryable(code), "retry " + std::to_string(code));
	for (int code : {400, 413, 422})
		Check(!UploadPolicy::IsRetryable(code), "drop " + std::to_string(code));

	// Activation: only 401/403 are refusals; 500 (device not registered yet on API v3) and no connection are not.
	Check(UploadPolicy::IsReleased(410) && !UploadPolicy::IsReleased(404) && !UploadPolicy::IsReleased(200), "410 = released");
	Check(UploadPolicy::IsActivationRefused(401) && UploadPolicy::IsActivationRefused(403), "refused 401/403");
	for (int code : {-1, 0, 404, 500, 502})
		Check(!UploadPolicy::IsActivationRefused(code), "not refused " + std::to_string(code));

	Check(UploadPolicy::ActivationRetryDelay_s(0) == 60, "delay 0");
	Check(UploadPolicy::ActivationRetryDelay_s(1) == 60, "delay 1");
	Check(UploadPolicy::ActivationRetryDelay_s(2) == 120, "delay 2");
	Check(UploadPolicy::ActivationRetryDelay_s(5) == 960, "delay 5");
	Check(UploadPolicy::ActivationRetryDelay_s(6) == 1800, "delay 6");
	Check(UploadPolicy::ActivationRetryDelay_s(1000) == 1800, "delay max");

	// Calendar arithmetic.
	Check(LocalTime::DaysFromCivil(1970, 1, 1) == 0, "epoch");
	Check(LocalTime::DaysFromCivil(2000, 3, 1) == 11017, "2000-03-01");
	Check(Utc(2026, 11, 18, 12, 0) == 1795003200, "2026-11-18 12:00 UTC");

	// Winter: UTC+1. Summer: UTC+2.
	Check(Local(Utc(2026, 11, 18, 13, 10)) == "2026-11-18 14:10", "winter");
	Check(Local(Utc(2026, 7, 1, 12, 0)) == "2026-07-01 14:00", "summer");
	Check(Local(Utc(2026, 12, 31, 23, 30)) == "2027-01-01 00:30", "new year");

	// 2026: summer time from Sunday 29 March 01:00 UTC to Sunday 25 October 01:00 UTC.
	Check(Local(Utc(2026, 3, 29, 0, 59)) == "2026-03-29 01:59", "before spring change");
	Check(Local(Utc(2026, 3, 29, 1, 0)) == "2026-03-29 03:00", "spring change");
	Check(Local(Utc(2026, 10, 25, 0, 59)) == "2026-10-25 02:59", "before autumn change");
	Check(Local(Utc(2026, 10, 25, 1, 0)) == "2026-10-25 02:00", "autumn change");
	// 2027: 28 March and 31 October (October ends on a Sunday).
	Check(Local(Utc(2027, 3, 28, 1, 0)) == "2027-03-28 03:00", "spring 2027");
	Check(Local(Utc(2027, 10, 31, 0, 59)) == "2027-10-31 02:59", "before autumn 2027");
	Check(Local(Utc(2027, 10, 31, 1, 0)) == "2027-10-31 02:00", "autumn 2027");

	// Offset from the server: used until the next change, then its next offset for at most 240 days, then the rule.
	LocalTime::ServerOffset none;
	Check(LocalTime::Offset_s(Utc(2026, 11, 18, 12, 0), none) == 3600, "no server offset: rule");
	LocalTime::ServerOffset s;
	Check(LocalTime::Parse("3600,1806195600,7200", s) && s.valid && s.offset_s == 3600 && s.nextChange == 1806195600 &&
			  s.nextOffset_s == 7200, "parse");
	Check(LocalTime::Serialize(s) == "3600,1806195600,7200", "serialize");
	Check(LocalTime::Offset_s(Utc(2027, 3, 28, 0, 59), s) == 3600, "server: before change");
	Check(LocalTime::Offset_s(Utc(2027, 3, 28, 1, 0), s) == 7200, "server: after change");
	Check(LocalTime::Offset_s(Utc(2028, 1, 15, 12, 0), s) == 3600, "server: too old, rule");
	// The EU ends summer time: the server says winter time, no next change.
	LocalTime::ServerOffset fixed;
	Check(LocalTime::Parse("3600,0,3600", fixed), "parse fixed");
	Check(LocalTime::Offset_s(Utc(2030, 7, 1, 12, 0), fixed) == 3600, "server: no changes any more");
	Check(Local(Utc(2026, 11, 18, 13, 10)) == "2026-11-18 14:10", "local still winter");
	struct tm parts = {};
	LocalTime::Local(Utc(2030, 7, 1, 12, 0), fixed, parts);
	Check(parts.tm_hour == 13, "local with fixed server offset");
	LocalTime::ServerOffset bad;
	Check(!LocalTime::Parse("", bad) && !bad.valid, "parse empty");
	Check(!LocalTime::Parse("3600,1806195600", bad), "parse two values");
	Check(!LocalTime::Parse("3600,1806195600,7200x", bad), "parse trailing");
	Check(!LocalTime::Parse("99999,0,3600", bad), "parse implausible");
	// Screen header date in Dutch, from local time (late evening UTC is already the next day in the Netherlands).
	struct tm day = {};
	LocalTime::Local(Utc(2026, 11, 18, 13, 10), fixed, day);
	Check(LocalTime::DateNl(day) == "wo 18 nov", "date: wednesday 18 november");
	LocalTime::Local(Utc(2026, 12, 31, 23, 30), fixed, day);
	Check(LocalTime::DateNl(day) == "vr 1 jan", "date: new year in local time");
	Check(std::string(LocalTime::WeekdayNl(day)) == "vr", "weekday");
	Check(LocalTime::DateNl(day, false) == "1 jan", "date without weekday");
	// Footer: last upload today, earlier this week, or longer ago (local times).
	struct tm now = {}, sent = {};
	LocalTime::Local(Utc(2026, 11, 18, 13, 10), fixed, now); // wo 18 nov 14:10
	LocalTime::Local(Utc(2026, 11, 18, 13, 0), fixed, sent);
	Check(LocalTime::SentNl(sent, now, true) == "14:00", "sent today");
	LocalTime::Local(Utc(2026, 11, 17, 22, 50), fixed, sent); // di 17 nov 23:50
	Check(LocalTime::SentNl(sent, now, true) == "di 23:50", "sent yesterday: " + LocalTime::SentNl(sent, now, true));
	LocalTime::Local(Utc(2026, 11, 11, 9, 0), fixed, sent);
	Check(LocalTime::SentNl(sent, now, true) == "11 nov", "sent a week ago");
	Check(LocalTime::SentNl(sent, now, false) == "11 nov", "today unknown");
	Check(LocalTime::SentNl(sent, now, true).size() <= 16, "footer length");

	// Header: date and time of the measurement shown.
	LocalTime::Local(Utc(2026, 12, 3, 13, 10), fixed, day);
	Check(LocalTime::MeasuredNl(day) == "do 3 dec 14:10", "measured: " + LocalTime::MeasuredNl(day));
	Check(LocalTime::MeasuredNl(day, false) == "3 dec 14:10", "measured without weekday");
	LocalTime::Local(Utc(2026, 12, 3, 23, 5), fixed, day);
	Check(LocalTime::MeasuredNl(day) == "vr 4 dec 00:05", "measured after midnight local");
	// Header with the ruler icon: weekday and time within 6 days (today too), else date and time.
	LocalTime::Local(Utc(2026, 12, 3, 22, 40), fixed, day); // do 3 dec 23:40
	LocalTime::Local(Utc(2026, 12, 3, 23, 0), fixed, now);	// vr 4 dec 00:00
	Check(LocalTime::MeasuredShortNl(day, now, true) == "do 23:40", "measured yesterday: " + LocalTime::MeasuredShortNl(day, now, true));
	Check(LocalTime::MeasuredShortNl(now, now, true) == "vr 00:00", "measured today: weekday too");
	LocalTime::Local(Utc(2026, 12, 10, 9, 0), fixed, now); // do 10 dec
	Check(LocalTime::MeasuredShortNl(day, now, true) == "3 dec 23:40", "a week ago: the date");
	Check(LocalTime::MeasuredShortNl(day, now, false) == "3 dec 23:40", "today unknown: the date");

	// Upload at the clock times of the upload schedule on battery (TODO #batch). Winter: local = UTC + 1 h.
	{
		using namespace UploadPolicy;
		const int64_t winter = 3600, summer = 7200, mi = 600, iv = 3 * 3600;
		Check(BATTERY_UPLOAD_INTERVAL_S == 3 * 3600, "default interval 3 h");
		Check(EffectiveUploadInterval(3 * 3600, mi) == 3 * 3600, "3 h allowed");
		Check(EffectiveUploadInterval(24 * 3600, mi) == 24 * 3600, "24 h allowed");
		Check(EffectiveUploadInterval(48 * 3600, mi) == mi, "48 h too long: every round");
		Check(EffectiveUploadInterval(5 * 3600, mi) == mi, "5 h does not divide a day: every round");
		Check(EffectiveUploadInterval(300, mi) == mi, "shorter than a round: every round");

		Check(EffectiveUploadInterval(0, mi) == mi, "0: every round");
		Check(EffectiveUploadInterval(900, 300) == 900, "15 min with a round every 5 min");
		Check(EffectiveUploadInterval(900, 900) == 900, "15 min with a round every 15 min");
		Check(EffectiveUploadInterval(900, 600) == 600, "15 min does not fit rounds of 10 min: every round");
		Check(EffectiveUploadInterval(1500, 300) == 300, "25 min does not divide an hour: every round");
		Check(EffectiveUploadInterval(3 * 3600, 900) == 3 * 3600, "3 h with a round every 15 min");
		Check(POWER_UPLOAD_INTERVAL_S == 0, "default with power: every round");

		// With power: a round every 5 min, an upload at each quarter; a failed upload is tried again in the next round.
		{
			const int64_t start0 = Utc(2026, 12, 23, 18, 0);
			State s;
			s.lastUpload = start0 + 40;
			std::string uploads;
			for (int round = 1; round <= 12; round++)
			{
				const int64_t start = start0 + round * 300 + 5;
				if (IsUploadDue(start, s, true, winter, 900, false))
				{
					uploads += std::to_string(round * 5) + " ";
					s = AfterAttempt(s, round != 6, start + 35, winter, 900, 300); // the one of 18:30 fails
				}
			}
			Check(uploads == "15 30 35 45 60 ", "uploads at the quarters: " + uploads);
		}

		// Slots at local 00, 03, 06 ... h: in winter at 23, 02, 05 ... UTC.
		Check(SlotAtOrBefore(Utc(2026, 12, 4, 2, 0), winter, iv) == Utc(2026, 12, 4, 2, 0), "slot 03:00 local");
		Check(SlotAtOrBefore(Utc(2026, 12, 4, 1, 59), winter, iv) == Utc(2026, 12, 3, 23, 0), "slot 00:00 local");
		Check(SlotAtOrBefore(Utc(2026, 7, 4, 1, 0), summer, iv) == Utc(2026, 7, 4, 1, 0), "summer: 03:00 local is 01 UTC");
		Check(SlotAtOrBefore(Utc(2026, 12, 4, 2, 5), winter, iv, 240) == Utc(2026, 12, 4, 2, 4), "offset 4 min");
		Check(NextSlotAfter(Utc(2026, 12, 4, 2, 0), winter, iv) == Utc(2026, 12, 4, 5, 0), "next slot");
		Check(SlotAtOrBefore(Utc(2026, 12, 4, 12, 0), winter, 24 * 3600) == Utc(2026, 12, 3, 23, 0), "24 h: local midnight");

		State up;
		const int64_t r0 = Utc(2026, 12, 4, 2, 0); // 03:00 local
		Check(IsUploadDue(r0 + 5, up, true, winter, iv, false), "due: never uploaded");
		up.lastUpload = r0 + 40;
		Check(IsUploadDue(r0 + 600, up, false, winter, iv, false), "due: clock not synced");
		Check(IsUploadDue(r0 - 600, up, true, winter, iv, false), "due: clock went back");
		Check(!IsUploadDue(r0 + 600, up, true, winter, iv, false), "not due: next round");
		Check(IsUploadDue(r0 + 600, up, true, winter, iv, true), "due: buffer half full");
		Check(!IsUploadDue(r0 + iv - 600 + 5, up, true, winter, iv, false), "not due: round before the slot");
		Check(IsUploadDue(r0 + iv + 5, up, true, winter, iv, false), "due: the slot round");
		// An upload by hand at 05:55 local does not replace the 06:00 slot.
		State byHand = up;
		byHand.lastUpload = r0 + iv - 300;
		Check(IsUploadDue(r0 + iv + 5, byHand, true, winter, iv, false), "slot after an upload by hand");

		// One day of rounds: 8 uploads, each in the slot round (local 00, 03, ... h).
		{
			State s;
			s.lastUpload = Utc(2026, 12, 3, 23, 0) + 40;
			int uploads = 0;
			for (int round = 1; round <= 144; round++)
			{
				int64_t start = Utc(2026, 12, 3, 23, 0) + round * 600 + 5;
				if (IsUploadDue(start, s, true, winter, iv, false))
				{
					Check((start - 5 - Utc(2026, 12, 3, 23, 0)) % iv == 0, "upload in a slot round");
					s = AfterAttempt(s, true, start + 35, winter, iv, mi);
					uploads++;
				}
			}
			Check(uploads == 8, "8 uploads a day, got " + std::to_string(uploads));
		}

		// Failed uploads: retry after 1, 2, 4, 8 rounds, never past the next slot; then one try per slot.
		{
			State s;
			s.lastUpload = Utc(2026, 12, 3, 23, 0) + 40;
			std::string tries;
			for (int round = 1; round <= 36; round++)
			{
				int64_t start = Utc(2026, 12, 3, 23, 0) + round * 600 + 5;
				// From round 20 the buffer is half full: while failing that gives no extra tries.
				if (IsUploadDue(start, s, true, winter, iv, round >= 20))
				{
					tries += std::to_string(round) + " ";
					s = AfterAttempt(s, false, start + 35, winter, iv, mi);
				}
			}
			// Slot 03:00 local = round 18; retries after 1, 2, 4, 8 rounds (19, 21, 25, 33); 16 more would pass the
			// 06:00 slot (round 36), so the next try is that slot.
			Check(tries == "18 19 21 25 33 36 ", "retry rounds: " + tries);
			Check(s.failures == 6, "failures counted");
			s = AfterAttempt(s, true, Utc(2026, 12, 4, 5, 0) + 600, winter, iv, mi);
			Check(s.failures == 0 && s.nextRetry == 0, "success resets the backoff");
		}
		Check(RetryRounds(1) == 1 && RetryRounds(2) == 2 && RetryRounds(4) == 8 && RetryRounds(40) == 1024, "retry rounds");

		const int64_t t0 = r0 + 40;
		Check(!IsUploadLate(t0 + iv - 30, t0, iv, mi), "not late: waiting as planned");
		Check(!IsUploadLate(t0 + iv + 570, t0, iv, mi), "not late: the upload round failed once");
		Check(IsUploadLate(t0 + iv + 1200, t0, iv, mi), "late: 20 min after the planned upload");
		Check(IsUploadLate(t0, 0, iv, mi), "late: never uploaded");

		// Thinning while uploads fail.
		Check(KeepWhenFilling(0.9, false, 3), "uploads fine: keep all");
		Check(KeepWhenFilling(0.7, true, 3), "below 3/4: keep all");
		Check(KeepWhenFilling(0.8, true, 4) && !KeepWhenFilling(0.8, true, 5), "3/4: every 2nd round");
		Check(KeepWhenFilling(0.9, true, 8) && !KeepWhenFilling(0.9, true, 6), "7/8: every 4th round");
	}

	if (failures)
	{
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("upload_policy_test: all passed\n");
	return 0;
}
