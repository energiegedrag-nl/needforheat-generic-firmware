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

	// Cells: a new set and its kind.
	{
		CellsState s;
		Check(Left_mAh(s, 4.3) == -1 && Left_J(s, 4.3) == 0, "no set seen: unknown, no energy");
		Check(OnRest(s, 4.389) && s.chemistry == Chemistry::NiMH && Near(s.lowestRest_V, 4.389), "LADDA just charged: NiMH");
		Check(Near(Left_mAh(s, 4.389), 472), "a full NiMH set gives 472 mAh");
		Check(!OnRest(s, 4.38), "a little lower: no change (no NVS write)");
		Check(OnRest(s, 4.36) && Near(s.lowestRest_V, 4.36) && s.chemistry == Chemistry::NiMH, "lower in steps");
		Check(!OnRest(s, 4.45), "recovering a little: same set");
		Check(!OnRest(s, 0), "no reading: nothing");

		CellsState a;
		Check(OnRest(a, 4.72) && a.chemistry == Chemistry::Alkaline && Near(Left_mAh(a, 4.72), 749), "fresh alkaline");
		a.used_mAh = 300;
		Check(OnRest(a, 3.9) && Near(a.used_mAh, 300), "alkaline lower: same set, count kept");
		Check(OnRest(a, 4.70) && Near(a.used_mAh, 0) && a.chemistry == Chemistry::Alkaline, "new alkaline set: count reset");
		CellsState b = a;
		b.lowestRest_V = 3.4;
		Check(OnRest(b, 4.39) && b.chemistry == Chemistry::NiMH && Near(b.used_mAh, 0), "NiMH after alkaline: new NiMH set");
		Check(Near(Left_mAh(b, 2.9), 0), "below the start threshold: nothing left");
	}

	// Cells: counting the charge into the LiPo.
	{
		CellsState s;
		OnRest(s, 4.3);
		const int64_t t0 = 1796000000;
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
		Check(Near(Left_mAh(s, 4.2), 472 - s.used_mAh), "left = capacity - counted");
		Check(Near(Left_J(s, 4.2), (472 - s.used_mAh) * 3.7 * 3.6), "as energy at 3.7 V");
		s.used_mAh = 900;
		Check(Near(Left_mAh(s, 4.2), 0), "never below zero");
	}

	// Cells: NVS text.
	{
		CellsState s;
		s.chemistry = Chemistry::Alkaline;
		s.used_mAh = 123.4;
		s.lowestRest_V = 4.512;
		s.lastChargeTime = 1796000000;
		s.lastCharge_A = 0.0592;
		CellsState r;
		Check(Parse(Serialize(s), r) && r.chemistry == Chemistry::Alkaline && Near(r.used_mAh, 123.4) &&
				  Near(r.lowestRest_V, 4.512) && r.lastChargeTime == 1796000000 && Near(r.lastCharge_A, 0.0592),
			  "serialize and parse");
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
