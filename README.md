# Generic firmware for Twomes measurement devices
This repository contains the generic firmware, with features common to various Twomes measurement devices, based on an [ESP32](https://en.wikipedia.org/wiki/ESP32).

See [Twomes presence detection documentation](https://www.energietransitiewindesheim.nl/twomes-generic-esp-firmware/deploying/configuring-presence-detection) for more specific information about the optional presence detection capabilities of this Twomes generic firmware.

## Table of contents
* [General info](#general-info)
* [Deploying](#deploying)
* [Developing](#developing) 
* [Supported devices](#supported-devices)
* [Features](#features)
* [Status](#status)
* [License](#license)
* [Credits](#credits)

## General info

![Twomes generic firmware functions overview](./docs/twomes-generic-firmware-functions.png)

Different Twomes measurement devices may have various features in common, including device preperation, provisioning of home Wi-Fi network credentials via Bluetooth Low Energy (BLE) or via a temporary software access point (SoftAP), device-backend activation, network time synchronisation, persistent buffering and secure uploading of measurement data. The generic firmware currently uploads the following data: 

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
| [ESP32](https://en.wikipedia.org/wiki/ESP32) device clock  | *`upload_time`* | [Unix time](https://en.wikipedia.org/wiki/Unix_time)   | %d   | 0:10:00           | Uploads of the contents of the secure upload queue to a [Twomes server](https://github.com/energietransitie/twomes-backoffice-configuration) are timestamped |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) internet | `booted_fw`         | version   | %s   | 48:00:00           | Version string of firmware on first boot after provisioning or OTA update                        |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) internet | `new_fw`         | version   | %s   | 48:00:00  | If Over-The-Air (OTA) firmware updates are enabled; data is only logged when new valid firmware was downloaded |
| [ESP32](https://en.wikipedia.org/wiki/ESP32) internet  | (none yet)         | [-]   | %u   | 24:00:00           | Device clock is synchronized regularly via the internet over NTP (time skew will be recorded in a future version of the firmware) |

This software repository provides a shared libary for many of these common features. With this library, we also intend to make it easier to port software between Twomes devices based on an ESP32 SoC. This facilitates development of firmware for Twomes measurement devices.

## Deploying

Go to the [deploying section of the twomes-generic-esp-firmware library documentation](https://www.energietransitiewindesheim.nl/twomes-generic-esp-firmware/deploying/prerequisites/) to learn you can deploy binary releases of the firmware, i.e. without changing the source code, without a development environment and without needing to compile the source code.

## Developing 
Go to the [developing section of the twomes-generic-esp-firmware library documentation](https://www.energietransitiewindesheim.nl/twomes-generic-esp-firmware/starting/prerequisites/) to learn how you can change the source code using a development environment and compile the source code into a binary release of the firmware that can be deployed, either via the development environment, or via the method described in the section [Deploying](#deploying).

## Supported devices

Ths firmware currently only supports ESP32 devices. In particular, we tested on:

- [LilyGO TTGO T7 Mini32 V1.3 ESP32](https://github.com/LilyGO/ESP32-MINI-32-V1.3)
- [M5Stack CoreInk](https://github.com/m5stack/M5-CoreInk)`

In future releases support could be added for devices based on an ESP8266 SoC, such as the [Wemos LOLIN D1 mini](https://www.wemos.cc/en/latest/d1/d1_mini.html).
## Features
Currently ready:

* Unified Provisioning over Bluetooth Low Energy (BLE; ESP32 only) and SoftAP
* Time synchronisation using NTP
* Secure transport over TLS/SSL (ESP32 only), using the [ISRG Root X1 certificate](https://crt.sh/?id=9314791)
* Heartbeats: regular measurement and upload of timestamped measurment data with property `heartbeat`
* Wi-Fi reset via long button press
* Example code
* Over-the-Air (OTA) firmware updates
* Presence Detection (with deploy-time onboarding of static Bluetooth MAC addresses to be counted)
* And on [M5Stack CoreInk](https://github.com/m5stack/M5-CoreInk) only
  * Display QR-code on e-ink screen, for provisioning
  * "Info" in the device menu shows an "Info? Scan!" QR code of the campaign's information page (from the server: the campaign's info_url + `/info/`, fetched at activation and at every start-up), for housemates and visitors; without a page the screen says so
  * Run-time onboarding of smartphones to be counted, using menu on e-ink screen

To-do:

* Persistent buffering of measurement data
* Log time skew after NTP sync
* Visual indication via the LEDs, buzzer and/or the e-ink screen that allows the end user to recognize various device states
 	* ready for device activation
 	* device activation
 	* (last time) a heartbeat was sent
* Support for ESP8266

## Status
Project is: in-progress

## License
This software is available under the [Apache 2.0 license](./LICENSE.md), Copyright 2021 [Research group Energy Transition, Windesheim University of Applied Sciences](https://windesheim.nl/energietransitie) 

## Credits
This software is made by:
* Nick van Ravenzwaaij ·  [@n-vr](https://github.com/n-vr)

Run-time onboarding for presence detection using the e-ink screen was recently added by: 
* Joël van de Weg · [@JoelvdWeg](https://github.com/JoelvdWeg)

Thanks also go to:
* Jorrin Kievit · [@JorrinKievit](https://github.com/JorrinKievit)
* Kevin Jansen ·  [@KevinJan18](https://github.com/KevinJan18)
* Sjors Smit ·  [@Shorts1999](https://github.com/Shorts1999)
* Stijn Wingens · [@stijnwingens](https://github.com/stijnwingens)
* Tiemen Molenaar · [@Tiemen-M](https://github.com/Tiemen-M)

Product owner:
* Henri ter Hofte · [@henriterhofte](https://github.com/henriterhofte) · Twitter [@HeNRGi](https://twitter.com/HeNRGi)

We use and gratefully acknowlegde the efforts of the makers of the following source code and libraries:
* [ESP-IDF](https://github.com/espressif/esp-idf), by Espressif Systems, licensed under [Apache 2.0 license](https://github.com/espressif/esp-idf/blob/73db142403c6e5b763a0e1c07312200e9b622673/LICENSE)
* [bm8563](https://github.com/tuupola/bm8563), by [Mika Tuupola](https://github.com/tuupola), licensed under [MIT License](https://github.com/tuupola/bm8563/blob/master/LICENSE)
* [LovyanGFX](https://github.com/lovyan03/LovyanGFX), by [lovyan03](https://github.com/lovyan03), licensed under [FreeBSD](https://github.com/lovyan03/LovyanGFX/blob/master/license.txt)
