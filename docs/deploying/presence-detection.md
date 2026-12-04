# Presence detection

With `CONFIG_TWOMES_PRESENCE_DETECTION`, a device counts how many registered smartphones are nearby, every 10 minutes:

| Property | Meaning |
|---|---|
| `occupancy__p` | number of registered smartphones that answered |
| `onboarded__p` | number of registered smartphones |

The device sends a Bluetooth *name request* to each registered smartphone; every phone with Bluetooth on answers, without pairing and without an app. Phones that are not registered (neighbours, visitors) are never addressed, and only the count leaves the device. See the [presence detection README](https://github.com/energiegedrag-nl/needforheat-generic-firmware/blob/main/src/presence_detection/README.md) for why this method was chosen.

## Registering smartphones (CoreInk)

Participants register their smartphones themselves in the device menu:

1. Press the dial, choose **Smartphones** and press again.
2. Choose **+ toevoegen**: the device becomes visible over Bluetooth as `NeedForHeat_OK`.
3. On the smartphone, open the Bluetooth settings and tap `NeedForHeat_OK`. A beep confirms it; the phone's name appears in the list.

A phone is removed by choosing its name in the same list. The participants' manual and FAQ in [needforheat-manuals](https://github.com/energiegedrag-nl/needforheat-manuals) describe this for participants.

## Registering smartphones before handing out a device

The list is stored in NVS, namespace `twomes_storage`: key `mac_addresses` holds the Bluetooth addresses separated by `;` (for example `AB:CD:EF:01:23:45;12:34:56:78:9A:BC`), key `bt_names` the names shown in the menu, in the same order. For a device without a screen, write it with an NVS partition image after flashing:

```shell
python $IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py generate nvs.csv nvs.bin 0xC000
esptool.py --chip esp32 write_flash 0x3D0000 nvs.bin
```

with `nvs.csv` as in the device repository and the offset and size of the `nvs` partition from its `partitions.csv` (`0x3D0000` and `0xC000` for the living room module). Writing this image replaces the whole NVS partition, including Wi-Fi credentials and tokens: do it right after flashing, before provisioning.

> Bluetooth addresses of real persons are personal data: never commit an `nvs.csv` with real addresses.
