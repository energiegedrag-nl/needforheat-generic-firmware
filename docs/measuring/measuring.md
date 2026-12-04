# Measuring

A measurement device measures one or more *properties*. The library lets your firmware:

- [name and format a property](#properties-and-formatting);
- [create a timestamped measurement](#creating-and-timestamping-a-measurement);
- [add it to the upload queue](#adding-a-measurement-to-the-upload-queue), which keeps it until the server confirmed it;
- run your code at fixed times with the [scheduler](scheduling.md), in [measurement tasks](running-tasks.md);
- [upload](uploading.md) the queued measurements to a NeedForHeat server.

## Properties and formatting

A property name has the form `name__unit`, for example `co2__ppm`, `temp_in__degC` or `battery_voltage__V`: the part after the double underscore is the unit (see [physiquant__unit](https://github.com/energietransitie/physiquant__unit) for the conventions; `__0` is a dimensionless fraction, `__p` a count of persons, `__s` seconds). A property without a unit, such as `heartbeat` or `booted_fw`, has no double underscore.

The server stores a property the first time a device uploads it; there is nothing to register beforehand. What participants see as its name in the app comes from the server's property labels.

Before your firmware creates a measurement of a property, it must give the property a [printf format string](https://en.wikipedia.org/wiki/Printf_format_string). The value is formatted with it once, when the measurement is created, and sent as text:

```cpp title="Example: adding a property formatter"
Measurements::Measurement::AddFormatter("co2__ppm", "%u"); // (1)!
```

1. `co2__ppm` is the property name; `%u` formats its value. Use as many decimals as the sensor is accurate (`%.1f` for a temperature in °C): every character is stored on the device and sent over Wi-Fi.

Creating a measurement of a property without a formatter logs an error and creates an empty measurement.

## Creating and timestamping a measurement

### With the current task time (the default)

Without a timestamp, a measurement gets the [current task time](scheduling.md#task-time): the start of the current round. All measurements of one round then have the same timestamp, which makes analysis easier.

```cpp title="Example: a measurement with the current task time"
#include <measurements.hpp>

Measurements::Measurement co2("co2__ppm", ppm);
```

### With a timestamp of your own

For a value that belongs to another moment (for example a reading that took minutes, or an event), pass a Unix timestamp:

```cpp title="Example: a measurement with its own timestamp"
Measurements::Measurement event("example", value, time(nullptr));
```

A timestamp from before the clock was set (1970) or a garbage clock value is not plausible: the queue drops measurements dated more than a year before the firmware was built or more than ten years after, with a warning in the log.

## Adding a measurement to the upload queue

There is one upload queue per device, shared by all tasks:

```cpp title="Adding a measurement to the queue"
#include <secure_upload.hpp>

auto &queue = SecureUpload::Queue::GetInstance();
queue.AddMeasurement(co2);
```

If the device has an `nfhbuf` partition (see [the partition table](../starting/existing-project.md#partition-table)), the measurement is written to flash at once: it survives a restart, an empty battery and a long Wi-Fi or server outage. Without that partition it is kept in RAM until the next upload. See [Uploading](uploading.md) for when it is sent.
