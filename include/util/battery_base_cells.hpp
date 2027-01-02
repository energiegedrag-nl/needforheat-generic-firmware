#pragma once
// What is left in the BatteryBASE's three AAA cells, as charge it can still put into the CoreInk's LiPo.
//
// No fuel gauge on the cells (needforheat-battery-base-hardware, design.md § 4): the firmware
//  1. recognises a new set of cells by its resting voltage rising, and the kind of cells by that voltage
//     (a fresh alkaline cell rests above 1.5 V, a NiMH cell, even just charged, below);
//  2. counts the charge it delivered into the LiPo: the measured charge current between rounds (the ADS1115 reads the
//     TP4056's PROG pin);
//  3. left = what that kind of set gives in total (docs/measuring/battery-life.md § 2) minus what was counted; nothing
//     once the set is EXHAUSTED (below).
// A set is exhausted, and the firmware starts no more charges from it, at the first of:
//  * a charge that stopped early: it ended while still at full current (above abortAbove_A at its last round) and the
//    LiPo is not full (below fullAbove_V). That is U4 (TPS3840DL28) cutting the charge when the cells sag below 2.8 V
//    under load. At rest the cells recover well above 3.0 V, so without this the firmware would start a new charge
//    every round, each one cut again, and drain NiMH cells deep enough to reverse the weakest one;
//  * the same cut within one round: a charge that ran earlier in this boot and is gone at its measurement. The count
//    then never saw the current (device 8, 22-12-2026: an empty set got a second start for this reason);
//  * a start (FORCE pulse) that gave no charge current: the same cut, at once;
//  * a settled resting voltage below the empty level of the kind of cells: 3.30 V for NiMH (1.10 V per cell, a flat
//    curve that only drops at the very end), 3.0 V for alkaline (Policy::cellsMin_V).
// A charge that ends with the LiPo full clears it (a false alarm), and so do other cells (a new set).
// Under a charge the cells sag (3.80 V at rest -> 3.58 V charging on 11-12-2026) and they recover for a day after it
// (3.656 V ten minutes after, 3.725 V twelve hours later, about 3.80 V before the next charge). So:
//  * only a SETTLED resting voltage (settle_s after a charge ended) moves the lowest resting voltage, which says when
//    the cells are empty: a reading under load or just after a charge does not empty the estimate;
//  * a new set is a JUMP of newSetRise_V above the previous resting reading (lastRest_V, kept in restDrop_V steps),
//    not a rise above the lowest: the slow recovery after a charge (+0.147 V on 11-12-2026) is not a new set;
//  * until the voltage has settled after a charge, the jump must be larger (newSetRiseUnsettled_V): nearly empty cells
//    recover fast (+0.154 V in the second 10 minutes on 30-12-2026, taken for a new set: 318 h left instead of 239);
//  * a reading below absentBelow_V means the holder is empty: it is no resting voltage. The same cells put back are then
//    not a new set (22-12-2026: an empty set put back counted as full, 508 h left instead of 16).
// What a set gives is learned: a set that gave more than its kind's capacity raises that capacity for the next set
// (kept in NVS per kind), and while counting past the capacity the cells still count as having some charge left
// (minLeftShare) until a settled resting voltage says they are empty.
// Header-only and without ESP-IDF, so the host tests can run it (test/host/battery_base_test.cpp).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#include <util/battery_base_policy.hpp>

namespace BatteryBase
{
	enum class Chemistry : int
	{
		Unknown = 0,
		NiMH = 1,	  // rechargeable, e.g. IKEA LADDA 750 mAh (flat curve: the voltage says little, the count says more)
		Alkaline = 2, // 1.5 V primary cells
	};

	/**
	 * The value uploaded as bbase_cells_type__cat (physiquant__unit: a category is a label, not a code). The texts per
	 * language stand in docs/manuals/charts.json of the device's repository. Keep a label the same once it is in use.
	 */
	inline const char *Label(Chemistry chemistry)
	{
		switch (chemistry)
		{
		case Chemistry::NiMH:
			return "NiMH";
		case Chemistry::Alkaline:
			return "alkaline";
		default:
			return "unknown";
		}
	}

	struct CellsModel
	{
		// Three fresh alkaline cells rest at 4.6 to 4.8 V; three NiMH cells just off the charger at most about 4.4 V
		// (4.389 V measured on 4-12-2026). A used alkaline set below this counts as NiMH: the smaller, careful estimate.
		double alkalineAbove_V = 4.50;
		double newSetRise_V = 0.15;	   // a resting voltage this much above the previous one: other cells were put in
		double newSetRiseUnsettled_V = 0.40; // the same while the cells still recover from a charge (settle_s)
		double absentBelow_V = 1.0;	   // no cells in the holder (0.010 V measured without them)
		double restDrop_V = 0.02;	   // keep the resting voltages in steps of this (spares NVS writes)
		// Counted charge (CountCharge) of a full set. NiMH: measured, 3 x 750 mAh LADDA gave 613 mAh in 7 full charges
		// (4 to 16-12-2026). Alkaline: calculated (about 1000 mAh per cell at the charge current, to 0.93 V, x 77 % = 749
		// mAh into the LiPo), divided by countedShare; not measured yet.
		double nimh_mAh = 610;
		double alkaline_mAh = 1010;
		// Part of the counted charge that keeps the module running, on the energy scale of the battery monitor: those 7
		// charges ran it for 230 h, or 452 mAh at 26.2 J/h. The count also holds the CoreInk's own use while awake.
		double countedShare = 0.74;
		double lipo_V = 3.7;		   // to turn LiPo charge into energy, as the battery monitor does
		int64_t maxGap_s = 30 * 60;	   // longer between two rounds: count no more than this (a missed round, a restart)
		double chargingAbove_A = Policy().chargingAbove_A;
		double emptyBelow_V = Policy().cellsMin_V; // the firmware does not start a charge below this
		int64_t settle_s = 60 * 60;	   // a resting voltage counts this long after a charge ended (the cells recover)
		double nimhEmptyBelow_V = 3.30; // a NiMH set settled below this is empty (1.10 V per cell at rest)
		double abortAbove_A = 0.040;	// a charge that ends while still above this was cut (normal ends: 29-35 mA)
		double fullAbove_V = 4.10;		// LiPo resting voltage just after a normal charge (4.13 V measured, 7-13 Dec 2026)
		double minLeftShare = 0.10;	   // counted past the capacity, not empty yet: at least this share of it left
		double learnWeight = 0.5;	   // a set that gave more: move the capacity of its kind this far towards it
		double maxCapacityFactor = 2;  // never learn more than this times the model capacity
	};

	/** Kept in NVS (the CoreInk switches off between rounds). */
	struct CellsState
	{
		Chemistry chemistry = Chemistry::Unknown;
		double used_mAh = 0;		// charge counted into the LiPo since these cells were put in
		double lowestRest_V = -1;	// lowest settled resting voltage of this set; -1: no set seen yet
		double lastRest_V = -1;		// the previous resting reading (within restDrop_V); -1: none yet
		int64_t lastChargeTime = 0; // last round that saw a charge running (UTC s); 0: none running
		double lastCharge_A = 0;	// the current then
		int64_t chargeEndTime = 0;	// the first round that saw no charge after one ran (UTC s); 0: none since this set
		double nimhCap_mAh = -1;	// learned capacity of a NiMH set (into the LiPo); -1: the model's
		double alkalineCap_mAh = -1; // the same for alkaline cells
		bool exhausted = false;		// the set is empty: no more charges from it (see the top of this file)
	};

	/** Settled resting voltage below which a set of this kind is empty. */
	inline double EmptyBelow_V(Chemistry c, const CellsModel &m = CellsModel())
	{
		return c == Chemistry::NiMH ? m.nimhEmptyBelow_V : m.emptyBelow_V;
	}

	inline Chemistry ChemistryFromRest(double rest_V, const CellsModel &m = CellsModel())
	{
		return rest_V >= m.alkalineAbove_V ? Chemistry::Alkaline : Chemistry::NiMH;
	}

	/** Cells in the holder? A failed reading (negative) counts as yes: the careful side for the switch-off voltage. */
	inline bool CellsIn(double cells_V, const CellsModel &m = CellsModel())
	{
		return cells_V < 0 || cells_V >= m.absentBelow_V;
	}

	/** The model's capacity of a kind of set. */
	inline double Capacity_mAh(Chemistry c, const CellsModel &m = CellsModel())
	{
		return c == Chemistry::Alkaline ? m.alkaline_mAh : m.nimh_mAh;
	}

	/** The capacity of this set's kind: learned from earlier sets, or the model's. */
	inline double Capacity_mAh(const CellsState &s, const CellsModel &m = CellsModel())
	{
		double learned = s.chemistry == Chemistry::Alkaline ? s.alkalineCap_mAh : s.nimhCap_mAh;
		// Capacities are only learned upwards; one below the model was learned against an older, lower model.
		return std::max(learned, Capacity_mAh(s.chemistry, m));
	}

	/**
	 * A set ends (other cells were put in): when it gave more than its kind's capacity, move that capacity towards what
	 * it gave. Only upwards: a set put in half charged, or taken out early, gives less without the kind holding less.
	 */
	inline void LearnCapacity(CellsState &s, const CellsModel &m = CellsModel())
	{
		if (s.chemistry == Chemistry::Unknown)
			return;
		double cap = Capacity_mAh(s, m);
		if (s.used_mAh <= cap)
			return;
		double learned = std::min(cap + m.learnWeight * (s.used_mAh - cap), m.maxCapacityFactor * Capacity_mAh(s.chemistry, m));
		(s.chemistry == Chemistry::Alkaline ? s.alkalineCap_mAh : s.nimhCap_mAh) = learned;
	}

	/**
	 * Whether a reading at time now (UTC s) is a settled resting voltage: no charge ran at the last count, and the last
	 * one ended at least settle_s ago. Without a clock, only when no charge was seen since this set came in.
	 */
	inline bool Settled(const CellsState &s, int64_t now, const CellsModel &m = CellsModel())
	{
		if (s.lastChargeTime != 0)
			return false;
		if (s.chargeEndTime == 0)
			return true;
		return now > 0 && now - s.chargeEndTime >= m.settle_s;
	}

	/**
	 * A resting voltage of the cells at time now (UTC s; at boot, before a charge starts; not while one runs). Starts a
	 * new set when none was seen or the voltage jumped newSetRise_V above the previous resting reading, or
	 * newSetRiseUnsettled_V while the cells still recover from a charge (*newSet true;
	 * the old set's count teaches its kind's capacity). Lowers the lowest resting voltage only when Settled. Returns
	 * true when the state changed (to store).
	 */
	inline bool OnRest(CellsState &s, double rest_V, int64_t now, const CellsModel &m = CellsModel(), bool *newSet = nullptr)
	{
		if (newSet)
			*newSet = false;
		if (rest_V < m.absentBelow_V)
			return false; // no reading, or no cells in the holder
		const double rise_V = Settled(s, now, m) ? m.newSetRise_V : m.newSetRiseUnsettled_V;
		if (s.lowestRest_V < 0 || (s.lastRest_V > 0 && rest_V >= s.lastRest_V + rise_V))
		{
			if (s.lowestRest_V >= 0)
				LearnCapacity(s, m);
			s.chemistry = ChemistryFromRest(rest_V, m);
			s.used_mAh = 0;
			s.lowestRest_V = rest_V;
			s.lastRest_V = rest_V;
			s.chargeEndTime = 0;
			s.exhausted = false;
			if (newSet)
				*newSet = true;
			return true;
		}
		bool changed = false;
		if (s.lastRest_V < 0 || std::fabs(rest_V - s.lastRest_V) >= m.restDrop_V)
		{
			s.lastRest_V = rest_V; // a state from before rc.29 has none: this reading starts it, never a new set
			changed = true;
		}
		if (Settled(s, now, m) && rest_V <= s.lowestRest_V - m.restDrop_V)
		{
			s.lowestRest_V = rest_V;
			changed = true;
		}
		if (!s.exhausted && s.lowestRest_V < EmptyBelow_V(s.chemistry, m))
		{
			s.exhausted = true;
			changed = true;
		}
		return changed;
	}

	/**
	 * At boot on battery, before deciding about a new charge: if a charge ran at the last count and is no longer
	 * running, it ended since. lipo_V: the LiPo's resting voltage now. Ended at full current with the LiPo not full:
	 * it was cut, the set is exhausted. Ended with the LiPo full: a normal end, which clears an earlier exhausted (a
	 * false alarm). Call only when no charge runs now and not on external power (USB stops a charge too). Returns true
	 * when the state changed.
	 */
	inline bool OnChargeEnded(CellsState &s, double lipo_V, const CellsModel &m = CellsModel())
	{
		if (s.lastChargeTime == 0 || lipo_V <= 0)
			return false;
		if (s.lastCharge_A > m.abortAbove_A && lipo_V < m.fullAbove_V)
		{
			if (s.exhausted)
				return false;
			s.exhausted = true;
			return true;
		}
		if (lipo_V >= m.fullAbove_V && s.exhausted)
		{
			s.exhausted = false;
			return true;
		}
		return false;
	}

	/**
	 * At the measurement of a round, before CountCharge: a charge ran earlier in this boot at earlier_A and now reads
	 * now_A. Gone while still at full current with the LiPo (lipo_V, at boot) not full: cut, the set is exhausted. Call
	 * only when not on external power (that stops a charge too). Returns true when the state changed.
	 */
	inline bool OnCutInRound(CellsState &s, double earlier_A, double now_A, double lipo_V, const CellsModel &m = CellsModel())
	{
		if (s.exhausted || s.lowestRest_V < 0 || now_A < 0 || now_A > m.chargingAbove_A)
			return false;
		if (earlier_A <= m.abortAbove_A || lipo_V <= 0 || lipo_V >= m.fullAbove_V)
			return false;
		s.exhausted = true;
		return true;
	}

	/** A start (FORCE pulse) that gave no charge current (a reading of 0, not a failed reading): exhausted. */
	inline bool OnStartFailed(CellsState &s)
	{
		if (s.exhausted || s.lowestRest_V < 0)
			return false;
		s.exhausted = true;
		return true;
	}

	/**
	 * One round's charge current at time now (UTC s). While a charge runs, the charge since the previous round is
	 * counted at the mean of the two currents; at the first round without a charge, half the gap at the last current
	 * (it stopped somewhere in between). Returns true when the state changed.
	 */
	inline bool CountCharge(CellsState &s, double charge_A, int64_t now, const CellsModel &m = CellsModel())
	{
		bool charging = charge_A > m.chargingAbove_A;
		if (now <= 0)
			return false;
		bool changed = false;
		if (s.lastChargeTime > 0 && now > s.lastChargeTime)
		{
			double gap_h = static_cast<double>(std::min<int64_t>(now - s.lastChargeTime, m.maxGap_s)) / 3600.0;
			double mean_A = charging ? (s.lastCharge_A + charge_A) / 2 : s.lastCharge_A / 2;
			s.used_mAh += mean_A * 1000 * gap_h;
			changed = true;
		}
		if (charging)
		{
			s.lastChargeTime = now;
			s.lastCharge_A = charge_A;
			changed = true;
		}
		else if (s.lastChargeTime != 0)
		{
			s.chargeEndTime = now;
			s.lastChargeTime = 0;
			s.lastCharge_A = 0;
			changed = true;
		}
		return changed;
	}

	/**
	 * Charge the cells can still put into the LiPo (mAh). 0 once the set is exhausted (a cut charge, a failed start, or
	 * a settled resting voltage below its kind's empty level); a reading under load does not count. Counted past the
	 * capacity but not empty: minLeftShare of it. -1: no set.
	 */
	inline double Left_mAh(const CellsState &s, const CellsModel &m = CellsModel())
	{
		if (s.lowestRest_V < 0)
			return -1;
		if (s.exhausted || s.lowestRest_V < EmptyBelow_V(s.chemistry, m))
			return 0;
		double cap = Capacity_mAh(s, m);
		return std::max(cap * m.minLeftShare, cap - s.used_mAh);
	}

	/** The same as energy for the battery monitor (J), 0 without a set. */
	inline double Left_J(const CellsState &s, const CellsModel &m = CellsModel())
	{
		double left = Left_mAh(s, m);
		return left > 0 ? left * m.countedShare * m.lipo_V * 3.6 : 0;
	}

	/**
	 * "1,812.4,4.291,1796000000,0.0590,1796003600,520.0,-1.0,4.312,0" for NVS: chemistry, used mAh, lowest rest V, last
	 * charge time, its current, charge end time, learned NiMH and alkaline capacity, previous rest V, exhausted.
	 */
	inline std::string Serialize(const CellsState &s)
	{
		char text[128];
		std::snprintf(text, sizeof(text), "%d,%.1f,%.3f,%lld,%.4f,%lld,%.1f,%.1f,%.3f,%d", static_cast<int>(s.chemistry),
					  s.used_mAh, s.lowestRest_V, static_cast<long long>(s.lastChargeTime), s.lastCharge_A,
					  static_cast<long long>(s.chargeEndTime), s.nimhCap_mAh, s.alkalineCap_mAh, s.lastRest_V,
					  s.exhausted ? 1 : 0);
		return text;
	}

	/**
	 * Reads what Serialize wrote, or an older form: nine fields (v2.0.0-rc.29: not exhausted) or five (before rc.29: no
	 * charge end time, the model's capacities); false (and s unchanged) for anything else.
	 */
	inline bool Parse(const std::string &text, CellsState &s)
	{
		int chemistry, exhausted = 0;
		double used, lowest, current, nimhCap = -1, alkalineCap = -1, lastRest = -1;
		long long t, end = 0;
		int consumed = 0;
		int fields = std::sscanf(text.c_str(), "%d,%lf,%lf,%lld,%lf,%lld,%lf,%lf,%lf,%d%n", &chemistry, &used, &lowest,
								 &t, &current, &end, &nimhCap, &alkalineCap, &lastRest, &exhausted, &consumed);
		bool full = fields == 10 && consumed == static_cast<int>(text.size());
		if (!full)
		{
			exhausted = 0;
			consumed = 0;
			fields = std::sscanf(text.c_str(), "%d,%lf,%lf,%lld,%lf,%lld,%lf,%lf,%lf%n", &chemistry, &used, &lowest, &t,
								 &current, &end, &nimhCap, &alkalineCap, &lastRest, &consumed);
		}
		if (!full && (fields != 9 || consumed != static_cast<int>(text.size())))
		{
			end = 0;
			nimhCap = alkalineCap = lastRest = -1;
			consumed = 0;
			if (std::sscanf(text.c_str(), "%d,%lf,%lf,%lld,%lf%n", &chemistry, &used, &lowest, &t, &current, &consumed) != 5 ||
				consumed != static_cast<int>(text.size()))
				return false;
		}
		if (chemistry < 0 || chemistry > static_cast<int>(Chemistry::Alkaline) || used < 0 || lowest > 10 || t < 0 ||
			current < 0 || current > 1 || end < 0 || nimhCap > 10000 || alkalineCap > 10000 || lastRest > 10 ||
			exhausted < 0 || exhausted > 1)
			return false;
		s.chemistry = static_cast<Chemistry>(chemistry);
		s.used_mAh = used;
		s.lowestRest_V = lowest;
		s.lastChargeTime = t;
		s.lastCharge_A = current;
		s.chargeEndTime = end;
		s.nimhCap_mAh = nimhCap > 0 ? nimhCap : -1;
		s.alkalineCap_mAh = alkalineCap > 0 ? alkalineCap : -1;
		s.lastRest_V = lastRest > 0 ? lastRest : -1;
		s.exhausted = exhausted == 1;
		return true;
	}
} // namespace BatteryBase
