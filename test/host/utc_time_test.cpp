// Host test of util/utc_time.h: the RTC is in UTC, whatever time zone is set. Run: sh test/host/run.sh
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <initializer_list>
#include <util/utc_time.h>

int main()
{
    int failed = 0;
    for (const char *zone : {"UTC", "CET-1CEST,M3.5.0/2,M10.5.0/3"})
    {
        setenv("TZ", zone, 1);
        tzset();
        // Every 6 h 50 min 11 s from 2000 to 2060: all months, leap days, both clock changes.
        for (long long at = 946684800; at < 2840140800LL; at += 24611)
        {
            const time_t utc = static_cast<time_t>(at);
            struct tm t = {};
            gmtime_r(&utc, &t);
            if (utc_time_from_tm(&t) != utc && failed++ < 5)
                printf("FAILED: %lld in %s\n", at, zone);
        }
    }
    if (failed)
        printf("%d failed\n", failed);
    else
        printf("all UTC time tests passed\n");
    return failed ? 1 : 0;
}
