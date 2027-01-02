#pragma once

#include <cstdint>

#include <util/battery_base_cells.hpp>
#include <util/battery_base_policy.hpp>

namespace M5CoreInkSpecific
{
    /**
     * Driver for the NeedForHeat BatteryBASE (energiegedrag-nl/needforheat-battery-base-hardware): ADS1115 at 0x48
     * (cell voltage, charge current) and PCA9536 at 0x41 (INHIBIT on IO0, FORCE on IO1), on the CoreInk's internal I²C
     * bus (G21/G22, I2C_NUM_0, shared with the RTC; rtc_initialize installs the driver). Both chips are powered from
     * the CoreInk's 3V3 only, so they are off (and the INHIBIT and FORCE gates low) while the CoreInk is off.
     */
    namespace BatteryBaseDriver
    {
        struct Status
        {
            bool present = false;
            double cells_V = -1;   // the three cells in series
            double charge_A = -1;  // charge current into the LiPo; 0: not charging
            bool charging = false;
            BatteryBase::Action action = BatteryBase::Action::None; // what this boot did
            uint32_t starts = 0;   // charges started by the firmware (kept in NVS)
            bool forceFailed = false; // this boot: a FORCE pulse gave no charge current
            BatteryBase::Chemistry chemistry = BatteryBase::Chemistry::Unknown; // of the cells now in (kept in NVS)
            double used_mAh = 0;   // charge counted into the LiPo from these cells
            double left_mAh = -1;  // what they can still give; -1: unknown
            bool cellsEmpty = false; // the set is empty: no more charges from it, the screen says "AAA leeg"
        };

        /**
         * At boot, after rtc_initialize and before Wi-Fi: detect the board, set up the PCA9536 (output register 0
         * before the pins become outputs: it powers up as 1), read the cells and the charge current.
         * Returns true when a BatteryBASE is present.
         */
        bool Probe();

        /**
         * Decide and act (FORCE pulse or INHIBIT) with the LiPo's resting voltage. Call after Probe.
         * externalPower: USB feeds the CoreInk.
         */
        void Act(double lipo_V, bool externalPower);

        /** USB found later (a power-off that did not happen): keep the charger off while awake. */
        void Inhibit();

        /** The latest status (present = false without a BatteryBASE). */
        Status GetStatus();

        /** A BatteryBASE with cells in it (at the latest reading): the module then switches off at a higher voltage. */
        bool CellsIn();

        /** Energy the cells can still put into the LiPo (J); -1 without a BatteryBASE or before its first reading. */
        double CellsLeft_J();

        /**
         * Measure again, count the charge delivered since the previous round, and add bbase_cells__V, bbase_charge__A,
         * bbase_starts, bbase_used__mAh, bbase_cells_type__cat (NiMH, alkaline) and, in a round whose FORCE gave no
         * current, bbase_force_failed to the upload queue (only with a BatteryBASE). A charge that ran earlier in this boot
         * and stopped marks the cells empty, unless on externalPower.
         */
        void AddMeasurements(bool externalPower);
    } // namespace BatteryBaseDriver
} // namespace M5CoreInkSpecific
