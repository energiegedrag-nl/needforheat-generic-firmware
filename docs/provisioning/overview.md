# Provisioning

Provisioning connects a measurement device to the participant's home Wi-Fi and to their account on the server. In a campaign it goes like this:

1. **Preparation** (by the campaign team): the device is flashed and registered in the [Energiegedrag Cockpit](https://github.com/energiegedrag-nl/energiegedrag-cockpit), which reads the device's provisioning QR code and prints it on a label. On the CoreInk the QR code is also on the screen until the device is provisioned.
2. **Activation of the app** with the participant's personal invitation link.
3. **Scanning** the device's QR code in the [NeedForHeat app](https://github.com/energiegedrag-nl/needforheat-gearup-app). The app shows the installation manual of the device type, then connects to the device over Bluetooth Low Energy.
4. **Wi-Fi provisioning**: the device scans for networks, the participant chooses one and enters its password. Before that, the app may tell the device which server to use (see [Server choice](#server-choice)).
5. **Activation**: the device connects, registers itself on the server with its proof of possession and receives a bearer token for its uploads. The app shows the first measurement as soon as it arrives.

The Bluetooth session uses [ESP-IDF unified provisioning](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/provisioning/wifi_provisioning.html) with security 1: the proof of possession from the QR code protects it.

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

While a CoreInk that is not paired is switched off, its screen does not show this code but a link: `HTTPS://ENERGIEGEDRAG.NL/NFH/` followed by the four hexadecimal digits of bytes 1–2 (`4F45` for the smart meter module). That page leads to the app and the manual of the device. The pairing code appears when the device is switched on, so it cannot be read or photographed while the device is in the post. The link is in capitals because the QR code then stays as small as the pairing code; another deployment sets its own with `CONFIG_NFH_DEVICE_INFO_URL` (at most 43 characters, capitals, no lower case).

## Server choice

A device has a built-in server and, with `CONFIG_NFH_ALT_SERVER_HOSTNAMES`, a list of other servers the app may choose. During provisioning the app sends `{"server":"<host>"}` to the custom endpoint `nfh-config`; the device only accepts host names compiled into its firmware, so it cannot be pointed anywhere else. One release can thus serve both the test and the production server.

## After provisioning

When activation keeps failing (the server refuses the device three times), the device forgets the Wi-Fi network and shows its QR code again. *Wifi opnieuw* in the CoreInk's menu, or a long press on the button of other boards, does the same on purpose. To give a device to another participant, erase and flash it again in the Cockpit's flash station: that also gives it a new proof of possession.
