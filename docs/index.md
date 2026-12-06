# Introduction

The [needforheat-generic-firmware](https://github.com/energiegedrag-nl/needforheat-generic-firmware) library turns an [ESP32](https://en.wikipedia.org/wiki/ESP32) into a NeedForHeat measurement device: it handles provisioning over Bluetooth, activation on the server, the clock, buffering and uploading of measurements, power management and (on the [M5Stack CoreInk](https://docs.m5stack.com/en/core/coreink)) the e-ink screen and the device menu. A device firmware, such as the [living room module](https://github.com/energiegedrag-nl/needforheat-living-room-module-firmware) or the [P1 reader](https://github.com/energiegedrag-nl/needforheat-p1-reader-firmware), adds its own sensor tasks on top.

![NeedForHeat generic firmware functions overview](./needforheat-generic-firmware-functions.png)

## Who reads what

| You want to … | Read |
|---|---|
| write or change firmware for a measurement device | this site: [Starting](starting/prerequisites.md), [Measuring](measuring/measuring.md), [Testing](testing.md), [Releasing](releasing/releasing.md) |
| flash, register, label and hand out devices for a campaign | the [Energiegedrag Cockpit](https://github.com/energiegedrag-nl/energiegedrag-cockpit) and its [deployment guide](https://github.com/energiegedrag-nl/energiegedrag-cockpit/blob/main/docs/deploying-devices.md); see also [Deploying](deploying/index.md) |
| write the manual, FAQ or info page that participants see | [needforheat-manuals](https://github.com/energiegedrag-nl/needforheat-manuals); see [Manuals](documenting/manuals.md) |
| run a server, or change what it accepts | [needforheat-server-api](https://github.com/energiegedrag-nl/needforheat-server-api) and [needforheat-server-configuration](https://github.com/energiegedrag-nl/needforheat-server-configuration) |
| know what is still open | [TODO.md](https://github.com/energiegedrag-nl/needforheat-generic-firmware/blob/main/TODO.md) |

## Versions and branches

The current line is **v3** (branch `main`; `release/v3` was merged into it on 6-12-2026), built with ESP-IDF 6 through PlatformIO (`platform = espressif32@9.0.0`). Device repositories pin a tag of this library in `lib_deps`. The branch `main` holds the documentation, README and TODO; code changes for the v3 line go to `release/v3` through pull requests. Release candidates (`v3.5.0-rc.N`) are tagged on feature branches while a change is being tested on devices.
