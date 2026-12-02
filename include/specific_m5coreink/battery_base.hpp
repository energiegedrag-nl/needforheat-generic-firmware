#pragma once

#include <cstdint>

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

        /** Add bbase_cells__V, bbase_charge__A and bbase_starts to the upload queue (only with a BatteryBASE). */
        void AddMeasurements();
    } // namespace BatteryBaseDriver
} // namespace M5CoreInkSpecific
