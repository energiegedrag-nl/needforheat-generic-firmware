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
	// State of charge from the voltage (table measured on a living room module, see the header).
	Check(Near(SocFromVoltage(4.25), 1.0), "above full");
	Check(Near(SocFromVoltage(4.16), 1.0), "full");
	Check(Near(SocFromVoltage(3.77), 0.50), "half");
	Check(Near(SocFromVoltage(3.76), 0.475), "interpolated (halfway between 3.75 and 3.77 V)");
	Check(Near(SocFromVoltage(3.62), 0.10), "knee");
	Check(Near(SocFromVoltage(3.46), 0.02), "about ten minutes left");
	Check(Near(SocFromVoltage(3.30), 0.0), "empty");
	Check(Near(SocFromVoltage(3.0), 0.0), "below empty");
	Check(SocFromVoltage(3.13) == 0.0, "3.13 V (first home test) is empty");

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

	Model m; // 5195 J, 85% usable, 490 J/h
	// Full battery: (1 - 0.02) * 5195 * 0.85 / 490 = 8.8 h, as measured (9 h).
	Check(Near(HoursLeft(1.0, m, 1.0), 0.98 * m.capacity_J * 0.85 / 490.0, 1e-6) && HoursLeft(1.0, m, 1.0) > 8 &&
			  HoursLeft(1.0, m, 1.0) < 10,
		  "hours full (about 9 h)");
	Check(Near(HoursLeft(0.01, m, 1.0), 0.0), "hours below empty");
	Check(Near(HoursLeft(0.5, m, 2.0), HoursLeft(0.5, m, 1.0) / 2), "factor halves the hours");
	Check(HoursLeft(1.0, m, MIN_FACTOR) > 150, "a device that switches off can learn days");

	// Levels and hysteresis.
	Check(LevelFor(100, 0.5, m, Level::Unknown) == Level::Ok, "ok");
	Check(LevelFor(20, 0.5, m, Level::Ok) == Level::Day, "day");
	Check(LevelFor(5, 0.5, m, Level::Day) == Level::Today, "today");
	Check(LevelFor(0.5, 0.5, m, Level::Today) == Level::Critical, "critical");
	Check(LevelFor(10, 0.02, m, Level::Ok) == Level::Empty, "empty by charge");
	Check(LevelFor(30, 0.09, m, Level::Ok) == Level::Critical, "past the knee: critical whatever the hours say");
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
	r = Update(st, 4.10, 2000, m, dirty); // plug pulled: below 4.12 and not rising
	Check(!r.usb && r.level == Level::Day && st.sampleTime == 2000 && dirty, "plug pulled: learning starts");
	double soc0 = st.sampleSoc;
	r = Update(st, 4.095, 2000 + 600, m, dirty);
	Check(st.sampleTime == 2000 && Near(st.factor, 1.0), "too soon to learn");
	// 3 hours later the charge dropped from 0.95 to 0.60, close to the model: a smoothed step.
	r = Update(st, 3.82, 2000 + 3 * 3600, m, dirty);
	double ratio = (soc0 - 0.60) * m.capacity_J * m.usable / 3.0 / m.perHour_J;
	Check(ratio > 0.5 && ratio < 2 && Near(st.factor, 0.7 + 0.3 * ratio, 1e-9), "factor learned (smoothed)");
	Check(st.sampleTime == 2000 + 3 * 3600 && Near(st.sampleSoc, 0.60), "new learning point");
	Check(dirty, "learning step is written");
	Check(Near(r.hours, HoursLeft(0.60, m, st.factor)), "hours use the factor");
	r = Update(st, 3.819, 2000 + 3 * 3600 + 600, m, dirty);
	Check(!dirty, "unchanged reading is not written (spares the flash)");
	double learned = st.factor;
	r = Update(st, 4.18, 2000 + 4 * 3600, m, dirty);
	Check(r.usb && st.sampleSoc < 0 && Near(st.factor, learned), "usb again: learning point dropped, factor kept");

	// A device that uses far less than modelled learns it in one step (most of the way at once).
	{
		State low;
		Update(low, 4.05, 1000, m, dirty);							 // 0.90
		Update(low, 3.95, 1000 + 40 * 3600, m, dirty);				 // 0.80 after 40 h: about 11 J/h
		Check(low.factor < 0.25, "far-off model corrected at once");
	}

	// Replay of the measured discharge (minutes after 10:00, voltage; 29-11-2026, living room module, 10-minute rounds).
	{
		static const int curve[][2] = {
			{27, 416}, {30, 417}, {40, 412}, {50, 410}, {60, 408}, {70, 406}, {80, 405}, {90, 404}, {100, 402},
			{110, 401}, {120, 400}, {130, 397}, {140, 395}, {150, 392}, {160, 393}, {170, 392}, {180, 391}, {190, 390},
			{200, 388}, {210, 386}, {220, 382}, {230, 384}, {240, 382}, {250, 381}, {260, 379}, {270, 379}, {280, 379},
			{290, 378}, {300, 377}, {310, 375}, {320, 375}, {330, 374}, {340, 373}, {350, 373}, {360, 372}, {370, 372},
			{380, 366}, {390, 371}, {400, 367}, {410, 370}, {420, 370}, {430, 369}, {440, 369}, {450, 369}, {460, 368},
			{470, 367}, {480, 366}, {490, 366}, {500, 365}, {510, 363}, {520, 362}, {530, 358}, {540, 360}, {550, 353},
			{560, 346}, {570, 327}};
		constexpr int END = 570; // the last upload
		State d;
		d.level = Level::Usb; // on the charger before the test
		d.lastVoltage = 4.16;
		bool ok = true;
		bool warnedBeforeEnd = false;
		for (const auto &p : curve)
		{
			double left_h = (END - p[0]) / 60.0;
			Reading x = Update(d, p[1] / 100.0, 1795000000 + p[0] * 60, m, dirty);
			if (p[0] >= 60 && p[0] <= 480 && x.hours >= 0 && (x.hours < 0.4 * left_h || x.hours > 1.6 * left_h))
			{
				// Single readings in the flat part can be off (3.66 V at 380 min); count only the large errors.
				if (p[0] != 380 && p[0] != 400)
				{
					std::printf("  replay %d min: %.2f V, %.1f h estimated, %.1f h left\n", p[0], p[1] / 100.0, x.hours, left_h);
					ok = false;
				}
			}
			if (left_h > 1.5 && (x.level == Level::Critical || x.level == Level::Empty) && p[0] != 380)
				ok = false;
			if (left_h <= 1.0 && left_h > 0.2 && x.level == Level::Critical)
				warnedBeforeEnd = true;
		}
		Check(ok, "replay: hours within 0.4 to 1.6 times the real time left, no early critical");
		Check(warnedBeforeEnd, "replay: critical in the last hour, before the end");
		Check(d.level == Level::Empty, "replay: empty at the end");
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
	State c;
	Check(!Parse("", c) && !Parse("3.9,1,0.5,1.0", c) && !Parse("3.9,1,0.5,1.0,3x", c) && !Parse("3.9,1,0.5,99,3", c) && !Parse("3.9,1,0.5,0.01,3", c),
		  "parse rejects garbage");

	if (failures)
	{
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("battery_monitor_test: all passed\n");
	return 0;
}
