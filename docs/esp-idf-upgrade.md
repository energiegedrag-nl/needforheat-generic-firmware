# Plan: upgrade from ESP-IDF 4.2 to ESP-IDF 5.5

Status: plan (29-11-2026). Tracked in [TODO.md](../TODO.md#idf).

## Why

All NeedForHeat firmware is built with PlatformIO `espressif32@3.2.0`, which is ESP-IDF 4.2 from 2020. ESP-IDF 4.2 has been
out of support for years: it gets no security fixes, cannot join WPA3-only networks (no PMF support for WPA3-SAE in our
configuration), and has trouble with some Wi-Fi 6 routers and phone hotspots. At least one participant dropped out
because of this. It also blocks [WPA3 in the app](https://github.com/energiegedrag-nl/needforheat-gearup-app/blob/main/TODO.md#wpa3),
the certificate bundle and current versions of the display and Bluetooth libraries.

## Target version

**ESP-IDF 5.5.x, written against the APIs that ESP-IDF 6.0 keeps.**

| Option | Support | For us |
|---|---|---|
| ESP-IDF 5.5.x | maintenance until about January 2028 | Supported by the official PlatformIO platform (`espressif32` 6.12 and later; 6.13 has ESP-IDF 5.5.3) and by the pioarduino fork (5.5.5). Spike done: it builds after a limited set of fixes (see below). |
| ESP-IDF 6.0.x | until about September 2028 | Released March 2026. Breaking: Picolibc instead of Newlib, PSA Crypto instead of the mbedTLS API, legacy drivers and `wifi_provisioning` moved out. Not yet in the official PlatformIO platform; M5GFX/LovyanGFX support not confirmed. |

So: go to 5.5 now and avoid every API that 6.0 removes. Moving to 6.0 later is then a small step (see [Phase 6](#phase-6-later-esp-idf-60)).
All boards we use are classic ESP32 (CoreInk: ESP32-PICO-D4; ESP32 DevKit), which both versions fully support.

Choice of build platform: stay on **PlatformIO with the official `espressif32` platform** (pin an exact version, e.g. `espressif32@6.13.0`).
Use the pioarduino fork only if the official platform lags behind on a fix we need. A switch to plain `idf.py`
(CMake + `idf_component.yml`) is the route to 6.0 if PlatformIO does not follow; keep that open by moving dependencies to
the ESP Component Registry where possible.

## Components

| Component | Now | Target | Notes |
|---|---|---|---|
| Display (CoreInk e-ink) | LovyanGFX 0.4.18 | **M5GFX** (component `m5stack/m5gfx`, lists CoreInk) or LovyanGFX 1.x | 0.4.x does not build on IDF 5 (spike). M5GFX is maintained by M5Stack and in the Component Registry, which also helps a later `idf.py` build. The v0 → v1 API has small changes in our display code. |
| RTC (BM8563) | `tuupola/bm8563` over the legacy I2C driver (`driver/i2c.h`) | own small driver on the new I2C master driver (`driver/i2c_master.h`), or a maintained registry component | The legacy I2C driver is deprecated in 5.x and goes in 6.0. Both drivers must not be mixed in one firmware. While at it: clear the alarm on Wi-Fi reset (→ [provint](../TODO.md#provint)). |
| Provisioning | built-in `wifi_provisioning` | component `espressif/network_provisioning` | Same protocol (protocomm, security 1/2), so the app keeps working; check the custom `nfh-config` endpoint and proof of possession. `wifi_provisioning` leaves IDF in 6.0. |
| Bluetooth | Bluedroid (6 files use `esp_bt*`) | Bluedroid where classic Bluetooth is needed (presence detection), **NimBLE** for devices that use BLE only for provisioning | NimBLE saves about 100 KB flash and RAM. Enable Bluetooth in the new `sdkconfig.defaults` (the spike failed on `esp_bt_defs.h` for that reason). |
| Time | `sntp_*` | `esp_sntp_*` / `esp_netif_sntp_*` | Clock skew: done (16-12-2026), `clock_skew__s` from the sync callback. |
| OTA | `esp_https_ota(&http_config)` | `esp_https_ota(&esp_https_ota_config_t)` | Plus `esp_app_get_description()` instead of `esp_ota_get_app_description()`. |
| TLS roots | pinned PEM files | `esp_crt_bundle` | Done (16-12-2026): `UseTrustedRoots()` in `include/util/certs.h`; the pinned PEM stays as a fallback without the bundle. |
| ADC (battery) | `driver/adc.h` + `esp_adc_cal` | `esp_adc/adc_oneshot.h` + `adc_cali` | Legacy ADC driver removed in 6.0. Re-check the battery voltage against a multimeter: the calibration scheme differs, and the OCV table depends on it (→ [battery](../TODO.md#battery)). |
| GPIO, LEDC, tasks | `driver/gpio.h`, `driver/ledc.h`, `xTaskCreate` | unchanged | No action expected. |
| Events / netif | `esp_event_loop` (1 file), `esp_netif` | `esp_event` + `esp_netif` | Remove the last `esp_event_loop.h` use. |
| NVS wrapper | `util/nvs.hpp` with `int` overloads | explicit `int32_t` / `uint32_t` | Spike: ambiguous overloads with the IDF 5 types. Data on devices must stay readable (same keys and types). |
| Configuration | full `sdkconfig` per project | `sdkconfig.defaults` (+ per board `sdkconfig.defaults.<env>`) | Generated `sdkconfig` files are not portable across IDF versions; only keep the options we really set. |

## Phases

Each phase ends with a pre-release (`-rc.N`) of the generic library and a build of every device firmware against it.

### Phase 1: build on 5.5 (generic library)

Start from branch `spike/esp-idf-5.5` ([#4](https://github.com/energiegedrag-nl/needforheat-generic-firmware/pull/4), closed spike).

1. `platformio.ini`: `espressif32@6.13.0` (exact pin), replace the full `sdkconfig` with `sdkconfig.defaults`.
2. Fix the compile errors from the spike: NVS types, OTA config, SNTP, Bluetooth config, app description.
3. Display: switch to M5GFX (or LovyanGFX 1.x) and port the screens; compare every screen with a photo of the current firmware
   (host render in `build/host-render` helps).
4. New I2C master driver with a BM8563 driver on top; new ADC oneshot driver.
5. CI: `build.yml` and `release.yml` on the new platform; keep the host tests green.

Done when: the generic test project builds without deprecation warnings for APIs that 6.0 removes
(`-Werror=deprecated-declarations` for our own code).

### Phase 2: provisioning and Bluetooth

1. `network_provisioning` instead of `wifi_provisioning`; check that the current app (and the previous app version still
   in use) can provision: QR v2, security 2, `nfh-config` endpoint.
2. NimBLE for devices without presence detection; Bluedroid with classic BT for presence detection.
3. Enable WPA3-SAE / PMF (`CONFIG_ESP_WIFI_ENABLE_WPA3_SAE`, PMF capable) and test with a WPA3-only network, a mixed
   WPA2/WPA3 network, a Wi-Fi 6 router and an iPhone and Android hotspot.

### Phase 3: in-field upgrade path (the main risk)

Devices in homes have an ESP-IDF 4.2 **bootloader and partition table** that OTA cannot replace.

1. Test OTA from v3.4 (IDF 4.2) to the new firmware on a device with the old bootloader: boot, rollback after a failed
   boot, and NVS data kept (Wi-Fi credentials, device token, server choice, measurement buffer).
2. Check the app image header and `CONFIG_APP_COMPATIBLE_*` options for the old bootloader; keep the partition table identical
   (sizes and offsets, including `nfhbuf`).
3. Check that the app image still fits in the OTA slot (IDF 5 images are larger; NimBLE and dropping unused components help).
4. Decide per device type: OTA possible, or USB reflash via the flash station only (new bootloader, new partition table).
   Write the outcome in the release notes and in the flash station.

### Phase 4: device firmware

In this order, each as its own pre-release with a hardware test:
needforheat-living-room-module-firmware (CoreInk, most devices in use) → needforheat-p1-reader-firmware →
needforheat-presence-detector-firmware (retired instead: archived in December 2026) → needforheat-boiler-monitor-firmware.
Per device: device-specific drivers (sensors on I2C/UART) to the new drivers, `sdkconfig.defaults`, size check, a day
with real measurements next to a device on the old firmware.

### Phase 5: release

1. Generic library v4.0.0 (major: breaking for device firmware).
2. Device firmware releases; flash station and firmware mirror list them; app accepts WPA3-only networks for devices
   that report a new enough firmware version (→ [wpa3](https://github.com/energiegedrag-nl/needforheat-gearup-app/blob/main/TODO.md#wpa3)).
3. Update the docs (`docs/starting/prerequisites.md`, `docs/releasing/building.md`).

### Phase 6 (later): ESP-IDF 6.0

When PlatformIO (or our own `idf.py` build) and M5GFX support 6.0: check Picolibc formatting (`printf` of 64-bit and
float values in uploads and on the screen) and replace any direct mbedTLS calls with PSA Crypto. If phases 1–5 avoided
the removed APIs, this should be a small step.

## Estimate

About 3–6 weeks of work in total, mostly phases 1, 3 and 4 (screens, upgrade path, hardware tests). Phase 3 can start in
parallel with phase 1 as soon as one device boots on 5.5.

## Sources

- ESP-IDF v6.0 release notes: <https://release-notes.espressif.com/release/6.0>
- Announcing ESP-IDF v6.0: <https://developer.espressif.com/blog/2026/03/idf-v6-0-release/>
- ESP-IDF releases and support periods: <https://github.com/espressif/esp-idf/releases>
- PlatformIO espressif32 with ESP-IDF 5.5.3: <https://piolabs.com/blog/news/platformio-oss-februrary-2026-updates.html>
- pioarduino platform: <https://github.com/pioarduino/platform-espressif32>
- M5GFX (supports CoreInk): <https://github.com/m5stack/M5GFX>, <https://components.espressif.com/components/m5stack/m5gfx>
