# Without the Cockpit

Use the [Energiegedrag Cockpit](index.md) whenever you can. This page is for when it is not available yet: a new
server without a Cockpit, or a developer bench. It describes the same steps by hand, for firmware of the v3 line
(ESP-IDF 6, generic firmware v3).

## What you need

* Python 3 with esptool: `python -m pip install esptool`.
* A USB cable that carries data. On Windows the port shows up in Device Manager under *Ports (COM & LPT)*; add
  `--port COM?` to the commands below if esptool does not find it.

> esptool 5 writes commands with a hyphen (`erase-flash`, `write-flash`); older versions use an underscore
> (`erase_flash`, `write_flash`).

## 1. Erase

Erase the whole flash unless you are certain the device has never been given out. Erasing removes the Wi-Fi
credentials, the bearer token, the proof of possession, the server choice and the stored measurements:

```shell
python -m esptool --chip esp32 erase-flash
```

## 2. Flash

Download the release zip for your board from the device's GitHub releases (for example
`needforheat-living-room-module-firmware_M5STACK_COREINK_<tag>.zip`), unpack it and run in that folder:

```shell
python -m esptool --chip esp32 --baud 460800 write-flash 0x1000 bootloader.bin 0xF000 partitions.bin 0x3dc000 ota_data_initial.bin 0x10000 firmware.bin
```

These offsets belong to the ESP-IDF 6 layout (`CONFIG_PARTITION_TABLE_OFFSET=0xF000` in `sdkconfig.defaults`, the
rest in `partitions.csv`). They differ from older releases on ESP-IDF 4.2, which used `0x18000`, `0x1d000` and
`0x20000`: when in doubt, read them from the repository at the release tag. The one release that is not one build
for all servers is a firmware built with its own `CONFIG_NFH_SERVER_HOSTNAME`; see
[which server](../starting/existing-project.md).

A developer with the source can also flash with `pio run -e <ENV> -t upload` (add `-t erase` first to erase).

## 3. The QR code

There is no need to register the device on the server first: the app registers it when the participant scans the
QR code (`POST /device` with the name and the proof of possession).

* **M5Stack CoreInk**: the device shows its QR code on the screen after it starts.
* **Without a screen** (for example `ESP32DEV`): open a serial monitor at 115200 baud (`pio device monitor`) and
  look for `QR Code Payload:`. The line below it (`NFH:` followed by Base32, see
  [provisioning](../provisioning/overview.md)) is the content of the QR code. Make the QR code with an offline
  generator and print it as a label: the proof of possession is what links the device to a participant's account.

## Reusing a device

A device keeps its name after an erase (the name follows from its MAC address and device type), and the server
accepts a name only once. Before giving a device to another participant:

1. erase and flash it as above (it then makes a new proof of possession, so it needs a new label);
2. in the server's database, append something like `-OLD` to the `name` of the existing row in the `device` table,
   for example with [CloudBeaver](https://github.com/energiegedrag-nl/needforheat-server-configuration/tree/main/cloudbeaver);
   otherwise the app gets `duplicate` when the new participant scans the QR code.
