# SynapSense

SynapSense is a watch that detects tonic–clonic seizures and alerts a phone. We built it on the Seeed XIAO
nRF52840 Sense for the Embedded Challenge, Fall 2026. Team: Enes Sissenbi, Ivan Ni, Danish Puri.
**Educational prototype, not a medical device.**

## What it does

The watch reads wrist motion from the accelerometer and gyroscope. It looks for strong, regular 2–8 Hz
shaking with wrist rotation that lasts about 8–10 s. When it sees this:

1. **Pre-alert.** The LED blinks amber and the phone gets a warning. The wearer has 10 s to cancel by holding
   the wrist still and double-tapping the watch.
2. **Alert.** If nobody cancels, the LED blinks red and the phone gets `ALERT #n: possible tonic-clonic
   seizure` with the confidence, duration and frequency. An update is sent every 30 s.
3. **Ended.** After 15 s without shaking, the phone gets `ENDED #n`. Then there is a 60 s cooldown, so one
   seizure gives one alert.

It does not detect seizures without strong shaking, like absence or focal-aware seizures. Hard rhythmic
activity can also trigger it, which is why the pre-alert can be cancelled.

## How it works

The IMU samples at 52 Hz into its FIFO and wakes the CPU once a second (`src/imu.cpp`). The CPU sleeps in
between. We keep the last 30 s of samples in a ring buffer and save a copy at every alert (`src/main.cpp`).

Every second, we look at the last 4 s and compute the RMS, dominant frequency and rhythm for both sensors
(`lib/detector/features.cpp`). A window counts as a candidate when both sensors show strong, rhythmic
2–8 Hz motion and the wrist is still moving in the newest second. 8 candidates in the last 10 windows start the pre-alert (`lib/detector/detector.cpp`). All
thresholds are in `DetectorConfig` in `lib/detector/detector.h`.

The phone link is a BLE service with text messages (`src/ble_link.cpp`). The LED patterns run on a timer
(`src/leds.cpp`).

Safety rules:
- A double-tap only cancels during the pre-alert, and only if the wrist is still. A seizure should never
  cancel its own alert.
- If nobody cancels, the alert is sent.
- Device faults (IMU missing or stalled, FIFO overrun, clipping, low battery) go to the Status channel, not as
  seizure alerts.

## LED

| LED | Meaning |
|---|---|
| 3 green blinks | Booted |
| Blue blip every 5 s | Waiting for a phone |
| Green blip every 5 s | Phone connected |
| Amber blinking | Pre-alert: hold still and double-tap to cancel |
| Fast red blinking | Alert |
| Red blip every 3 s | Alert not acknowledged yet |
| Long green | Cancelled or acknowledged |
| 3 quick red | Cancel ignored (wrist still moving) |
| Purple double blink | Sensor fault |

## Phone (nRF Connect)

Connect to **SynapSense** in nRF Connect and open the service `7A3E0001-…`. Subscribe to **Alert** and
**Status** (and **Live features** for tuning), and set the display to text (UTF-8). Write `test`, `cancel`, `ack` or `status` to **Command**.

## Build, flash, test

```bash
pio run -e xiao -t upload        # build + flash (export LANG=en_US.UTF-8 if nrfutil complains)
pio test -e native               # detector tests on the computer
python tools/monitor.py          # live features + events over USB
python tools/monitor.py --raw --seconds 60 --out recordings/brushing.csv   # record data
make -C tools replay && tools/replay recordings/brushing.csv      # run a recording through the detector
make -C tools check              # wearing it: no alert, 48 s shake: 1 alert
```

## Results

We recorded 3.5 min of normal wear and a 48 s forearm shake on 2026-11-23
(`recordings/2026-11-23_wear_then_30s_shake.csv`). Normal wear gave zero candidate windows. The shake (4–6 Hz, 1–2.5 g,
400–850 °/s) gave a pre-alert at 8 s, one alert at 18 s, and "ended, lasted 48 s". The board and the computer replay gave the same results.

We also tested it live with the phone on 2026-12-11. We got the pre-alert at 7 s (88%), the alert at 17 s
(100%, 4.5 Hz), updates, and "ENDED: shaking lasted 42s". The screenshots and a screen recording are in `docs/live_test/`.

USB serial commands (115200 baud): `status stream feat test cancel ack dump log`. `dump` prints the 30 s
saved at the last alert.
