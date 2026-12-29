#ifndef LRE_ECU_H
#define LRE_ECU_H
/* ISO C90 core. All wire and persistent integers have explicit byte order. */
#ifdef __C166__
typedef unsigned char u8;
typedef signed char s8;
typedef unsigned int u16;
typedef signed int s16;
typedef unsigned long u32;
typedef signed long s32;
#define SHARED /* C166 functions use the user stack and are reentrant by default. */
#define SYSTEM_RAM sdata /* on-chip RAM, 16-bit near address */
#else
#include <stdint.h>
typedef uint8_t u8;
typedef int8_t s8;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef int32_t s32;
#define SHARED
#define SYSTEM_RAM
#endif
typedef char check_u16[(sizeof(u16) == 2) ? 1 : -1];
typedef char check_u32[(sizeof(u32) == 4) ? 1 : -1];
#include "storage_layout.h"

#define CAL_SIZE 3072U
#define CAL_SCHEMA 5U
#define CAL_MAGIC 0x900U
#define CAL_RUN_RPM 0x904U
#define CAL_CRANK_RPM 0x906U
#define CAL_RUN_MS 0x908U
#define CAL_AE_DECAY 0x90AU
#define CAL_STFT_KI 0x90CU
#define CAL_MAX_MAP 0x90EU
#define CAL_IAC_MAX 0x910U
#define CAL_STOICH 0x912U
#define CAL_VSS_PPM 0x914U
#define CAL_FLAGS 0x916U
#define CAL_INJ_PHASE 0x918U
#define CAL_CRANK_ADV 0x91AU
#define CAL_HOME_MS 0x91CU
#define CAL_MIN_BAT 0x91EU
#define CAL_SENSOR_AGE 0x920U
#define CAL_PLAN_AGE 0x922U
#define CAL_IDLE_STEP_MS 0x924U
/* IAC closing steps driven during homing; zero keeps the original 250. */
#define CAL_IAC_HOME_STEPS 0x93CU
/* Zero preserves the 200 RPM restart margin of existing schema-4 tunes. */
#define CAL_DFCO_EXIT_RPM 0x93EU
#define DFCO_EXIT_RPM_DEFAULT 200U
/* STFT stays off this long after the overrun fuel cut ends: the sensor still
   reads the air of the cut. */
#define STFT_OVERRUN_HOLD_MS 1000UL
/* A running engine whose sync returns within this many ms resumes RUNNING
   with its original start time; zero treats every sync loss as a new start. */
#define CAL_SYNC_RECOVERY_MS 0x96CU
/* A running engine that dips below CAL_CRANK_RPM after this long keeps its
   start time and returns to RUNNING at CAL_RUN_RPM without qualification. */
#define ENGINE_DIP_RUN_MS 1000UL
/* Idle spark correction only up to idle target + this RPM; zero = no limit. */
#define CAL_IDLE_SPARK_RPM 0x96EU
/* Idle feedback only below idle target + this RPM; zero = no limit. Above
   it idle holds base position and closes as a dashpot. */
#define CAL_IDLE_FEEDBACK_RPM 0x970U
/* 0x972..0x973 reserved. */
/* Idle spark retard limit while RPM is falling, 0.5 deg; zero = no limit. */
#define CAL_IDLE_RETARD_FALLING 0x974U
/* Overrun fuel cut minimum coolant, deg C; zero keeps the former fixed 60. */
#define CAL_DFCO_MIN_CLT 0x975U
#define DFCO_MIN_CLT_DEFAULT 60
/* Maximum dwell while not running, us; zero = CRANK_DWELL_DEFAULT_US. The
   validated maximum keeps dwell x CRANK_SLOWDOWN under the coil watchdog. */
#define CAL_CRANK_DWELL_US 0x976U
#define CRANK_DWELL_DEFAULT_US 3500U
#define CRANK_DWELL_MAX_US 4000U /* literal in cal_validate (wizard generator) */
#define CRANK_FIRE_LIMIT_TICKS 7500UL /* 6.0 ms: latest fire after a cranking charge start */
/* Overrun cut ends early when rpm would reach the exit rpm within this time
   at the measured fall rate; 10 ms units, zero = off. */
#define CAL_DFCO_PREDICT 0x978U
/* Fuel multiplier when the overrun cut ends, percent (0 = off, 101..200),
   decaying to neutral over this many engine cycles (1..64). */
#define CAL_DFCO_BOOST_PERCENT 0x979U
#define CAL_DFCO_BOOST_CYCLES 0x97AU
/* Idle feedback starts its target at engine rpm and decays to the table with
   this time constant; 10 ms units, zero = table target from the start. */
#define CAL_IDLE_TARGET_TAU 0x97BU
/* ---- 0xAB8..0xB2F: settings after the TU5JP ROM.
   All zero keeps the behaviour of firmware 0.0.9. */
#define CAL_TU5 0xAB8U /* CTL_* switches */
#define CTL_AFTERSTART_REVS 0x01U /* after-start from CAL_ASE_*, by revolutions */
#define CTL_CLOSED_SPARK 0x02U    /* own spark table on a closed throttle */
#define CTL_STFT_RAMP 0x04U       /* narrowband trim: jump and ramp by rpm */
/* Narrowband sensor check: drop time, 0.1 s (0 = no check), and the window
   around the bias voltage that counts as silent, 5 mV. ROM 0x18842 (10 s),
   0x15B44 (406 mV), 0x15B42 (601 mV). */
#define CAL_O2_DROP 0xAB9U
#define CAL_O2_SILENT_LOW 0xABAU
#define CAL_O2_SILENT_HIGH 0xABBU
#define O2_READY_MS 200UL      /* signal outside the window this long: ready */
#define O2_PLAUSIBLE_MV 1085U  /* ROM 0x15ADC; above it is not a sensor signal */
#define O2_HEAT_MS 60000UL     /* no activity fault before a cold sensor had this */
#define O2_FAULT_ENRICH 105U   /* percent: no activity fault above this enrichment */
/* Idle valve: lowest commanded position (ROM 0x10FAE: 5), and the integral
   gain that replaces 0x632 while rpm is more than this above target. */
#define CAL_IAC_MIN 0xABCU
#define CAL_IDLE_CLOSE_RPM 0xABDU
#define CAL_IDLE_CLOSE_KI 0xABEU
/* Longest pulse while cranking, ms; 0 = 25 as when running. */
#define CAL_CRANK_PULSE_MS 0xAC0U
#define CRANK_PULSE_LIMIT_MS 250U /* literal in cal_validate (wizard generator) */
/* Closed-throttle spark: floor and table as map 0x100, over rpm above the
   idle target; fade to and from the main table, 10 ms. */
#define CAL_CLOSED_SPARK_MIN 0xAC1U
#define CAL_CLOSED_SPARK_FADE 0xAC2U
#define CAL_CLOSED_SPARK_AXIS 0xAC4U
#define CAL_CLOSED_SPARK 0xAD4U
/* Wideband check: a reading that sticks at a plausible AFR. Trim that has
   moved this far (percent) while the reading stayed within the span (0.1 AFR)
   got no answer; during an overrun cut the reading must reach the lean limit
   (0.1 AFR) within the time (0.1 s). Percent or limit 0 = that check is off. */
#define CAL_WB_TRAVEL 0xADCU
#define CAL_WB_SPAN 0xADDU
#define CAL_WB_CUT_AFR 0xADEU
#define CAL_WB_CUT_TIME 0xADFU
#define WB_ANSWER_MS 3000UL /* exhaust transport and sensor lag at idle, with margin */
#define WB_STALE_TRIM 1U
#define WB_STALE_CUT 2U
/* Narrowband trim over rpm: ramp 0.1 %/s, jump 0.05 %, lockout 10 ms. */
#define CAL_STFT_AXIS 0xAE0U
#define CAL_STFT_RAMP 0xAF0U
#define CAL_STFT_JUMP 0xAF8U
#define CAL_STFT_LOCKOUT 0xB00U
/* After-start: extra fuel at the start, percent, and its decay, 0.01 % per
   revolution, both over the coolant temperature at the start. */
#define CAL_ASE_EXTRA 0xB10U
#define CAL_ASE_DECAY 0xB20U
#define CAL_TU5_END 0xB30U
#define DFCO_RATE_PERIOD_MS 100UL
#define IAC_HOME_STEPS_DEFAULT 250U
#define IAC_HOME_MS_PER_STEP 12U /* 10 ms step cadence plus scheduling margin */
/* OEM stepper timing (0x40FA6/0x41040): a step call every 5th ~1 ms ADC
   completion, every 4th after an opening step; reversal waits 5 calls. */
#define IAC_STEP_MS 5U
#define IAC_OPEN_STEP_MS 4U
#define IAC_REVERSE_MS 25U
/* OEM position re-sync (0x41258): 5 s at >= 120 rpm over target adds 5
   counts, at most 40 times (files 0x15AD2, 0x159F8, 0x10FB2, 0x10FB0). */
#define IAC_RESYNC_MS 5000UL
#define IAC_RESYNC_RPM 120
#define IAC_RESYNC_COUNTS 5U
#define IAC_RESYNC_LIMIT 40U
/* Geometry, units and sensor/equipment changes require a stopped engine. */
#define CFG_ALPHA_N 0x01U
#define CFG_STFT 0x20U
#define CFG_DFCO 0x02U
#define CFG_BOOST 0x10U
#define CFG_LAUNCH 0x04U
#define EQUIP_UPSTREAM_RELAY_HEATER 0x01U
#define EQUIP_DOWNSTREAM_RELAY_HEATER 0x02U

#define INH_SYNC 0x0001U
#define INH_CAL 0x0002U
#define INH_SENSOR 0x0004U
#define INH_STALE 0x0008U
#define INH_SERVICE 0x0010U
#define INH_DEADLINE 0x0020U
#define INH_POWER 0x0040U
#define INH_BOARD 0x0080U
#define INH_OUTPUT 0x0100U
/* Latching inhibits (cleared by reset, service_poll or the stall recovery
   in runtime.c). DEADLINE is a per-pass condition: the OEM has no timing
   latch, only its hardware watchdog. */
#define INH_LATCHED (INH_SERVICE | INH_OUTPUT | INH_BOARD)
/* DEADLINE is excluded: one late tick must not drop the fuel pump or the
   wideband heater supply (log nieuwedag.csv: pump off with the deadline). */
#define AUX_SHUTDOWN_INHIBITS (INH_CAL | INH_SERVICE | INH_POWER | INH_BOARD | INH_OUTPUT)
#define CAL_TRANSACTION_MS 5000UL
/* Check that last tripped INH_OUTPUT or INH_DEADLINE (Authority.trip_source,
   live frame version 5). Codes 1..3 latch INH_OUTPUT; 4..5 are DEADLINE. */
#define TRIP_NONE 0U
#define TRIP_COIL_REFUSED 1U     /* hal_coil_start refused a charge (board/arguments) */
#define TRIP_INJECTOR_REFUSED 2U /* hal_injector_start refused a pulse (board/arguments) */
#define TRIP_COIL_WATCHDOG 3U    /* coil watchdog repeated while running */
#define TRIP_TICK_GAP 4U         /* millisecond tick serviced > 3 ms late */
#define TRIP_FOREGROUND_GAP 5U   /* foreground pass gap > 50 ms */
/* Coil watchdog trips in a row on one coil while running before the latch. */
#define COIL_WATCHDOG_LATCH 3U
/* Stall recovery: a remaining latch clears after this long without crank
   edges, at most LATCH_CLEARS_PER_KEY times per key cycle. */
#define LATCH_CLEAR_QUIET_MS 1000UL
#define LATCH_CLEARS_PER_KEY 3U
/* Largest injector pulse a pair start accepts (hal_injector_start takes up
   to 31250 ticks = 25 ms); a longer one is clamped and counted. Only a
   cranking plan with long_ticks may exceed it (CAL_CRANK_PULSE_MS): the end
   compare then lets whole T7 rounds (52 ms) pass first. */
#define INJECTOR_MAX_TICKS 31000U
#define INJECTOR_SHORT_TICKS 31250U
#define INJECTOR_LONG_TICKS 312500UL /* CRANK_PULSE_LIMIT_MS */
#define CUT_REV 0x0001U
#define CUT_DFCO 0x0002U
#define CUT_FLOOD 0x0004U
#define CUT_LAUNCH 0x0008U
#define CUT_BOOST 0x0010U
#define QUALITY_VALID 1U
#define QUALITY_STALE 2U
#define QUALITY_RANGE 4U
#define QUALITY_CONFIG 8U
#define ENGINE_STOPPED 0U
#define ENGINE_CRANKING 1U
#define ENGINE_RUNNING 2U
#define ROT_UNSYNCED 0U
#define ROT_ACQUIRING 1U
#define ROT_VALID 2U
#define IAC_UNKNOWN 0U
#define IAC_HOMING 1U
#define IAC_READY 2U
#define IAC_FAULT 3U
/* A latched driver fault is retried after IAC_RETRY_MS, then at most once per
   IAC_RETRY_SPACING_MS, so one disturbance cannot freeze idle control. */
#define IAC_RETRY_MS 200UL
#define IAC_RETRY_SPACING_MS 10000UL
/* Cause of the most recent counted synchronization loss (Rotation.loss_reason). */
#define ROT_LOSS_NONE 0U
#define ROT_LOSS_GAP_EARLY 1U     /* gap before tooth 57 */
#define ROT_LOSS_GAP_MISSING 2U   /* tooth 58 without a gap */
#define ROT_LOSS_IRREGULAR 3U     /* tooth interval outside 0.6..1.8 of the previous */
#define ROT_LOSS_NOISE 4U         /* rejected short edge: < 100 ticks or < half a tooth */
#define ROT_LOSS_CAPTURE 5U       /* counted edge without a capture (two edges in one latency) */
#define ROT_LOSS_CAPTURE_FAULT 6U /* capture hardware fault */
#define IDLE_UNAVAILABLE 0U
#define IDLE_CRANK 1U
#define IDLE_CATCH 2U
#define IDLE_FEEDBACK 3U
#define IDLE_RETURN 4U
#define IDLE_OFF 5U

typedef struct {
    u16 raw, result; /* Preserve the captured ADDAT word for native diagnostics. */
    u32 stamp;
    u16 generation;
    u8 seen;
} AdcSample;
typedef struct {
    s16 value;
    u8 quality;
} Sensor;
typedef struct {
    Sensor tps, map, clt, iat, battery, oxygen;
    u16 filtered[16], generation[16];
    u8 seeded[16];
    u16 speed_kph, oxygen_mv, afr10;
    u8 vss_valid, wideband_ready;
    u32 stamp;
    /* Last conversion of coolant [0] and intake air [1]: see temperature(). */
    u16 ntc_raw[2], ntc_generation[2];
    s16 ntc_value[2];
    u8 ntc_seen[2];
} Sensors;
typedef struct {
    volatile u32 last, normal, revolution, gap_stamp, losses;
    volatile u32 older; /* acquisition: the interval before `normal` */
    volatile u16 rpm, epoch, cycle;
    /* Last timed half turn in 1.6 us (0 = none, or under about 286 rpm) and
       the epoch it was timed in. */
    volatile u16 half, half_epoch;
    volatile u8 state, tooth, seen, have_gap;
    volatile u8 loss_reason, loss_tooth; /* last counted loss: ROT_LOSS_*, tooth at loss */
} Rotation;
typedef struct {
    volatile u16 generation, epoch, fuel_cut, spark_cut;
    volatile u16 pulse_us, requested_us, dwell_us, rpm, injection_phase10, max_age_ms;
    volatile s16 advance10, trigger10;
    volatile u8 soft_fuel, soft_spark, dwell_feedback;
    volatile u32 stamp;
    /* Cranking pulse over 25 ms in 0.8 us ticks, else 0; pulse_us then
       saturates at 65535 and is telemetry only. */
    volatile u32 long_ticks;
} EnginePlan;
typedef struct {
    volatile u16 inhibits, epoch;
    volatile u32 faults, first_time;
    volatile u16 first_reason;
    EnginePlan plan;
    volatile u8 injector_active[4], coil_active[2];
    volatile u16 coil_epoch[2], fuel_accumulator[2], spark_accumulator[2];
    volatile u16 feedback_missing[2], feedback_invalid[2], late_events;
    volatile s16 feedback_correction[2];
    volatile u8 spark_draining;
    /* Per-event output faults handled without a latch (saturating), the
       last trip check (TRIP_*), consecutive coil watchdog trips while
       running and stall recoveries in this key cycle. */
    volatile u16 coil_timeouts, injector_clamps;
    volatile u8 trip_source, coil_timeout_run[2], latch_clears;
    /* Bumped by every write of inhibits, epoch or plan (safety.c). An
       injector ticket prepared under one generation is valid only in it. */
    volatile u16 generation;
} Authority;
/* injector_admit split around the critical section: the plan-derived checks
   run before hal_lock, the lock only re-validates and starts the pair. */
typedef struct {
    u32 ticks;
    u16 generation;
    u8 ok;
} InjectorTicket;
typedef struct {
    u8 bytes[2][CAL_SIZE];
    u8 active, staging, valid, dirty;
    u16 generation, error_offset;
    /* Live map-cell writes (protocol 32). They leave generation unchanged:
       generation restarts wideband warm-up, disarms launch and aborts saves. */
    u16 live_edits;
    u32 touched_at;
} Calibration;
typedef struct {
    u8 mode, rev_limited, dfco, launch, fan, pump, gauge, boost;
    u8 fan_request, fan_waiting, throttle_closed;
    u16 fan_target, idle_fan_steps;
    u32 fan_at;
    u8 warmup, target_afr, idle_mode;
    u16 afterstart; /* percent */
    u16 ve; /* Running or cranking VE percentage. */
    u32 qualify_at, running_at, dfco_at, prime_until, last_control, last_trim;
    u8 qualifying, dfco_waiting, key_on, previous_key, trim_enabled, ae_seeded;
    u16 ae_percent, ae_peak, previous_tps, idle_target, idle_position;
    u32 ae_at, ae_qualify_at, idle_step_at;
    u8 ae_qualifying, rich, lambda_type;
    s16 tps_rate, idle_spark10;
    s32 trim_q16, idle_integral;
    u16 applied_trim, previous_generation;
    /* Map cell of the last fuel plan: axis index and fraction (0..256). */
    u8 cell_rpm, cell_load;
    u16 cell_rpm_fraction, cell_load_fraction;
    /* Last in-deadband idle integral without fan demand, and the floor it
       sets while the fan is requested so feedback cannot trim the preload. */
    s32 idle_settled_integral, idle_fan_floor;
    u8 idle_settled_valid, idle_fan_floor_valid;
    /* Running sync loss awaiting recovery (CAL_SYNC_RECOVERY_MS). */
    u8 sync_recovering;
    u32 sync_lost_at;
    /* Cranking re-entered from an established RUNNING engine (rpm dip). */
    u8 dip_recovering;
    /* The plan computed by the last control pass, published or not, for the
       live frame: an inhibit refuses publication, which froze these fields. */
    u16 plan_pulse_us;
    s16 plan_advance10;
    u16 plan_fuel_cut, plan_spark_cut;
    /* Idle: RPM 100 ms ago for the falling test, and the stall recovery's
       quiet period (no crank activity since latch_quiet_at). */
    u16 idle_rpm_ref, latch_activity;
    u32 idle_rpm_at, latch_quiet_at;
    u8 idle_falling;
    /* Overrun: measured rpm fall rate (rpm/s), early-end latch, and the fuel
       boost after the cut (mrev = 1/1000 revolution since it started). */
    u8 dfco_predicted, dfco_boost;
    u16 dfco_rpm_ref, dfco_fall_rate, dfco_boost_q8;
    u32 dfco_rate_at, dfco_boost_at, dfco_boost_mrev;
    u32 trim_overrun_at; /* last control pass with the overrun cut active */
    u8 trim_overrun;     /* overrun cut active, or within the hold after it */
    /* Idle feedback target while decaying from entry rpm, rpm Q8; 0 = table. */
    s32 idle_decay_q8;
    /* Narrowband sensor check: oxygen_at is the last time the signal agreed
       with oxygen_ready; oxygen_known = was ready since the engine started.
       trim_allowed = every trim condition except the sensor itself. */
    u8 oxygen_ready, oxygen_known, trim_allowed;
    u32 oxygen_at;
    /* Wideband check: WB_STALE_* verdicts, the readings and the trim since
       wideband_since, and the last pass without the overrun cut. */
    u8 wideband_stale, wideband_seeded;
    u16 wideband_low, wideband_high;
    s32 wideband_trim;
    u32 wideband_since, wideband_cut_at;
    u32 trim_switch_at; /* last accepted lean/rich switch (CTL_STFT_RAMP) */
    u16 trim_remainder;
    /* After-start by revolutions: start it belongs to, coolant then, and the
       remaining share of the extra fuel, 2^24 = all. */
    u8 ase_seen;
    s16 ase_clt;
    u32 ase_start, ase_at, ase_mrev, ase_left;
    /* Weight of the closed-throttle spark table, 0..256. */
    u16 closed_spark;
    u32 closed_spark_at;
} Controls;
typedef struct {
    u8 state, phase, previous_active, open_count, fault, response, pending;
    u8 off_pending, holding;
    u16 position, target, remaining;
    u32 deadline, next_step, fault_count;
    /* Recovery telemetry: last_fault survives recovery until reset. */
    u8 last_fault, retry_armed, retries;
    u32 retry_at, retried_at;
    /* Reversal wait: direction of the last step (1 open, 2 close). */
    u8 last_direction, resyncs;
    u32 reverse_at, resync_since;
} Iac;
typedef struct {
    volatile u8 ring[128], head, tail, overflow;
    u8 packet[40], used, length, checksum, state;
    u32 started;
    u8 tx[132];
    u16 tx_length; /* reply waiting for the transmitter */
    u32 rejected, dropped;
    u8 job, step; /* stepped calibration transaction in progress */
    u8 update;    /* command 01 accepted: enter the update handler after the reply */
    u32 update_at;
    /* Baud rate (stream_format.h RATE_xxx): in use, and accepted but not yet
       applied. Past rate_until without a valid request, 19531 returns. */
    u8 rate, rate_next;
    u32 rate_until;
} Protocol;
/* Buffers the PEC can reach (segment 0). The C167's own 2 KB XRAM at E000
   holds them: no external bus cycles, and iRAM is full. Startup does not
   clear it; board_init and stream_init set what matters. */
#define STREAM_RING 1536U
#define STREAM_SENDING 1U
#define STREAM_LAST 2U /* sending up to `limit`, then the host's turn */
typedef struct {
    /* STREAM_DELTA_SLOTS each: sent with the previous record, and current.
       encode() relies on `now` directly following `last`. */
    u16 last[39], now[39], mask;
    u16 head, tail, sent, wrap, limit, generation;
    u8 open, turn, slot, skipped;
    u32 turn_until, close_at, sampled_at;
    u8 ring[STREAM_RING + 78U];
} StreamState;
#define UART_RX_RING 64U
typedef struct {
    u8 rx[UART_RX_RING], tx[132];
    StreamState stream;
} FastRam;
typedef char check_fast_ram[(sizeof(FastRam) <= 2048) ? 1 : -1];
#ifdef __C166__
#define fast_ram (*(FastRam SYSTEM_RAM *)0xE000)
#else
extern FastRam fast_ram;
#endif
typedef struct {
    u8 phase, slot, active_slot, valid, header[32], verify[32];
    u16 offset, crc, generation;
    u32 sequence, deadline;
    u8 result;
} Storage;
typedef struct {
    u16 live[128];
    u8 support[128]; /* 0=pending, 1=producer verified, 2=full parity verified */
    u8 mil_steady, mil_flashing_requested, mil_output, mil_flash_active;
    u32 mil_flash_at;
} Diagnostics;
typedef struct {
    Calibration cal;
    volatile AdcSample adc[16];
    Sensors sensors;
    Rotation rotation;
    Authority authority;
    Controls control;
    Iac iac;
    Protocol protocol;
    Storage storage;
    const void *storage_owner; /* Foreground journal lease; reset clears it. */
    Diagnostics diagnostics;
    volatile u32 milliseconds, foreground_stamp;
    volatile u16 vss_count;
    u16 vss_previous;
    u32 vss_stamp, watchdog_stamp;
    volatile u32 vss_edge_stamp;
    u8 board_released;
    volatile u8 service, key_input, wideband_input;
    /* Service session: engine stayed stopped/unsynced throughout. */
    u8 service_clean;
} Ecu;
extern Ecu ecu;
/* Worst observed timing since boot or the last protocol 2F reset. Bench
   evidence for CPU headroom on the actual ECU (simulation cannot establish
   external bus timing). u16 fields saturate at 65535. */
typedef struct {
    volatile u16 pass_max_ms, interval_max_ms, tick_max_ms, plan_age_max_ms;
    volatile u16 capture_overruns;
    /* Counter/capture mismatches recovered by resynchronization. */
    volatile u16 capture_resyncs;
    /* First capture failure only, published by level 14 with reason last.
       Read-only until reset; ordinary timing reports retain their wire format. */
    volatile u16 capture_reason, capture_counter, capture_expected;
    volatile u16 capture_last, capture_latest, capture_irq, capture_pec, capture_dest;
    volatile u16 capture_words[30]; /* the failed block, unused words 0 */
    volatile u8 capture_head, capture_tail, capture_next, capture_count;
    volatile u8 seen;
    /* Events the OEM crank path absorbs without a sync loss: [0] block ends
       where T0 and the PEC count differed by one and T0 was re-sampled (the
       ROM never compares them), [1] gaps found one tooth off, which moved the
       block boundary (68678, 9BB4/9BAC). Saturate at 65535. */
    volatile u16 capture_repairs[2];
} TimingHealth;
extern TimingHealth timing_health;

/* HAL: calls are bounded; critical enter/leave preserves the prior state. On
   the C167 hal_lock raises the CPU level to 14; crank capture stays at 15.
   Engine hardware writes below are made only with interrupts masked. */
u16 hal_lock(void) SHARED;
void hal_unlock(u16 state) SHARED;
void hal_cancel_all(void) SHARED;
void hal_cancel_fuel(void) SHARED;
/* Disarm injector starts not yet begun; open pulses end at their compare. */
void hal_revoke_fuel(void) SHARED;
void hal_cancel_spark(void) SHARED;
void hal_revoke_spark(u8 lost_angle) SHARED;
u8 hal_injector_start(u8 channel, u32 ticks) SHARED; /* 0=fault, 1=started, 2=late skip */
u8 hal_coil_start(u8 channel, u16 ticks) SHARED; /* 0=fault, 1=started, 2=late/revoked skip */
void hal_coil_off(u8 channel) SHARED;
void hal_injector_off(u8 channel) SHARED;
/* 1 only when every coil and injector pin is off and no output compare is armed. */
u8 hal_outputs_off(void) SHARED;
/* Counts crank capture interrupts; it does not change while the crank is still. */
u16 hal_crank_activity(void) SHARED;
/* A plan was just published: the next segment pass uses its advance. */
void hal_plan_published(void);
void hal_phase_arm(void) SHARED;
void hal_phase_disarm(void) SHARED;
void hal_aux(u8 pump, u8 fan, u8 boost, u8 gauge, u8 heaters, u8 mil);
u8 hal_iac_transfer(u8 command, u8 *response);
u8 hal_iac_hold_start(u8 high_command);
u8 hal_iac_hold_fault(void);
u8 hal_iac_hold_response(void);
u8 hal_iac_hold_reset(void);
u8 hal_eeprom_read(u16 address, u8 *bytes, u8 length);
u8 hal_eeprom_write(u16 address, const u8 *bytes, u8 length);
u8 hal_eeprom_busy(void); /* 0=ready, 1=busy, 2=bus failure */
void hal_watchdog_service(void);
/* Serial line: whole blocks by PEC, no interrupt per byte. Blocks must lie
   in fast_ram and stay unchanged until hal_uart_ready. The receiver is off
   while a block goes out, so its echo on the single wire is never seen. */
#define HAL_UART_BLOCK 255U
void hal_uart_write(u8 SYSTEM_RAM *bytes, u16 count);
void hal_uart_drain(void); /* pass received bytes to protocol_receive */
void hal_uart_rate(u8 reload);
/* Enter the RAM firmware-update handler; returns only if it cannot start. */
void hal_firmware_update(void);
u8 hal_uart_ready(void);

u16 get16(const u8 *p);
void put16(u8 *p, u16 value);
u32 get32(const u8 *p);
void put32(u8 *p, u32 value);
s32 clamp32(s32 value, s32 low, s32 high);
u32 scale32(u32 value, u16 multiplier, u16 divisor);
u16 us_ticks(u16 us) SHARED;
u16 crc16(u16 crc, const u8 *p, u16 count);
s16 lerp(s16 a, s16 b, u16 fraction);
u16 axis_fraction(const u8 *axis, u8 n, s16 x, u8 signed_axis, u8 *index);
typedef struct {
    u8 index;
    u16 fraction;
} AxisAt;
void axis_at(const u8 *axis, u8 n, s16 x, u8 signed_axis, AxisAt *at);
u16 table1_at(const u8 *cal, u16 offset, const AxisAt *temperature, u8 wide);
u8 table2_at(const u8 *cal, u16 offset, const AxisAt *rpm, const AxisAt *load);
u16 table1(const u8 *cal, u16 offset, s16 temperature, u8 wide);
u8 table2(const u8 *cal, u16 offset, u16 rpm, u16 load, u16 load_axis);
u16 voltage_table(const u8 *cal, u16 offset, u16 millivolts);

void cal_init(void);
u8 cal_validate(const u8 *bytes, u16 *error);
u8 cal_begin(void);
u8 cal_write(u16 offset, const u8 *bytes, u8 count);
u8 cal_commit(u8 stopped);
u8 cal_commit_check(void);
u8 cal_commit_apply(u8 stopped);
void cal_abort(void);
u8 cal_live_write(u16 offset, const u8 *bytes, u8 count);
void cal_poll(u32 now);
void cal_example(u8 *bytes); /* test/recovery template, never auto-enabled */
const u8 *cal_active(void);
void sensors_update(u32 now);
void adc_publish(u16 result, u32 now) SHARED;
/* Returns one only for a newly accepted, synchronized tooth. */
u8 rotation_edge(u32 capture_ticks) SHARED;
/* end: tooth this half-turn block is aligned to end on (1 or 31), or
   ROT_NO_BOUNDARY for a block without an asserted phase. *shift receives the
   OEM boundary correction for the block in flight: +1, -1 or 0. */
#define ROT_NO_BOUNDARY 0xFFU
u8 rotation_block(volatile u16 SYSTEM_RAM *cap, u8 count, u32 last_stamp, u8 eligible, u8 end,
                  u32 *fastest, s8 *shift) SHARED;
void rotation_snapshot(Rotation *out);
u16 rotation_half_rpm(const Rotation *r);
void safety_inhibit(u16 reason, u32 now) SHARED;
void safety_trip(u16 reason, u8 source, u32 now) SHARED;
void coil_timeout(u8 channel) SHARED;
void latch_poll(u32 now);
void safety_conditions(u16 reasons, u32 now);
u8 safety_aux_permitted(void) SHARED;
u8 safety_publish(const EnginePlan *plan) SHARED;
u8 injector_admit(u8 pair) SHARED;
u8 injector_prepare(InjectorTicket *ticket) SHARED;
u8 injector_commit(u8 pair, const InjectorTicket *ticket) SHARED;
u8 coil_admit(u8 channel, u16 epoch, u16 dwell_us) SHARED;
void injector_done(u8 channel) SHARED;
void coil_done(u8 channel) SHARED;
void ecu_init(u8 board_released);
void ecu_tick(void) SHARED;
void ecu_tick_elapsed(u16 elapsed_ms) SHARED;
void ecu_poll(void);
void controls_update(u32 now, const Rotation *rotation);
void iac_home(u32 now);
void iac_service(u32 now);
void iac_resync(u32 now, u8 qualified);
void iac_disable(void);
void protocol_receive(u8 byte) SHARED;
void protocol_poll(u32 now);
void protocol_service(u32 now, u8 steps);
void protocol_flush(void);
void storage_load(void);
/* Foreground/boot only. A lease spans a complete journal transaction, including
   EEPROM internal write time. It is separate from the per-transfer SSC lease. */
u8 storage_claim(const void *owner);
void storage_release(const void *owner);
u8 storage_save(u32 now);
void storage_poll(u32 now);
u8 service_enter(u32 now);
void service_poll(u32 now);
u16 dtc_report_word(u8 event, u8 subtype);
#define DTC_INGEST_NEW 1U
#define DTC_INGEST_CLEAR 2U
#define DTC_INGEST_COMPLETE 4U
#define DTC_INGEST_SUBTYPE 8U
u8 dtc_ingest_action(u16 previous, u16 descriptor);
#endif
