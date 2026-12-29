#pragma once

#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * UTC date and time to Unix time, whatever TZ is set to: the opposite of gmtime_r(). mktime() reads the fields as local
 * time in TZ, which device firmware may have changed (the P1 reader converts the meter's Dutch time).
 */
static inline time_t utc_time_from_tm(const struct tm *t)
{
    // Days since 1-1-1970, with years that start in March so that a leap day comes last.
    long month = t->tm_mon + 1;
    long year = t->tm_year + 1900L - (month <= 2);
    long yearOfEra = year % 400;
    long dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + t->tm_mday - 1;
    long dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    long days = year / 400 * 146097 + dayOfEra - 719468;
    return (time_t)days * 86400 + t->tm_hour * 3600L + t->tm_min * 60L + t->tm_sec;
}

#ifdef __cplusplus
}
#endif
