# Integrate with an existing project

For most cases we recommend to [start from an existing device firmware](new-project.md). To add the library to an existing PlatformIO project for an ESP32 with ESP-IDF, follow the steps below.

## platformio.ini

```ini title="platformio.ini"
[env:ESP32DEV]
platform = espressif32@9.0.0
board = esp32dev
framework = espidf

[env:M5STACK_COREINK]
platform = espressif32@9.0.0
board = m5stack-coreink
framework = espidf

[env]
board_upload.flash_size = 4MB
board_upload.maximum_size = 1966080
board_build.partitions = partitions.csv

lib_deps = https://github.com/energiegedrag-nl/needforheat-generic-firmware#v3.5.0

build_flags =
    -DCONFIG_NFH_PROV_TRANSPORT_BLE
;   -DCONFIG_NFH_PRESENCE_DETECTION
;   -DCONFIG_NFH_OTA_FIRMWARE_UPDATE
    -D"$PIOENV"

monitor_speed = 115200
monitor_filters = esp32_exception_decoder

board_build.embed_txtfiles =
  src/certs/github_root.pem
  src/certs/isrg_root.pem
```

Pin a tag (`#v3.5.0`), not a branch, in anything you release: the firmware mirror and the release notes then say exactly which library a device runs. `-D"$PIOENV"` defines `M5STACK_COREINK` or `ESP32DEV`, which the library uses to include board-specific code.

## Build flags

Until December 2026 the flags were called `CONFIG_TWOMES_*` (NFH is short for NeedForHeat). A build that still sets an old name stops with an error, so nothing builds silently without the feature it asked for.

| Flag | Effect |
|---|---|
| `CONFIG_NFH_PROV_TRANSPORT_BLE` | provisioning over Bluetooth Low Energy (the NeedForHeat app uses this) |
| `CONFIG_NFH_PROV_TRANSPORT_SOFTAP` | provisioning over a temporary Wi-Fi access point instead; not supported by the app |
| `CONFIG_NFH_ALT_SERVER_HOSTNAMES` | comma-separated host names the app may choose during provisioning (endpoint `nfh-config`) besides the built-in one; no other host is accepted |
| `CONFIG_NFH_SERVER_HOSTNAME` | a built-in server of your own deployment, see [Which server](#which-server) |
| `CONFIG_NFH_API_PREFIX` | API path prefix, default `"/v3"` |
| `CONFIG_NFH_PRESENCE_DETECTION` | count registered smartphones over Bluetooth (see [Presence detection](../deploying/presence-detection.md)) |
| `CONFIG_NFH_OTA_FIRMWARE_UPDATE` | check GitHub every 6 hours (on battery once a day) for a newer release of the device repository and install it |
| `CONFIG_NFH_CUSTOM_GPIO` | your firmware configures buttons and LED itself (boards other than the CoreInk) |
| `CONFIG_NFH_STRESS_TEST` | short intervals for stress tests; never in a release |
| `CONFIG_NFH_QR_V1_JSON` | the old JSON provisioning QR code instead of v2, for old apps only |
| `NFH_POWER_UPLOAD_INTERVAL_S` | upload interval with power from outside in seconds (default 0: every round), for example 900 |
| `NFH_BATTERY_UPLOAD_INTERVAL_S` | upload interval on battery in seconds (default 10800, 3 hours); must match the data source type's `upload_schedule` on the server |

## Which server

The server is chosen during provisioning: the app sends its own server to the device (endpoint `nfh-config`), and the device accepts it if it is the built-in server or one of the alternatives. One build thus serves the test and the production server; the device stores the choice and shows a TEST badge on a test server.

| Build flags | Built-in server (default for an app that sends no choice) | Alternatives |
|---|---|---|
| none | `api.energiegedrag.nl` | `api.tst.energiegedrag.nl` |
| `CONFIG_NFH_SERVER_HOSTNAME="api.example.org"` | `api.example.org` | none |
| `CONFIG_NFH_ALT_SERVER_HOSTNAMES="…"` | (as above) | the listed host names |

## Partition table

The library expects a partition table with two OTA app slots and, for the persistent measurement buffer, a data partition named `nfhbuf` with subtype `0x40`. Without `nfhbuf` measurements are buffered in RAM only and are lost when the power goes. The table of the living room module (partition table at `0xF000`, set by `CONFIG_PARTITION_TABLE_OFFSET` in `sdkconfig.defaults`):

```text
# Name,   Type, SubType,  Offset,    Size,      Flags
ota_0,    app,  ota_0,    0x10000,   0x1e0000,
ota_1,    app,  ota_1,    0x1f0000,  0x1e0000,
nvs,      data, nvs,      0x3d0000,  0xc000,
otadata,  data, ota,      0x3dc000,  0x2000,
phy_init, data, phy,      0x3de000,  0x1000,
nvs_keys, data, nvs_keys, 0x3df000,  0x1000,    encrypted
nfhbuf,   data, 0x40,     0x3e0000,  0x20000,
```

A device that changes its partition table cannot be updated over the air from the old layout: it must be flashed over USB (in the Cockpit's flash station).

## main.cpp

```cpp title="src/main.cpp"
#include <generic_esp_32.hpp>
#include <generic_tasks.hpp>
#include <scheduler.hpp>

constexpr const char *DEVICE_TYPE_NAME = "my-device-type";

extern "C" void app_main(void)
{
    Scheduler::AddTask(MySensorTask, "My sensor task", 4096, nullptr, 1, Scheduler::Interval::MINUTES_10);
    GenericTasks::AddTasksToScheduler(); // heartbeat, battery, time sync, upload; presence and OTA if enabled
    GenericESP32Firmware::SetShortName("Mijn ding");
    GenericESP32Firmware::Initialize(DEVICE_TYPE_NAME); // provisioning, Wi-Fi, activation
    Scheduler::Start();
}
```

## CoreInk: a short press on the power button

On battery the CoreInk's power button powers the module only while it is pressed, until the firmware takes over. Without a hook in the bootloader that takes until the whole firmware has been loaded and checked, so a short press does nothing. The hook is `bootloader_hooks/coreink_power_hold.c` in this library. ESP-IDF builds the bootloader per project: copy the folder `test/generic-test/bootloader_components/` to the root of your project; it only refers to the code in the library.

An update over the air does not replace the bootloader: devices in use need one flash over USB.
