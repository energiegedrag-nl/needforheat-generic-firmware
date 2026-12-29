#pragma once
// Battery monitor for a single LiPo cell without a fuel gauge (M5Stack CoreInk, 390 mAh).
//
// A step between a plain voltage threshold and a coulomb counter:
//  1. the resting voltage (measured at boot, before Wi-Fi) gives the state of charge from a LiPo OCV table;
//  2. a measured use per hour of the device type (Model::perHour_J) gives the expected use;
//  3. while on battery, the measured drop in charge over hours corrects that model (a factor kept in NVS);
//  4. remaining hours = usable energy left / (expected use per hour x factor), with warning levels and hysteresis.
// Header-only and without ESP-IDF, so the host tests can run it (test/host/battery_monitor_test.cpp).
// With a BatteryBASE, the energy its cells can still put into the LiPo (include/util/battery_base_cells.hpp) is
// added to the hours left (extra_J in Update), so the warnings come when LiPo and cells together run low.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

// Resting voltage at or below which a module on battery uploads once more and switches itself off; a build flag can set
// another limit. It keeps the LiPo above 3.5 V: there the BatteryBASE's U3 starts a charge by itself, also from cells
// the firmware found empty, which are then cut (U4, 2.8 V), recover and start again (its design.md § 2). U3 only
// releases at 3.7 V, so one dip during a Wi-Fi peak is enough: the limit needs room for that. It also keeps the LiPo
// away from a deep discharge (a module ran on to 2.63 V on 30-11-2026).
#ifndef NFH_BATTERY_SWITCH_OFF_V
#define NFH_BATTERY_SWITCH_OFF_V 3.60
#endif
// The same with cells in a BatteryBASE. On 23-12-2026 U3 started a charge from an empty set at 3.608 V at rest, so 3.60 V
// came too late there. 3.65 V is a margin above that one event, not a measured minimum; it costs about 15 h of 16 days.
#ifndef NFH_BATTERY_SWITCH_OFF_CELLS_V
#define NFH_BATTERY_SWITCH_OFF_CELLS_V 3.65
#endif

namespace BatteryMonitor
{
	constexpr double SWITCH_OFF_V = NFH_BATTERY_SWITCH_OFF_V;
	constexpr double SWITCH_OFF_CELLS_V = NFH_BATTERY_SWITCH_OFF_CELLS_V;
	constexpr double WARN_V = 3.65;		  // at least Critical from here
	constexpr double WARN_CELLS_V = 3.68; // the same with cells in a BatteryBASE
	constexpr double SWITCH_OFF_AT_ONCE_V = 3.50; // no second reading needed any more
	constexpr double PLAUSIBLE_V = 2.0;			  // below this the reading failed: the CoreInk does not run on it

	/** The switch-off voltage, with or without cells in a BatteryBASE; 0 when the build never switches off. */
	inline constexpr double SwitchOffVoltage(bool cellsIn)
	{
		if (SWITCH_OFF_V <= 0)
			return 0;
		return cellsIn && SWITCH_OFF_CELLS_V > SWITCH_OFF_V ? SWITCH_OFF_CELLS_V : SWITCH_OFF_V;
	}

	/**
	 * Whether a module with this resting voltage (at boot, before Wi-Fi) has to switch off after this round. One low
	 * reading is not enough, since it then stays off until someone acts: the next round on battery must be low too,
	 * unless the voltage is at or below SWITCH_OFF_AT_ONCE_V. onBattery: the RTC alarm switched the module on, so it was
	 * off (a start by hand or USB never switches off). charging: a BatteryBASE charges the LiPo.
	 * cellsIn: cells in a BatteryBASE, so the higher limit. low: an earlier reading was low; kept by the caller between rounds (NVS) and updated here.
	 */
	inline bool SwitchOffDue(double rest_V, bool onBattery, bool charging, bool &low, bool cellsIn = false)
	{
		if (rest_V < PLAUSIBLE_V)
			return false;
		if (charging || rest_V > SwitchOffVoltage(cellsIn))
		{
			low = false;
			return false;
		}
		if (!onBattery)
			return false;
		const bool due = low || rest_V <= SWITCH_OFF_AT_ONCE_V;
		low = true;
		return due;
	}

	/**
	 * Resting voltage (at boot, before Wi-Fi) against the part of the running time left until 3.40 V. Measured on one
	 * living room module (CoreInk 390 mAh, off between 10-minute rounds, uploads every 3 hours) from the end of a
	 * BatteryBASE charge on 15-12-2026 to 22-12-2026: 169 h (needforheat-living-room-module-firmware,
	 * docs/battery-discharge). The use was steady, so the part of the time left serves as the state of charge. Read with
	 * the radio on, 7 mV added for the resting voltage. After 3.70 V about 38 h are left until the module switches itself
	 * off at 3.60 V, after 3.65 V about 15 h.
	 * Not every CoreInk reads the same: the Brains4Buildings device of 2022 (the table until December 2026) read about
	 * 0.085 V higher for the same part of its discharge.
	 */
	inline double SocFromVoltage(double v)
	{
		static const double table[][2] = {
			{3.40, 0.000}, {3.50, 0.005}, {3.55, 0.017}, {3.58, 0.023}, {3.60, 0.033}, {3.61, 0.055}, {3.62, 0.086},
			{3.63, 0.101}, {3.64, 0.111}, {3.65, 0.119}, {3.66, 0.132}, {3.67, 0.175}, {3.68, 0.206}, {3.69, 0.234},
			{3.70, 0.259}, {3.71, 0.317}, {3.72, 0.366}, {3.74, 0.444}, {3.76, 0.499}, {3.80, 0.554}, {3.85, 0.633},
			{3.90, 0.716}, {3.95, 0.806}, {4.00, 0.856}, {4.05, 0.928}, {4.10, 0.982}, {4.13, 1.000}};
		constexpr int n = sizeof(table) / sizeof(table[0]);
		if (v <= table[0][0])
			return 0.0;
		if (v >= table[n - 1][0])
			return 1.0;
		for (int i = 1; i < n; i++)
		{
			if (v <= table[i][0])
			{
				double f = (v - table[i - 1][0]) / (table[i][0] - table[i - 1][0]);
				return table[i - 1][1] + f * (table[i][1] - table[i - 1][1]);
			}
		}
		return 1.0;
	}

	/** Battery and energy model of a device type. */
	struct Model
	{
		double capacity_J = 390.0 * 3.7 * 3.6; // 390 mAh at 3.7 V nominal = 5195 J
		double usable = 0.85;					// part of the capacity that the device can use (ageing, cut-off, cold)
		// Expected use per hour of a CoreInk that switches off between rounds, on the scale of capacity_J x usable: a
		// living room module ran 169 h from full to 3.40 V (table above), so about 4400 J / 169 h = 26 J/h. A CoreInk that
		// does not switch off (the CH9102 batches before the GPIO1 fix in powerpin_reset) used about 490 J/h; the factor
		// learned on battery corrects such differences per device (up to MAX_FACTOR).
		double perHour_J = 26.2;
		// Below this the cell is treated as empty: where the module switches itself off (3.40 V when it never does), so
		// the hours left count down to that moment.
		double emptySoc = SocFromVoltage(SWITCH_OFF_V > 3.40 ? SWITCH_OFF_V : 3.40);
		double criticalSoc = SocFromVoltage(WARN_V); // at least Critical, whatever the hours say: about 15 h before the
												   // switch-off at 3.60 V, so the warning comes by day
	};


	/** Set where the battery counts as empty and nearly empty, with or without cells in a BatteryBASE. */
	inline void SetLimits(Model &model, bool cellsIn)
	{
		const double off_V = SwitchOffVoltage(cellsIn);
		model.emptySoc = SocFromVoltage(off_V > 3.40 ? off_V : 3.40);
		model.criticalSoc = SocFromVoltage(cellsIn && off_V > 0 ? WARN_CELLS_V : WARN_V);
	}

	constexpr double MIN_FACTOR = 0.05; // a device may use 20 times less than the default
	constexpr double MAX_FACTOR = 20.0; // or 20 times more (one that does not switch off between rounds: about 14 times)

	/** Warning level, from good to bad. */
	enum class Level : int
	{
		Unknown = 0,
		Usb = 1,	  // on USB power (charging or full)
		Ok = 2,		  // more than a day left
		Day = 3,	  // at most 24 h left: charge soon
		Today = 4,	  // at most 6 h left: charge today
		Critical = 5, // at most 1 h left: full-screen warning
		Empty = 6	  // last screen before the device stops
	};

	/** What is kept in NVS between boots (the CoreInk switches off between rounds). */
	struct State
	{
		int64_t sampleTime = 0;	 // start of the current learning interval on battery (UTC s); 0: none
		double sampleSoc = -1;	 // state of charge at sampleTime
		double factor = 1.0;	 // measured use / modelled use, learned on battery
		double lastVoltage = 0;	 // last stored resting voltage, to see it rise when charging
		Level level = Level::Unknown;
		int64_t chargeStart = 0; // a BatteryBASE charge started then (UTC s); 0: not charging
		double chargeHours = -1; // hours left at chargeStart, counted down while it charges; -1: unknown
		// No learning point before this time (UTC s): after USB or a BatteryBASE charge the resting voltage keeps
		// falling for a while without any use (6-12-2026: 4.07 to 4.05 V in the first 2 h after USB, learned as about
		// 5 times the model, so 290 h left became 61 h). -1: set on the next reading on battery; 0: no wait.
		// A fresh state waits too: after an erase the first round may count as battery while the plug is still in or
		// just pulled (device 8, 6-12-2026: a point at 4.12 V, 2 h later learned as 5.7 times the model).
		int64_t learnFrom = -1;
		// USB was pulled then with the cell not full (UTC s); 0: no, or the cell was full. See PartialChargeOffset_V.
		int64_t partialSince = 0;
	};

	constexpr int64_t SETTLE_S = 3 * 3600;		 // wait this long after USB or a charge before the first learning point
	constexpr double FAR_OFF_MIN_HOURS = 6.0; // a big correction at once only from at least this many hours of data

	/**
	 * How much the resting voltage (V) reads too high, so long after a charge that did not fill the cell. The table was
	 * measured from a full cell, so there its own settling is in it. On 22-12-2026 a nearly empty cell got 50 minutes of
	 * USB and read 3.70 V: about 27 h were left, not the 48 h of the table; ten hours later the two agreed. One
	 * measurement: careful rather than exact.
	 */
	inline double PartialChargeOffset_V(double hoursSince)
	{
		constexpr double START_V = 0.035;
		constexpr double DECAY_H = 8.0;
		return hoursSince < 0 || hoursSince > 48 ? 0.0 : START_V * std::exp(-hoursSince / DECAY_H);
	}
	constexpr double PARTIAL_BELOW_V = 4.05; // first reading after USB below this: the cell was not full

	/** Result of one update. */
	struct Reading
	{
		double voltage = 0;
		double soc = -1; // 0..1; -1: unknown
		bool usb = false;
		bool charging = false; // a BatteryBASE charges the cell: not a resting voltage, and not mains power either
		double hours = -1; // estimated hours left on battery; -1: unknown or on USB
		double extraHours = -1; // part of hours from a BatteryBASE's cells; -1: none
		Level level = Level::Unknown;
		int bars = -1; // 0..4 for the icon; -1: no icon
	};

	/**
	 * On USB power: the charger keeps the cell near 4.2 V, or the resting voltage rises between two readings. A full cell
	 * on the charger reads 4.14 to 4.16 V for hours (measured), so once on USB it stays so above 4.12 V; on battery a full
	 * cell drops below that within about half an hour.
	 */
	inline bool OnUsb(double voltage, const State &previous)
	{
		constexpr double USB_V = 4.15;
		constexpr double HOLD_V = 4.12;
		constexpr double RISE_V = 0.05; // a cell on battery never rises this much between rounds
		if (voltage >= USB_V || (previous.level == Level::Usb && voltage >= HOLD_V))
			return true;
		return previous.lastVoltage > 0 && voltage - previous.lastVoltage >= RISE_V;
	}

	/** Hours left on battery at this state of charge. */
	inline double HoursLeft(double soc, const Model &model, double factor, double extra_J = 0)
	{
		double energy = std::max(0.0, soc - model.emptySoc) * model.capacity_J * model.usable + std::max(0.0, extra_J);
		double perHour = model.perHour_J * std::max(MIN_FACTOR, factor);
		return perHour > 0 ? energy / perHour : -1;
	}

	/** Warning level for the hours left, with hysteresis: a better level needs 25% more than its threshold. */
	inline Level LevelFor(double hours, double soc, const Model &model, Level previous)
	{
		if (soc <= model.emptySoc)
			return Level::Empty;
		auto raw = [](double h)
		{
			if (h <= 1)
				return Level::Critical;
			if (h <= 6)
				return Level::Today;
			if (h <= 24)
				return Level::Day;
			return Level::Ok;
		};
		Level level = raw(hours);
		if (soc <= model.criticalSoc && static_cast<int>(level) < static_cast<int>(Level::Critical))
			level = Level::Critical; // past the knee the voltage drops fast, however long the model says it lasts
		bool previousWasWarning = previous == Level::Day || previous == Level::Today || previous == Level::Critical ||
								  previous == Level::Empty;
		if (previousWasWarning && static_cast<int>(level) < static_cast<int>(previous))
		{
			// Better than before: only when clearly so (a resting voltage that recovers a little is no reason).
			Level withMargin = raw(hours / 1.25);
			if (static_cast<int>(withMargin) > static_cast<int>(level))
				level = withMargin;
			if (previous == Level::Empty && soc <= model.emptySoc * 2)
				level = Level::Empty;
		}
		return level;
	}

	/** Bars for the icon (0..4). */
	inline int BarsFor(double soc)
	{
		if (soc > 0.75)
			return 4;
		if (soc > 0.50)
			return 3;
		if (soc > 0.25)
			return 2;
		if (soc > 0.08)
			return 1;
		return 0;
	}

	/**
	 * Update the state with a resting voltage at time now (UTC s). Returns the reading; sets dirty when the state
	 * should be written to NVS (kept rare to spare the flash: level changes, learning steps, a charged battery).
	 * knownOnBattery: the device knows it runs on battery (the RTC alarm switched it on, so it was off: USB would have
	 * kept it on). A full cell that switches off between rounds reads above the USB threshold for hours (up to 4.25 V
	 * in the Brains4Buildings test), so the voltage alone cannot tell.
	 * externalPower: the device knows it is powered or charged from outside: it tried to switch itself off and is still
	 * running (USB holds the power switch on, also below 4.15 V: a laptop on 1-12-2026 read 3.98 to 4.11 V), or a
	 * BatteryBASE charging is not external power (6-12-2026: counted as such, the module uploaded every round while the
	 * cells charged it). It wins over knownOnBattery: USB plugged in after an alarm start.
	 * extra_J: energy a BatteryBASE can still put into the cell (negative: no BatteryBASE); it adds to the hours left.
	 * charging: a BatteryBASE charges the cell, so the voltage is not a resting one: nothing is learned from it, and the
	 * hours left are those at the start of the charge (NoteChargeStart) counted down, since the energy only moves from
	 * the cells into the cell. The device stays on battery: it switches off and uploads on its schedule.
	 */
	inline Reading Update(State &state, double voltage, int64_t now, const Model &model, bool &dirty,
						  bool knownOnBattery = false, bool externalPower = false, double extra_J = -1,
						  bool charging = false)
	{
		dirty = false;
		Reading r;
		r.voltage = voltage;
		r.soc = SocFromVoltage(voltage);
		r.usb = externalPower || (!charging && !knownOnBattery && OnUsb(voltage, state));
		r.bars = BarsFor(r.soc);

		const bool afterBbaseCharge = state.chargeStart != 0 || state.chargeHours >= 0;
		if (r.usb || !charging)
		{
			if (state.chargeStart != 0 || state.chargeHours >= 0)
				dirty = true; // a charge ended (or USB took over)
			state.chargeStart = 0;
			state.chargeHours = -1;
		}

		if (r.usb)
		{
			r.level = Level::Usb;
			if (state.sampleSoc >= 0 || state.level != Level::Usb)
				dirty = true;
			state.sampleSoc = -1; // learning starts again when the plug is pulled, after SETTLE_S
			state.sampleTime = 0;
			if (state.learnFrom != -1)
				dirty = true;
			state.learnFrom = -1;
			state.partialSince = 0;
		}
		else if (charging)
		{
			r.charging = true;
			state.partialSince = 0; // it fills the cell
			// Learning point kept while it charges; after the charge learning starts again once the voltage settled.
			if (state.learnFrom != -1)
				dirty = true;
			state.learnFrom = -1;
			if (state.chargeStart > 0 && state.chargeHours >= 0 && now >= state.chargeStart)
				r.hours = std::max(0.0, state.chargeHours - (now - state.chargeStart) / 3600.0);
			r.level = (state.level == Level::Usb || state.level == Level::Unknown) ? Level::Ok : state.level;
		}
		else
		{
			constexpr int64_t LEARN_MIN_S = 2 * 3600;  // at least 2 hours between two points
			constexpr int64_t LEARN_MAX_S = 48 * 3600; // older points say little (charging in between, a long gap)
			constexpr double LEARN_MIN_DROP = 0.08;	   // and at least 8% less charge (the middle of the curve is flat)
			if (state.learnFrom == -1)
			{
				state.learnFrom = now + SETTLE_S; // the first reading on battery after USB or a charge
				state.partialSince = !afterBbaseCharge && voltage < PARTIAL_BELOW_V ? now : 0;
				dirty = true;
			}
			// The charge behind the hours: lower than the voltage says for a while after a partial charge. The bars, the
			// uploaded charge and the levels by voltage keep the plain reading.
			double soc = r.soc;
			if (state.partialSince > 0)
				soc = SocFromVoltage(voltage - PartialChargeOffset_V((now - state.partialSince) / 3600.0));
			if (now < state.learnFrom)
			{
				if (state.sampleSoc >= 0)
					dirty = true;
				state.sampleSoc = -1; // the voltage still settles: no learning point yet
				state.sampleTime = 0;
			}
			else if (state.sampleSoc < 0 || now < state.sampleTime || now - state.sampleTime > LEARN_MAX_S ||
				soc > state.sampleSoc + 0.02)
			{
				state.sampleTime = now;
				state.sampleSoc = soc;
				dirty = true;
			}
			else if (now - state.sampleTime >= LEARN_MIN_S && state.sampleSoc - soc >= LEARN_MIN_DROP)
			{
				double hours = (now - state.sampleTime) / 3600.0;
				double used = (state.sampleSoc - soc) * model.capacity_J * model.usable / hours;
				double ratio = used / model.perHour_J;
				// Far off (the model was wrong for this device): move most of the way at once, but only from enough hours
				// of data (a short interval can still hold some settling); else smooth.
				bool farOff = ratio > 2 * state.factor || ratio < state.factor / 2;
				double weight = farOff && hours >= FAR_OFF_MIN_HOURS ? 0.8 : 0.3;
				state.factor = std::min(MAX_FACTOR, std::max(MIN_FACTOR, (1 - weight) * state.factor + weight * ratio));
				state.sampleTime = now;
				state.sampleSoc = soc;
				dirty = true;
			}
			r.hours = HoursLeft(soc, model, state.factor, extra_J);
			if (extra_J >= 0)
				r.extraHours = HoursLeft(model.emptySoc, model, state.factor, extra_J);
			r.level = LevelFor(r.hours, r.soc, model, state.level);
		}

		if (r.level != state.level)
			dirty = true;
		state.level = r.level;
		if (std::fabs(voltage - state.lastVoltage) >= 0.02)
		{
			state.lastVoltage = voltage;
			dirty = true;
		}
		return r;
	}

	/**
	 * A BatteryBASE charge starts now: keep the hours left from the last resting voltage (hoursAtStart, before the
	 * charge started), so they can be counted down while it charges. Written to NVS by the caller (once per charge).
	 */
	inline void NoteChargeStart(State &state, int64_t now, double hoursAtStart)
	{
		state.chargeStart = now;
		state.chargeHours = hoursAtStart;
	}

	/** "±18 u" or "±3 dagen", rounded so it does not suggest more precision than there is. */
	inline std::string HoursText(double hours)
	{
		if (hours < 0)
			return "?";
		if (hours >= 48)
			return "±" + std::to_string(static_cast<int>(hours / 24 + 0.5)) + " dagen";
		if (hours >= 2)
			return "±" + std::to_string(static_cast<int>(hours + 0.5)) + " u";
		return "<2 u";
	}

	/**
	 * Footer text for a warning (at most 16 characters); empty when there is nothing to say. With a BatteryBASE
	 * (extraHours >= 0) a warning means its cells are (nearly) empty too: new AAA cells help, as does USB. Cells found
	 * empty (extraHours 0) are no "AAA: nog": they give nothing more, so the warning asks to replace them at once.
	 */
	inline std::string FooterText(const Reading &r)
	{
		bool cells = r.extraHours >= 0;
		bool cellsEmpty = cells && r.extraHours <= 0;
		switch (r.level)
		{
		case Level::Day:
			if (cellsEmpty)
				return "vervang AAA " + HoursText(r.hours);
			return (cells ? "AAA: nog " : "opladen: ") + HoursText(r.hours);
		case Level::Today:
			return (cells ? "vervang AAA " : "laad nu op: ") + HoursText(r.hours);
		default:
			return "";
		}
	}

	/**
	 * "4.02,1795000000,0.81,1.20,3,0,-1.00,0,0" for NVS: lastVoltage, sampleTime, sampleSoc, factor, level, chargeStart,
	 * chargeHours, learnFrom, partialSince. Forms with five, seven or eight fields are from before the table of December
	 * 2026: their factor and learning point belong to the old table, so learning starts again (as after USB).
	 */
	inline std::string Serialize(const State &s)
	{
		char text[180];
		std::snprintf(text, sizeof(text), "%.3f,%lld,%.4f,%.3f,%d,%lld,%.2f,%lld,%lld", s.lastVoltage,
					  static_cast<long long>(s.sampleTime), s.sampleSoc, s.factor, static_cast<int>(s.level),
					  static_cast<long long>(s.chargeStart), s.chargeHours, static_cast<long long>(s.learnFrom),
					  static_cast<long long>(s.partialSince));
		return text;
	}

	/** Reads what Serialize wrote; false (and s unchanged) for anything else. */
	inline bool Parse(const std::string &text, State &s)
	{
		double v = 0, soc = -1, factor = 1, chargeHours = -1;
		long long t = 0, chargeStart = 0, learnFrom = -1, partialSince = 0;
		int level = 0;
		const int fields = static_cast<int>(std::count(text.begin(), text.end(), ',')) + 1;
		int used = 0;
		int n = 0;
		if (fields == 9)
			n = std::sscanf(text.c_str(), "%lf,%lld,%lf,%lf,%d,%lld,%lf,%lld,%lld%n", &v, &t, &soc, &factor, &level,
							&chargeStart, &chargeHours, &learnFrom, &partialSince, &used);
		else if (fields == 8)
			n = std::sscanf(text.c_str(), "%lf,%lld,%lf,%lf,%d,%lld,%lf,%lld%n", &v, &t, &soc, &factor, &level,
							&chargeStart, &chargeHours, &learnFrom, &used);
		else if (fields == 7)
			n = std::sscanf(text.c_str(), "%lf,%lld,%lf,%lf,%d,%lld,%lf%n", &v, &t, &soc, &factor, &level, &chargeStart,
							&chargeHours, &used);
		else if (fields == 5)
			n = std::sscanf(text.c_str(), "%lf,%lld,%lf,%lf,%d%n", &v, &t, &soc, &factor, &level, &used);
		if (n != fields || used != static_cast<int>(text.size()))
			return false;
		if (v < 0 || v > 5 || factor < MIN_FACTOR || factor > MAX_FACTOR || soc > 1 || level < 0 || level > static_cast<int>(Level::Empty) ||
			chargeStart < 0 || learnFrom < -1 || partialSince < 0)
			return false;
		if (fields != 9)
		{
			t = 0;
			soc = -1;
			factor = 1.0;
			learnFrom = -1;
		}
		s.lastVoltage = v;
		s.sampleTime = t;
		s.sampleSoc = soc;
		s.factor = factor;
		s.level = static_cast<Level>(level);
		s.chargeStart = chargeStart;
		s.chargeHours = chargeHours;
		s.learnFrom = learnFrom;
		s.partialSince = partialSince;
		return true;
	}

	/**
	 * Time for a beep series? Every round while the battery is nearly empty or empty, at a local hour from 8 to 21 h:
	 * at night a beep in a living room does more harm than an empty battery. sinceLast_s: since the last beep in this
	 * boot, < 0 for none; a redraw of the screen in the same round (after the menu) does not beep again.
	 */
	inline bool BeepDue(Level level, int localHour, double sinceLast_s)
	{
		return (level == Level::Critical || level == Level::Empty) && localHour >= 8 && localHour < 21 &&
			   (sinceLast_s < 0 || sinceLast_s >= 300);
	}
} // namespace BatteryMonitor
