#include "control.h"
#include "lifecycle.h"
void engine_state_update(u32 now, const Rotation *r, const u8 *c) {
    Controls *s = &ecu.control;
    u16 window;
    /* Shared, undebounced no-load decision, including invalid-TPS rejection. */
    s->throttle_closed = (u8)(ecu.sensors.tps.quality == QUALITY_VALID &&
                             ecu.sensors.tps.value <= (s16)c[0x5E6] * 10);
    /* Both DFCO and idle use this cycle's coolant-dependent target. */
    s->idle_target = table1(c, 0x4D0, ecu.sensors.clt.value, 1);
    window = get16(c + CAL_SYNC_RECOVERY_MS);
    if (s->sync_recovering && (!s->key_on || now - s->sync_lost_at > window))
        s->sync_recovering = 0;
    if (!s->key_on || r->state != ROT_VALID) {
        if (s->key_on && window && s->mode == ENGINE_RUNNING) {
            s->sync_recovering = 1;
            s->sync_lost_at = now;
        }
        s->mode = ENGINE_STOPPED;
        s->qualifying = 0;
        s->dip_recovering = 0;
        if (!s->sync_recovering)
            s->running_at = now;
        return;
    }
    if (s->sync_recovering) {
        /* Brief running sync loss: no cranking VE/advance, no new start. */
        s->sync_recovering = 0;
        if (s->mode == ENGINE_STOPPED)
            s->mode = ENGINE_RUNNING;
    }
    if (s->mode == ENGINE_STOPPED)
        s->mode = ENGINE_CRANKING;
    if (s->mode == ENGINE_RUNNING && r->rpm < get16(c + CAL_CRANK_RPM)) {
        /* A dip of an established engine that keeps sync is not a new start:
           cranking fuel and advance help it catch, but it returns to RUNNING
           as soon as it is back at the running threshold, with its original
           start time (no second after-start or start-catch). */
        s->dip_recovering = (u8)(now - s->running_at >= ENGINE_DIP_RUN_MS);
        s->mode = ENGINE_CRANKING;
        s->qualifying = 0;
    }
    if (s->mode == ENGINE_CRANKING) {
        if (r->rpm >= get16(c + CAL_RUN_RPM)) {
            if (!s->qualifying) {
                s->qualifying = 1;
                s->qualify_at = now;
            }
            /* Qualification rejects a brief cranking spike. At twice the
               threshold the engine is plainly running: stop cranking fuel
               now instead of carrying it through the start flare. */
            if (s->dip_recovering) {
                s->mode = ENGINE_RUNNING;
                s->qualifying = s->dip_recovering = 0;
            } else if (now - s->qualify_at >= get16(c + CAL_RUN_MS) ||
                       (u32)r->rpm >= 2UL * get16(c + CAL_RUN_RPM)) {
                s->mode = ENGINE_RUNNING;
                s->running_at = now;
                s->qualifying = 0;
            }
        } else
            s->qualifying = 0;
    }
}
void limits_update(u32 now, const Rotation *r, const u8 *c, EnginePlan *p) {
    Controls *s = &ecu.control;
    Sensors *in = &ecu.sensors;
    u16 threshold, exit_rpm;
    s16 min_clt;
    u32 fall;
    u8 method, eligible, predicted, was_cut;
    p->fuel_cut = p->spark_cut = 0;
    p->soft_fuel = p->soft_spark = 0;
    if (r->rpm >= get16(c + 0x5DB))
        s->rev_limited = 1;
    else if (r->rpm <= get16(c + 0x5DD))
        s->rev_limited = 0;
    method = (u8)((c[0x7B4] >> 1) & 3U);
    if (s->rev_limited) {
        if (method != 2)
            p->fuel_cut |= CUT_REV;
        if (method != 1)
            p->spark_cut |= CUT_REV;
    }
    threshold = get16(c + 0x7B5);
    if ((c[0x7B4] & 1U) && threshold && r->rpm >= threshold) {
        u16 pct = (u16)((u32)(r->rpm - threshold) * c[0x7B7] / (get16(c + 0x5DB) - threshold));
        if (pct > 100)
            pct = 100;
        if (method != 2)
            p->soft_fuel = (u8)pct;
        if (method != 1)
            p->soft_spark = (u8)pct;
    }
    vehicle.main_soft_fuel = p->soft_fuel;
    vehicle.launch_soft = 0;
    s->launch = (u8)(launch_permitted(now) && in->tps.value >= (s16)c[0x8C5] * 10 &&
                     s->mode == ENGINE_RUNNING);
    if (s->launch && r->rpm >= get16(c + 0x5E7)) {
        method = (u8)((c[0x7B4] >> 4) & 3U);
        if (method != 2)
            p->fuel_cut |= CUT_LAUNCH;
        if (method != 1)
            p->spark_cut |= CUT_LAUNCH;
    }
    threshold = get16(c + CAL_LAUNCH_SOFT_RPM);
    if (s->launch && (c[0x7B4] & 8U) && threshold && r->rpm >= threshold) {
        u32 pct = (u32)(r->rpm - threshold) * c[CAL_LAUNCH_SOFT_PERCENT] /
                  (get16(c + 0x5E7) - threshold);
        method = (u8)((c[0x7B4] >> 4) & 3U);
        if (pct > c[CAL_LAUNCH_SOFT_PERCENT])
            pct = c[CAL_LAUNCH_SOFT_PERCENT];
        vehicle.launch_soft = (u8)pct;
        if (method != 2U && pct > p->soft_fuel)
            p->soft_fuel = (u8)pct;
        if (method != 1U && pct > p->soft_spark)
            p->soft_spark = (u8)pct;
    }
    exit_rpm = get16(c + CAL_DFCO_EXIT_RPM);
    exit_rpm = (u16)(s->idle_target + (exit_rpm ? exit_rpm : DFCO_EXIT_RPM_DEFAULT));
    min_clt = c[CAL_DFCO_MIN_CLT] ? (s16)c[CAL_DFCO_MIN_CLT] : DFCO_MIN_CLT_DEFAULT;
    was_cut = s->dfco;
    /* Fall rate over fixed windows, averaged with the previous window: rpm
       is measured once per revolution and is noisy over a single window. */
    if (s->mode != ENGINE_RUNNING) {
        s->dfco_fall_rate = 0;
        s->dfco_rpm_ref = r->rpm;
        s->dfco_rate_at = now;
    } else if (now - s->dfco_rate_at >= DFCO_RATE_PERIOD_MS) {
        fall = r->rpm < s->dfco_rpm_ref
                   ? (u32)(s->dfco_rpm_ref - r->rpm) * 1000UL / (now - s->dfco_rate_at)
                   : 0UL;
        s->dfco_fall_rate = (u16)(((u32)s->dfco_fall_rate + (fall > 65535UL ? 65535UL : fall)) / 2UL);
        s->dfco_rpm_ref = r->rpm;
        s->dfco_rate_at = now;
    }
    fall = (u32)s->dfco_fall_rate * c[CAL_DFCO_PREDICT] / 100UL; /* rpm lost in the lead time */
    predicted = (u8)(c[CAL_DFCO_PREDICT] && s->mode == ENGINE_RUNNING &&
                     (u32)r->rpm <= (u32)exit_rpm + fall);
    /* An early end must not re-enter above the entry rpm on the way down. */
    if (!c[CAL_DFCO_PREDICT] || !s->throttle_closed || s->mode != ENGINE_RUNNING ||
        r->rpm <= exit_rpm)
        s->dfco_predicted = 0;
    else if (s->dfco && predicted)
        s->dfco_predicted = 1;
    eligible =
        (u8)((c[0x5D4] & CFG_DFCO) && s->mode == ENGINE_RUNNING &&
             s->throttle_closed && in->clt.quality == QUALITY_VALID && in->clt.value >= min_clt &&
             r->rpm > exit_rpm && !predicted && !s->dfco_predicted &&
             (s->dfco || r->rpm > get16(c + 0x5E9)));
    if (!eligible) {
        s->dfco = 0;
        s->dfco_waiting = 0;
    } else {
        if (!s->dfco_waiting) {
            s->dfco_waiting = 1;
            s->dfco_at = now;
        }
        if (now - s->dfco_at >= (u32)c[0x603] * 100UL)
            s->dfco = 1;
    }
    if (s->dfco) {
        p->fuel_cut |= CUT_DFCO;
        s->dfco_boost = 0;
    } else if (was_cut && s->mode == ENGINE_RUNNING && c[CAL_DFCO_BOOST_PERCENT]) {
        /* The walls dried during the cut: fuel_plan decays this boost. */
        s->dfco_boost = 1;
        s->dfco_boost_at = now;
        s->dfco_boost_mrev = 0;
    }
    if (s->mode == ENGINE_CRANKING && in->tps.quality == QUALITY_VALID && in->tps.value >= 900)
        p->fuel_cut |= CUT_FLOOD;
    if (in->map.quality == QUALITY_VALID && in->map.value > get16(c + CAL_MAX_MAP)) {
        p->fuel_cut |= CUT_BOOST;
        p->spark_cut |= CUT_BOOST;
    }
    antilag_update(now, r, p);
}
