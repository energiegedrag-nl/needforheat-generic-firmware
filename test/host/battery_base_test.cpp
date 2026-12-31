// Host test of the BatteryBASE policy and cell estimate (include/util/battery_base_policy.hpp, battery_base_cells.hpp).
// Run: sh test/host/run.sh
#include <util/battery_base_cells.hpp>
#include <util/battery_base_policy.hpp>

#include <cmath>
#include <cstdio>

using namespace BatteryBase;

static int failures = 0;

static void Check(bool ok, const char *what)
{
	if (!ok)
	{
		std::printf("FAIL: %s\n", what);
		failures++;
	}
}

static bool Near(double a, double b, double eps = 1e-6) { return std::fabs(a - b) < eps; }

int main()
{
	// Conversions (design.md § 4).
	Check(Near(ChargeCurrentFromAin1(0.91), 0.060), "AIN1 0.91 V is 60 mA");
	Check(Near(ChargeCurrentFromAin1(0.0), 0.0) && Near(ChargeCurrentFromAin1(-0.01), 0.0), "no negative current");
	Check(Near(CellsFromAin0(2.1), 4.2), "AIN0 is half the cells");

	// Decisions.
	Check(Decide(3.90, 4.2, 0.0, false) == Action::Start, "LiPo low, cells good: start");
	Check(Decide(3.96, 4.2, 0.0, false) == Action::None, "LiPo high enough: nothing");
	Check(Decide(3.90, 2.9, 0.0, false) == Action::None, "cells empty: do not start");
	Check(Decide(3.90, 4.2, 0.055, false) == Action::None, "already charging: nothing");
	Check(Decide(3.90, 4.2, 0.002, false) == Action::Start, "trickle below C/20 does not count as charging");
	Check(Decide(3.90, 4.2, 0.0, true) == Action::Inhibit, "external power: inhibit");
	Check(Decide(3.90, 4.2, 0.055, true) == Action::Inhibit, "external power stops a running charge");
	Check(Decide(0, 4.2, 0.0, false) == Action::None, "no LiPo reading: nothing");
	Check(Decide(3.90, 3.40, 0.0, false, true) == Action::None, "set exhausted: no start, though the cells recovered at rest");
	Check(Decide(3.90, 3.40, 0.0, true, true) == Action::Inhibit, "set exhausted, on USB: still inhibit");

	// Cells exhausted: a charge cut by U4, a failed start, a NiMH set settled below 3.30 V (device 8's LADDA set, the
	// end expected around 17-12-2026: rest before a charge 3.947 -> 3.740 V over five charges, under a charge 3.72 -> 3.49 V).
	{
		const int64_t t0 = 1796000000;
		CellsState s;
		OnRest(s, 3.67, t0);
		s.used_mAh = 521;
		CountCharge(s, 0.060, t0 + 600); // a charge starts
		CellsState cut = s;
		Check(OnChargeEnded(cut, 3.98) && cut.exhausted && Near(Left_mAh(cut), 0) && Near(Left_J(cut), 0),
			  "ended at 60 mA with the LiPo at 3.98 V: cut by U4, set empty");
		Check(!OnChargeEnded(cut, 3.98), "the same again: no change (no NVS write)");
		Check(Decide(3.98, 3.45, 0.0, false, cut.exhausted) == Action::None, "and no new start next round");

		CellsState normal = s;
		CountCharge(normal, 0.030, t0 + 7200); // tapering towards the end
		Check(!OnChargeEnded(normal, 4.13) && !normal.exhausted && Left_mAh(normal) > 0,
			  "ended at 30 mA with the LiPo at 4.13 V: a normal end");
		CellsState late = normal;
		Check(!OnChargeEnded(late, 4.02) && !late.exhausted,
			  "cut late, near the end (30 mA): not seen, the next charge is cut earlier (no false alarm)");
		CellsState full = s;
		CountCharge(full, 0.060, t0 + 1200);
		Check(!OnChargeEnded(full, 4.12) && !full.exhausted, "ended at 60 mA but the LiPo full: not cut");

		CellsState none;
		OnRest(none, 3.67, t0);
		Check(!OnChargeEnded(none, 3.98), "no charge ran: nothing ended");

		CellsState alarm = cut; // a false alarm: U3 (LiPo below 3.5 V) starts a charge in hardware, and it completes
		CountCharge(alarm, 0.030, t0 + 3 * 86400);
		Check(OnChargeEnded(alarm, 4.13) && !alarm.exhausted && Left_mAh(alarm) > 0,
			  "a charge that ends with the LiPo full clears exhausted");

		CellsState fail;
		OnRest(fail, 3.40, t0);
		Check(OnStartFailed(fail) && fail.exhausted && Near(Left_mAh(fail), 0), "a start without current: empty");
		Check(!OnStartFailed(fail), "again: no change");
		CellsState noSet;
		Check(!OnStartFailed(noSet) && !noSet.exhausted, "no set seen yet: nothing to mark");

		bool newSet = false;
		Check(OnRest(fail, 4.38, t0 + 600, CellsModel(), &newSet) && newSet && !fail.exhausted && Left_mAh(fail) > 0,
			  "new cells clear exhausted");

		// Device 8, 22-12-2026: the charge ran at boot (59.9 mA) and was gone at the measurement (0.7 mA).
		CellsState inRound;
		OnRest(inRound, 3.40, t0);
		CellsState running = inRound, stopped = inRound, tail = inRound, full2 = inRound, unread = inRound;
		Check(OnCutInRound(inRound, 0.0599, 0.0007, 3.70) && inRound.exhausted && Near(Left_mAh(inRound), 0),
			  "cut within the round: empty");
		Check(!OnCutInRound(inRound, 0.0599, 0.0007, 3.70), "again: no change");
		Check(!OnCutInRound(running, 0.0599, 0.0598, 3.70), "still charging: not cut");
		Check(!OnCutInRound(stopped, 0, 0.0007, 3.70), "no charge ran: not cut");
		Check(!OnCutInRound(tail, 0.030, 0.0007, 4.05), "ended at 30 mA: a normal end");
		Check(!OnCutInRound(full2, 0.0599, 0.0007, 4.12), "the LiPo full: not cut");
		Check(!OnCutInRound(unread, 0.0599, -1, 3.70), "current not read: unknown");

		// The same day: an empty set taken out for three days and put back.
		CellsState back;
		OnRest(back, 3.55, t0);
		back.used_mAh = 532.5;
		back.exhausted = true;
		newSet = true;
		Check(!OnRest(back, 0.010, t0 + 600, CellsModel(), &newSet) && !newSet && Near(back.lastRest_V, 3.55),
			  "no cells in the holder: no resting voltage");
		OnRest(back, 3.60, t0 + 3 * 86400, CellsModel(), &newSet);
		Check(!newSet && back.exhausted && Near(back.used_mAh, 532.5), "the same empty cells put back: still empty");
		Check(OnRest(back, 4.35, t0 + 4 * 86400, CellsModel(), &newSet) && newSet && !back.exhausted, "charged cells: a new set");
		CellsState holder;
		Check(!OnRest(holder, 0.010, t0) && holder.lowestRest_V < 0, "never any cells: no set");

		CellsState nimh;
		OnRest(nimh, 3.40, t0);
		Check(!nimh.exhausted && Left_mAh(nimh) > 0, "NiMH at 3.40 V: not empty");
		Check(OnRest(nimh, 3.28, t0 + 600) && nimh.exhausted && Near(Left_mAh(nimh), 0),
			  "NiMH settled below 3.30 V (1.10 V per cell): empty");
		CellsState alk;
		OnRest(alk, 4.70, t0);
		alk.lowestRest_V = alk.lastRest_V = 3.30;
		OnRest(alk, 3.20, t0 + 600);
		Check(!alk.exhausted && Left_mAh(alk) > 0, "alkaline at 3.20 V: not empty yet (below 3.0 V)");
	}

	// Cells: a new set and its kind.
	{
		CellsState s;
		const int64_t t = 1796000000;
		bool newSet = false;
		Check(Left_mAh(s) == -1 && Left_J(s) == 0, "no set seen: unknown, no energy");
		Check(OnRest(s, 4.389, t, CellsModel(), &newSet) && newSet && s.chemistry == Chemistry::NiMH &&
				  Near(s.lowestRest_V, 4.389) && Near(s.lastRest_V, 4.389),
			  "LADDA just charged: NiMH");
		Check(Near(Left_mAh(s), 610), "a full NiMH set gives 610 mAh");
		Check(!OnRest(s, 4.38, t), "a little lower: no change (no NVS write)");
		Check(OnRest(s, 4.36, t, CellsModel(), &newSet) && !newSet && Near(s.lowestRest_V, 4.36) &&
				  s.chemistry == Chemistry::NiMH,
			  "lower in steps");
		s.used_mAh = 50;
		Check(OnRest(s, 4.45, t, CellsModel(), &newSet) && !newSet && Near(s.used_mAh, 50) && Near(s.lowestRest_V, 4.36),
			  "recovering a little: same set, lowest kept");
		Check(!OnRest(s, 0, t), "no reading: nothing");

		CellsState a;
		Check(OnRest(a, 4.72, t) && a.chemistry == Chemistry::Alkaline && Near(Left_mAh(a), 1010), "fresh alkaline");
		a.used_mAh = 300;
		Check(OnRest(a, 3.9, t, CellsModel(), &newSet) && !newSet && Near(a.used_mAh, 300), "alkaline lower: same set, count kept");
		Check(OnRest(a, 4.70, t, CellsModel(), &newSet) && newSet && Near(a.used_mAh, 0) && a.chemistry == Chemistry::Alkaline,
			  "new alkaline set (a jump): count reset");
		CellsState b = a;
		b.lowestRest_V = b.lastRest_V = 3.4;
		Check(OnRest(b, 4.39, t, CellsModel(), &newSet) && newSet && b.chemistry == Chemistry::NiMH && Near(b.used_mAh, 0),
			  "NiMH after alkaline: new NiMH set");
		b.lowestRest_V = 2.9;
		Check(Near(Left_mAh(b), 0), "settled rest below the start threshold: nothing left");
	}

	// Cells: a nearly empty LADDA set recovers fast after a charge (device 12, 30-12-2026, readings every 10 minutes).
	{
		CellsState s;
		const int64_t t0 = 1796000000;
		bool newSet = false;
		OnRest(s, 3.847, t0);
		s.used_mAh = 143;
		CountCharge(s, 0.0503, t0 + 600);
		CountCharge(s, 0.0482, t0 + 1200);
		OnRest(s, 3.330, t0 + 1800, CellsModel(), &newSet);
		CountCharge(s, 0.0007, t0 + 1800);
		const double used = s.used_mAh;
		const double rest[] = {3.484, 3.531, 3.549, 3.560, 3.568, 3.573, 3.578, 3.582};
		bool any = newSet;
		for (int i = 0; i < 8; i++)
		{
			OnRest(s, rest[i], t0 + 2400 + i * 600, CellsModel(), &newSet);
			any = any || newSet;
		}
		Check(!any && used > 143 && Near(s.used_mAh, used), "fast recovery after a charge: same set, count kept");

		CellsState soon = s;
		soon.lastRest_V = 3.330;
		Check(OnRest(soon, 4.20, t0 + 2400, CellsModel(), &newSet) && newSet && Near(soon.used_mAh, 0),
			  "charged cells put in within the hour after a charge: a new set");
		Check(OnRest(s, 3.80, t0 + 86400, CellsModel(), &newSet) && newSet, "settled: a jump of 0.15 V is a new set");
	}

	// Cells: the sag under a charge and the recovery after it (device 8, BatteryBASE with LADDA, 7 to 11-12-2026).
	{
		CellsState s;
		const int64_t t0 = 1796000000;
		OnRest(s, 3.948, t0);
		s.used_mAh = 263;
		CountCharge(s, 0.060, t0 + 600);
		Check(!Settled(s, t0 + 1200), "a charge running: not settled");
		CountCharge(s, 0.029, t0 + 7800);
		CountCharge(s, 0.0007, t0 + 8400);
		Check(s.chargeEndTime == t0 + 8400 && !Settled(s, t0 + 8400 + 600), "just after a charge: not settled");
		s.used_mAh = 263; // what the charge counted is tested below; here the voltages
		Check(Settled(s, t0 + 8400 + 3600), "an hour after: settled");
		bool newSet = true;
		Check(OnRest(s, 3.656, t0 + 9000, CellsModel(), &newSet) && !newSet && Near(s.lowestRest_V, 3.948) &&
				  Near(s.lastRest_V, 3.656),
			  "ten minutes after a charge: no new lowest");
		double v = 3.656;
		bool anyNew = false;
		for (int i = 1; i <= 180; i++) // 30 h of slow recovery, 10-minute rounds
		{
			v += (3.803 - 3.656) / 180;
			OnRest(s, v, t0 + 9000 + i * 600, CellsModel(), &newSet);
			anyNew = anyNew || newSet;
		}
		Check(!anyNew && Near(s.used_mAh, 263), "recovering +0.147 V over 30 h is not a new set");
		Check(Near(Left_mAh(s), 610 - 263), "count kept");

		// Near the end of an alkaline set (empty below 3.0 V at rest): under a charge below 3.0 V, at rest above it.
		CellsState e;
		OnRest(e, 3.30, t0);
		e.chemistry = Chemistry::Alkaline;
		e.used_mAh = 450;
		CountCharge(e, 0.060, t0 + 600);
		CountCharge(e, 0.0007, t0 + 1200);
		Check(Left_mAh(e) > 0, "a reading of 2.95 V under load does not empty the estimate (it is not a rest reading)");
		OnRest(e, 2.98, t0 + 1800);
		Check(Left_mAh(e) > 0 && Near(e.lowestRest_V, 3.30), "2.98 V just after a charge: not settled, not empty");
		OnRest(e, 3.05, t0 + 1200 + 3600);
		Check(Left_mAh(e) > 0 && Near(e.lowestRest_V, 3.05), "recovered to 3.05 V, settled: lower, not empty");
		OnRest(e, 2.97, t0 + 1200 + 7200);
		Check(Near(Left_mAh(e), 0), "settled below 3.0 V: empty");
	}

	// Cells: a set that gives more than the model.
	{
		CellsState s;
		const int64_t t0 = 1796000000;
		OnRest(s, 4.389, t0);
		s.used_mAh = 538;
		Check(Near(Left_mAh(s), 72), "below the capacity: capacity - counted");
		s.used_mAh = 608;
		Check(Near(Left_mAh(s), 61), "near the capacity, not empty: at least a tenth of it");
		s.used_mAh = 700;
		Check(Near(Left_mAh(s), 61), "past the capacity, not empty: still a tenth");
		s.lowestRest_V = s.lastRest_V = 3.2;
		bool newSet = false;
		Check(OnRest(s, 4.38, t0 + 600, CellsModel(), &newSet) && newSet, "new LADDA set");
		Check(Near(s.nimhCap_mAh, 610 + 0.5 * (700 - 610)) && Near(Capacity_mAh(s), 655) && Near(Left_mAh(s), 655),
			  "the next set expects halfway to what the last one gave");
		s.used_mAh = 300;
		s.lowestRest_V = s.lastRest_V = 3.4;
		OnRest(s, 4.38, t0 + 1200);
		Check(Near(s.nimhCap_mAh, 655), "a set that gave less (taken out early): capacity kept");
		s.used_mAh = 5000;
		s.lowestRest_V = s.lastRest_V = 3.4;
		OnRest(s, 4.38, t0 + 1800);
		Check(Near(s.nimhCap_mAh, 1220), "never above twice the model");
		CellsState old;
		old.chemistry = Chemistry::NiMH;
		old.nimhCap_mAh = 502;
		Check(Near(Capacity_mAh(old), 610), "learned against the lower model until rc.33: the model wins");
		s.lowestRest_V = s.lastRest_V = 3.4;
		OnRest(s, 4.72, t0 + 2400);
		Check(s.chemistry == Chemistry::Alkaline && Near(Capacity_mAh(s), 1010), "alkaline keeps its own capacity");
	}

	// Cells: counting the charge into the LiPo.
	{
		CellsState s;
		const int64_t t0 = 1796000000;
		OnRest(s, 4.3, t0);
		Check(!CountCharge(s, 0.0007, t0), "no charge, none running: nothing to store");
		Check(CountCharge(s, 0.060, t0) && Near(s.used_mAh, 0) && s.lastChargeTime == t0, "charge starts: noted, nothing counted yet");
		Check(CountCharge(s, 0.060, t0 + 600) && Near(s.used_mAh, 10.0), "10 minutes at 60 mA: 10 mAh");
		Check(CountCharge(s, 0.040, t0 + 1200) && Near(s.used_mAh, 10.0 + 50.0 / 6), "mean of 60 and 40 mA over 10 minutes");
		Check(CountCharge(s, 0.0007, t0 + 1800) && Near(s.used_mAh, 10.0 + 50.0 / 6 + 20.0 / 6) && s.lastChargeTime == 0,
			  "stopped in between: half the gap at the last current");
		Check(!CountCharge(s, 0.0007, t0 + 2400), "no charge afterwards: nothing more");
		double before = s.used_mAh;
		CountCharge(s, 0.060, t0 + 3000);
		CountCharge(s, 0.060, t0 + 3000 + 10 * 3600);
		Check(Near(s.used_mAh, before + 30.0), "a long gap counts at most 30 minutes");
		Check(!CountCharge(s, 0.060, 0), "no clock: nothing");
		Check(Near(Left_mAh(s), 610 - s.used_mAh), "left = capacity - counted");
		Check(Near(Left_J(s), (610 - s.used_mAh) * 0.74 * 3.7 * 3.6), "as energy at 3.7 V");
		s.used_mAh = 900;
		Check(Near(Left_mAh(s), 61), "past the capacity: a tenth until the cells are empty at rest");
	}

	Check(CellsIn(3.53) && !CellsIn(0.010) && CellsIn(-1), "cells in the holder; a failed reading counts as yes");

	// Cells: NVS text.
	{
		CellsState s;
		s.chemistry = Chemistry::Alkaline;
		s.used_mAh = 123.4;
		s.lowestRest_V = 4.512;
		s.lastChargeTime = 1796000000;
		s.lastCharge_A = 0.0592;
		s.chargeEndTime = 1796003600;
		s.nimhCap_mAh = 516;
		s.lastRest_V = 4.601;
		CellsState r;
		Check(Parse(Serialize(s), r) && r.chemistry == Chemistry::Alkaline && Near(r.used_mAh, 123.4) &&
				  Near(r.lowestRest_V, 4.512) && r.lastChargeTime == 1796000000 && Near(r.lastCharge_A, 0.0592) &&
				  r.chargeEndTime == 1796003600 && Near(r.nimhCap_mAh, 516) && r.alkalineCap_mAh == -1 &&
				  Near(r.lastRest_V, 4.601),
			  "serialize and parse");
		Check(!r.exhausted, "not exhausted");
		s.exhausted = true;
		Check(Parse(Serialize(s), r) && r.exhausted, "exhausted is kept");
		CellsState rc29;
		Check(Parse("1,440.2,3.569,0,0.0000,1797000000,-1.0,-1.0,3.660", rc29) && !rc29.exhausted &&
				  Near(rc29.used_mAh, 440.2) && rc29.chargeEndTime == 1797000000 && Near(rc29.lastRest_V, 3.660),
			  "the nine-field form of rc.29 (device 8) still reads, not exhausted");
		CellsState bad;
		Check(!Parse("1,440.2,3.569,0,0.0000,1797000000,-1.0,-1.0,3.660,2", bad) && bad.lowestRest_V == -1,
			  "exhausted other than 0 or 1 is refused");
		CellsState old;
		Check(Parse("1,351.2,3.656,0,0.0000", old) && old.chemistry == Chemistry::NiMH && Near(old.used_mAh, 351.2) &&
				  Near(old.lowestRest_V, 3.656) && old.chargeEndTime == 0 && old.nimhCap_mAh == -1 && old.lastRest_V == -1,
			  "the five-field form of rc.27 (device 8) still reads");
		bool newSet = true;
		Check(OnRest(old, 3.80, 1796000000, CellsModel(), &newSet) && !newSet && Near(old.used_mAh, 351.2) &&
				  Near(old.lastRest_V, 3.80),
			  "after the upgrade: 0.144 V above the old lowest is no new set, it starts lastRest");
		CellsState u;
		Check(!Parse("x", u) && !Parse("3,1,4.2,0,0", u) && !Parse("1,1,4.2,0,0,9", u) && u.lowestRest_V == -1,
			  "garbage is refused");
	}

	if (failures)
	{
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("battery_base_test: all passed\n");
	return 0;
}
