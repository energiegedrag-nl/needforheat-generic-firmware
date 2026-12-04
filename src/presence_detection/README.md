# NeedForHeat presence detection
Presence detection counts the occupants of a home by checking, over Bluetooth, which registered smartphones are nearby. It is part of the [NeedForHeat generic firmware](https://github.com/energiegedrag-nl/needforheat-generic-firmware) and is enabled at build time with `CONFIG_TWOMES_PRESENCE_DETECTION`.

How to use it (build flag, properties, registering smartphones in the device menu or in NVS): see [Presence detection](https://energiegedrag-nl.github.io/needforheat-generic-firmware/deploying/presence-detection/) in the documentation.

## General info
Presence detection of home occupants helps the NeedForHeat research project in three ways:
1. Humans exhale CO₂ and are one of the primary sources of CO₂ in a room or house. Presence detection data provides additional insights in the variations that cause the CO₂-concentration in a room or house to rise. This additional data is expected to increase the precision of algorithms that aim to establish the contribution of voluntary ventilation to heat losses, based on CO₂-concentrations measured with the [NeedForHeat Living Room Module](https://github.com/energiegedrag-nl/needforheat-living-room-module-firmware).
2. Detecting presence in combination with thermostat programs, setpoints or indoor temperatures allow for the detection of inefficient heating behaviour and/or settings, such as heating a home when no one is present (soon).
3. Humans produce (a little) heat: the average Dutch citizen produces about 80 W when sleeping and about 100 W when awake. When present in the home, this heat contributes (a little) to the heating balance of the home. Data about the presence of absence of occupants helps to improve the heating balance (a little), compared to just taking the average sleeping, presence, and absence patterns of Dutch citizens.

Presence detection is performed via Bluetooth by one or more NeedForHeat measurement devices. Since ESP8266 SoCs do not support Bluetooth, only newer ESP devices, such as the ESP32 can be used as a presence detection device. Whether a NeedForHeat measurement device is enabled for presence detection is determined at compile time. If enabled for presence detection, NeedForHeat measurement devices scan the presence of well-known smartphones of home occupants at regular intervals (e.g., every 10 minutes). 

The mechanism used, a Bluetooth [name request](https://www.amd.e-technik.uni-rostock.de/ma/gol/lectures/wirlec/bluetooth_info/lmp.html#Name%20Request), requires knowledge at the NeedForHeat measurement device of the static Bluetooth MAC address of home occupants. The name request is a primitive of the Bluetooth GAP LWP-layer that all smartphones respond to. A more common use of this primitive is after initiation of device discovery by a device, which is responded to only by devices in discoverable mode, with their static Bluetooth address. Subsequently, the initiator issues the name request. We only issue the name request to well-known smartphones whose owners have opted in to their presence being tracked and who have given us their static Bluetooth address as part of this procedure.

We also considered using another approach, just listening for Bluetooth advertisements and counting the number of unique Bluetooth MAC-addresses at any given moment, but decided against this apprach for the following reasons:
* many contemporary smartphones employ MAC address randomization;
* this may cause tracking of the MAC address of people who did not give informed consent;
* the [Dutch Autoriteit Persoonsgegevens considers MAC-addresses to be personal data](https://autoriteitpersoonsgegevens.nl/nl/onderwerpen/internet-telefoon-tv-en-post/internet-en-telecom#verwerk-ik-als-organisatie-persoonsgegevens-met-wifitracking-en-bluetoothtracking-6963) and did not specify an exemption for randomized MAC addresses;
* not just smartphones have a (random) Bluetooth MAC address that is advertised: also smart watches, fitness trackers, laptops, digital photo frames; this may cause a large and unknown overestimation of the number of persons present in the home.

So, ultimately, we chose the approach using targeted Bluetooth name requests to well-known smartphones of persons that gave consent for their presence to be tracked via their smartphone.

## Status
Ready and field tested on the M5Stack CoreInk. Open work: see [TODO.md](https://github.com/energiegedrag-nl/needforheat-generic-firmware/blob/main/TODO.md#presence-other).

## Credits
See the [README](https://github.com/energiegedrag-nl/needforheat-generic-firmware#credits) of the generic firmware.

This work was inspired by the [monitor](https://github.com/andrewjfreyer/monitor) program for Raspberry Pi, by Andrew J Freyer.
