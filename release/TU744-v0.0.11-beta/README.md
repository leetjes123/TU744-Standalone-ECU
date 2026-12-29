# Firmware 0.0.11 beta

> **This is a test version.** It has not been run on a real ECU, cable or engine
> yet, only in simulation. If you just want to drive, use 0.0.10.

Identity: `TU744 0.0.11-beta`. Calibration schema 5, 3072 bytes, unchanged; tunes
from 0.0.10 work without migration.

## New: much faster logging

- Fast values (rpm, MAP, throttle, oxygen sensor, injection, ignition, trims,
  knock voltage, idle valve) are logged about 92 to 100 times per second. That was
  about 17 per second.
- Slow values (temperatures, battery, speed, gear, faults, counters) are refreshed
  about 25 times per second.
- Every log row is complete. Values that did not change are not sent again, but
  the Wizard fills them in.
- The Wizard switches the cable to 62500 baud by itself. If the cable cannot do
  that, it goes to 39062 or 19200 baud. At 19200 the ECU may have to skip samples
  when many values change at once.
- Reading, writing and saving a tune and updating the firmware still run at 19200.

**Use the Tuning Wizard from this package.** Older Wizards still connect, but log at
the old speed.

## New: idle ignition reacts faster

- The idle ignition now follows the engine speed about 75 ms sooner. It came so
  late that a strong idle spark correction made the idle hunt instead of
  steadying it.
- The speed for the idle spark correction and the closed-throttle ignition table
  is measured every half turn, as on the original ECU. That was once per turn.
- A new ignition angle is used half a turn sooner. This applies at every engine
  speed, not only at idle.
- The idle valve, fuel and the main ignition table still use the speed over a full
  turn. No tune setting changed. The shown and logged rpm is also the same as
  before.

**Downloaded this beta before?** This part was added later on 2026-12-29. The first
download has the same version number but not this change; its
`TU744_0.0.11-beta_M95080.bin` has a SHA-256 that starts with `55aa1054`.

## Other changes

- The main loop is faster: engine control now runs about 100 times per second at
  6000 rpm (was 79). The calculations give the same results as before.
- Fixed: a firmware update or a tune save could copy its routine wrongly to memory,
  depending on where the build placed it. The published 0.0.9 and 0.0.10 files are
  not affected.

## Before the first start

1. Save your current tune to a file. **Updating the firmware erases the tune in the
   ECU.**
2. Update with the engine off, switch the ignition off and on, and write your tune
   back.
3. With the engine off, connect and check that live values and logging work.
4. Log at idle first, then at higher rpm. Watch the idle speed and the ignition
   timing: the idle should be at least as steady as before.

The bench test for the injector outputs in the 0.0.10 notes still applies if you
have not done it.

Please report which cable you use, whether logging works and whether you see gaps
(the "Sample Gap" channel).

## What is in the package

| File | Use |
|---|---|
| `firmware/TU744_0.0.11-beta_M95080.bin` / `.hex` | The image, with the TU5JP 1.6 basemap built in |
| `basemaps/` | TU5JP 1.6 (the built-in map) and TU3JP 1.4, the same as in 0.0.10 |
| `wizard/TuningWizard_0.0.11-beta.exe` | Tuning Wizard with fast logging |
| `verification/` | Test logs, and `NOT-RUN.txt`: what was not tested or fails |

## What was checked

- Firmware and Wizard tests on the PC, emulator tests on this build, and a boot of
  this exact image in the emulator at 900 to 6000 rpm.
- Logging speed in the Keil simulator: 99.8 samples per second at 900 and 3000 rpm,
  92 to 97 at 6000 and 6500 rpm. A real ECU has slower memory and may log a bit
  slower at high rpm.
- Ten emulator tests fail. They also fail on 0.0.10; see
  `verification/NOT-RUN.txt`.
