# Building firmware

Device firmware is built with PlatformIO, per environment:

| Environment | Board |
|---|---|
| `M5STACK_COREINK` | M5Stack CoreInk: screen, dial, real-time clock, power switch, battery monitor, BatteryBASE |
| `ESP32DEV` | other ESP32 boards; buttons and LED configured by the firmware (`CONFIG_TWOMES_CUSTOM_GPIO`) |

In Visual Studio Code: the PlatformIO icon, the environment, then *Build* or *Upload and Monitor*. On the command line:

```shell
pio run -e M5STACK_COREINK                    # build
pio run -e M5STACK_COREINK -t upload          # build and flash over USB
pio device monitor                            # serial monitor, 115200 baud
```

The first build of an environment downloads the toolchain and ESP-IDF and takes several minutes. The build output is in `.pio/build/<environment>/`: `bootloader.bin`, `partitions.bin`, `ota_data_initial.bin` and `firmware.bin`. Their flash offsets follow from `sdkconfig.defaults` (partition table at `0xF000`) and `partitions.csv` (first app at `0x10000`); the Cockpit's firmware mirror derives them from a release in the same way, so you never have to type them.

Build options are described in [Integrate with an existing project](../starting/existing-project.md#build-flags).

## Secure boot and flash encryption

Not in use. The partition table leaves room for a Secure Boot v2 bootloader and reserves `nvs_keys` for NVS encryption, so they can be turned on later without a new layout, but no released firmware uses them, and the Cockpit's flash station refuses builds that do. Burning eFuses cannot be undone: do not experiment with it on devices meant for participants. The device repositories contain `sdkconfig.secure.example` as a starting point; see [TODO #security](https://github.com/energiegedrag-nl/needforheat-generic-firmware/blob/main/TODO.md#security).
