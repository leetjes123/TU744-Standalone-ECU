#include "control.h"
#include "lifecycle.h"
/* A cold, broken or disconnected narrowband rests at the bias voltage, which
   the trim would read as one side for ever. As on the ROM (0x44FE0, 0x44CBE)
   the sensor counts once its signal has left the window around the bias, and
   keeps counting until it has stayed inside for the drop time. */
static void oxygen_check(u32 now, const u8 *c) {
    Controls *s = &ecu.control;
    u16 mv = ecu.sensors.oxygen_mv;
    u8 silent;
    if (s->mode == ENGINE_STOPPED)
        s->oxygen_known = 0;
    if (c[0x600] || !c[CAL_O2_DROP]) {
        s->oxygen_ready = 1;
        s->oxygen_at = now;
        return;
    }
    if (s->mode == ENGINE_STOPPED || ecu.sensors.oxygen.quality != QUALITY_VALID) {
        s->oxygen_ready = 0;
        s->oxygen_at = now;
        return;
    }
    silent = (u8)((mv > (u16)c[CAL_O2_SILENT_LOW] * 5U && mv < (u16)c[CAL_O2_SILENT_HIGH] * 5U) ||
                  mv > O2_PLAUSIBLE_MV);
    if (silent != s->oxygen_ready)
        s->oxygen_at = now; /* the signal agrees with the present verdict */
    else if (now - s->oxygen_at >= (s->oxygen_ready ? (u32)c[CAL_O2_DROP] * 100UL : O2_READY_MS)) {
        s->oxygen_ready ^= 1U;
        s->oxygen_at = now;
    }
    if (s->oxygen_ready)
        s->oxygen_known = 1;
}
/* A wideband may rightly rest at one value, so silence proves nothing. It is
   stuck when the trim keeps pushing the same way and the reading does not
   answer, or when it does not go lean while the overrun cut pumps air. Each
   verdict is cleared by keeping only the other one. */
static void wideband_check(u32 now, const u8 *c) {
    Controls *s = &ecu.control;
    u16 afr = ecu.sensors.afr10;
    s32 error, travel;
    u8 usable;
    if (!c[0x600] || !s->key_on)
        s->wideband_stale = 0;
    if (!c[0x600]) {
        s->wideband_seeded = 0;
        s->wideband_cut_at = now;
        return;
    }
    usable = (u8)(s->mode == ENGINE_RUNNING && ecu.sensors.oxygen.quality == QUALITY_VALID &&
                  ecu.sensors.wideband_ready);
    if (!c[CAL_WB_CUT_AFR])
        s->wideband_stale &= WB_STALE_TRIM;
    if (!c[CAL_WB_CUT_AFR] || !s->dfco || s->mode != ENGINE_RUNNING)
        s->wideband_cut_at = now;
    else if (afr >= c[CAL_WB_CUT_AFR]) {
        /* Also at the end stop, which counts as out of range. */
        s->wideband_stale &= WB_STALE_TRIM;
        s->oxygen_known = 1;
    } else if (!usable)
        s->wideband_cut_at = now;
    else if (now - s->wideband_cut_at >= (u32)c[CAL_WB_CUT_TIME] * 100UL)
        s->wideband_stale |= WB_STALE_CUT;
    if (!c[CAL_WB_TRAVEL] || !(c[0x5D4] & CFG_STFT))
        s->wideband_stale &= WB_STALE_CUT;
    if (!c[CAL_WB_TRAVEL] || !(c[0x5D4] & CFG_STFT) || !usable)
        s->wideband_seeded = 0;
    else {
        if (s->wideband_seeded) {
            if (afr < s->wideband_low)
                s->wideband_low = afr;
            if (afr > s->wideband_high)
                s->wideband_high = afr;
            if (s->wideband_high - s->wideband_low > c[CAL_WB_SPAN]) {
                s->wideband_stale &= WB_STALE_CUT; /* it moves */
                s->oxygen_known = 1;
                s->wideband_seeded = 0;
            } else if (!(s->wideband_stale & WB_STALE_TRIM)) {
                /* On target the trim rests, and slow drift that a working loop
                   follows would add up: count one correction at a time. */
                error = (s32)afr - s->target_afr;
                travel = s->trim_q16 - s->wideband_trim;
                if (error < 0) error = -error;
                if (travel < 0) travel = -travel;
                if (error <= c[0x8C1])
                    s->wideband_seeded = 0;
                else if (travel * 25L >= (s32)c[CAL_WB_TRAVEL] * 16384L &&
                         now - s->wideband_since >= WB_ANSWER_MS) {
                    s->wideband_stale |= WB_STALE_TRIM;
                    s->wideband_seeded = 0;
                }
            }
        }
        if (!s->wideband_seeded) {
            s->wideband_seeded = 1;
            s->wideband_low = s->wideband_high = afr;
            s->wideband_trim = s->trim_q16;
            s->wideband_since = now;
        }
    }
    if (s->wideband_stale)
        s->oxygen_ready = 0;
}
/* Trim change of the ROM's narrowband loop (0x45B82): one jump at an accepted
   switch, then a slow ramp the same way. Further switches are ignored until
   the lockout ends; the ramp goes on. */
static s32 ramp_delta(u32 now, u16 elapsed, u8 rich, u16 rpm, const u8 *c) {
    Controls *s = &ecu.control;
    AxisAt at;
    u32 ramp;
    s32 jump = 0;
    axis_at(c + CAL_STFT_AXIS, 8, (s16)rpm, 0, &at);
    if (!s->trim_enabled) {
        /* (Re)start: ramp the way the sensor points, without a jump. */
        s->rich = rich;
        s->trim_remainder = 0;
        s->trim_switch_at = now - 10000UL;
    } else if (rich != s->rich &&
               now - s->trim_switch_at >= (u32)table1_at(c, CAL_STFT_LOCKOUT, &at, 0) * 10UL) {
        s->rich = rich;
        s->trim_switch_at = now;
        jump = (s32)table1_at(c, CAL_STFT_JUMP, &at, 0) * 32768L / 1000L; /* 0.05 % */
    }
    /* 0.1 %/s x ms, in 1/65536: x 65536 / 10^6 = x 1024 / 15625. The
       remainder is kept, or a 10 ms step would lose slow ramps. */
    ramp = (u32)table1_at(c, CAL_STFT_RAMP, &at, 0) * elapsed * 1024UL + s->trim_remainder;
    s->trim_remainder = (u16)(ramp % 15625UL);
    jump += (s32)(ramp / 15625UL);
    return s->rich ? -jump : jump;
}
void lambda_update(u32 now, const u8 *c, const EnginePlan *p) {
    Controls *s = &ecu.control;
    Sensors *in = &ecu.sensors;
    s32 delta, low, high, error, step;
    u32 elapsed;
    u8 eligible, ramp, rich;
    oxygen_check(now, c);
    wideband_check(now, c);
    s->trim_allowed = 0;
    if (!(c[0x5D4] & CFG_STFT)) {
        /* Explicit disable clears the integrator as well as its application.
           Re-enabling starts neutral, without restoring an old correction. */
        s->trim_q16 = 65536L;
        s->applied_trim = 1024;
        s->trim_enabled = 0;
        s->last_trim = now;
        return;
    }
    low = (s32)c[0x732] * 512L;
    high = (s32)c[0x731] * 512L;
    if (s->lambda_type != c[0x600]) {
        s->trim_q16 = 65536L;
        s->lambda_type = c[0x600];
        s->last_trim = now;
    }
    if (s->trim_q16 < low || s->trim_q16 > high)
        s->wideband_seeded = 0; /* new limits: this step is not trim travel */
    s->trim_q16 = clamp32(s->trim_q16, low, high); /* clamp even during deadband/inhibit */
    ramp = (u8)(!c[0x600] && (c[CAL_TU5] & CTL_STFT_RAMP));
    /* After-start by revolutions decays exponentially, as on the ROM, and like
       there its tail does not hold the trim back. */
    eligible =
        (u8)((c[0x5D4] & CFG_STFT) && s->mode == ENGINE_RUNNING &&
             now - s->running_at >= (u32)c[0x8C7] * 1000UL &&
             in->clt.quality == QUALITY_VALID && in->tps.quality == QUALITY_VALID &&
             in->clt.value >= (s8)c[0x7BE] && p->rpm >= get16(c + 0x7BA) &&
             p->rpm <= get16(c + 0x7BC) && (!c[0x7BF] || in->tps.value <= (s16)c[0x7BF] * 10) &&
             !p->fuel_cut && !p->spark_cut && !p->soft_fuel && !p->soft_spark && s->ae_percent == 100U &&
             (s->afterstart == 100U || (c[CAL_TU5] & CTL_AFTERSTART_REVS)) && !s->dfco_boost && !vehicle.antilag);
    /* Overrun fuel cut (the DFCO flag): no trim while it is active and for
       STFT_OVERRUN_HOLD_MS after it, while the sensor still reads the air of
       the cut and ramped the trim up. The correction is held, not reset. */
    if (s->dfco) {
        s->trim_overrun = 1;
        s->trim_overrun_at = now;
    } else if (s->trim_overrun && now - s->trim_overrun_at >= STFT_OVERRUN_HOLD_MS)
        s->trim_overrun = 0;
    eligible = (u8)(eligible && !s->trim_overrun);
    if (!c[0x600])
        eligible = (u8)(eligible && s->target_afr >= c[0x8C8] && s->target_afr <= c[0x8C9]);
    /* Everything but the sensor: the condition of its activity fault, which
       has to keep counting while a silent sensor stops the trim. */
    s->trim_allowed = eligible;
    eligible = (u8)(eligible && in->oxygen.quality == QUALITY_VALID && s->oxygen_ready &&
                    (!c[0x600] || (in->wideband_ready && in->afr10 > 0)));
    if (!eligible) {
        /* Neutral application on every disable. History is reset for invalid
           feedback/start; short AE interruptions hold the bounded controller. */
        if (in->oxygen.quality != QUALITY_VALID || s->mode != ENGINE_RUNNING || !s->oxygen_ready ||
            (!in->wideband_ready && c[0x600]))
            s->trim_q16 = 65536L;
        s->applied_trim = 1024;
        s->trim_enabled = 0;
        s->last_trim = now;
        return;
    }
    elapsed = now - s->last_trim;
    if (ramp || elapsed >= (u32)c[0x730] * 10UL) {
        if (elapsed > 2000UL)
            elapsed = 2000UL;
        if (c[0x600]) {
            error = (s32)in->afr10 - s->target_afr;
            if (error < 0 ? -error <= c[0x8C1] : error <= c[0x8C1])
                error = 0;
            /* Incremental integral of relative lambda error, gain per second.
               Scale before elapsed multiplication to remain within signed32. */
            delta = error * 65536L / (s->target_afr ? s->target_afr : 1);
            delta = delta * get16(c + CAL_STFT_KI) / 1000L;
            delta = delta * (s32)elapsed / 1000L;
            if (c[0x8CD]) {
                step = (s32)c[0x8CD] * 512L;
                delta = clamp32(delta, -step, step);
            }
        } else {
            rich = s->rich;
            if (in->oxygen_mv < (u16)c[0x8C3] * 5U)
                rich = 0;
            else if (in->oxygen_mv > (u16)c[0x8C4] * 5U)
                rich = 1;
            if (ramp)
                delta = ramp_delta(now, (u16)elapsed, rich, p->rpm, c);
            else {
                s->rich = rich;
                delta = (s32)c[0x8C2] * 512L;
                if (rich)
                    delta = -delta;
            }
        }
        s->trim_q16 = clamp32(s->trim_q16 + delta, low, high);
        s->last_trim = now;
    }
    s->applied_trim = (u16)(s->trim_q16 / 64L);
    s->trim_enabled = 1;
}
