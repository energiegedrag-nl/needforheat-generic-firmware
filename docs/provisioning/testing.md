# Testing provisioning

Test provisioning end to end with:

* a test server (`api.tst.energiegedrag.nl`, or your own), with the device type of your firmware and a campaign whose data source list contains it;
* a firmware build that lists the test server in `CONFIG_TWOMES_ALT_SERVER_HOSTNAMES` (or has it built in);
* a test build of the [NeedForHeat app](https://github.com/energiegedrag-nl/needforheat-gearup-app) (its *Android APK* workflow builds an installable APK) and a test invitation from the Cockpit;
* a freshly flashed device: flash with *erase* in the Cockpit's flash station, so that no old Wi-Fi credentials or tokens are left.

Watch the serial monitor while you provision: the device logs each step (Bluetooth session, `nfh-config`, Wi-Fi, activation, first upload).

To test only the Wi-Fi part, Espressif's provisioning apps work too ([Android](https://play.google.com/store/apps/details?id=com.espressif.provble), [iOS](https://apps.apple.com/app/esp-ble-provisioning/id1473590141)): enter the proof of possession as a decimal number. They cannot choose a server or activate the device on the server.
