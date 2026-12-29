#include "ecu.h"
#include "diagnostic_monitors.h"
void rotation_snapshot(Rotation *out) {
    u16 lock = hal_lock();
    *out = ecu.rotation;
    hal_unlock(lock);
}
/* Speed over the last half turn, as the ROM's F8AE. rpm covers a full turn and
   is renewed once per turn, so it follows the crank about 35 ms later at idle.
   Without a half turn timed since the last sync: rpm. */
u16 rotation_half_rpm(const Rotation *r) {
    u16 half = r->half;
    if (!r->rpm || half < 500U || r->half_epoch != r->epoch)
        return r->rpm;
    return (u16)(18750000UL / half);
}
/* Tooth interval above which the ROM does not trust a gap: 4 x 0xC4B4 / 100
   (0x162EE) in its ticks >> 4, about 39 rpm. */
#define ACQUIRE_SLOWEST_TICKS 32224UL
/* No angle asserted: the ROM's per-edge search (688BC..68976). The interval
   before this one is the gap when it is over twice both its neighbours. Sync
   is declared at once, on this edge, the second after the gap. */
static u8 acquisition_edge(u32 stamp, u32 dt) {
    u32 gap = ecu.rotation.normal, before = ecu.rotation.older;
    ecu.rotation.older = gap;
    ecu.rotation.normal = dt;
    if (before && before < ACQUIRE_SLOWEST_TICKS && dt < (gap >> 1) && before < (gap >> 1)) {
        ecu.rotation.older = 0;
        ecu.rotation.state = ROT_VALID;
        ecu.rotation.tooth = 1;
        ecu.rotation.have_gap = 1;
        ecu.rotation.gap_stamp = stamp - dt;
        ecu.rotation.cycle++;
        ecu.rotation.epoch++;
        /* As F8AE (669F0): speed from the tooth until a turn has been timed. */
        ecu.rotation.rpm = (u16)(1250000UL / dt);
        safety_inhibit(INH_SYNC, ecu.milliseconds);
        diagnostic_rotation_edge(stamp - dt, ecu.rotation.epoch, 0, 1, 1);
        return 1;
    }
    if (ecu.rotation.tooth < 255)
        ecu.rotation.tooth++;
    diagnostic_rotation_edge(stamp, ecu.rotation.epoch, ecu.rotation.tooth, 0, 0);
    return 0;
}
u8 rotation_edge(u32 stamp) SHARED {
    u32 dt, normal;
    u16 short_dt, short_normal, scaled_dt, upper;
    u8 gap, irregular, cranking_gap;
    if (!ecu.rotation.seen) {
        ecu.rotation.seen = 1;
        ecu.rotation.last = stamp;
        return 0;
    }
    dt = stamp - ecu.rotation.last;
    normal = ecu.rotation.normal;
    if (dt < 100UL || (ecu.rotation.state == ROT_VALID && dt < normal / 2UL))
        return 0;
    ecu.rotation.last = stamp;
    if (dt > 250000UL) { /* 200 ms accepted-edge timeout, 60-2 only */
        ecu.rotation.state = ROT_UNSYNCED;
        ecu.rotation.normal = ecu.rotation.older = 0;
        ecu.rotation.have_gap = 0;
        ecu.rotation.rpm = 0;
        ecu.rotation.epoch++;
        safety_inhibit(INH_SYNC, ecu.milliseconds);
        diagnostic_rotation_edge(stamp, ecu.rotation.epoch, ecu.rotation.tooth, 0, 0);
        return 0;
    }
    if (ecu.rotation.state != ROT_VALID)
        return acquisition_edge(stamp, dt);
    /* All scaled products fit in a C166 word in this domain. Keep the
       original widened comparisons for slow rotation and large intervals. */
    if (dt <= 7281UL && normal <= 7281UL) {
        short_dt = (u16)dt;
        short_normal = (u16)normal;
        scaled_dt = (u16)((short_dt << 2) + short_dt);
        upper = (u16)((short_normal << 3) + short_normal);
        irregular = (u8)(short_normal &&
            (scaled_dt < (short_normal << 1) + short_normal || scaled_dt > upper));
        /* A regular interval (0.6..1.8 normal) cannot be a gap (2.5..4.5).
           Reuse that classification without changing either strict bound. */
        gap = (u8)(irregular && (short_dt << 1) > (short_normal << 2) + short_normal &&
                   (short_dt << 1) < upper);
    } else {
        gap = (u8)(normal && dt * 2UL > normal * 5UL && dt * 2UL < normal * 9UL);
        irregular = (u8)(normal && (dt * 5UL < normal * 3UL || dt * 5UL > normal * 9UL));
    }
    /* Not RUNNING (cranking, first firing): the crank speed changes across the
       18 degree gap, so its interval leaves 2.5..4.5 of the tooth before it
       (a firing kick gave 1.9). The tooth count already says where the gap
       is: at tooth 57 an interval of 1.5..9 teeth is the gap. Every other
       tooth, and a tooth count that disagrees with the gap, is judged as
       before. Once per turn, so the wide arithmetic costs nothing. */
    cranking_gap = 0;
    if (ecu.control.mode != ENGINE_RUNNING && ecu.rotation.tooth == 57U && normal &&
        (dt << 1) > (normal << 1) + normal && dt < (normal << 3) + normal) {
        gap = 1;
        irregular = 0;
        cranking_gap = 1;
    }
    if (gap) {
        ecu.rotation.cycle++;
        if (ecu.rotation.have_gap && ecu.rotation.tooth == 57) {
            ecu.rotation.revolution = stamp - ecu.rotation.gap_stamp;
            ecu.rotation.rpm = (u16)(75000000UL / ecu.rotation.revolution);
            ecu.rotation.state = ROT_VALID;
            /* The tooth after the gap is compared with the speed across the
               gap, not with the tooth 18 degrees earlier. */
            if (cranking_gap)
                ecu.rotation.normal = dt / 3UL;
        } else {
            if (ecu.rotation.state == ROT_VALID) {
                ecu.rotation.losses++;
                ecu.rotation.loss_reason = ROT_LOSS_GAP_EARLY;
                ecu.rotation.loss_tooth = ecu.rotation.tooth;
            }
            ecu.rotation.epoch++;
            ecu.rotation.state = ROT_ACQUIRING;
            ecu.rotation.older = 0;
            ecu.rotation.rpm = 0;
            safety_inhibit(INH_SYNC, ecu.milliseconds);
        }
        ecu.rotation.gap_stamp = stamp;
        ecu.rotation.have_gap = 1;
        ecu.rotation.tooth = 0;
    } else {
        if (ecu.rotation.state != ROT_UNSYNCED &&
            (ecu.rotation.tooth >= 57 || irregular)) {
            /* Count losses of an asserted angle only: acquisition has none to
               lose. A slowdown past 1.8 tooth periods while not RUNNING is a
               stopping (or stalling, rocking) crank, not a pattern fault;
               sync still drops (log nieuwedag.csv: 4 losses at 0 rpm). */
            if (ecu.rotation.state == ROT_VALID &&
                !(irregular && dt > normal && ecu.control.mode != ENGINE_RUNNING)) {
                ecu.rotation.losses++;
                ecu.rotation.loss_reason = irregular ? ROT_LOSS_IRREGULAR : ROT_LOSS_GAP_MISSING;
                ecu.rotation.loss_tooth = ecu.rotation.tooth;
            }
            ecu.rotation.epoch++;
            ecu.rotation.state = ROT_UNSYNCED;
            ecu.rotation.have_gap = 0;
            ecu.rotation.rpm = 0;
            safety_inhibit(INH_SYNC, ecu.milliseconds);
        }
        if (ecu.rotation.tooth < 255)
            ecu.rotation.tooth++;
        ecu.rotation.normal = dt;
    }
    diagnostic_rotation_edge(stamp, ecu.rotation.epoch, ecu.rotation.tooth, gap,
                             (u8)(ecu.rotation.state == ROT_VALID));
    return (u8)(ecu.rotation.state == ROT_VALID);
}
/* Leading run of regular synchronized teeth from cap[i]: each 16-bit capture
   difference is 100..7281 ticks and 0.6..1.8 of the previous one, the tooth
   stays below 56 and never reaches the tooth-30 misfire boundary. Only 16-bit
   register arithmetic; the caller applies the result once. */
typedef struct {
    u32 span;
    u16 normal, fastest;
    u8 teeth;
} ToothRun;
static void regular_run(volatile u16 SYSTEM_RAM *cap, u8 i, u8 count, u16 normal, u8 tooth,
                        ToothRun *run) {
    u16 previous = cap[i - 1U], current, dt, scaled, fastest = 0xFFFFU, span_low = 0, span_high = 0;
    u8 teeth = 0;
    while (i < count && tooth < 56U && tooth != 29U) {
        current = cap[i];
        dt = (u16)(current - previous);
        if (dt < 100U || dt > 7281U)
            break;
        scaled = (u16)((dt << 2) + dt);
        if (scaled < (u16)((normal << 1) + normal) || scaled > (u16)((normal << 3) + normal))
            break;
        if (dt < fastest)
            fastest = dt;
        span_low += dt;
        if (span_low < dt)
            span_high++;
        normal = dt;
        previous = current;
        tooth++;
        teeth++;
        i++;
    }
    run->span = ((u32)span_high << 16) | span_low;
    run->normal = normal;
    run->fastest = fastest;
    run->teeth = teeth;
}
static u32 capture_span(volatile u16 SYSTEM_RAM *cap, u8 count) {
    u16 previous = cap[0], current, low = 0, high = 0, dt;
    u8 i;
    for (i = 1; i < count; i++) {
        current = cap[i];
        dt = (u16)(current - previous);
        low += dt;
        if (low < dt)
            high++;
        previous = current;
    }
    return ((u32)high << 16) | low;
}
static u16 median3(u16 a, u16 b, u16 c) {
    u16 swap;
    if (a > b) { swap = a; a = b; b = swap; }
    return c < a ? a : (c > b ? b : c);
}
/* Aligned half-turn block with angle asserted: the ROM's check (sub_68678).
   Individual teeth are not judged. Only a block ending on tooth 1, whose last
   three intervals should be short/gap/short, can drop sync. A gap found one
   interval early or late keeps sync and moves the next block boundary. */
static u8 boundary_block(volatile u16 SYSTEM_RAM *cap, u8 count, u32 last_stamp, u8 eligible,
                         u8 end, u32 *fastest, s8 *shift) {
    u16 previous = (u16)ecu.rotation.last, dt, best = 0xFFFFU, a, b, c, regular;
    u32 edge, revolution;
    u8 i, gap;
    for (i = 0; i < count; i++) {
        dt = (u16)(cap[i] - previous);
        previous = cap[i];
        if (dt >= 100U && dt < best)
            best = dt;
    }
    *fastest = best == 0xFFFFU ? 0xFFFFFFFFUL : best;
    if (!eligible)
        diagnostic_rotation_ineligible();
    if (end == 1U) {
        a = (u16)(cap[count - 3U] - cap[count - 4U]);
        b = (u16)(cap[count - 2U] - cap[count - 3U]);
        c = (u16)(cap[count - 1U] - cap[count - 2U]);
        if (c < (u16)(b >> 1) && a < (u16)(b >> 1)) {
            gap = (u8)(count - 2U);
            regular = c;
        } else if (b <= (u16)(c >> 1)) { /* gap is the last interval (9BB4) */
            gap = (u8)(count - 1U);
            regular = b;
            *shift = 1;
        } else if (b < (u16)(a >> 1)) {  /* gap is the first interval (9BAC) */
            gap = (u8)(count - 3U);
            regular = c;
            *shift = -1;
        } else {                         /* no gap here (B038) */
            ecu.rotation.losses++;
            ecu.rotation.loss_reason = ROT_LOSS_GAP_MISSING;
            ecu.rotation.loss_tooth = ecu.rotation.tooth;
            ecu.rotation.state = ROT_UNSYNCED;
            ecu.rotation.have_gap = 0;
            ecu.rotation.rpm = 0;
            ecu.rotation.older = 0;
            ecu.rotation.epoch++;
            ecu.rotation.last = last_stamp;
            safety_inhibit(INH_SYNC, ecu.milliseconds);
            diagnostic_rotation_edge(last_stamp, ecu.rotation.epoch, end, 0, 0);
            return 0;
        }
        edge = last_stamp - (u16)(cap[count - 1U] - cap[gap]);
        ecu.rotation.cycle++;
        revolution = edge - ecu.rotation.gap_stamp;
        if (ecu.rotation.have_gap && revolution) {
            ecu.rotation.revolution = revolution;
            ecu.rotation.rpm = (u16)(75000000UL / revolution);
        }
        ecu.rotation.gap_stamp = edge;
        ecu.rotation.have_gap = 1;
        diagnostic_rotation_edge(edge, ecu.rotation.epoch, 0, 1, 1);
    } else if (count >= 2U) {
        edge = last_stamp - (u16)(cap[count - 1U] - cap[count - 2U]);
        diagnostic_rotation_edge(edge, ecu.rotation.epoch, 30, 0, 1);
        regular = count >= 4U ? median3((u16)(cap[count - 1U] - cap[count - 2U]),
                                        (u16)(cap[count - 2U] - cap[count - 3U]),
                                        (u16)(cap[count - 3U] - cap[count - 4U])) :
                                (u16)(cap[count - 1U] - cap[count - 2U]);
    } else {
        regular = (u16)(cap[0] - (u16)ecu.rotation.last);
    }
    ecu.rotation.last = last_stamp;
    ecu.rotation.tooth = end;
    ecu.rotation.normal = regular;
    return 1;
}
/* Decode one PEC capture block, as the OEM consumes half-turn blocks rather
   than individual edges. cap[] holds the low T1 words of `count` consecutive
   captures; the last one is `last_stamp`. Runs of regular synchronized teeth
   are checked by regular_run and the rotation state is written back once.
   Every other edge goes through rotation_edge, followed by the rule that a
   rejected edge revokes synchronization. Effects equal decoding each edge in
   order with rotation_edge; misfire-window eligibility is evaluated once for
   the block. *fastest receives the smallest accepted interval >= 100 ticks. */
u8 rotation_block(volatile u16 SYSTEM_RAM *cap, u8 count, u32 last_stamp, u8 eligible, u8 end,
                  u32 *fastest, s8 *shift) SHARED {
    u32 stamp, interval, best = 0xFFFFFFFFUL, last = 0;
    u16 dt, normal = 0, scaled;
    u8 i, tooth = 0, cached = 0, accepted = 0, valid;
    ToothRun run;
    *shift = 0;
    if (end != ROT_NO_BOUNDARY && ecu.rotation.state == ROT_VALID && ecu.rotation.seen &&
        (end != 1U || count >= 4U))
        return boundary_block(cap, count, last_stamp, eligible, end, fastest, shift);
    stamp = last_stamp - capture_span(cap, count);
    i = 0;
    for (;;) {
        if (!cached && ecu.rotation.state == ROT_VALID && ecu.rotation.seen &&
            ecu.rotation.normal && ecu.rotation.normal <= 7281UL) {
            last = ecu.rotation.last;
            normal = (u16)ecu.rotation.normal;
            tooth = ecu.rotation.tooth;
            cached = 1;
        }
        valid = 0;
        if (cached) {
            interval = stamp - last;
            if (tooth < 56U && tooth != 29U && interval >= 100UL && interval <= 7281UL) {
                dt = (u16)interval;
                scaled = (u16)((dt << 2) + dt);
                if (scaled >= (u16)((normal << 1) + normal) && scaled <= (u16)((normal << 3) + normal)) {
                    if (interval < best) best = interval;
                    last = stamp;
                    tooth++;
                    normal = dt;
                    accepted = 1;
                    if (!eligible)
                        diagnostic_rotation_ineligible();
                    valid = 1;
                }
            }
            if (!valid) {
                ecu.rotation.last = last;
                ecu.rotation.tooth = tooth;
                ecu.rotation.normal = normal;
                cached = 0;
            }
        }
        if (!valid) {
            interval = stamp - ecu.rotation.last;
            if (interval >= 100UL && interval < best) best = interval;
            valid = rotation_edge(stamp);
            accepted |= valid;
            /* T0 counts electrical edges. Rejected noise invalidates its angle
               relation; do not silently continue with an extra counter tooth. */
            if (!valid && ecu.rotation.state == ROT_VALID) {
                ecu.rotation.state = ROT_UNSYNCED;
                ecu.rotation.have_gap = 0;
                ecu.rotation.epoch++;
                ecu.rotation.losses++;
                ecu.rotation.loss_reason = ROT_LOSS_NOISE;
                ecu.rotation.loss_tooth = ecu.rotation.tooth;
                safety_inhibit(INH_SYNC, ecu.milliseconds);
            }
        }
        if (++i >= count)
            break;
        if (cached) {
            regular_run(cap, i, count, normal, tooth, &run);
            if (run.teeth) {
                stamp += run.span;
                last = stamp;
                tooth = (u8)(tooth + run.teeth);
                normal = run.normal;
                if (run.fastest < best) best = run.fastest;
                accepted = 1;
                if (!eligible)
                    diagnostic_rotation_ineligible();
                i = (u8)(i + run.teeth);
                if (i >= count)
                    break;
            }
        }
        stamp += (u16)(cap[i] - cap[i - 1U]);
    }
    if (cached) {
        ecu.rotation.last = last;
        ecu.rotation.tooth = tooth;
        ecu.rotation.normal = normal;
    }
    *fastest = best;
    return accepted;
}
