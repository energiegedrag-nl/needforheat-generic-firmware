# Manuals

What participants read about a device, in the app and in the browser, lives in [needforheat-manuals](https://github.com/energiegedrag-nl/needforheat-manuals), not in the firmware repositories. Per device type (`devices/<type>/`) it holds:

* the installation manual the app shows after scanning the device's QR code;
* the FAQ, opened from the question mark next to the device in the app;
* `display_names.json` and `short_names.json`: the device's name in running text and as a short label. The short name must be the same as `GenericESP32Firmware::SetShortName()` in the firmware, which shows it on the provisioning screen.

The pages are served by [needforheat-manual-server](https://github.com/energiegedrag-nl/needforheat-manual-server); after a merge, *Handleidingen › Nu bijwerken* in the Cockpit makes them live. See the needforheat-manuals README for languages, templates and the brand.

When firmware changes what a participant sees or does (screen texts, the device menu, the dial, what happens on battery), update the manual and FAQ of the device type in the same round.
