# Firmware 0.0.10 (pre-release)

> **NOT TESTED on a bench or on an engine.** This version was checked only on a
> PC: native tests, a C167 emulator and the Keil simulator. It has new code
> that switches the injectors. Do not start or drive an engine on it before the
> bench test below. For normal use, stay on 0.0.8.

**The files were replaced on 2026-12-28** to add the wideband sensor check. The
version number is the same. If you downloaded 0.0.10 before that, download it
again: `TU744_0.0.10_M95080.bin` now starts with SHA-256 `195b888ee5a8f0e7`, the first
one with `8eb941d5544ce9b5`. Use the Wizard from the same package.

Identity: `TU744 0.0.10`. Calibration schema 5, 3072 bytes, unchanged; no
migration is needed. The package includes Tuning Wizard 0.0.10.

## Bench test before any engine start

Fuel pump off, injectors out of the engine or replaced by test loads:

1. Command cranking pulses of 50, 100 and 250 ms and measure them. The injector
   must open once and close on time.
2. During a long pulse, one at a time: remove the crank signal, stop the crank,
   switch the key off. **The injector must close every time.**
3. Go from cranking to running speed during a long pulse. The pulse must end
   and normal injection must follow.
4. Repeat with "Longest cranking pulse" at 0 (as in the built-in map).

## What is in the package

| File | Use |
|---|---|
| `firmware/TU744_0.0.10_M95080.bin` / `.hex` | The image, with the TU5JP 1.6 basemap built in |
| `basemaps/TU5JP_1.6_8v_speed_density_v0.0.9.bin` | The built-in map, the same bytes as in 0.0.8. All new functions are off |
| `basemaps/TU3JP_1.4_8v_speed_density_v0.0.9.bin` | Same bytes as in 0.0.8. All new functions are off |
| `basemaps/draft-do-not-flash/` | Two TU5JP drafts matched to the stock ROM in the simulator. **Do not run an engine on them** |
| `wizard/TuningWizard_0.0.10.exe` | Tuning Wizard with the new settings |
| `verification/` | Test logs, and `NOT-RUN.txt`: what was not tested or fails |

## New since 0.0.9

All settings are live tunable, in `0xAB8..0xB2F`, and off at 0.

- **Narrowband sensor check.** Trim needs a live sensor signal. If the signal
  stays in the silent window, the trim goes to neutral.
- **Wideband sensor check**, for a reading that sticks at a believable AFR. While
  a check has tripped, the trim is neutral and P0130 is set, if that code is on.
  - **Stuck:** the trim moved by a set amount and the AFR did not change.
  - **Overrun:** the fuel is cut and the reading does not go lean in time.

  Starting values are in the operator manual. They come from a simulated engine
  and sensor, not from a car. A reading stuck close to the target AFR is found
  only by the overrun check. Leave that check off if another system can still
  give fuel during the cut, such as some LPG systems.
- **After-start enrichment by crank revolutions**, from the coolant temperature
  at the start.
- **Closed-throttle ignition table** with its own minimum and fade.
- **Idle valve** minimum position, and a separate gain for closing.
- **Narrowband trim ramp, jump and switch lockout by engine speed.**
- **Cranking pulses up to 250 ms** (was 25 ms), and Cranking VE up to 4000 %.

These work with every tune, also with the settings above at 0:

- The injector interrupt code was changed for the long pulses. In the emulator
  normal pulses behave as in 0.0.9.
- The oxygen activity fault counts missing switches only while the target AFR
  is stoichiometric.

Firmware 0.0.9 and older refuse a tune with Cranking VE above 1000 %.

**Sync loss recovery window (`0x96C`).** It is 0 in the built-in map. A crank
sync loss while driving then counts as a new start, and the after-start fuel
begins again. With after-start by revolutions on a cold engine that can be up to
three times the normal fuel. Set the window, for example to 500 ms, before you
turn that switch on. The drafts already have 500 ms.

## New since 0.0.8

Version 0.0.9 was not published as a package. For these changes **no bench or
engine test is recorded** either:

- Crank decoding follows the OEM ROM: a difference of one count at a block end
  is absorbed instead of dropping sync, and sync is declared on the first gap.
- Cranking sparks are timed from the latest tooth period.
- New settings in `0x978..0x97B`, off at 0: early end of the overrun cut, fuel
  boost when fuel returns, and idle target decay.
- Trim is held during the overrun cut and for 1 s after it.

## What was checked

- Native tests, Wizard tests, and emulator tests on this build. The logs are in
  `verification/`.
- Tunes without the new settings give the same control outputs as 0.0.9 on
  simulated random drives.
- The 0.0.10 draft map against the stock TU5JP ROM in Keil, with the engine
  speed imposed: main grid fuel 1.3 % RMS; cranking fuel 73-87 % of stock, from
  -30 to 90 C; fuel while driving off after a cold start within -3 to +10 %.

`verification/NOT-RUN.txt` lists the tests that fail. They fail in the same way
on 0.0.9.
