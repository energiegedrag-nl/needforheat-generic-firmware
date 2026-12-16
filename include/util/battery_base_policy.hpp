#pragma once
// What the firmware does with a NeedForHeat BatteryBASE (3 x AAA that charge the CoreInk's LiPo at 60 mA; hardware:
// energiegedrag-nl/needforheat-battery-base-hardware, docs/design.md § 4). The charger runs on its own once started
// (a latch keeps the boost on until the TP4056 reports "done"), so the firmware only decides at each wake-up whether to
// start a charge (FORCE pulse) or to keep charging off while it is awake (INHIBIT).
// Header-only and without ESP-IDF, so the host tests can run it (test/host/battery_base_test.cpp).

namespace BatteryBase
{
	/** Thresholds; see design.md § 2 and § 4. */
	struct Policy
	{
		double startBelow_V = 3.95; // LiPo resting voltage below which a charge starts (U3 at 3.5 V is only a safety net)
		double cellsMin_V = 3.0;	// three cells below 1.0 V each: empty, do not start (U4 stops the charge at 2.8 V)
		double chargingAbove_A = 0.003; // charge current above which the charger counts as running (half of C/10 = 6 mA)
	};

	/** ADS1115 AIN1 is the TP4056 PROG voltage x 0.91 (R23 / (R23 + R24)); PROG 1.0 V = 60 mA with R3 = 20 kΩ. */
	inline double ChargeCurrentFromAin1(double ain1_V)
	{
		double prog_V = ain1_V / 0.91;
		double current_A = prog_V * 0.060;
		return current_A > 0 ? current_A : 0;
	}

	/** ADS1115 AIN0 is VCELL / 2 (100k / 100k). */
	inline double CellsFromAin0(double ain0_V)
	{
		return ain0_V * 2;
	}

	enum class Action : int
	{
		None = 0,	 // leave the charger as it is (running or not)
		Start = 1,	 // FORCE pulse: start a charge
		Inhibit = 2, // keep the charger off while awake (USB charges the LiPo, at most one charger at a time)
	};

	/**
	 * lipo_V: the LiPo's resting voltage (CoreInk ADC, at boot before Wi-Fi). cells_V: the three cells in series.
	 * charge_A: the charge current now. externalPower: USB (or another charger) feeds the CoreInk. cellsEmpty: the
	 * cell estimate found the set empty (battery_base_cells.hpp, Exhausted): no more starts until other cells are in.
	 */
	inline Action Decide(double lipo_V, double cells_V, double charge_A, bool externalPower, bool cellsEmpty = false,
						 const Policy &p = Policy())
	{
		if (externalPower)
			return Action::Inhibit;
		if (charge_A > p.chargingAbove_A)
			return Action::None; // already charging
		if (cellsEmpty)
			return Action::None; // each start would stop again at once (U4, 2.8 V under load) and drain the cells deeper
		if (lipo_V > 0 && lipo_V < p.startBelow_V && cells_V >= p.cellsMin_V)
			return Action::Start;
		return Action::None;
	}
} // namespace BatteryBase
