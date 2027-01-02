# Generic firmware for NeedForHeat measurement devices
This repository contains the generic firmware, with features common to various NeedForHeat measurement devices, based on an [ESP32](https://en.wikipedia.org/wiki/ESP32).

> **Own deployment.** This repository is maintained by [energiegedrag-nl](https://github.com/energiegedrag-nl) and deployed under `energiegedrag.nl`. To run your own instance, replace `energiegedrag-nl` by your GitHub organisation and `energiegedrag.nl` by your domain (hosts used: `api.<domain>`, `manuals.<domain>`), consistently in configuration and build settings.

Documentation for developers: **[energiegedrag-nl.github.io/needforheat-generic-firmware](https://energiegedrag-nl.github.io/needforheat-generic-firmware/)**. Flashing and handing out devices is done in the [Energiegedrag Cockpit](https://github.com/energiegedrag-nl/energiegedrag-cockpit).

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

NeedForHeat measurement devices have much in common: provisioning of the home Wi-Fi over Bluetooth Low Energy with the NeedForHeat app, activation on the server, a clock synchronised over NTP, buffering of measurements on flash, secure uploading, and power management on battery. This library provides those features, so a device firmware (such as the [living room module](https://github.com/energiegedrag-nl/needforheat-living-room-module-firmware) or the [P1 reader](https://github.com/energiegedrag-nl/needforheat-p1-reader-firmware)) only adds its sensors.

Besides the measurements of the device firmware, the library uploads:

| Property | Unit | Format | Interval | Description |
|---|---|---|---|---|
| `heartbeat` | | `%d` | 10 min | counter within one start of the ESP32; 1 in every round on a device that switches off between rounds |
| `battery_voltage__V` | V | `%.2f` | 10 min | CoreInk: battery voltage |
| `battery_voltage_boot__V` | V | `%.3f` | 10 min | CoreInk on battery, not while a BatteryBASE charges it: battery voltage at rest, read at boot before Wi-Fi |
| `battery_soc__0` | [-] | `%.2f` | 10 min | CoreInk: state of charge, 0–1, from the voltage |
| `battery_remaining__h` | h | `%.1f` | 10 min | CoreInk on battery: estimated hours left |
| `bbase_cells__V`, `bbase_charge__A`, `bbase_starts` | V, A, [-] | | 10 min | CoreInk with an M5Stack BatteryBASE: cell voltage, charge current, starts |
| `bbase_used__mAh`, `bbase_cells_type__cat`, `bbase_force_failed` | mAh, [-], [-] | | 10 min | CoreInk with a BatteryBASE: charge counted from the cells now in, kind of cells (`NiMH` or `alkaline`; until v5.0.0-rc.18 `bbase_cells_type`: 1 or 2), a charge start without current (only when it happens) |
| `bbase_charge_boot__A` | A | | 10 min | CoreInk with a BatteryBASE, only while it charges: the charge current read at boot, before sensors, screen and Wi-Fi (diagnostic: how much of `bbase_charge__A` is the CoreInk's own load) |
| `occupancy__p` | [-] | `%d` | 10 min | with presence detection: registered smartphones that answered |
| `onboarded__p` | [-] | `%d` | 10 min | with presence detection: registered smartphones |
| `clock_skew__s` | s | `%.3f` | | in the round after an NTP sync: how far it corrected the clock (positive: the clock was behind); a CoreInk on battery syncs at the first upload round after 23 hours, from its RTC with a resolution of 1 s |
| `booted_fw` | version | `%s` | | at the first start of a new firmware version (USB flash or OTA update) |
| `new_fw` | version | `%s` | | with OTA updates: a new version was downloaded |
| `measurement_interval__s`, `upload_interval__s`, `upload_offset__s` | s | `%d` | | at the first start and when they change (such as USB power that comes or goes): what to expect from this device |
| `prev_round_stage`, `prev_reset_reason`, `power_off_failures`, `rtc_status2`, `rtc_int`, `rtc_alarm_in__s` | | `%d` | | CoreInk, only when something went wrong: diagnostics of the previous round and the power-off |

Every measurement has its own timestamp (Unix time), normally the start of its round.

## Deploying

Released firmware is flashed, registered and labelled in the [Energiegedrag Cockpit](https://github.com/energiegedrag-nl/energiegedrag-cockpit) (flash station in Chrome or Edge, firmware mirror, inventory); see its [deployment guide](https://github.com/energiegedrag-nl/energiegedrag-cockpit/blob/main/docs/deploying-devices.md). No development environment is needed.

## Developing

See the [documentation](https://energiegedrag-nl.github.io/needforheat-generic-firmware/): prerequisites, using the library in a device firmware, measurement tasks, scheduling, uploading, testing and releasing. The current line is v3 on branch `main` (ESP-IDF 6 through PlatformIO `espressif32@9.0.0`; `release/v3` was merged into `main` on 6-12-2026).

## Supported devices

- [M5Stack CoreInk](https://docs.m5stack.com/en/core/coreink) (environment `M5STACK_COREINK`), optionally with an M5Stack BatteryBASE: all features, including screen, menu and power-off between rounds;
- other ESP32 boards, such as the [LilyGO TTGO T7 Mini32 V1.3](https://github.com/LilyGO/ESP32-MINI-32-V1.3) (environment `ESP32DEV`): without the CoreInk-specific features; they stay on between rounds.

## Features

**Ready and field tested:**

* provisioning over Bluetooth Low Energy with the NeedForHeat app; provisioning QR code v2 (`NFH:` + Base32, CRC-8, 64-bit proof of possession);
* choice of test or production server during provisioning (endpoint `nfh-config`, only host names from the built-in list), so one build serves both;
* NTP time synchronisation; implausible clock or NTP times are not used;
* uploads over TLS, checked against the common root certificates of the ESP-IDF certificate bundle;
* home networks with WPA2, WPA2/WPA3 or only WPA3, and phone hotspots;
* no restart when Wi-Fi or the server is unreachable: measurements are kept and sent later; Wi-Fi is retried with growing pauses; when activation keeps failing the device forgets the Wi-Fi network and shows its QR code again;
* presence detection by Bluetooth name requests to registered smartphones;
* on the M5Stack CoreInk:
  * the provisioning steps and QR code on the e-ink screen, then an overview of the latest measurements, Wi-Fi, battery, people present and the last upload;
  * a device menu on the dial: Status, Batterij, Batterijpiep, Nu meten, Scherm verversen, Info (QR code of the campaign's information page), Wifi opnieuw, Uitzetten, Herstarten, and Smartphones with presence detection;
  * power-off between rounds on battery (real-time clock alarm), where the power button switches the module on and opens the menu; deep sleep on USB, where turning the dial opens the menu; *Uitzetten* in the menu switches it off until the power button is pressed;
  * a short press on the power button switches the module on (in the bootloader, so a module with an older bootloader needs one USB flash);
  * battery estimate (state of charge and hours left, with a use per hour learned on battery) with warnings before the battery runs out and an optional beep (*Batterijpiep*); battery icon with bars, a USB bolt, or a plus while a BatteryBASE charges.
* built on ESP-IDF 6 (v3 line); settings kept in NVS namespace `nfh_storage` (copied once from the older `twomes_storage`, so a reflash keeps the pairing);
* at a new firmware version the device reports `booted_fw` and its intervals, so the server knows them per device;
* persistent buffering of measurements on flash (partition `nfhbuf`), surviving power loss;
* on battery, uploads at the clock times of an upload interval (default every 3 hours), with retries after 1, 2, 4, 8 … rounds after a failure and thinning of a filling buffer; the device reports its intervals;
* Over-the-Air (OTA) firmware updates: the device looks for a new release and installs it over Wi-Fi by itself; *Nu meten* in the menu also looks for one at once and shows the result;
* NeedForHeat BatteryBASE support: the firmware starts and stops the charge of the CoreInk's LiPo from the AAA cells, estimates what the cells have left (kind of cells from their resting voltage, charge counted from the measured current) and adds it to the hours left;
* several devices in one home: the room chosen in the app is on the screen, and the devices share their list of registered smartphones without sending it to the server.

**Ready, but not yet tested on a device:**

* going back by itself to the previous firmware version when a new one does not finish a round.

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
