#pragma once

#include <cstdint>
#include <ctime>

#include <esp_err.h>

namespace M5StackCoreInk
{
    /**
     * Wait for the next measurement interval for platform M5STACK_COREINK.
     */
    void WaitUntilNextTaskTime(time_t nextTaskTime_s);

    /**
     * How often the device tried to switch itself off between rounds while on battery and was still running afterwards
     * (since the last start). Should stay 0: a device that does not switch off uses about 25 times more (TODO battery).
     */
    uint32_t PowerOffFailures();
} // namespace M5StackCoreInk
