# Provisioning

Provisioning connects a measurement device to the participant's home Wi-Fi and to their account on the server. In a campaign it goes like this:

1. **Preparation** (by the campaign team): the device is flashed and registered in the [Energiegedrag Cockpit](https://github.com/energiegedrag-nl/energiegedrag-cockpit), which reads the device's provisioning QR code and can print it on a label. The CoreInk shows its QR code on the screen until the device is provisioned; scan that one, because a label has an older [pairing code](#pairing-code).
2. **Activation of the app** with the participant's personal invitation link.
3. **Scanning** the device's QR code in the [NeedForHeat app](https://github.com/energiegedrag-nl/needforheat-gearup-app). The app shows the installation manual of the device type, then connects to the device over Bluetooth Low Energy.
4. **Wi-Fi provisioning**: the device scans for networks, the participant chooses one and enters its password. Before that, the app may tell the device which server to use (see [Server choice](#server-choice)).
5. **Activation**: the device connects, registers itself on the server with its proof of possession and receives a bearer token for its uploads. The app shows the first measurement as soon as it arrives.

The Bluetooth session uses [ESP-IDF unified provisioning](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/wifi_provisioning.html) with security 2 (SRP6a and AES-GCM): the proof of possession from the QR code protects it. The user name is always `nfh`. The app asks the device for its security version, so it also works with older firmware (security 1).

## Pairing code

The proof of possession in the QR code is also the secret with which the device activates on the server. A device with a screen makes a new one each time it starts without a Wi-Fi network, so also after *Wifi opnieuw*. A photo of an earlier QR code, or of a label, is then worthless; a label only tells which device it is. There is one exception: after a wrong Wi-Fi password the device keeps its code for one restart, because the app then tries again with the code it has already scanned.

This needs an app that renews the secret on the server when it pairs a device again (needforheat-gearup-app#99, needforheat-server-api#53).

Boards without a screen have their QR code on a label. Build their firmware with `CONFIG_NFH_PRINTED_QR_CODE`: the code then stays the same until the NVS partition is erased. A full erase gives a new code, so print a new label after it. On these devices anyone with a photo of the label can pair while the device waits for a Wi-Fi network.

## Provisioning QR code (v2)

The QR code holds `NFH:` followed by 24 Base32 characters, which fits in a small alphanumeric QR code (version 2) that the e-ink screen shows sharply. The 15 bytes it encodes are:

| Bytes | Content |
|---|---|
| 0 | format version 2 and flags (`0x21`: Bluetooth transport) |
| 1–2 | CRC-16 of the device type name |
| 3–5 | last three bytes of the station MAC address |
| 6–13 | proof of possession (64 bits), shown as a decimal number |
| 14 | CRC-8 of bytes 0–13, so a code typed in by hand is checked |

The device's Bluetooth name follows from bytes 1–5 (`%04X-%02X%02X%02X`, for example `FE2E-979798`), and that is also the device name on the server. The device logs the payload on its serial console after boot (`QR Code Payload: …`); that is where the Cockpit's flash station reads it. The format is defined in `include/util/provisioning_code.hpp`; builds with `CONFIG_NFH_QR_V1_JSON` still show the old JSON code for old apps.

## Server choice

A device has a built-in server and, with `CONFIG_NFH_ALT_SERVER_HOSTNAMES`, a list of other servers the app may choose. During provisioning the app sends `{"server":"<host>"}` to the custom endpoint `nfh-config`; the device only accepts host names compiled into its firmware, so it cannot be pointed anywhere else. One release can thus serve both the test and the production server.

## After provisioning

When activation keeps failing (the server refuses the device three times), the device forgets the Wi-Fi network and shows its QR code again. *Wifi opnieuw* in the CoreInk's menu, or a long press on the button of other boards, does the same on purpose. To give a device to another participant, erase and flash it again in the Cockpit's flash station: that also gives it a new proof of possession.
