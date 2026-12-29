# Tuning Wizard operator manual

Firmware 0.0.2 adds Engine Protection / Knock Control: operating mode,
automatic/manual gain, sensor gain, two hardware filter bands, and RPM-based
window/threshold/load curves. OEM values are starting values; mode defaults to
disabled. Actual filter frequencies depend on board straps and clock. Retard per
event, maximum retard and recovery speed are single settings. Knock changes
require a stopped engine. Voltage, detection, freshness, fault and requested
retard appear in the dashboard/logs; ignition timing remains the base command.

## Files and connection

Open a **3072-byte schema-5 calibration** or connect a 19200-baud K-line adapter
and select **ECU > Read calibration**. Full firmware images are separate files.
The wizard checks protocol and live-frame compatibility when connecting.
An unsupported calibration protocol is rejected. An older standalone live-frame
revision permits tune backup and firmware update only; it is never decoded as the
new sync-loss layout. There is no ECU identity indicator.

Use the sidebar to open maps or settings. Map rows are load; columns are RPM.
The VE, target AFR and ignition load axes follow speed-density (MAP) or alpha-N
(TPS). Boost always uses TPS. Hover over controls for definitions and ranges.
Shared axis breakpoints are available under **Advanced > Shared Table Axes**.
Table tools retain selection, paste, smoothing, interpolation and undo/redo.
Compare tune highlights differences against another schema-5 file.

The closed-loop fuel-trim enable switch remains editable when trim is off;
its dependent controller settings are disabled. Switching it changes the local
tune; choose **Write active tune** to apply it to the ECU. Until the write is
verified, live monitor values still describe the ECU's active tune.

The sidebar follows tuning workflow rather than alphabetical order. **Tuning**
contains Fuel, Ignition, Idle Control, Boost & Motorsport, and Engine Protection.
Fuel opens first with the Fuel VE and AFR Target tables, followed by closed-loop
control, acceleration enrichment and starting/warm-up. **Setup** contains the
engine/fuel system, sensors/calibration, auxiliary outputs and advanced settings.
**Diagnostics & DTCs** is last, including the Fault Viewer, thresholds, monitor
enables and individual code enables. The Fault Viewer works without a loaded tune.

Search matches current and previous table names, category names, and common
abbreviations such as ECT/CLT, IAT, STFT, WUE and AE. Matching branches expand
automatically. Boost, cooling fan, fuel pump and coolant gauge now have separate
pages; injector setup and trigger reference are separate from everyday map tuning.

**Save file** writes the local calibration to disk. It does not change the ECU.
Opening a file does not silently migrate or normalize its calibration.
Read operations preserve the existing file until the whole ECU read succeeds.
Local changes are guarded before opening, reading or closing. Safety backups
are kept under `%LOCALAPPDATA%\TuningWizard\backups` with a `.twbackup` extension.

## Write and save

**Write active tune** updates ECU RAM. When the ECU baseline is unknown, the
wizard first reads it while preserving your open file, then computes the changes.
Map-only edits use live cell writes, up to 16 bytes within one map. Settings and
axes use a validated transaction. A successful write includes readback; failures
invalidate the host baseline, and the next write reads it again.

**Live tuning** sends local map edits as you make them, while connected and
synchronized. It pauses if you change a setting or axis. Use Write active tune
for those changes. Structural settings require a stopped engine and completed
idle homing; the ECU also enforces its own acceptance conditions.

The dashboard shows **Unsaved tune in ECU RAM** when persistence is needed.
Stop the engine and select **Save tune to ECU flash**. The wizard polls until the
ECU reports success, failure or timeout. **A key cycle is required afterwards**:
service mode leaves outputs off until reset. A timeout is an unknown result,
not a successful save. Local edits must be written to the active tune first.

## Live data and logs

Monitor channels use consistent full names in lists and CSV headers, with compact
labels on instruments and graph legends. Examples: Engine Speed (RPM), Manifold
Absolute Pressure (MAP), Coolant Temperature (ECT), AFR Actual, AFR Target and
Short Term Fuel Trim (STFT). Hover a channel for its meaning and legacy aliases.
Search also recognizes old labels such as CLT, Measured AFR and Applied trim.
Existing CSV files remain readable; recognized headers display the new names
while retaining their original units and values. Commanded injection, calculated
duty cycle, base ignition timing and requested knock retard retain their distinct
meanings. Raw flags, table indices/weights and calibration generation are grouped
under **Advanced / ECU Status**.

The visual dashboard has an RPM gauge, MAP/TPS bars, and a mixture panel with
measured AFR, target AFR and applied STFT. Standard layout adds temperatures,
battery and fuel/ignition details; Compact keeps the primary instruments and
engine status. Diagnostic adds the full signal table. Recent RPM/MAP trends are
expandable and show up to 1000 accepted samples, not a fixed time interval.
Instruments reflow into fewer columns in narrow windows. Gauge shapes are vector
drawings; instrument fonts are rendered at their display sizes and rebuilt when
the window moves between displays with different DPI settings. Gauge ranges are
display scales, not engine protection thresholds. The RPM gauge maximum is the
hard rev limit plus 1000 RPM, using the verified ECU tune when available or the
loaded calibration otherwise. Without a valid tune limit it uses 8000 RPM.

The dashboard shows RPM, MAP, TPS, temperatures, battery, measured/target AFR,
oxygen voltage, trim, VE, planned pulse width and advance, enrichment, idle,
speed, gear, fuel-plan cells/weights, sync, sync losses, cuts and output inhibits.
The frame remains exactly 40 bytes. Sync loss is a cumulative counter since ECU
reset, saturated at **65535** in this frame; the dashboard displays **65535+**.
CSV values of 65535 have the same saturation meaning.

Planned injector duty is derived from pulse width and RPM (`us * RPM / 600000`)
using the standalone firmware's per-revolution pulse period. It costs no frame bytes.
Planned pulse width, duty and advance do not prove an output fired: admission,
inhibits and cuts still apply. A zero measured AFR means unavailable, including
narrowband mode. The dashboard shows a dash; CSV retains zero and a separate
AFR-valid signal. Target AFR is never substituted for measured AFR.

The bottom monitor row stays visible across tabs and during operations, wrapping
to fit the window. It includes measured AFR, Lean/Rich/Stoich, VE, ignition timing
and signed STFT correction. Unavailable or stale readings show labeled dashes.
Mixture uses the ECU's narrowband classification, or measured wideband AFR within
0.1 of the active tune's stoichiometric AFR for Stoich (14.7 until the active tune
has been read). Ignition timing is planned advance, and STFT is applied trim.

With firmware 0.0.3 the Wizard requests the 64-byte version 4 frame. The engine
status panel then shows the idle valve state, position and target, the idle
control mode, any active or last idle valve fault with the fault and recovery
counts, and the cause and tooth of the last sync loss. The ECU retries a faulted
idle valve driver automatically (after 0.2 s, then at most every 10 s), so
**automatic recovery pending** is normally brief. A rising recovery count or a
sync-loss cause of **Noise edge** or **Capture missed edge** points to electrical
interference on the crank or stepper wiring. With older firmware the Wizard
falls back to the 44-byte frame and these values show as unavailable.

### Output inhibits (Tuning Wizard 0.0.7)

A coloured banner at the top of the dashboard always shows whether the ECU
lets fuel and spark through:

- **OUTPUTS ENABLED** (green): no inhibit is active. Cuts such as the rev
  limiter or overrun fuel cut still apply.
- **OUTPUTS WAITING - engine stopped** (amber): only crank sync or key/power,
  which is normal with the engine stopped.
- **OUTPUTS INHIBITED** (amber): one or more conditions. Each clears by
  itself when its cause is gone.
- **OUTPUTS INHIBITED - LATCHED** (red): at least one inhibit stays until its
  clear condition is met.

Each active inhibit is a chip under the banner, red if it is latched and
amber if it is a condition. Hover a chip for what it blocks, how it clears
and the live detail the ECU reports. That detail includes the last sync-loss
cause, the check that tripped an output latch or deadline, and the automatic
latch clears in this key cycle. The engine status panel shows the same chips,
and the bottom monitor row lists the inhibit names on every tab.

| Inhibit | Type | Clears |
|---|---|---|
| Crank sync | condition | when sync returns |
| Calibration | condition | after a valid tune is written |
| Sensor | condition | when the sensor reads valid |
| Stale plan | condition | on the next control pass |
| Service | latched | when the tool session ends with the engine stopped, else key-off/on |
| Deadline | condition (latched before firmware 0.0.8) | on the next control pass |
| Key off / power | condition | key on |
| Board | latched | flash the release firmware |
| Output driver | latched | automatically after 1 s stopped with all outputs off, at most 3 times per key cycle; else key-off/on |

With firmware 0.0.8 the Wizard requests the 72-byte version 5 frame. The
engine status panel then also shows output events since ECU reset: coil
watchdog trips, clamped injector pulses and late events. Each of these costs
one spark or one injection, not a latch. With firmware 0.0.7 the Wizard falls
back to version 4 and these show as unavailable. Tuning Wizard 0.0.7 adds the
log columns Output Trip Source, Output Latch Clears, Coil Watchdog Trips,
Clamped Injector Pulses and Late Output Events.

### Live frame 6 (Tuning Wizard 0.0.8)

With the current firmware 0.0.8 the Wizard requests the 76-byte version 6
frame and falls back to version 5 on an earlier build. It adds:

- **O2 Sensor Voltage** over the full 0-5 V range (version 5 and older stop
  at 1275 mV, which hid a wideband's raw signal).
- **AFR Target - Enrichment Adjusted**: the target AFR divided by warm-up,
  after-start and acceleration enrichment, the mixture the fuel model really
  asks for. Compare the measured AFR with this, not with AFR Target, while
  the engine warms up.
- **Knock Fallback Retard**: knock control is selected but knock sensing is
  faulted, so the full knock retard limit applies wherever knock control
  would be active. It also shows on the dashboard.

Injector pulse width and ignition timing now show the latest calculated
plan even while an inhibit blocks the outputs; before, they froze at the
last delivered value.

### Developer mode

**View > Developer mode** (remembered between sessions) adds the
**Developer** tab. Nothing in it changes the tune.

- **Live output health** lists the inhibit mask, the first inhibit since
  reset, the last trip source, the latch clears, the output event counters
  and crank capture resyncs and overruns.
- **Read timing health** reads command `2F 03` (`2F 02` on older firmware).
  With firmware that follows the OEM crank path it also shows how many
  one-tooth counter/capture differences and off-by-one gaps were absorbed
  without losing sync. It shows the worst main loop
  pass, the gap between passes, the tick service gap and plan age, and the
  first crank capture failure since ECU reset.
- **Read and reset maxima** does the same and then resets the maxima.

For a missed crank edge (sync-loss cause *Capture missed edge*), the tab
shows the 30 capture times of the failed block. It marks the interval that
spans two tooth periods and states how many teeth before the block end the
edge was lost. If no interval is doubled, the edge was lost in the re-arm
window at the block end. Monitoring pauses for the read.

**Knock sensing** shows why the dashboard's *Knock Sensor Fault* is on. The
ECU does not store a knock fault code, and it clears the fault when the
engine stops. With developer mode on, the Wizard therefore reads the cause
(command `34`) as soon as the live fault flag appears and keeps it as *Last
captured fault* until the Wizard closes. Hover the fault for what it means:

| Fault | Meaning |
|---|---|
| ADC conversion | the knock ADC conversion did not complete (ECU input) |
| Stale sample | no fresh knock sample while knock sensing was active |
| Measurement window | a knock window could not be opened or closed on time |
| Reference | adapted reference or divisor is zero (calibration) |
| Null level | the knock IC's null measurement is out of tolerance |
| Test pulse | the knock IC's test pulse did not raise the reading |
| Signal at rail | the signal read 0 or full scale repeatedly: open or shorted sensor circuit |
| Null drift | the null level drifted faster than the OEM limit |

**Read knock detail** reads the current values: level, adapted reference,
gain, ratio and threshold, detections, retard and error counters. With the
engine stopped and the key on, **Run self-test** runs three null/test-pulse
pairs and seven gain measurements on the knock IC and ends by itself.
**Bench sampling** samples the sensor until **Stop job**, so you can tap the
block near the sensor and watch the raw level. Fuel and spark stay off while
a bench job runs and are released when it has ended. The gain measurements
need a controlled sensor stimulus to interpret, so no pass limit is applied.

CSV logs from 0.0.3 add these columns: Idle Valve Target, Idle Valve State,
Idle Valve Fault, Idle Valve Last Fault, Idle Valve Recoveries, Idle Valve Fault
Count, Idle Driver Response, Idle Control Mode, Idle Integral, Idle Spark
Correction, Sync Loss Reason, Sync Loss Tooth, First Inhibit Reason, Crank
Capture Resyncs and Crank Capture Overruns. They are `nan` when the ECU runs
older firmware. Codes are explained in each signal's tooltip.

Logging records every accepted monitor sample, including sync state, sync-loss
count, status bitfields and map weights. Both live logging and opened CSV files
use stacked graphs with a shared time axis and cursor. Each sample is stamped
when its reply arrived from the ECU, so the time column shows the real packet
timing; a gap means the ECU did not deliver a valid frame in that time.

Tuning Wizard 0.0.5 adds two link-health columns: **Link Failures** (failed
live-frame requests since connecting) and **Link Last Failure** (cause of the
most recent one: 1 no reply, 2 serial error, 3 echo mismatch, 4 bad frame,
5 failed validation). A count that only rises with the engine running usually
means noise on the K-line. Older Wizard versions could drop received samples
while the window was visible; logs from them can show gaps that were not real.

Two more columns record gaps directly: **Dropped Frames** (frames received but
discarded because the Wizard could not keep up; should stay 0) and **Sample
Gap** (seconds since the previous logged sample). A large Sample Gap together
with a rising Link Failures means the ECU did not answer; with no new failures
it means monitoring was paused, for example for an ECU read, write or save.

Use **Channels** to search, enable traces, assign each trace to a graph, select
full-log, visible-window or manual ranges, and change colors. **Graph configuration**
controls graph names, adding/removing panels, grid lines, trace width and linked
scales for matching units. Click a trace's legend to display its Y axis; hover
the legend to inspect its range. Other traces retain their own scales.

Wheel over a graph to zoom around the pointer. With **Drag to zoom** enabled,
click and drag across a region, then release to zoom all graphs into that time
interval. Dragging works in either direction; a click without dragging sets the
cursor. Turn **Drag to zoom** off to pan with a drag. Double-click fits the complete
log. Shift-drag selects an interval across all graphs without zooming automatically
and shows each visible channel's minimum, maximum and average.
Choose **Zoom selection** to inspect that interval. Right-click a graph for
time/range fitting and cursor controls. **Fit graph heights** fills the available
space; turn it off to adjust individual panel heights and scroll through panels.

**Pause view** freezes a live snapshot while capture and CSV recording continue.
**Follow live** resumes the latest window. CSV files offer playback from 0.1x to
8x speed and a cursor/time slider. Short spikes remain visible when zoomed out;
unavailable measured AFR and interruptions appear as gaps. Clearing live history
preserves graph settings and does not interrupt an active CSV recording.

Unavailable or stale live data is not shown as fresh. A lost connection requires
reconnecting; live tuning does not resume automatically.

## Settings after the stock ROM (firmware 0.0.10)

These settings need firmware 0.0.10 or later. In older tunes they are all
zero and off. Fill the tables before you turn a switch on; the ECU refuses a
switch whose table or RPM axis is empty. An axis of only zeros can be filled
from the last point back to the first.

| Page | Switch | Settings |
|---|---|---|
| Starting & Warm-Up | After-start by revolutions | After-start extra fuel, After-start decay |
| Starting & Warm-Up | none | Longest cranking pulse; Cranking VE now goes to 4000 % |
| Ignition | Closed-throttle ignition table | Closed-throttle advance, minimum advance, fade |
| Idle Control | none | IAC minimum position, Idle closing gain and its threshold |
| Closed-Loop Fuel Control | none | Narrowband sensor drop time and silent window |
| Closed-Loop Fuel Control | none | Wideband stuck: trim travel and smallest AFR change; Wideband overrun check: lean limit and time |
| Closed-Loop Fuel Control | Narrowband trim by engine speed | Narrowband trim ramp, jump, switch lockout |

- Firmware 0.0.9 ignores these settings, but refuses a tune with Cranking VE
  above 1000 %. Wizard 0.0.9 does the same.
- "Idle spark correction" is added to the closed-throttle table. When you turn
  that table on, set the correction again: on the idle target the sum of the two
  is the idle advance.
- After-start above 255 % shows as 255 in the live data, and a cranking pulse
  above 65.5 ms as 65.5 ms.
- With "Sync loss recovery window" at 0, a crank sync loss while driving counts
  as a new start, and the after-start fuel begins again: on a cold engine up to
  three times the normal fuel. Use for example 500 ms.
- The two wideband checks find a sensor that sticks at a believable AFR. Each
  one is off at 0, and both need the closed-loop trim and the wideband input.
  While a check has tripped, the trim is neutral and P0130 is set, if that code
  is on.
  - **Stuck:** the trim moved by the set travel, for at least 3 s, and the AFR
    did not change. Start with 12 % and 0.3 AFR; both trim limits must allow that
    travel. It ends when the reading moves again.
  - **Overrun:** the fuel is cut and the reading does not go lean in the set
    time. Start with 18.0 AFR and 2.0 s for a 10-20 AFR sensor. It ends at a
    later overrun that does go lean, or at key off. Leave it at 0 if another
    system can still give fuel during the cut, such as some LPG systems.
  - A stuck reading that is close to the target AFR moves the trim very little.
    Only the overrun check can find it.
- The oxygen sensor codes for missing switches now count only while the target
  AFR equals the stoichiometric AFR, with every tune.

## Autotune suggestions

The **Autotune** tab learns VE corrections from live data or from a recorded CSV
log. Collection is read-only. Proposals are bounded and shown for review before
anything changes. Applying them only edits the local VE map. Write active tune
or Live tuning sends them through the normal verified path. Autotune never saves
to flash.

### Feedback modes

| Mode | Correction | Requirements |
|---|---|---|
| Auto | Picks a mode from the oxygen input setting (0x600) and the trim state. | |
| Wideband, open loop | Measured AFR / target AFR one lambda delay earlier. | Wideband input; closed-loop trim inactive. |
| Wideband, trim compensated | As open loop, multiplied by the trim applied at that time. | Wideband input. Trim may be on. |
| Narrowband trim learning | Mean closed-loop trim over complete lean/rich switching cycles. | Narrowband input, STFT enabled and active, target AFR inside the narrowband window (0x8C8-0x8C9), trim not at its limit. |

Narrowband learning can only tune cells whose target AFR is inside the
narrowband window, which is about stoichiometric. Power-enrichment and other
rich cells still need a wideband. In narrowband mode those cells are hatched on
the map, and **Lock cells outside narrowband window** locks them.

The header shows a live requirements checklist for the detected mode. Below it,
counters show how many samples were accepted and why each rejected sample was
rejected.

### Lambda delay

A measurement is attributed to the fuel plan from one transport delay earlier:
`delay = base + cycles x 120 / RPM`. The defaults (0.05 s and 6 engine cycles)
give about 0.95 s at 800 rpm and 0.17 s at 6000 rpm. Confirm them for your
exhaust from a log of a fuel step.

### Filters and confidence

Fixed gates that cannot be changed: sync, running, not cranking, no DFCO, no rev
limit, cuts, launch, antilag, storage or staging, no output inhibits, and the
calibration must match the ECU. Configurable filters: RPM, load, TPS, coolant
minimum (70 C), intake air maximum (60 C), TPS/RPM/MAP rate limits, settle time
after a transient (0.5 s), idle exclusion, enrichments (off is recommended),
plausible AFR range, maximum per-sample error (20%) and minimum cell weight
(**Centre only** sets 0.5).

A cell is ready with at least 20 hits, weight 10 and a standard deviation of at
most 3%. After 10 hits, samples more than 3 standard deviations from the cell
mean are rejected. Changing the mode, delay or filters clears the statistics;
changing proposal limits does not.

### Proposal limits

| Setting | Default | Effect |
|---|---|---|
| Change resistance | Normal (0.5) | Fraction of the measured error used per update: Easy 1.0, Normal 0.5, Hard 0.25, Very hard 0.1, or custom. |
| Authority from baseline | +/-20% | Maximum change from the baseline VE: the value when the session started or at **Reset baseline**. This bounds the total change however often proposals are applied. |
| Max step per update | Off | Optional limit for one update. |
| VE bounds | 1-255 | Absolute cell limits. |
| Deadband | 0.5% | Smaller errors are ignored. |
| Smoothing | Off | Blends a proposal with ready neighbours. |

Presets: **Conservative** (Hard, +/-10%, centre only), **Normal** and
**Aggressive** (Easy, +/-30%). A cell at its authority limit is outlined red.
That usually means wrong injector data or a sensor problem, which retuning
cannot fix. A cell whose correction is smaller than one VE unit after limits is
outlined violet (blocked by resolution).

### Map, locks and review

The map shows coverage, correction, confidence, proposed VE, change from
baseline or locks. Click a cell to lock or unlock it. Locks are stored by the
Wizard for each calibration file, not in the ECU image. Right-click selects
cells for **Clear selected**. The review table lists ready cells with their
correction, standard deviation and limit flags.

After VE changes, only the changed cells and their neighbours are reset. Other
calibration changes, a new tune or a generation mismatch clear everything.

### Auto-apply

Enable **Show auto-apply** in the settings. With Live tuning and collection on,
ready proposals are applied every interval (10 s by default) with an undo entry,
and Live tuning writes them. The authority limit bounds the total change.
Auto-apply stops on disconnect, mode change or calibration mismatch. Validate
narrowband learning on the car before using it.

### Log analysis

**Analyse log...** runs a Live logging CSV through the same engine with the
current settings against the loaded calibration. It replaces the current
statistics, so the filters can be tuned and the same drive re-run. The Wizard
warns when the log spans several calibration generations or when the logged VE
does not match the loaded VE table.

This is a software implementation; delay settings and engine behavior still
require validation on the installation.

## Diagnostics and freeze frames

Open **Diagnostics** from its tab, the sidebar or View menu. No calibration
needs to be loaded. Connect and select **Read fault memory**. The scan shows
stored DTCs, currently failing records and the MIL demand at scan time. These
are snapshots, not continuously polled live values. Counts include separately
identified controller faults; they are not OBD pending/permanent categories.

Search codes/descriptions and filter current or stored-not-failing records.
Click any DTC card to open its **Freeze frame**: engine speed, MAP, throttle,
coolant, intake temperature, battery, speed, fuel correction and engine state.
The snapshot belongs to the first confirmed subtype/code, which can differ
from the latest code. Subsequent occurrences retain that frame. The occurrence
clock is approximate ECU on-time, not a date or wall-clock timestamp. Older
records without fuel correction show **Unavailable**. Controller-specific
records show their recorded reason/count/ticks and explicitly have no engine
freeze frame. No live values are substituted for missing stored data.

**Clear DTCs...** opens a confirmation. Keep the key on and stop the engine.
The wizard checks stopped state again, sends clear once and reads the memory
back. Acceptance is not proof of persistent storage: history saves at key-off.
The clear resets native records, freeze frames and readiness. Faults can
requalify; active controller faults remain. A lost acknowledgement is reported
as uncertain and never causes an automatic second clear. Failed or changing
scans retain the previous result and label it accordingly. Reconnecting discards
the previous ECU's snapshot. Diagnostics pauses live tuning and sample
collection; resume these explicitly after the scan.

## Firmware update

Choose **ECU > Update firmware** and a 512 KiB raw image with a valid reset vector.
Click **Program firmware** to start directly, without a tune-backup Save As dialog.
Both calibration slots are erased. An embedded tune is used only if the image contains one.
The bare stock-profile build contains no tune: after flashing, reconnect, open your
saved schema-5 tune, Write active tune, Save tune to ECU flash, and key-cycle.
Migrate older schema-4 tunes with `tools/migrate_schema5.py` before opening them.
The wizard waits for each erase and checks handler failure status where supported.
Firmware page checksum checking is disabled.

On an uncertain programming result, the wizard leaves the RAM handler running
and reports failure rather than resetting an incomplete image. Physical flashing
and recovery must still be validated on an ECU with a recovery path available.
The supplied stock-profile image remains labelled **EXPERIMENTAL**.

## Functional evidence

Bosch training document 1.3.277 (September 2000) supplies terminology: PDF p.15
(printed p.9) MAP/IAT; PDF p.17 (printed p.11) 60-2 speed reference; PDF p.26
(printed p.20) coolant; PDF p.39 (printed p.33) upstream oxygen polarity and
equipment differences. These are supplied vehicle-function references, not proof
of standalone addresses or strategies. Standalone behavior comes from this
repository's firmware source. M7.4.4 and ME7.4.4 equipment variants remain distinct.

For diagnostics, supplied Bosch PDF p.52 / printed p.46 describes scan-tool
fault reading, associated contexts and erasure; PDF p.36 / printed p.30
describes fault-memory saving during power latch. The standalone command and
record contracts above are proven by this repository, not inferred from the
training document. TU5JP event/subtype P-code labels are imported from the
ROM-derived report table, with unmapped entries displayed explicitly.
