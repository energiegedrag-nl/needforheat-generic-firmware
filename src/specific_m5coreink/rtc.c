#include <specific_m5coreink/rtc.h>
#include <util/utc_time.h>
#include <time.h>
#include <sys/time.h>
#include <i2c_hal.h>
#include <esp_log.h>
#include <stdlib.h>

// The RTC and its alarm are in UTC. Never use localtime() or mktime() here: they follow TZ, which device firmware may
// change. The P1 reader left it on Dutch time after reading the meter, so its alarm was an hour late (23-12-2026).

// private global variables
bm8563_t bm8563;

static bool s_woken_by_alarm = false;

// initialize rtc library
void rtc_initialize() {
  // initialize bm8563 functions and i2c hal
  i2c_hal_init();
  bm8563.handle = NULL;
  bm8563.read = i2c_hal_read;
  bm8563.write = i2c_hal_write;

  // The alarm flag tells whether the RTC alarm switched the device on, i.e. this start is a scheduled measurement round
  // on battery (the device is off between rounds), not the power button or a reset.
  uint8_t reg = 0;
  if (bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS2_READ, &reg) == BM8563_OK)
  {
    s_woken_by_alarm = (reg & BM8563_AF) != 0;

    // Clear the flags (INT goes inactive; GPIO12 already holds the power) but keep the alarm armed. bm8563_init() wrote
    // 0 to control/status 2, which also cleared AIE: a start that died before the next rtc_set_alarm() (a restart while
    // the power was still going down after a power-off) left the module off without an alarm, until the power button
    // (3-12-2026, LRM v2.0.0-rc.7: off after 17:47, no wake at 17:50 or 18:00).
    reg &= ~(BM8563_AF | BM8563_TF | BM8563_TIE);
    bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS2_WRITE, &reg);
  }

  // Control/status 1: normal mode, clock running (what bm8563_init() also wrote there).
  uint8_t status1 = 0x00;
  bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS1_WRITE, &status1);
}

// true when the RTC alarm switched the device on (see rtc_initialize)
bool rtc_woken_by_alarm() {
  return s_woken_by_alarm;
}

uint8_t rtc_control_status2() {
  uint8_t reg = 0;
  bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS2_READ, &reg);
  return reg;
}

static int bcd(uint8_t value) {
  return (value >> 4) * 10 + (value & 0x0f);
}

int32_t rtc_alarm_in_seconds() {
  // 0x02..0x08: seconds, minutes, hours, day, weekday, month, year; 0x09..0x0C: alarm minute, hour, day, weekday.
  uint8_t r[11] = {0};
  if (bm8563.read(bm8563.handle, BM8563_ADDRESS, BM8563_SECONDS, r, sizeof(r)) != BM8563_OK)
    return -1;
  ESP_LOGW("RTC", "time %02x:%02x:%02x day %02x wd %02x; alarm min %02x hour %02x day %02x wd %02x",
           r[2], r[1], r[0], r[3], r[4], r[7], r[8], r[9], r[10]);
  if (r[7] & BM8563_ALARM_DISABLE)
    return -2;
  int32_t now = bcd(r[2] & 0x3f) * 3600 + bcd(r[1] & 0x7f) * 60 + bcd(r[0] & 0x7f);
  int32_t alarm = bcd(r[8] & 0x3f) * 3600 + bcd(r[7] & 0x7f) * 60;
  return ((alarm - now) % 86400 + 86400) % 86400;
}

// copy system time to rtc
void rtc_syncronize_rtc_time() {
 time_t current_time;
  // set rtc time with system time
  current_time = time(NULL);
  struct tm utc = {0};
  gmtime_r(&current_time, &utc);
  bm8563_write(&bm8563, &utc);
}

// copy rtc time to system
void rtc_syncronize_sys_time() {
 struct tm rtc_time;
 struct timeval tv = {0, 0};
 struct timezone tz = {0, 0}; // UTC+0
  // retrieve rtc time
  bm8563_read(&bm8563, &rtc_time);

  // Only trust the RTC if its year is plausible (build year - 1 .. + 10); otherwise wait for NTP.
  // A drained RTC produced timestamps in 2036 (Trello #886).
  int build_year = atoi(&__DATE__[7]); // __DATE__ = "Mmm dd yyyy"
  int rtc_year = rtc_time.tm_year + 1900;
  if (rtc_year < build_year - 1 || rtc_year > build_year + 10) {
    ESP_LOGW("RTC", "Ignoring implausible RTC time (year %d); waiting for NTP.", rtc_year);
    return;
  }
  tv.tv_sec = utc_time_from_tm(&rtc_time);

  // set system time
  settimeofday(&tv, &tz);
}

// reads out the rtc time and print formated string
void rtc_print_time() {
  char buffer[128];
  struct tm rtc;
  bm8563_read(&bm8563, &rtc);
  strftime(buffer, 128, "%c (day %j)", &rtc);
  ESP_LOGD("print", "RTC: %s\n", buffer);
}

// set rtc alarm for next wake up
void rtc_set_alarm(time_t alarm_time) {
  uint8_t reg;
  // clear alarm and timer flag
  bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS2_READ, &reg);
  reg &= ~(BM8563_AF | BM8563_TF);
  bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS2_WRITE, &reg);

  // enable alarm interrupt and disable timer interrupt
  bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS2_READ, &reg);
  reg |= (BM8563_AIE);
  reg &= ~(BM8563_TIE);
  bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS2_WRITE, &reg);

  struct tm rtc_time = {0};
  gmtime_r(&alarm_time, &rtc_time);

  // set rtc alarm.
  bm8563_ioctl(&bm8563, BM8563_ALARM_SET, &rtc_time);
}

void rtc_disable_alarm() {
  uint8_t reg;
  bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS2_READ, &reg);
  reg &= ~(BM8563_AF | BM8563_TF | BM8563_AIE);
  bm8563_ioctl(&bm8563, BM8563_CONTROL_STATUS2_WRITE, &reg);
}

// get the time that the RTC alarm was set to
time_t rtc_get_alarm() {
  struct tm rtc_time;

  // read the rtc alarm
  bm8563_ioctl(&bm8563, BM8563_ALARM_READ, &rtc_time);

  return utc_time_from_tm(&rtc_time);
}
