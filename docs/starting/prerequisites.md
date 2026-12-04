# Prerequisites for developing

You need:

* [Visual Studio Code](https://code.visualstudio.com/download) with the [PlatformIO](https://platformio.org/install/ide?install=vscode) extension (or the PlatformIO Core command line: `pip install platformio`);
* [Git](https://git-scm.com/downloads);
* a USB cable for your device. The M5Stack CoreInk uses a CH9102 USB-to-serial chip; recent Windows, macOS and Linux versions have a driver for it. If no serial port appears, install the [WCH driver](https://www.wch-ic.com/downloads/CH9102_PDF.html);
* a device without secure boot or flash encryption (development devices should keep their eFuses untouched).

PlatformIO downloads the toolchain and ESP-IDF itself on the first build of an environment (`espressif32@9.0.0`, ESP-IDF 6); that takes several minutes. You do not need a separate ESP-IDF installation, CMake or esptool.

If your user directory contains a space, PlatformIO cannot build ESP-IDF projects ("Detected a whitespace character in project paths"). Set a core directory without spaces in `platformio.ini`:

```ini
[platformio]
core_dir = C:/pio
```

Prefer a container? See [developing using a devcontainer](devcontainer.md).

## Building and flashing during development

1. Clone a device firmware repository (for example the [living room module](https://github.com/energiegedrag-nl/needforheat-living-room-module-firmware)) and open its folder in Visual Studio Code. Wait until PlatformIO has finished "Loading tasks".
2. To work on the library at the same time, point `lib_deps` in the device's `platformio.ini` at your branch (`https://github.com/energiegedrag-nl/needforheat-generic-firmware#my-branch`) or at a local clone (`symlink://../needforheat-generic-firmware`).
3. Set the built-in server for the build: PlatformIO reads extra flags from the environment variable `PLATFORMIO_BUILD_FLAGS`, for example `-DCONFIG_TWOMES_PRODUCTION_SERVER` (see [Which server](existing-project.md#which-server)); without it the build stops with "No server configured".
4. Choose the environment of your board: `M5STACK_COREINK` for the CoreInk, `ESP32DEV` for other ESP32 boards. Do not build `ESP32DEV` for a CoreInk: the screen, the dial, the real-time clock and the power switch are only included in `M5STACK_COREINK`.
5. *Upload and Monitor* builds, flashes and opens the serial monitor at 115200 baud (set by `monitor_speed` in `platformio.ini`).
6. Provision the device with the NeedForHeat app; see [Provisioning](../provisioning/overview.md).

See [Building](../releasing/building.md) for the build options.
