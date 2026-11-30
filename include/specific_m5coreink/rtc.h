#ifndef RTC_H
#define RTC_H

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
time_t rtc_get_alarm();
bool rtc_woken_by_alarm();

// control/status register 2 of the BM8563 (alarm and timer flags and enables), for diagnostics
uint8_t rtc_control_status2();

#ifdef __cplusplus
}
#endif // __cplusplus

#endif
