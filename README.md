# Generic firmware for NeedForHeat measurement devices
This repository contains the generic firmware, with features common to various NeedForHeat measurement devices, based on an [ESP32](https://en.wikipedia.org/wiki/ESP32).

> **Own deployment.** This repository is maintained by [energiegedrag-nl](https://github.com/energiegedrag-nl) and deployed under `energiegedrag.nl`. To run your own instance, replace `energiegedrag-nl` by your GitHub organisation and `energiegedrag.nl` by your domain (hosts used: `api.<domain>`, `manuals.<domain>`), consistently in configuration and build settings.

See [NeedForHeat presence detection documentation](https://github.com/energiegedrag-nl/needforheat-generic-firmware/blob/main/docs/deploying/configuring-presence-detection.md) for more specific information about the optional presence detection capabilities of this NeedForHeat generic firmware.

## Table of contents<!-- omit in toc -->
- [General info](#general-info)
- [Deploying](#deploying)
- [Developing](#developing)
- [Supported devices](#supported-devices)
- [Features](#features)
- [Status](#status)
- [License](#license)
- [Citation](#citation)
- [Credits](#credits)

## General info

![NeedForHeat generic firmware functions overview](./docs/needforheat-generic-firmware-functions.png)

Different NeedForHeat measurement devices may have various features in common, including device preperation, provisioning of home Wi-Fi network credentials via Bluetooth Low Energy (BLE) or via a temporary software access point (SoftAP), device-server activation, network time synchronisation, persistent buffering and secure uploading of measurement data. The generic firmware currently uploads the following data: 

| Sensor | Property or *timestamp*           | Unit | [Printf format](https://en.wikipedia.org/wiki/Printf_format_string) | Default measurement interval \[h:mm:ss\] | Description                            |
|--------|--------------------|------|--------|-------------------|----------------------------------------|
| [ESP32](https://en.wikipedia.org/wiki/ESP32)  | `heartbeat` |   | %d     | 0:10:00           | Incrementing counter indicating the device is working                       |
| [ESP32](https://en.wikipedia.org/wiki/ESP32)  | `battery_voltage__V` | V  | %.2f   | 0:10:00           | Measures the battery voltage                      |
| [ESP32](https://en.wikipedia.org/wiki/ESP32)  | `battery_soc__0` | [-]  | %.2f   | 0:10:00           | M5Stack CoreInk: estimated state of charge (0..1) from the resting voltage at boot |
| [ESP32](https://en.wikipedia.org/wiki/ESP32)  | `battery_remaining__h` | h  | %.1f   | 0:10:00           | M5Stack CoreInk, only on battery: estimated hours left (was `battery_runtime__h` up to v3.5.0-rc.4); with a BatteryBASE including what its AAA cells can still put into the LiPo |
| [ESP32](https://en.wikipedia.org/wiki/ESP32)  | `power_off_failures` | [-]  | %d   | 0:10:00           | M5Stack CoreInk, only when non-zero: rounds since the start in which the RTC INT output or the power button kept the device on; with `rtc_status2`, `rtc_int`, `rtc_alarm_in__s` |
| [ESP32](https://en.wikipedia.org/wiki/ESP32)  | `prev_round_stage` | [-]  | %d   | at start          | only when the previous start did not end its round: the last stage it reached (1 boot, 2 Wi-Fi, 3 ready, 4 tasks started, 5 tasks done, 6 Bluetooth done, 7 uploaded, 8 round ended); 100 + task id: that task hung (scheduler timeout); 200 + stage: hung after that stage (round watchdog: 11 min, 2 min for the power-off, so 209 = hung while switching off); 11: the RTC alarm read back wrong before switching off |
| [BatteryBASE](https://github.com/energiegedrag-nl/needforheat-battery-base-hardware) ADS1115  | `bbase_cells__V` | V  | %.3f   | 0:10:00           | If a BatteryBASE is present: voltage of the three AAA cells in series |
| [BatteryBASE](https://github.com/energiegedrag-nl/needforheat-battery-base-hardware) ADS1115  | `bbase_charge__A` | A  | %.4f   | 0:10:00           | If a BatteryBASE is present: current charging the CoreInk's LiPo (0: not charging) |
| [BatteryBASE](https://github.com/energiegedrag-nl/needforheat-battery-base-hardware) | `bbase_starts` | [-]  | %d   | 0:10:00           | If a BatteryBASE is present: charges started by the firmware (kept in NVS) |
| [BatteryBASE](https://github.com/energiegedrag-nl/needforheat-battery-base-hardware) | `bbase_used__mAh` | mAh  | %.1f   | 0:10:00           | If a BatteryBASE is present: charge counted into the LiPo from the cells now in (from the measured charge current; starts again at 0 when other cells are put in) |
| [BatteryBASE](https://github.com/energiegedrag-nl/needforheat-battery-base-hardware) | `bbase_cells_type` | [-]  | %d   | 0:10:00           | If a BatteryBASE is present: kind of cells, from their resting voltage when put in: 1 NiMH, 2 alkaline |
| [BatteryBASE](https://github.com/energiegedrag-nl/needforheat-battery-base-hardware) | `bbase_force_failed` | [-]  | %d   | when it happens   | Only in a round in which the firmware started a charge (FORCE) and no charge current followed: 1 |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) Bluetooth  | `occupancy__p`         | [-]   | %u   | 0:10:00           | If enabled; number of smartphones responding to Bluetooth name request                        |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) Bluetooth  | `onboarded__p`         | [-]   | %u   | 0:10:00           | If enabled; number of smartphones that were onboarded and that are regularly sent Bluetooth name requests                        |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) device clock  | *`timestamp`* | [Unix time](https://en.wikipedia.org/wiki/Unix_time)   | %d   | 0:10:00           | Each measurement is timestamped |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) device clock  | *`upload_time`* | [Unix time](https://en.wikipedia.org/wiki/Unix_time)   | %d   | 0:10:00           | Uploads of the contents of the secure upload queue to a [NeedForHeat server](https://github.com/energiegedrag-nl/needforheat-server-configuration) are timestamped |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) internet | `booted_fw`         | version   | %s   | 48:00:00           | Version string of firmware on first boot after provisioning or OTA update                        |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) internet | `new_fw`         | version   | %s   | 48:00:00  | If Over-The-Air (OTA) firmware updates are enabled; data is only logged when new valid firmware was downloaded |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) internet  | (none yet)         | [-]   | %u   | 24:00:00           | Device clock is synchronized regularly via the internet over NTP (time skew will be recorded in a future version of the firmware) |

This software repository provides a shared libary for many of these common features. With this library, we also intend to make it easier to port software between NeedForHeat devices based on an ESP32 SoC. This facilitates development of firmware for NeedForHeat measurement devices.

## Deploying

Go to the [deploying section of the needforheat-generic-firmware library documentation](https://github.com/energiegedrag-nl/needforheat-generic-firmware/blob/main/docs/deploying/prerequisites.md) to learn you can deploy binary releases of the firmware, i.e. without changing the source code, without a development environment and without needing to compile the source code.

## Developing 
Go to the [developing section of the needforheat-generic-firmware library documentation](https://github.com/energiegedrag-nl/needforheat-generic-firmware/blob/main/docs/starting/prerequisites.md) to learn how you can change the source code using a development environment and compile the source code into a binary release of the firmware that can be deployed, either via the development environment, or via the method described in the section [Deploying](#deploying).

## Supported devices

Ths firmware currently only supports ESP32 devices. In particular, we tested on:

- [LilyGO TTGO T7 Mini32 V1.3 ESP32](https://github.com/LilyGO/ESP32-MINI-32-V1.3)
- [M5Stack CoreInk](https://github.com/m5stack/M5-CoreInk)`

## Features

The current line is v3.5 (branch `main`; latest release v3.4.0, v3.5.0 release candidates in test), used by the living room module and the P1 reader. Branch `release/v3` has been merged into `main`.

**Ready and field tested:**

* Unified Provisioning over Bluetooth Low Energy (BLE; ESP32 only) and SoftAP
* Provisioning QR code v2: `NFH:` + Base32 in alphanumeric mode (QR version 2), with CRC-8 and a 64-bit proof of possession
* Choice of test or production server during provisioning (endpoint `nfh-config`, only host names from the built-in list)
* Time synchronisation using NTP; implausible RTC or NTP times are not used
* Secure transport over TLS/SSL (ESP32 only), using the [ISRG Root X1 certificate](https://crt.sh/?id=9314791)
* Heartbeats: regular measurement and upload of timestamped measurement data with property `heartbeat`
* No reboot when Wi-Fi or the server is unreachable: measurements are kept and sent later; Wi-Fi is retried with a growing pause
* When activation keeps failing, the device forgets the Wi-Fi network and shows its provisioning QR code again
* Wi-Fi reset via long button press
* Example code
* Presence Detection (with deploy-time onboarding of static Bluetooth MAC addresses to be counted)
* And on [M5Stack CoreInk](https://github.com/m5stack/M5-CoreInk) only:
  * provisioning QR code and the provisioning steps on the e-ink screen ("Koppelen", the same four steps as the app);
  * after provisioning an overview of the latest measurements, Wi-Fi, battery and the last upload;
  * a menu on the dial: Status, Batterij, Nu meten, Scherm verversen, Info, Wifi opnieuw, Herstarten (and Smartphones with presence detection);
  * *Info*: an "Info? Scan!" QR code of the campaign's information page, from the server (for housemates and visitors);
  * measuring at once after the power button, a reset or flashing, instead of waiting for the next interval;
  * battery estimate with warnings before the battery runs out;
  * run-time onboarding of smartphones to be counted, using the menu.

**Ready but not field tested:**

* Persistent buffering of measurement data on flash (partition `nfhbuf`, about 3 days on the living room module), surviving power loss
* Over-the-Air (OTA) firmware updates

**To-Do:** see [TODO.md](TODO.md).

**Possible improvements, contributions welcome:** see [TODO.md § Ideas](TODO.md#ideas-contributions-welcome).

## Status
Project is: in-progress

## License
This software is available under the [Apache 2.0 license](./LICENSE.md), Copyright 2021 [Research group Energy Transition, Windesheim University of Applied Sciences](https://windesheim.nl/energietransitie) 

## Citation

If you use this repository in your research or work, please cite the following pre-print, which describes the overall NeedForHeat DataGear system of which this repository is a part:

> Ter Hofte, H., & van Ravenzwaaij, N. (2025). *NeedForHeat DataGear: An Open Monitoring System to Accelerate the Residential Heating Transition*. arXiv preprint arXiv:2509.06927. https://doi.org/10.48550/arXiv.2509.06927

**Note:** This is a pre-print submitted on 8 Sep 2025 and has not yet been peer-reviewed. For the full paper, see [https://arxiv.org/abs/2509.06927](https://arxiv.org/abs/2509.06927).

## Credits
Author:
* Henri ter Hofte · [@henriterhofte](https://github.com/henriterhofte)

This repository continues [energietransitie/needforheat-generic-firmware](https://github.com/energietransitie/needforheat-generic-firmware), made by the Research group Energy Transition at Windesheim University of Applied Sciences.
Thanks to the authors and contributors of the original:
* Nick van Ravenzwaaij ·  [@n-vr](https://github.com/n-vr)
* Joël van de Weg · [@JoelvdWeg](https://github.com/JoelvdWeg)
* Jorrin Kievit · [@JorrinKievit](https://github.com/JorrinKievit)
* Kevin Jansen ·  [@KevinJan18](https://github.com/KevinJan18)
* Sjors Smit ·  [@Shorts1999](https://github.com/Shorts1999)
* Stijn Wingens · [@stijnwingens](https://github.com/stijnwingens)
* Tiemen Molenaar · [@Tiemen-M](https://github.com/Tiemen-M)

We use and gratefully acknowlegde the efforts of the makers of the following source code and libraries:
* [ESP-IDF](https://github.com/espressif/esp-idf), by Espressif Systems, licensed under [Apache 2.0 license](https://github.com/espressif/esp-idf/blob/73db142403c6e5b763a0e1c07312200e9b622673/LICENSE)
* [bm8563](https://github.com/tuupola/bm8563), by [Mika Tuupola](https://github.com/tuupola), licensed under [MIT License](https://github.com/tuupola/bm8563/blob/master/LICENSE)
* [LovyanGFX](https://github.com/lovyan03/LovyanGFX), by [lovyan03](https://github.com/lovyan03), licensed under [FreeBSD](https://github.com/lovyan03/LovyanGFX/blob/master/license.txt)

### AI assistance

Since November 2026, parts of the maintenance of this repository have been done with [Claude Code](https://claude.com/claude-code) (Anthropic), under the author's direction and review. Commits made this way carry a `Co-Authored-By: Claude …` trailer. The author remains responsible for all content.
