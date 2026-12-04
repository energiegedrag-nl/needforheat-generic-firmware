# Testing

## Host tests

The logic that decides most of the device's behaviour is written without ESP-IDF, so it is tested on a PC in seconds, with g++ (C++17), from the repository root:

```shell
sh test/host/run.sh
```

| Test | Covers |
|---|---|
| `flash_log_test.cpp` | the persistent buffer on a simulated NOR flash, with random power cuts |
| `upload_policy_test.cpp` | upload moments, retry backoff, upload interval rules, thinning a filling buffer |
| `battery_monitor_test.cpp` | state of charge, hours left and warnings |
| `battery_base_test.cpp` | the BatteryBASE readings |
| `provisioning_code_test.cpp` | the provisioning QR code v2 |
| `text_parse_test.cpp` | version strings and other parsing |

Add a test there for any new rule that can be written without hardware; a test that needs extra sources is listed once in `run.sh`, which both the build and the release workflow use.

## Screens

`test/host-render/` draws every e-ink screen of the CoreInk with sample data, with the same drawing code as the device. CI runs it in the job `screen-renders` of the build workflow; download the artifact `eink-screens` to look at them. See its README to run it on Linux.

## Build check

The build workflow compiles the test project in `test/generic-test/` for both environments, runs the host tests and renders the screens, on every pull request.

## On a device

Before a release, test on hardware what the host tests cannot cover: provisioning with the app, a night on battery (one upload block per upload interval, `heartbeat` 1 in every round, no diagnostics), behaviour on USB, and the device menu. Tag a release candidate (`v3.5.0-rc.N`) on the feature branch, build the device firmware against it, flash it in the Cockpit's flash station and read back what the server received.
