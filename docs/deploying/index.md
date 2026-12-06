# Deploying devices

Deploying, i.e. getting released firmware onto devices and the devices to participants, is done in the [Energiegedrag Cockpit](https://github.com/energiegedrag-nl/energiegedrag-cockpit), not with command-line tools. Its [deployment guide](https://github.com/energiegedrag-nl/energiegedrag-cockpit/blob/main/docs/deploying-devices.md) covers:

* the **flash station**: flash a mirrored release over USB from Chrome or Edge, with or without erasing the device first;
* reading the device's provisioning QR code and printing a **label**;
* the **inventory**: every device by MAC address, from flashed to assigned, shipped, returned and erased;
* **monitoring** whether each participant's devices keep uploading.

You need no development environment, no esptool and no flash offsets for that: the Cockpit's firmware mirror takes the release zips from GitHub, checks them and derives the offsets.

No Cockpit available yet (a new server, a developer bench)? The same steps work by hand with esptool: see [without the Cockpit](without-cockpit.md).

What remains for firmware developers:

* [Releasing](../releasing/releasing.md) a firmware version, so the mirror can pick it up;
* registering a new device type on the server and adding its repository to the mirror (`FIRMWARE_REPOS`);
* [Presence detection](presence-detection.md): which smartphones a device counts.

## Reusing a device

To give a device to another participant, erase and flash it again in the flash station. Erasing removes the Wi-Fi credentials, the bearer token and the proof of possession; the device then makes a new proof of possession, so it gets a new QR code and label. The inventory keeps its history.
