// Host tests of include/util/battery_monitor.hpp.
#include <util/battery_monitor.hpp>

#include <cmath>
#include <cstdio>
#include <string>

using namespace BatteryMonitor;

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
	// State of charge from the voltage (table from the discharge of December 2026, see the header).
	Check(Near(SocFromVoltage(4.30), 1.0) && Near(SocFromVoltage(4.13), 1.0), "full");
	Check(Near(SocFromVoltage(3.70), 0.259), "3.70 V: a table point");
	Check(Near(SocFromVoltage(3.78), (0.499 + 0.554) / 2), "interpolated (halfway between 3.76 and 3.80 V)");
	Check(Near(SocFromVoltage(3.40), 0.0) && SocFromVoltage(3.13) == 0.0, "empty");
	for (double v = 3.35; v < 4.2; v += 0.005)
		Check(SocFromVoltage(v + 0.005) >= SocFromVoltage(v), "the table never goes down");

	// Switching off at a low resting voltage: only on battery, and on the second low round in a row.
	{
		bool low = false;
		Check(!SwitchOffDue(SWITCH_OFF_V + 0.01, true, false, low) && !low, "above the limit: stays on");
		Check(!SwitchOffDue(SWITCH_OFF_V, true, false, low) && low, "first low round: only noted");
		Check(SwitchOffDue(SWITCH_OFF_V - 0.01, true, false, low) && low, "second low round: switch off");
		Check(SwitchOffDue(SWITCH_OFF_V - 0.01, true, false, low), "switched on again without charging: off again");
		Check(!SwitchOffDue(SWITCH_OFF_V + 0.02, true, false, low) && !low, "recovered: the mark is gone");
		low = false;
		Check(SwitchOffDue(3.50, true, false, low), "3.50 V: at once");
		low = false;
		Check(!SwitchOffDue(3.40, false, false, low) && !low, "USB or a start by hand: never");
		low = true;
		Check(!SwitchOffDue(3.40, false, false, low) && low, "a start by hand keeps the mark");
		Check(!SwitchOffDue(3.55, true, true, low) && !low, "a BatteryBASE charges: stays on, the mark is gone");
		low = false;
		Check(!SwitchOffDue(0.0, true, false, low) && !low, "no reading: stays on");
		low = true;
		Check(!SwitchOffDue(0.0, true, false, low) && low, "no reading: the mark stays");
	}

	// With cells in a BatteryBASE the limits are higher: its hardware started a charge from empty cells at 3.608 V.
	{
		bool low = false;
		Check(!SwitchOffDue(3.66, true, false, low, true) && !low, "cells in, 3.66 V: stays on");
		Check(!SwitchOffDue(3.65, true, false, low, true) && low, "cells in, 3.65 V: first low round");
		Check(SwitchOffDue(3.64, true, false, low, true), "cells in: off at the second low round, before 3.608 V");
		Check(!SwitchOffDue(3.64, true, false, low, false) && !low, "cells taken out: stays on until 3.60 V");
		Model with, without;
		SetLimits(with, true);
		SetLimits(without, false);
		Check(Near(without.emptySoc, Model().emptySoc) && Near(without.criticalSoc, Model().criticalSoc), "no cells: the model's limits");
		Check(LevelFor(30, SocFromVoltage(3.68), with, Level::Ok) == Level::Critical, "cells in: nearly empty from 3.68 V");
		Check(LevelFor(30, SocFromVoltage(3.70), with, Level::Ok) == Level::Ok, "cells in, 3.70 V: not yet");
		Check(LevelFor(30, SocFromVoltage(3.68), without, Level::Ok) == Level::Ok, "no cells, 3.68 V: not yet");
		Check(LevelFor(0, SocFromVoltage(3.65), with, Level::Critical) == Level::Empty, "cells in: empty at 3.65 V");
		const double less_h = HoursLeft(0.5, without, 1.0) - HoursLeft(0.5, with, 1.0);
		Check(less_h > 13 && less_h < 16, "cells in: about 15 h less");
	}

	// USB: near 4.2 V, a clear rise between two readings, or a full cell held by the charger.
	State s;
	Check(OnUsb(4.18, s), "usb by voltage");
	Check(!OnUsb(4.05, s), "no usb without history");
	Check(!OnUsb(4.14, s), "4.14 V on battery is not usb");
	s.level = Level::Usb;
	Check(OnUsb(4.14, s), "full cell on the charger (4.14 V for hours) stays usb");
	Check(!OnUsb(4.10, s), "below 4.12 V: plug pulled");
	s.level = Level::Ok;
	s.lastVoltage = 3.80;
	Check(OnUsb(3.86, s), "usb by rise");
	Check(!OnUsb(3.82, s), "small rise is noise");

	Model m; // 5195 J, 85% usable, 26.2 J/h
	Check(Near(m.emptySoc, SocFromVoltage(SWITCH_OFF_V)), "empty is where the module switches itself off");
	// Full: 163 h until the switch-off at 3.60 V, as measured from 15 to 22-12-2026.
	Check(std::fabs(HoursLeft(1.0, m, 1.0) - 163) < 2, "hours of a full battery");
	Check(std::fabs(HoursLeft(SocFromVoltage(3.70), m, 1.0) - 38) < 2, "hours at 3.70 V");
	Check(Near(HoursLeft(0.004, m, 1.0), 0.0), "hours below empty");
	Check(Near(HoursLeft(0.5, m, 2.0), HoursLeft(0.5, m, 1.0) / 2), "factor halves the hours");
	Check(HoursLeft(1.0, m, MAX_FACTOR) < 9, "a device that stays on (about 490 J/h) can learn hours");

	// Levels and hysteresis.
	Check(LevelFor(100, 0.5, m, Level::Unknown) == Level::Ok, "ok");
	Check(LevelFor(20, 0.5, m, Level::Ok) == Level::Day, "day");
	Check(LevelFor(5, 0.5, m, Level::Day) == Level::Today, "today");
	Check(LevelFor(0.5, 0.5, m, Level::Today) == Level::Critical, "critical");
	Check(LevelFor(10, 0.03, m, Level::Ok) == Level::Empty, "empty by charge");
	Check(LevelFor(30, 0.10, m, Level::Ok) == Level::Critical, "past the knee: critical whatever the hours say");
	Check(LevelFor(6.5, 0.5, m, Level::Today) == Level::Today, "no flapping back to day at 6.5 h");
	Check(LevelFor(8, 0.5, m, Level::Today) == Level::Day, "back to day at 8 h");
	Check(LevelFor(1.1, 0.5, m, Level::Critical) == Level::Critical, "no flapping out of critical");
	Check(LevelFor(26, 0.5, m, Level::Day) == Level::Day, "no flapping to ok at 26 h");
	Check(LevelFor(31, 0.5, m, Level::Day) == Level::Ok, "ok again at 31 h");

	Check(BarsFor(0.9) == 4 && BarsFor(0.6) == 3 && BarsFor(0.3) == 2 && BarsFor(0.1) == 1 && BarsFor(0.05) == 0, "bars");

	// Update: on USB, then on battery with learning of the real use.
	State st;
	bool dirty = false;
	Reading r = Update(st, 4.19, 1000, m, dirty);
	Check(r.usb && r.level == Level::Usb && dirty, "update on usb");
	Check(st.learnFrom == -1, "on usb: learning waits for the plug to be pulled");
	r = Update(st, 4.10, 2000, m, dirty); // plug pulled: below 4.12 and not rising
	Check(!r.usb && r.level == Level::Ok && r.hours > 0 && dirty, "plug pulled: on battery");
	Check(st.learnFrom == 2000 + SETTLE_S && st.sampleSoc < 0, "plug pulled: no learning point while it settles");
	r = Update(st, 4.08, 2000 + SETTLE_S - 600, m, dirty);
	Check(st.sampleSoc < 0 && Near(st.factor, 1.0), "still settling");
	const int64_t t0 = 2000 + SETTLE_S;
	r = Update(st, 4.07, t0, m, dirty);
	Check(st.sampleTime == t0 && dirty, "settled: learning starts");
	double soc0 = st.sampleSoc;
	r = Update(st, 4.065, t0 + 600, m, dirty);
	Check(st.sampleTime == t0 && Near(st.factor, 1.0), "too soon to learn");
	// 12 hours later the charge dropped from 0.84 to 0.75, close to the model: a smoothed step.
	r = Update(st, 3.99, t0 + 12 * 3600, m, dirty);
	double soc1 = SocFromVoltage(3.99);
	double ratio = (soc0 - soc1) * m.capacity_J * m.usable / 12.0 / m.perHour_J;
	Check(ratio > 0.5 && ratio < 2 && Near(st.factor, 0.7 + 0.3 * ratio, 1e-9), "factor learned (smoothed)");
	Check(st.sampleTime == t0 + 12 * 3600 && Near(st.sampleSoc, soc1), "new learning point");
	Check(dirty, "learning step is written");
	Check(Near(r.hours, HoursLeft(soc1, m, st.factor)), "hours use the factor");
	r = Update(st, 3.989, t0 + 12 * 3600 + 600, m, dirty);
	Check(!dirty, "unchanged reading is not written (spares the flash)");
	double learned = st.factor;
	r = Update(st, 4.18, t0 + 13 * 3600, m, dirty);
	Check(r.usb && st.sampleSoc < 0 && Near(st.factor, learned), "usb again: learning point dropped, factor kept");

	// Device 7 on 6-12-2026: after USB the voltage fell from 4.07 to 4.05 V in 2 h without that use. Learned at once
	// that read as about 5 times the model (290 h left became 61 h); now nothing is learned while it settles.
	{
		State d;
		const int64_t u = 1796000000;
		Update(d, 4.16, u, m, dirty, false, true); // on USB (flash, pairing)
		Update(d, 4.10, u + 600, m, dirty, true);  // plug pulled, woken by the alarm
		Update(d, 4.07, u + 1200, m, dirty, true);
		Update(d, 4.00, u + 2 * 3600 + 1200, m, dirty, true); // the surface charge gone: 0.10 less in 2 h
		Check(Near(d.factor, 1.0) && d.sampleSoc < 0, "settling after USB is not learned as use");
	}

	// A fresh state (after an erase) waits too: device 8 on 6-12-2026 took a point at 4.12 V in its first round.
	{
		State e;
		Update(e, 4.12, 1796000000, m, dirty, true);
		Check(e.learnFrom == 1796000000 + SETTLE_S && e.sampleSoc < 0, "fresh state: learning waits to settle");
		Update(e, 4.05, 1796000000 + 2 * 3600, m, dirty, true);
		Check(Near(e.factor, 1.0), "fresh state: settling not learned");
	}

	// A device that uses far more than modelled (one that does not switch off) learns it in one step, given 6 hours.
	// (learnFrom 0: settled already.)
	{
		State high;
		high.learnFrom = 0;
		Update(high, 4.05, 1000, m, dirty);			   // 0.81
		Update(high, 3.82, 1000 + 6 * 3600, m, dirty); // 0.43 after 6 h: about 280 J/h
		Check(high.factor > 5, "far-off model corrected at once");
		State shortHigh;
		shortHigh.learnFrom = 0;
		Update(shortHigh, 4.05, 1000, m, dirty);			// 0.81
		Update(shortHigh, 3.95, 1000 + 2 * 3600, m, dirty); // 0.68 after 2 h: about 290 J/h
		Check(shortHigh.factor > 1.5 && shortHigh.factor < 4, "far off after only 2 h: a smoothed step");
	}

	// A full cell on battery reads above the USB threshold; after a wake-up by the RTC alarm it is known to be battery.
	{
		State fresh;
		Check(Update(fresh, 4.22, 1000, m, dirty).usb, "4.22 V without a hint: usb");
		State known;
		Reading k = Update(known, 4.22, 1000, m, dirty, true);
		Check(!k.usb && k.hours > 100 && k.level == Level::Ok, "4.22 V woken by the RTC alarm: battery, days left");
	}

	// A BatteryBASE charge (6-12-2026: counted as USB, so the module uploaded every round): not external power, no
	// learning from the charging voltage, the hours at its start counted down, cleared when it ends.
	{
		State b;
		const int64_t t0 = 1795000000;
		Reading before = Update(b, 3.95, t0, m, dirty, true, false, 50000);
		Check(!before.usb && !before.charging && before.hours > 0, "on battery before the charge");
		const double sampleSoc = b.sampleSoc;
		const double factor = b.factor;
		NoteChargeStart(b, t0, before.hours);
		Reading c1 = Update(b, 4.10, t0 + 600, m, dirty, true, false, 49000, true);
		Check(c1.charging && !c1.usb, "charging: not usb");
		Check(Near(c1.hours, before.hours - 600 / 3600.0, 1e-9), "charging: counted down from the start");
		Check(c1.level == before.level, "charging: level kept");
		Reading c2 = Update(b, 4.13, t0 + 2 * 3600, m, dirty, false, false, 40000, true);
		Check(!c2.usb && Near(c2.hours, before.hours - 2.0, 1e-9), "charging, not woken by the alarm, high voltage: still not usb");
		Check(Near(b.sampleSoc, sampleSoc) && Near(b.factor, factor), "nothing learned while charging");
		Reading after = Update(b, 4.10, t0 + 2 * 3600 + 600, m, dirty, true, false, 40000);
		Check(!after.charging && b.chargeStart == 0 && b.chargeHours < 0 && dirty, "charge over: cleared and written");
		Check(b.learnFrom == t0 + 2 * 3600 + 600 + SETTLE_S && b.sampleSoc < 0, "charge over: learning waits to settle");
		State u;
		NoteChargeStart(u, t0, 100);
		Reading onUsb = Update(u, 4.10, t0 + 600, m, dirty, false, true, 40000, true);
		Check(onUsb.usb && !onUsb.charging && u.chargeStart == 0, "USB wins over charging");
		State unknown;
		Check(Update(unknown, 4.10, t0, m, dirty, true, false, 40000, true).hours < 0, "charging without a noted start: unknown");
	}

	// The measured discharge itself (minutes after the end of a BatteryBASE charge, resting voltage; 15 to 22-12-2026):
	// it switched off at 3.60 V would have been after 163 h. The table comes from it, so this checks the arithmetic,
	// the learning on top of it and the levels, not the table.
	{
		static const double run[][2] = {
			{0, 4.127}, {190, 4.097}, {380, 4.077}, {570, 4.067}, {760, 4.047}, {950, 4.027}, {1140, 4.017}, {1330, 4.007}, {1520, 3.997}, {1710, 3.977}, {1900, 3.957}, {2090, 3.937}, {2280, 3.927}, {2470, 3.917}, {2660, 3.907}, {2850, 3.897}, {3050, 3.887}, {3240, 3.877}, {3430, 3.867}, {3620, 3.857}, {3810, 3.837}, {4000, 3.827}, {4190, 3.817}, {4380, 3.807}, {4570, 3.797}, {4760, 3.787}, {4950, 3.767}, {5140, 3.757}, {5330, 3.747}, {5520, 3.737}, {5710, 3.737}, {5900, 3.737}, {6090, 3.737}, {6290, 3.727}, {6480, 3.717}, {6670, 3.717}, {6860, 3.707}, {7050, 3.707}, {7240, 3.707}, {7430, 3.707}, {7620, 3.697}, {7810, 3.687}, {8000, 3.677}, {8190, 3.677}, {8380, 3.667}, {8570, 3.667}, {8760, 3.657}, {8950, 3.647}, {9140, 3.627}, {9330, 3.617}, {9530, 3.617}, {9720, 3.607}};
		State d;
		bool ok = true;
		for (const auto &p : run)
		{
			const double left_h = 163.0 - p[0] / 60.0;
			Reading x = Update(d, p[1], 1797000000 + static_cast<int64_t>(p[0]) * 60, m, dirty, true, false, -1);
			if (left_h > 12 && (x.usb || std::fabs(x.hours - left_h) > 0.25 * left_h))
			{
				std::printf("  december %.0f min: %.3f V, %.1f h estimated, %.1f h left, factor %.2f\n", p[0], p[1], x.hours, left_h, d.factor);
				ok = false;
			}
		}
		Check(ok, "replay of December: hours within 25 % until 12 h before the end");
	}

	// A nearly empty cell after 50 minutes on USB (22 to 23-12-2026, minutes after the plug was pulled).
	{
		static const double run[][2] = {
			{8, 3.712}, {38, 3.709}, {68, 3.705}, {98, 3.703}, {128, 3.692}, {158, 3.692}, {188, 3.690}, {218, 3.683},
			{248, 3.682}, {278, 3.678}, {308, 3.678}, {338, 3.679}, {368, 3.669}, {398, 3.672}, {428, 3.669}, {458, 3.667}, {488, 3.664}, {518, 3.662}, {548, 3.662}, {578, 3.661}, {608, 3.657}, {638, 3.657}, {668, 3.657},
			{698, 3.654}, {728, 3.649}, {758, 3.647}, {788, 3.643}, {818, 3.641}, {848, 3.635}, {878, 3.632}, {908, 3.630}, {938, 3.628}, {968, 3.627}, {998, 3.622}, {1028, 3.627}, {1058, 3.622}, {1088, 3.622}, {1118, 3.624},
			{1148, 3.620}, {1178, 3.619}, {1208, 3.620}, {1238, 3.616}, {1268, 3.617}, {1298, 3.611}};
		State d;
		Update(d, 3.80, 1797500000 - 60, m, dirty, false, true); // on USB
		double lowEnd = 1e9, highEnd = 0;
		for (const auto &p : run)
		{
			Reading x = Update(d, p[1], 1797500000 + static_cast<int64_t>(p[0]) * 60, m, dirty, true);
			const double end = p[0] / 60.0 + x.hours;
			lowEnd = std::min(lowEnd, end);
			highEnd = std::max(highEnd, end);
		}
		std::printf("  partial charge: end expected %.1f to %.1f h after the plug was pulled, factor %.2f\n", lowEnd, highEnd, d.factor);
		Check(highEnd < 40, "partial charge: not the 55 h the table alone says");
	}

	// Replay of the Brains4Buildings discharge (minutes after the start, voltage x 100; 29-8 to 3-9-2022, a living room
	// module that switches off between rounds, 10-minute rounds; digitized from the report, every 2 hours).
	// That CoreInk read about 0.085 V higher than the one of the table: taken off here, so this tests the shape of the
	// table on another device, which also uploaded every round (its higher use has to be learned).
	{
		static const int curve[][2] = {
			{0, 425}, {120, 423}, {240, 421}, {360, 419}, {480, 416}, {600, 415}, {720, 414}, {840, 411}, {960, 410},
			{1080, 409}, {1200, 409}, {1320, 407}, {1440, 406}, {1560, 403}, {1680, 401}, {1800, 400}, {1920, 400},
			{2040, 399}, {2160, 398}, {2280, 398}, {2400, 396}, {2520, 395}, {2640, 394}, {2760, 393}, {2880, 392},
			{3000, 392}, {3120, 392}, {3240, 391}, {3360, 391}, {3480, 390}, {3600, 389}, {3720, 387}, {3840, 387},
			{3960, 386}, {4080, 384}, {4200, 383}, {4320, 382}, {4440, 382}, {4560, 381}, {4680, 381}, {4800, 381},
			{4920, 379}, {5040, 379}, {5160, 379}, {5280, 379}, {5400, 379}, {5520, 379}, {5640, 379}, {5760, 379},
			{5880, 377}, {6000, 377}, {6120, 377}, {6240, 376}, {6360, 375}, {6480, 375}, {6600, 374}, {6720, 373},
			{6840, 371}, {6960, 371}, {7080, 370}, {7200, 370}, {7320, 370}, {7440, 366}, {7459, 363}, {7519, 359},
			{7579, 353}, {7609, 350}, {7639, 344}, {7669, 338}, {7699, 330}};
		constexpr int END = 7365; // 3.685 V there: 3.60 V on the table
		State d;
		bool ok = true;
		bool warnedBeforeEnd = false;
		for (const auto &p : curve)
		{
			double left_h = (END - p[0]) / 60.0;
			const double volts = p[1] / 100.0 - 0.085;
			// Every round on battery starts with a wake-up by the RTC alarm.
			Reading x = Update(d, volts, 1795000000 + p[0] * 60, m, dirty, true);
			if (x.usb)
				ok = false;
			if (left_h >= 6 && x.hours >= 0 && (x.hours < 0.5 * left_h || x.hours > 2.0 * left_h))
			{
				std::printf("  replay %d min: %.2f V, %.1f h estimated, %.1f h left\n", p[0], volts, x.hours, left_h);
				ok = false;
			}
			// From 3.65 V the level is Critical by design (22-12-2026), about 15 h before the switch-off.
			if (left_h > 16 && (x.level == Level::Critical || x.level == Level::Empty))
			{
				std::printf("  replay %d min: critical with %.1f h left\n", p[0], left_h);
				ok = false;
			}
			if (left_h <= 16 && left_h > 0.2 && x.level == Level::Critical)
				warnedBeforeEnd = true;
		}
		Check(ok, "replay: on battery, hours within 0.5 to 2 times the real time left, no early critical");
		Check(warnedBeforeEnd, "replay: critical in the last hours, before the end");
		Check(d.level == Level::Empty, "replay: empty at the end");
	}

	// External power below the USB threshold (laptop, 1-12-2026: 3.98 to 4.11 V, alarm start before the plug went in):
	// externalPower wins over knownOnBattery, no hours, and learning starts again.
	{
		Model m;
		State s;
		bool dirty = false;
		Reading r = Update(s, 4.00, 1800000000, m, dirty, true);
		Check(!r.usb && r.hours > 0, "external power: on battery first");
		r = Update(s, 4.05, 1800000600, m, dirty, true, true);
		Check(r.usb && r.hours < 0 && r.level == Level::Usb, "external power: USB although started by the alarm");
		Check(s.sampleSoc < 0 && s.sampleTime == 0, "external power: learning restarts");
		r = Update(s, 4.04, 1800001200, m, dirty, true);
		Check(!r.usb && r.hours > 0, "external power: back on battery after the plug is pulled");
	}

	// Footer texts fit (about 16 characters next to nothing else).
	Reading day;
	day.level = Level::Day;
	day.hours = 18.4;
	Check(FooterText(day) == "opladen: ±18 u", "footer day");
	Reading today;
	today.level = Level::Today;
	today.hours = 4.6;
	Check(FooterText(today) == "laad nu op: ±5 u", "footer today");
	today.hours = 1.5;
	Check(FooterText(today) == "laad nu op: <2 u", "footer today, less than 2 h");
	Reading ok;
	ok.level = Level::Ok;
	Check(FooterText(ok).empty(), "no footer when ok");

	// BatteryBASE: the cells' energy adds to the hours left; warnings then name the AAA cells.
	{
		Check(Near(HoursLeft(0.5, m, 1.0, m.perHour_J * 10), HoursLeft(0.5, m, 1.0) + 10), "extra energy adds hours");
		State bs;
		bool dirtyB = false;
		Reading none = Update(bs, 3.95, 1796000000, m, dirtyB, true, false);
		Check(none.extraHours == -1, "no BatteryBASE: no cell hours");
		State cs;
		cs.learnFrom = 0; // settled: not just off USB
		Reading with = Update(cs, 3.95, 1796000000, m, dirtyB, true, false, 472 * 3.7 * 3.6);
		Check(Near(with.hours, HoursLeft(with.soc, m, 1.0) + 472 * 3.7 * 3.6 / m.perHour_J) && with.level == Level::Ok,
			  "LiPo plus a full NiMH set");
		Check(Near(with.extraHours, 472 * 3.7 * 3.6 / m.perHour_J), "the cells' part");
		State es;
		Reading empty = Update(es, 3.70, 1796000000, m, dirtyB, true, false, 0);
		Check(Near(empty.extraHours, 0) && empty.level != Level::Ok, "empty cells, low LiPo: a warning");
		Reading day;
		day.level = Level::Day;
		day.hours = 18;
		day.extraHours = 4;
		Check(FooterText(day) == "AAA: nog ±18 u", "footer day with cells");
		day.extraHours = 0;
		Check(FooterText(day) == "vervang AAA ±18 u", "footer day with empty cells: replace them, not \"AAA: nog\"");
		day.level = Level::Today;
		day.hours = 5;
		Check(FooterText(day) == "vervang AAA ±5 u", "footer today with cells");
		Reading charging = Update(cs, 4.10, 1796000600, m, dirtyB, false, true, 472 * 3.7 * 3.6);
		Check(charging.usb && charging.hours == -1, "while the BatteryBASE charges: no hours, as on USB");
	}
	Check(HoursText(100) == "±4 dagen", "days");
	// "±" is two bytes in UTF-8; count characters.
	auto chars = [](const std::string &t)
	{
		int n = 0;
		for (unsigned char c : t)
			n += (c & 0xC0) != 0x80;
		return n;
	};
	Check(chars(FooterText(today)) <= 16 && chars(FooterText(day)) <= 16, "footer length");

	// NVS round trip.
	State a;
	a.lastVoltage = 3.912;
	a.sampleTime = 1795000000;
	a.sampleSoc = 0.6512;
	a.factor = 1.234;
	a.level = Level::Day;
	State b;
	Check(Parse(Serialize(a), b), "parse serialized");
	Check(Near(b.lastVoltage, 3.912) && b.sampleTime == 1795000000 && Near(b.sampleSoc, 0.6512) &&
			  Near(b.factor, 1.234) && b.level == Level::Day,
		  "round trip");
	// Since 6-12-2026 the charge is stored too; the five-field form still parses (no charge noted).
	{
		State d;
		d.chargeStart = 1795003600;
		d.chargeHours = 133.5;
		State e;
		Check(Parse(Serialize(d), e) && e.chargeStart == 1795003600 && Near(e.chargeHours, 133.5), "charge round trip");
		State old;
		old.chargeStart = 5;
		Check(Parse("3.912,1795000000,0.6512,1.234,3", old) && old.chargeStart == 0 && old.chargeHours < 0 &&
				  old.level == Level::Day && old.learnFrom == -1,
			  "five-field form: no charge, learning waits");
		State seven;
		Check(Parse("3.912,1795000000,0.6512,1.234,3,1795003600,133.50", seven) && seven.chargeStart == 1795003600 &&
				  seven.learnFrom == -1,
			  "seven-field form: learning waits");
		State eight;
		Check(Parse("3.912,1795000000,0.6512,2.500,3,0,-1.00,1795000000", eight) && Near(eight.factor, 1.0) &&
				  eight.sampleSoc < 0 && eight.learnFrom == -1 && Near(eight.lastVoltage, 3.912) && eight.level == Level::Day,
			  "eight-field form (until rc.33): the factor belongs to the old table, learning starts again");
		State p;
		p.partialSince = 1795000000;
		State q;
		Check(Parse(Serialize(p), q) && q.partialSince == 1795000000, "partialSince round trip");
		State f;
		f.learnFrom = 1795010800;
		State g;
		Check(Parse(Serialize(f), g) && g.learnFrom == 1795010800, "learnFrom round trip");
	}

	State c;
	Check(!Parse("", c) && !Parse("3.9,1,0.5,1.0", c) && !Parse("3.9,1,0.5,1.0,3x", c) && !Parse("3.9,1,0.5,99,3", c) && !Parse("3.9,1,0.5,0.01,3", c),
		  "parse rejects garbage");

	Check(LevelFor(30, SocFromVoltage(3.65), m, Level::Ok) == Level::Critical, "3.65 V: critical");
	Check(LevelFor(30, SocFromVoltage(3.67), m, Level::Ok) != Level::Critical, "3.67 V: not yet critical");

	Check(BeepDue(Level::Critical, 8, -1) && BeepDue(Level::Empty, 20, -1), "beep by day when (nearly) empty");
	Check(BeepDue(Level::Critical, 12, 600), "beep every round");
	Check(!BeepDue(Level::Critical, 12, 20), "no second beep on a redraw in the same round");
	Check(!BeepDue(Level::Critical, 7, -1) && !BeepDue(Level::Empty, 21, -1) && !BeepDue(Level::Empty, 0, -1), "no beep at night");
	Check(!BeepDue(Level::Today, 12, -1) && !BeepDue(Level::Usb, 12, -1), "no beep before nearly empty or on USB");

	if (failures)
	{
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("battery_monitor_test: all passed\n");
	return 0;
}
