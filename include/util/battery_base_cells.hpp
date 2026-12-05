#pragma once
// What is left in the BatteryBASE's three AAA cells, as charge it can still put into the CoreInk's LiPo.
//
// No fuel gauge on the cells (needforheat-battery-base-hardware, design.md § 4): the firmware
//  1. recognises a new set of cells by its resting voltage rising, and the kind of cells by that voltage
//     (a fresh alkaline cell rests above 1.5 V, a NiMH cell, even just charged, below);
//  2. counts the charge it delivered into the LiPo: the measured charge current between rounds (the ADS1115 reads the
//     TP4056's PROG pin);
//  3. left = what that kind of set gives in total (docs/measuring/battery-life.md § 2) minus what was counted; nothing
//     once the cells at rest are below the level at which the firmware no longer starts a charge.
// Header-only and without ESP-IDF, so the host tests can run it (test/host/battery_base_test.cpp).

#include <algorithm>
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

	struct CellsModel
	{
		// Three fresh alkaline cells rest at 4.6 to 4.8 V; three NiMH cells just off the charger at most about 4.4 V
		// (4.389 V measured on 4-12-2026). A used alkaline set below this counts as NiMH: the smaller, careful estimate.
		double alkalineAbove_V = 4.50;
		double newSetRise_V = 0.15;	   // a resting voltage this much above the lowest seen: other cells were put in
		double restDrop_V = 0.02;	   // keep the lowest resting voltage in steps of this (spares NVS writes)
		double nimh_mAh = 472;		   // into the LiPo: 3 x 750 mAh LADDA (700 usable) x 90 % to 1.0 V per cell x 77 %
		double alkaline_mAh = 749;	   // into the LiPo: about 1000 mAh per cell at the charge current, to 0.93 V, x 77 %
		double lipo_V = 3.7;		   // to turn LiPo charge into energy, as the battery monitor does
		int64_t maxGap_s = 30 * 60;	   // longer between two rounds: count no more than this (a missed round, a restart)
		double chargingAbove_A = Policy().chargingAbove_A;
		double emptyBelow_V = Policy().cellsMin_V; // the firmware does not start a charge below this
	};

	/** Kept in NVS (the CoreInk switches off between rounds). */
	struct CellsState
	{
		Chemistry chemistry = Chemistry::Unknown;
		double used_mAh = 0;		// charge counted into the LiPo since these cells were put in
		double lowestRest_V = -1;	// lowest resting voltage of this set; -1: no set seen yet
		int64_t lastChargeTime = 0; // last round that saw a charge running (UTC s); 0: none running
		double lastCharge_A = 0;	// the current then
	};

	inline Chemistry ChemistryFromRest(double rest_V, const CellsModel &m = CellsModel())
	{
		return rest_V >= m.alkalineAbove_V ? Chemistry::Alkaline : Chemistry::NiMH;
	}

	/**
	 * A resting voltage of the cells (at boot, before a charge starts; not while one runs). Starts a new set when none
	 * was seen or the voltage rose clearly above the lowest of this set. Returns true when the state changed.
	 */
	inline bool OnRest(CellsState &s, double rest_V, const CellsModel &m = CellsModel())
	{
		if (rest_V <= 0)
			return false;
		if (s.lowestRest_V < 0 || rest_V >= s.lowestRest_V + m.newSetRise_V)
		{
			s.chemistry = ChemistryFromRest(rest_V, m);
			s.used_mAh = 0;
			s.lowestRest_V = rest_V;
			return true;
		}
		if (rest_V <= s.lowestRest_V - m.restDrop_V)
		{
			s.lowestRest_V = rest_V;
			return true;
		}
		return false;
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
			s.lastChargeTime = 0;
			s.lastCharge_A = 0;
			changed = true;
		}
		return changed;
	}

	inline double Capacity_mAh(Chemistry c, const CellsModel &m = CellsModel())
	{
		return c == Chemistry::Alkaline ? m.alkaline_mAh : m.nimh_mAh;
	}

	/** Charge the cells can still put into the LiPo (mAh); 0 when they are too low to start a charge. -1: no set. */
	inline double Left_mAh(const CellsState &s, double cells_V, const CellsModel &m = CellsModel())
	{
		if (s.lowestRest_V < 0)
			return -1;
		if (cells_V > 0 && cells_V < m.emptyBelow_V)
			return 0;
		return std::max(0.0, Capacity_mAh(s.chemistry, m) - s.used_mAh);
	}

	/** The same as energy for the battery monitor (J), 0 without a set. */
	inline double Left_J(const CellsState &s, double cells_V, const CellsModel &m = CellsModel())
	{
		double left = Left_mAh(s, cells_V, m);
		return left > 0 ? left * m.lipo_V * 3.6 : 0;
	}

	/** "1,812.4,4.291,1796000000,0.0590" for NVS: chemistry, used mAh, lowest rest V, last charge time, its current. */
	inline std::string Serialize(const CellsState &s)
	{
		char text[96];
		std::snprintf(text, sizeof(text), "%d,%.1f,%.3f,%lld,%.4f", static_cast<int>(s.chemistry), s.used_mAh,
					  s.lowestRest_V, static_cast<long long>(s.lastChargeTime), s.lastCharge_A);
		return text;
	}

	/** Reads what Serialize wrote; false (and s unchanged) for anything else. */
	inline bool Parse(const std::string &text, CellsState &s)
	{
		int chemistry;
		double used, lowest, current;
		long long t;
		int consumed = 0;
		if (std::sscanf(text.c_str(), "%d,%lf,%lf,%lld,%lf%n", &chemistry, &used, &lowest, &t, &current, &consumed) != 5 ||
			consumed != static_cast<int>(text.size()))
			return false;
		if (chemistry < 0 || chemistry > static_cast<int>(Chemistry::Alkaline) || used < 0 || lowest > 10 || t < 0 ||
			current < 0 || current > 1)
			return false;
		s.chemistry = static_cast<Chemistry>(chemistry);
		s.used_mAh = used;
		s.lowestRest_V = lowest;
		s.lastChargeTime = t;
		s.lastCharge_A = current;
		return true;
	}
} // namespace BatteryBase
