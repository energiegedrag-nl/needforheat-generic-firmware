# Use the library in a new project

The easiest start for the firmware of a new measurement device is a copy of an existing device firmware repository, for example the [living room module](https://github.com/energiegedrag-nl/needforheat-living-room-module-firmware). It has everything a device needs besides its sensor code:

* `platformio.ini` with the two environments, the library in `lib_deps` and the build flags (see [Integrate with an existing project](existing-project.md));
* `partitions.csv` with two app slots for over-the-air updates and the `nfhbuf` partition for the persistent measurement buffer;
* `sdkconfig.defaults`, the certificates in `src/certs/` and the release workflow in `.github/workflows/`;
* `src/main.cpp` that adds its sensor task and the generic tasks to the scheduler, calls `GenericESP32Firmware::Initialize()` and starts the scheduler.

Then:

1. Choose a device type name (`DEVICE_TYPE_NAME` in `main.cpp`), by convention `nfh-<what-it-is>-firmware`, for example `nfh-p1-reader-firmware`. The server must know it as a device type; it also determines the first part of the device's Bluetooth name and the provisioning QR code, so renaming a type renames every device of that type.
2. Write a task per sensor (see [Measurement tasks](../measuring/running-tasks.md)) and choose property names in the form `name__unit` (see [Measuring](../measuring/measuring.md)).
3. Set the short name for the screen with `GenericESP32Firmware::SetShortName()`, the same as in `devices/<type>/short_names.json` of [needforheat-manuals](https://github.com/energiegedrag-nl/needforheat-manuals).
4. Add the manual, FAQ and names of the device type to needforheat-manuals (see [Manuals](../documenting/manuals.md)).
5. Add the firmware repository to `FIRMWARE_REPOS` of the Cockpit's firmware mirror, so that its releases can be flashed in the Cockpit.
