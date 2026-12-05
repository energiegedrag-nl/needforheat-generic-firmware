#ifndef RTC_H
#define RTC_H
#include <time.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif // __cplusplus

#include <stdbool.h>
#include <bm8563.h>

extern bm8563_t bm8563;

void rtc_initialize();
void rtc_syncronize_rtc_time();
void rtc_syncronize_sys_time();
void rtc_print_time();
void rtc_set_alarm(time_t);
// Disable the alarm interrupt and clear its flag: the module then stays off until the power button (or USB).
void rtc_disable_alarm();
time_t rtc_get_alarm();
bool rtc_woken_by_alarm();

// control/status register 2 of the BM8563 (alarm and timer flags and enables), for diagnostics
uint8_t rtc_control_status2();

// seconds from the RTC's current time to the hour:minute of its alarm (0..86399), from the raw registers; also logs the
// raw time and alarm registers. -1 when the registers cannot be read, -2 when the minute alarm is disabled. Diagnostics.
int32_t rtc_alarm_in_seconds();

#ifdef __cplusplus
}
#endif // __cplusplus

#endif
