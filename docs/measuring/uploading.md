# Uploading

The upload task sends the queued measurements to the NeedForHeat server the device was activated on, over HTTPS (the server certificate is checked against the ISRG Root X1 certificate built into the firmware), with the device's bearer token.

## Payload

The firmware posts to `/v3/upload` (the prefix is `CONFIG_NFH_API_PREFIX`):

```json title="Example: an upload with two measurements"
{
  "device_time": 1733313600,
  "measurements": [
    { "property": { "name": "heartbeat" }, "time": 1733313600, "value": "1" },
    { "property": { "name": "co2__ppm" },  "time": 1733313600, "value": "612" }
  ]
}
```

`device_time` is the device clock just before the upload; each measurement has its own `time` (Unix time) and its value as formatted text. Measurements from the persistent buffer are sent in batches of 100 per request, at most 20 requests per upload moment, so a device catches up after a long outage without one huge request. A batch is only marked as sent on flash after the server confirmed it.

The server's answer may contain the local time offset (`utc_offset_s`, `next_offset_change`, `next_utc_offset_s`): the CoreInk uses it for the clock times on its screen, so it follows daylight saving time without a time zone database on the device.

## When the device uploads

**With power from outside** (USB, or a smart meter that charges the P1 reader) the device uploads every round. A device that measures more often than its data has to arrive can set an upload interval for this too, with `NFH_POWER_UPLOAD_INTERVAL_S` (default 0, every round): for example 900 uploads at each quarter of an hour. This needs the persistent buffer.

**On battery** Wi-Fi costs most of the energy of a round, so the device keeps measuring every round but uploads at the clock times of its *upload interval*: by default every 3 hours, at 00:00, 03:00, 06:00, … local time (`NFH_BATTERY_UPLOAD_INTERVAL_S`). The interval must be a whole number of hours that divides a day (1, 2, 3, 4, 6, 8, 12 or 24 h), so that the upload moments are the same clock times every day; any other value means an upload every round. (With power, whole minutes that divide an hour are possible as well.) The upload interval must be a multiple of the measurement interval. It must match the `upload_schedule` of the data source type on the server (`0 */3 * * *` for 3 hours), which the app uses to tell participants when the next upload is due.

Besides those moments the device uploads at once:

* after a start by hand (the power button, a reset, *Nu meten* in the menu);
* when it runs a firmware version the server has not heard of yet (so `booted_fw` arrives quickly);
* when its intervals changed and the server has not heard of it yet (see below);
* when the persistent buffer is half full.

**After a failed upload** (Wi-Fi up but the server unreachable, or an error from the server) the device tries again after 1, 2, 4, 8, … measurement rounds, but never later than the next regular upload moment. A Wi-Fi network that cannot be found is retried with growing pauses too. The device does not restart for either: it keeps measuring and sends everything once the connection is back. The CoreInk's screen shows the time of the last successful upload ("verstuurd 14:10", with the weekday when it was not today) or how many measurements are waiting.

The device reports its measurement interval, upload interval and upload offset as `measurement_interval__s`, `upload_interval__s` and `upload_offset__s`; the [NeedForHeat app](https://github.com/energiegedrag-nl/needforheat-gearup-app) uses them to decide when a device is late. The upload interval is the one that applies at that moment, not the configured one: that for battery or that for power from outside. When the power comes or goes, the device reports the change at once. The offset (seconds after each clock time, to spread the uploads of many devices) is 0 for now.

## The persistent buffer

With an `nfhbuf` partition, every measurement is written to flash as soon as it is added to the queue: a power-loss-safe ring log (`FlashLog`, see `include/flash_log.hpp`) with a CRC per record, where a record is marked as sent only after the server confirmed it. The 128 KB partition of the living room module holds a few days of measurements.

When uploads keep failing and the buffer fills up, the device thins out new measurements rather than losing everything after the trouble: from 75 % full it keeps the measurements of every 2nd round, from 87.5 % of every 4th round. Firmware versions, reported intervals and diagnostics are always kept. Only when the ring is completely full does it drop its oldest sector.

Without an `nfhbuf` partition, measurements are kept in RAM until the next upload and are lost when the power goes; such a device should upload every round.
