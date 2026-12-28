# TU744 – standalone firmware for the Bosch M7.4.4 on PSA TU engines

TU744 turns the Bosch **M7.4.4** engine computer used on Peugeot/Citroën **TU**
petrol engines into a fully tunable standalone ECU. You keep the original ECU
box and the original wiring loom, and you tune it live from your laptop with
the included **Tuning Wizard**.

**TU744 is running without issues on multiple TU engines.** The included basemaps
will get your car running just fine, but they are not a direct replacement for the
OEM program. You need to fine-tune the map for your own engine.

- **Download the newest version:** [Releases](https://github.com/leetjes123/TU744-Standalone-ECU/releases)
- **Want a pre-flashed ECU?** You can buy one from me: [message me on Discord](https://discord.com/users/1376158580712935578)

## What you can tune

- **Fuel:** speed-density or alpha-N, target AFR, closed-loop trim (narrowband or
  wideband), acceleration enrichment, cranking and warm-up
- **Ignition:** timing map, dwell and knock control
- **Idle:** the original idle stepper, plus ignition timing
- **Limits and motorsport:** rev limit, overrun fuel cut, boost control, launch
  control and anti-lag
- **Outputs:** cooling fan, fuel pump and coolant gauge
- **Tools:** live tuning, logging, autotune suggestions, fault codes and freeze
  frames

## Basemaps

| Engine | Basemap |
| --- | --- |
| TU5JP 1.6 8v | Built into the firmware, also in the `basemaps` folder of the release |
| TU3JP 1.4 8v | In the `basemaps` folder of the release |
| TU5J4 1.6 16v | Not included, you need to make your own map |

Do not flash the files with `DRAFT` in the name.

---

## Installing the firmware

### What you need

- A Bosch **M7.4.4** ECU from a TU engine (with its standard M95080 EEPROM)
- A **USB KKL / K-line cable** (the common "VAG-COM" style)
- A **12 V supply** and a few jumper wires
- A Windows PC
- The newest `TU744-v….zip` from [Releases](https://github.com/leetjes123/TU744-Standalone-ECU/releases)
- The [`flashing/`](flashing) folder from this repository
- Recommended: a **wideband lambda controller** with a 0–5 V output

### First time: flash the ECU on the bench

A factory ECU has to be opened once and started in debug mode. After that, updates
go over the cable.

**Watch this video first. It shows the whole procedure:**
▶️ **https://www.youtube.com/watch?v=HnpJFZFuZvM**

1. Disconnect the battery and remove the ECU from the car. If you ever want to go
   back to stock, read and save the original software first.
2. Open the ECU and connect 12 V, ground and the K-line, as shown in the video.
3. Put the processor in **debug mode** by making the connection shown in the video,
   then switch on the 12 V.
4. Run **`UploadViaDebug.exe`** from the `flashing` folder. Keep `STAGE1.BIN`,
   `STAGE2.BIN` and `stage3.bin` in the same folder.
5. Switch off, remove the debug connection, and switch on again.
6. Run **`FlashUpdate.exe`**, pick your COM port and the **`.bin`** file from the
   `firmware` folder of the release. Do not disconnect anything while it is writing.
7. Switch off and on again, then connect with the Tuning Wizard to check that it
   responds.
8. Close the ECU and plug it back into the original loom.

### Updating to a newer version

1. Connect with the Tuning Wizard, choose **ECU > Read calibration**, then
   **Save file** to keep your tune.
2. With the engine off, choose **ECU > Update firmware** and pick the new `.bin`
   from the `firmware` folder. This erases the tune in the ECU.
3. When it is done, switch the ignition off and on and connect again.
4. Open your saved tune, choose **Write active tune**, then **Save tune to ECU
   flash**, and switch the ignition off and on.

Use the Tuning Wizard from the same release as the firmware.

---

## First start

1. Connect the KKL cable to the car's diagnostic socket and open the Tuning Wizard
   from the `wizard` folder of the release.
2. **TU3JP or your own map:** choose **Open file**, **Write active tune**, then
   **Save tune to ECU flash**, and switch the ignition off and on.
   With a TU5JP you can skip this step.
3. Check that the settings match your engine: injectors, MAP sensor and O2 sensor.
   A wideband goes on the former upstream O2 sensor input.
4. **Calibrate the throttle** with the ignition on and the engine off: open the TPS
   calibration, click **Set Closed** with your foot off the pedal and **Set WOT**
   with the pedal flat. Then **Write active tune** and **Save tune to ECU flash**,
   and switch the ignition off and on.
5. Check the live data: temperatures, MAP near atmospheric, throttle at 0%.
6. Start the engine. Watch the AFR and coolant temperature, and check the ignition
   timing with a timing light.
7. Fine-tune the map. With **Live tuning** on, map edits take effect immediately.
   To keep them, stop the engine, choose **Save tune to ECU flash**, and switch the
   ignition off and on.

More detail: the [operator manual](wizard/OPERATOR_MANUAL.md).

> ⚠️ **Use at your own risk.** This is hobby software for off-road/motorsport use.
> Check fuelling with a wideband and timing with a timing light before driving hard.

---

## Building from source

Only needed if you want to change the software. You need Keil C166 (firmware),
Visual Studio (Wizard) and Python 3.

```powershell
cmake -S wizard -B wizard/build; cmake --build wizard/build --config Release
```

## Credits

- [WillItBoost/M744-Stand-Alone-ECU](https://github.com/WillItBoost/M744-Stand-Alone-ECU):
  the original M7.4.4 standalone project this port is based on, including the
  flashing tools.
