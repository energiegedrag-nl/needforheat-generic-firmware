# Battery life and upload interval

How long an M5Stack CoreInk device runs on battery, and how much it gains when it uploads its buffered measurements
every few hours instead of after every measurement round. Worked out for the two battery devices: the **living room
module** (LRM: SCD41 CO₂ sensor and Bluetooth presence detection) and the **P1 reader** (CoreInk with a P1-BASE on a
DSMR 2/3 meter, whose P1 port gives no power), each on the CoreInk's own LiPo and with a BatteryBASE.

> Status: **calculation from measurements of 2022, with [measurements of December 2026](#measured-in-december-2026)** for
> the living room module. Uploading every 3 hours on battery is standard since firmware v5. The P1 reader and alkaline
> cells are still being tested ([TODO.md](https://github.com/energiegedrag-nl/needforheat-generic-firmware/blob/main/TODO.md#batch)).

## 1. Measured basis

Tiemen Molenaar measured the CoreInk with a Nordic Power Profiler Kit at the LiPo (3.7 V) for his graduation project
(Windesheim, research group Energy Transition, 2022). The boot and setup values are also the constants of the
scheduler (`src/scheduler/platform_m5stack_coreink.cpp`).

| Phase | Current | Duration | Charge |
|---|---:|---:|---:|
| Boot (power on to end of boot) | 45 mA | 1.52 s | 0.019 mAh |
| Setup (end of boot to end of setup, Wi-Fi included) | 60 mA | 4.44 s | 0.074 mAh |
| Active, Wi-Fi off | 33.7 mA | | |
| Active, Wi-Fi on | ≈ 117 mA | | |
| Upload over Wi-Fi (a few heartbeats) | 72–77 mA | ≈ 4.7 s | ≈ 0.10 mAh |
| SCD41 single shot | 140 mA | 5.07 s | 0.20 mAh |
| Light sleep | 3.1 mA | | |
| Deep sleep | 2.66 mA | | |
| Power off (RTC wakes it) | 0.6–1.0 µA | | |

A field test of the living room module (Brains4Buildings, 29 August to 3 September 2022: SCD41, Bluetooth name
requests, upload and screen update every 10 minutes) ran 128 hours from full to empty: 34 J/h, 0.42 mAh per round
(`include/util/battery_monitor.hpp`). The model below reproduces that number.

## 2. Model

Charge drawn from the LiPo per 10-minute round:

| Part | LRM | P1 reader | Note |
|---|---:|---:|---|
| Wake-up: boot + setup without Wi-Fi | 0.038 mAh | 0.038 mAh | setup without Wi-Fi assumed ≈ 2 s at 34 mA (not measured) |
| Measurement task | 0.23 mAh | 0.09 mAh | LRM: SCD41 0.20 + Bluetooth ≈ 0.03; P1: waiting for a DSMR 2/3 telegram (every 10 s) ≈ 7.5 s at 34 mA, plus the P1-BASE's own load ≈ 0.02 (needforheat-p1-base-hardware, simulation § 7) |
| Upload in this round | 0.155 mAh | 0.155 mAh | Wi-Fi start and connect ≈ 0.055 plus sending ≈ 0.10 |
| Upload of a batch (every *n* rounds) | 0.205 mAh | 0.205 mAh | sending a larger batch ≈ 0.15 (an ESP32 board sent 380 heartbeats in 10 s at 52 mA, one in 4.6 s at 67 mA) |
| Switched off between rounds | 0.024 mAh/day | 0.072 mAh/day | 1 µA; the P1-BASE adds the TP4056's reverse current (≤ 2 µA) |

Every round: LRM 0.038 + 0.23 + 0.155 = 0.42 mAh, as in the field test.

Energy available, as charge into the LiPo:

| Source | Usable | Note |
|---|---:|---|
| CoreInk LiPo, 390 mAh | 331 mAh | 85 % usable, as in the battery monitor |
| BatteryBASE with 3 × NiMH AAA 700 mAh (IKEA LADDA) | + 472 mAh | 3.6 V × 0.7 Ah × 90 % to 1.0 V per cell, × 77 % charge efficiency (boost 90 % × TP4056 85 %) |
| BatteryBASE with 3 × alkaline AAA 1.5 V | + 749 mAh | ≈ 1000 mAh per cell at the ≈ 70 mA charge current, 1.2 V average, to 0.93 V per cell (BatteryBASE stops at 2.8 V), × 77 % |

## 3. Results

Days on one charge (one set of cells), measuring every 10 minutes, **optimistic** (setup without Wi-Fi costs 0.019 mAh,
as assumed above) / *conservative* (setup costs the full 0.074 mAh in every round, Wi-Fi or not):

**Living room module**

| Upload | Use per day | LiPo only | + 3 × LADDA 700 mAh | + 3 × alkaline AAA |
|---|---:|---:|---:|---:|
| every round (now) | 61 mAh | 5.4 | 13.2 | 17.7 |
| every 3 hours | 40 / *48* mAh | 8.2 / *6.9* | 20.0 / *16.8* | 26.8 / *22.6* |
| every 6 hours | 39 / *47* mAh | 8.4 / *7.0* | 20.4 / *17.0* | 27.4 / *22.9* |
| every 12 hours | 39 / *47* mAh | 8.5 / *7.1* | 20.6 / *17.2* | 27.7 / *23.1* |

**P1 reader (P1-BASE, DSMR 2/3 meter without P1 power)**

| Upload | Use per day | LiPo only | + 3 × LADDA 700 mAh | + 3 × alkaline AAA |
|---|---:|---:|---:|---:|
| every round (now) | 41 mAh | 8.1 | 19.7 | 26.5 |
| every 3 hours | 20 / *28* mAh | 16.5 / *12.0* | 39.9 / *29.1* | 53.6 / *39.1* |
| every 6 hours | 19 / *27* mAh | 17.2 / *12.3* | 41.6 / *29.7* | 55.9 / *40.0* |
| every 12 hours | 19 / *27* mAh | 17.5 / *12.4* | 42.5 / *30.1* | 57.1 / *40.4* |

On a DSMR 4/5 meter the P1-BASE charges the LiPo from the meter, so the battery does not limit the P1 reader there.

What this shows:

* **Uploading every 3 hours takes almost all of the gain**: the LRM lives about 1.5 times as long, the P1 reader
  about twice as long. Going from 3 to 12 hours adds only 2–6 %, but doubles the data at risk and the delay.
* After that, the round itself dominates: the wake-up and, for the LRM, the SCD41 (0.20 mAh, half of a round). Further
  gains come from measuring less often, a shorter SCD41 sequence, a shorter wait for the P1 telegram, or a cheaper
  wake-up (setup without Wi-Fi: the difference between the optimistic and the conservative columns).
* The largest uncertainty is the cost of a wake-up without Wi-Fi with the current firmware; measure it first.

### Measured in December 2026

One living room module (LRM v2.0.0-rc.21 to rc.30, measuring every 10 minutes, uploads every 3 hours, indoors) with one
set of 3 × IKEA LADDA, from 4 to 22 December 2026. Times on USB are left out; the end is the resting voltage of 3.60 V at
which the module switches itself off since rc.33.

| | Hours | Days |
|---|---:|---:|
| LiPo alone, from the end of a BatteryBASE charge (one run) | 163 | 6.8 |
| One set of LADDA: 7 full charges, 32.9 h apart (31.7 to 34.0 h) | 230 | 9.6 |
| LiPo left when the set is found empty | 131 | 5.5 |
| Full LiPo and a full set (31 + 230 + 131 h, added up) | 392 | 16.3 |

From rc.34 a module with cells in its BatteryBASE switches off at 3.65 V instead of 3.60 V. That takes about 15 h off the
last two rows: 116 h (4.8 days) after the set is found empty, 377 h (15.7 days) in all. Reason: at 3.61 V the BatteryBASE
hardware started a charge from the empty set by itself.

So the LRM uses more than the optimistic column above; the conservative one (6.9 and 16.8 days) is close. The battery
monitor uses this discharge since December 2026. Alkaline cells are not measured yet.

## 4. Deliberate buffering

The firmware already keeps measurements that are not uploaded yet in a power-loss-safe ring log on flash (`FlashLog`
on the data partition `nfhbuf`; the living room module has 128 KiB, about 3 days; without the partition it buffers in
RAM). Uploading on purpose only every few hours builds on that:

* **Interval rule and configuration**: upload interval = *n* × measurement interval, chosen per data source on the
  server; designed in [needforheat-server-api TODO #interval](https://github.com/energiegedrag-nl/needforheat-server-api/blob/main/TODO.md#interval).
  Until the server sends it, a build flag per device type is enough for a field test.
* **Buffer size**: at least two upload intervals (a missed upload must not lose data): 24 hours for a 12-hour upload
  interval, which the LRM's 128 KiB holds. The P1 reader has the same partition.
* **Flash wear (load levelling)**:
  * *Measurement log.* `FlashLog` is a ring of sectors, so its wear is levelled by design: each measurement is written
    once and later marked consumed by clearing one bit, without an erase; a sector is erased only when the ring comes
    round to it again. At ≈ 40 KiB a day in 128 KiB every sector is erased about once every 3 days, ≈ 120 times a year,
    against ≥ 100 000 erase cycles of the flash. Buffering on purpose does not add writes: the same measurements are
    written once either way.
  * *NVS.* What is written to NVS in **every round** (battery monitor state, scheduler and status values, upload
    counters) is the part to watch: NVS levels wear over its pages, but every changed value is a new entry, and its
    partition is small. Count the NVS writes per round, write only values that changed, and keep any new per-round
    bookkeeping for batching (time of the last upload, pending count) in RAM or in the ring log, not in NVS. Estimate
    the erase cycles per year of the NVS partition from that count.
* **Data at risk and timeliness**: measurements reach the server up to one upload interval late. The *late* warning in
  the Cockpit and the app must follow the upload interval (server-api #interval); the e-ink screen already shows the
  number of pending measurements and the last upload.
* **Battery monitor**: the hours-left estimate uses an energy model per device type (`SetBatteryUsePerHour`); set it
  from this page for each device type and upload interval, and let the learned factor correct it.
* **Spread uploads**: with batches, avoid that all devices upload at the same moment (TODO #upload).
