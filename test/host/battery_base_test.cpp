// Host test of the BatteryBASE policy (include/util/battery_base_policy.hpp). Run: sh test/host/run.sh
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

	if (failures)
	{
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("battery_base_test: all passed\n");
	return 0;
}
