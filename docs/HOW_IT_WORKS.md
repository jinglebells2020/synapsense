# How SynapSense works

This is a walkthrough of the code for our team. File paths are inside the PlatformIO project.

## One second on the watch

```
 IMU collects 52 samples (1 s)  ──INT1──►  main loop wakes up
                                                │
                     drainImu() reads them ◄────┘
                       │            │
          30 s ring buffer     FeatureExtractor  (last 4 s)
                                     │
                                Detector  (is this a seizure?)
                                     │
                         LED  +  Bluetooth  +  USB serial
                                     │
                              loop goes back to sleep
```

The CPU works for a moment each second and sleeps the rest of the time.

## Files

| File | What it does |
|---|---|
| `src/main.cpp` | `setup()`, `loop()`, sends events to the LED and phone |
| `src/imu.cpp` | Sets up and reads the IMU |
| `lib/detector/sample_ring.h` | Ring buffer |
| `lib/detector/features.cpp` | Turns samples into strength, frequency and rhythm |
| `lib/detector/fft.cpp` | The FFT |
| `lib/detector/detector.cpp` | Rules and alert states |
| `src/leds.cpp` | LED patterns |
| `src/ble_link.cpp` | Bluetooth for the phone |
| `src/commands.h` | Turns text like `cancel` into a command |
| `test/test_detector/` | Tests that run on the computer |

## 1. Reading the IMU: `imu.cpp`

The IMU is on the internal I2C bus `Wire1` at address `0x6A`. `begin()` sets it up by writing its registers.
Each register is written in binary with a comment for each bit field:

```cpp
  write(CTRL1_XL, 0b01101100);
  //                xxxx - Accel 416 Hz (fast enough for the tap engine)
  //                    xx - +/-8 g
  //                      xx - Default filter
```

The IMU is powered from a GPIO pin, so we turn that pin on first and check the chip ID (`WHO_AM_I` must read
`0x6A`). The settings:
- Accelerometer: ±8 g at 416 Hz. The high rate is only for the double-tap detection.
- Gyroscope: ±2000 °/s at 52 Hz, in low-power mode.
- FIFO: stores samples at 52 Hz and raises INT1 when 52 samples (1 s) are waiting.
- Double-tap: the IMU detects it and also raises INT1.

`readFifo()` reads the FIFO. Each sample is 6 values (gyro x, y, z, then accel x, y, z). It first skips ahead to
the start of a sample, then reads 5 samples per I2C read because the Wire buffer is 64 bytes. `kAccelG` and
`kGyroDps` convert the raw counts to g and °/s.

## 2. Storing the data: `main.cpp` and `sample_ring.h`

Every sample goes into `recent`, a ring buffer that holds the last 30 s (1560 samples). When it is full, the
newest sample overwrites the oldest, so memory use never grows. When an alert happens, we copy it into `snapshot`. The serial command
`dump` prints it.

## 3. Features: `features.cpp`

Every second, we look at the last 4 s (208 samples). For both the accelerometer and the gyroscope we compute:

1. **High-pass filter (0.5 Hz).** Removes gravity and gyro drift.
2. **RMS.** How strong the motion is. A still wrist is about 0.01 g. A seizure-like shake is about 1–2.5 g and
   400–850 °/s.
3. **RMS of the newest second.** Checks that the wrist is moving right now.
4. **FFT.** Splits the motion into frequencies from 0 to 26 Hz in 0.2 Hz bins (52 / 256). We apply a Hann window first and add
   up the x, y and z results.
5. **Dominant frequency.** The biggest bin between 0.6 and 15 Hz.
6. **Rhythm.** How much of the motion is at that frequency (±0.4 Hz) or twice it. Jerky shaking isn't a pure sine wave,
   so part of it shows up at twice the frequency (the second harmonic). Regular shaking scores 0.5–0.9. Slow
   everyday movements can also look regular, but they fail the 2–8 Hz test.

## 4. Deciding: `detector.cpp`

A window is a candidate when:
- acceleration RMS ≥ 0.3 g and rotation RMS ≥ 100 °/s
- the newest second reaches 70% of those
- the dominant frequency is 2–8 Hz for both sensors (walking is about 1 Hz)
- rhythm ≥ 0.3 for both sensors

The detector keeps the last 10 answers in an array (`was_candidate_`, newest first).

```
IDLE ──8 of last 10 are candidates──► PRE_ALERT ──10 s, no cancel──► ALERT ──15 s without shaking──► COOLDOWN
                                          │                            │                                  │
                                   cancel (tap or phone)         cancel (phone only)            60 s later
                                          └──────────────► COOLDOWN ◄──┘                                  ▼
                                                                                                        IDLE
```

- **PRE_ALERT:** amber LED, phone warning, 10 s to cancel.
- **ALERT:** red LED, phone alert, update every 30 s. If nobody cancels, the alert is sent, since the person may
  not be able to respond.
- **Ended:** after 15 s without shaking. This uses looser thresholds so a short pause doesn't end it early.
- **COOLDOWN:** no new alerts for 60 s.

A double-tap only cancels during the pre-alert and only if the wrist is still. A cancel from the phone always
works.

Confidence = 60% × (candidates out of 10) + 40% × (how clean the rhythm was).

## 5. LED, Bluetooth, commands

**LED.** Each pattern is a list of (color, ms) steps. A FreeRTOS timer moves to the next step, so the CPU only
wakes when the LED changes. There is a looping background pattern (like the blue blip every 5 s) and one-shot
patterns (like the long green "cancelled") that go back to the background when done.

**Bluetooth.** The watch shows up as `SynapSense` with four characteristics:
- **Alert:** pre-alerts, alerts, updates, ended, cancelled
- **Status:** state, battery, activity, faults
- **Live:** features every second
- **Command:** the phone writes `cancel`, `ack`, `test` or `status`

There is also the standard Battery Service. If an alert happens with no phone connected, it is sent when a
phone subscribes.

**Commands.** `parseCommand()` turns text into a command. The phone and USB serial use the same words.

## 6. Main loop: `main.cpp`

`setup()` starts serial, turns off the mic, and sets up the LED, Bluetooth, IMU, interrupt and battery reading.

`loop()`:
1. Sleeps until the IMU or Bluetooth wakes it (max 1 s). The ISR only gives a semaphore. While it waits,
   FreeRTOS puts the chip to sleep (tickless idle).
2. Reads the IMU. If there is no data for 3 s, it restarts the IMU (fault `imu-stall`).
3. Runs any phone or serial command.
4. Reads the battery every minute and sends a status every 30 s.
5. Updates the LED.
6. If INT1 is still high (more data waiting), it goes around again without sleeping.

Faults (IMU missing or stalled, FIFO overrun, clipping, low battery) only go to the Status channel, never as
seizure alerts.

## 7. Testing

- `pio test -e native` runs 18 tests on the computer with fake motion: seizure, walking, running, brushing,
  clapping, waving and the cancel rules.
- `make -C tools check` runs a real recording through the same code. Wearing it gives no alert and the 48 s
  shake gives one.
- We also tested it live with the phone (`docs/live_test/`).

## Terms

| Term | Meaning |
|---|---|
| I2C | Two-wire bus between the CPU and the IMU |
| Register | A setting inside the IMU |
| FIFO | Memory in the IMU that holds 1 s of samples |
| ISR | Function that runs right away on an interrupt |
| Semaphore | Wake-up signal from the ISR to the main loop |
| Tickless idle | FreeRTOS sleeps the chip when nothing needs to run |
| RMS | The typical size of a signal |
| High-pass filter | Removes slow or constant parts |
| FFT | Splits a signal into frequencies |
| Hann window | Fades the edges of the window before the FFT |
| Harmonic | A frequency at 2×, 3×… a base frequency |
| Ring buffer | Fixed buffer that overwrites its oldest item |
| State machine | A set of states with rules for moving between them |
| Hysteresis | Easier to stay in a state than to enter it |
| BLE service / characteristic | A group of values on a Bluetooth device / one value in it |
| Notify | The watch pushes a new value to the phone |

## Questions we might get

**Why 52 Hz?** Seizure jerks are 2–8 Hz, so we need more than 16 Hz (Nyquist). 52 Hz is enough and saves
power.

**Why a 4 s window?** It holds 8–32 jerks, enough for a clear frequency. Updating every second keeps it fast.

**Why both sensors?** Seizures shake and rotate the wrist. Brushing teeth mostly shakes and walking is slow,
so needing both cuts false alarms.

**How do we avoid false alarms?** Several features must agree, it needs 8 of 10 seconds, and the wearer can
cancel a pre-alert.

**What if the person can't cancel?** The alert is sent.

**Why can't a tap cancel an alert?** Jerks can look like taps. Only the phone can cancel an alert.

**How is it power-efficient?** The IMU buffers samples and the CPU sleeps. The IMU detects taps, the gyro is in
low-power mode, the mic is off, and Bluetooth advertising slows down.

**What's stored on the board?** The last 30 s of raw samples, plus a copy saved at each alert.

**What if the phone isn't connected during an alert?** The LED still shows it, and the alert is sent when the
phone reconnects and subscribes.

**What can't it detect?** Seizures without strong shaking, and it gives no warning before the shaking starts.

**How did we test without real seizures?** Fake seizure signals in the tests, a recording of us shaking the
watch, and a live test with the phone.
