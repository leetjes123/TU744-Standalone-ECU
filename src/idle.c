#include "control.h"
void idle_update(u32 now, u16 dt, const Rotation *r, const u8 *c) {
    Controls *s = &ecu.control;
    u16 base, start, duration, minimum, maximum, fan_steps, spark_rpm, limit, gain;
    u32 age;
    u8 mode, ix, close_to_target;
    s32 error, spark_error, p, change, output;
    u16 fraction;
    s32 table_q8;
    u32 diff, step, tau;
    AxisAt at_clt;
    maximum = get16(c + CAL_IAC_MAX);
    minimum = c[CAL_IAC_MIN]; /* below its maximum (cal_validate); homing still reaches 0 */
    axis_at(c + 0x460, 16, ecu.sensors.clt.value, 1, &at_clt);
    base = table1_at(c, 0x4F0, &at_clt, 0);
    start = table1_at(c, 0x500, &at_clt, 0);
    duration = (u16)c[0x5EE] * 100U;
    age = now - s->running_at;
    /* Feedback only near target. Coasting down from high RPM holds base and
       closes as a dashpot, whatever the DFCO or coolant state, instead of
       integrating the valve shut against a load it will lose at idle. */
    limit = get16(c + CAL_IDLE_FEEDBACK_RPM);
    close_to_target = (u8)(!limit || (s32)r->rpm < (s32)s->idle_target + limit);
    if (now - s->idle_rpm_at >= 100UL) {
        /* Falling: more than 20 rpm lower than 100 ms ago (200 rpm/s). */
        s->idle_falling = (u8)((u32)r->rpm + 20UL < s->idle_rpm_ref);
        s->idle_rpm_ref = r->rpm;
        s->idle_rpm_at = now;
    }
    if (s->mode == ENGINE_CRANKING)
        mode = IDLE_CRANK;
    else if (s->mode != ENGINE_RUNNING || ecu.sensors.tps.quality != QUALITY_VALID ||
             ecu.sensors.clt.quality != QUALITY_VALID)
        mode = IDLE_UNAVAILABLE;
    else if (age < duration)
        mode = IDLE_CATCH;
    else if (!s->throttle_closed)
        mode = IDLE_OFF;
    else if (s->dfco || !close_to_target)
        mode = IDLE_RETURN;
    else
        mode = IDLE_FEEDBACK;
    if (mode == IDLE_CRANK)
        base = (u16)(base + start);
    else if (mode == IDLE_CATCH && duration)
        base = (u16)(base + (u32)start * (duration - age) / duration);
    fan_steps = s->fan_request ? c[0x8C0] : 0;
    base = (u16)(base + fan_steps);
    /* Feedback starts on the engine speed and the target decays to the table,
       as the OEM target does: no valve kick on entry while coasting down, and
       an engine falling faster than the target reads as underspeed. */
    tau = (u32)c[CAL_IDLE_TARGET_TAU] * 10UL;
    table_q8 = (s32)s->idle_target * 256L;
    if (mode != IDLE_FEEDBACK || !tau) {
        s->idle_decay_q8 = 0;
    } else if (s->idle_mode != mode) {
        s->idle_decay_q8 = (s32)r->rpm * 256L > table_q8 ? (s32)r->rpm * 256L : 0;
    } else if (s->idle_decay_q8 > table_q8) {
        diff = (u32)(s->idle_decay_q8 - table_q8);
        step = dt >= tau ? diff : diff / tau * dt + diff % tau * dt / tau;
        if (!step)
            step = 1UL;
        s->idle_decay_q8 = step >= diff ? 0 : s->idle_decay_q8 - (s32)step;
    } else {
        s->idle_decay_q8 = 0;
    }
    error = (s->idle_decay_q8 ? s->idle_decay_q8 / 256L : (s32)s->idle_target) - r->rpm;
    /* Spark acts on the half-turn speed. A stock-strength correction on the
       full-turn speed comes so late that it drives the idle hunt it should
       damp. The valve is slow and keeps the steadier full-turn speed. */
    spark_error = error + r->rpm - (s32)rotation_half_rpm(r);
    if (error > -(s32)c[0x604] && error < (s32)c[0x604])
        error = 0;
    if (spark_error > -(s32)c[0x604] && spark_error < (s32)c[0x604])
        spark_error = 0;
    /* Steps mode moves only by the interval step; the hidden PI gains stay inert. */
    p = c[0x5D8] == 0U ? 0L : error * get16(c + 0x630) / 10000L;
    if (mode == IDLE_FEEDBACK && s->idle_mode != mode) {
        /* Entry: the integral starts from base position. */
        s->idle_integral = 0;
    } else if (s->idle_mode != mode || s->previous_generation != ecu.cal.generation) {
        /* Track the realizable output on mode change and live gain/map changes. */
        s->idle_integral =
            clamp32(((s32)s->idle_position + fan_steps - s->idle_fan_steps - base - p) * 1000L,
                    -220000L, 220000L);
    }
    if (s->mode != ENGINE_RUNNING)
        s->idle_settled_valid = 0;
    if (!s->fan_request)
        s->idle_fan_floor_valid = 0;
    else if (!s->idle_fan_floor_valid && s->idle_settled_valid) {
        /* An externally switched fan can start long after the request: hold
           the fan-free equilibrium so the feedforward stays in as reserve. */
        s->idle_fan_floor = s->idle_settled_integral;
        s->idle_fan_floor_valid = 1;
    }
    s->idle_spark10 = 0;
    if (mode == IDLE_FEEDBACK) {
        /* Coasting well above idle keeps its normal advance. */
        spark_rpm = get16(c + CAL_IDLE_SPARK_RPM);
        if (!spark_rpm || (s32)r->rpm <= (s32)s->idle_target + spark_rpm) {
            fraction = axis_fraction(c + 0x610, 8, (s16)clamp32(spark_error, -30000L, 30000L), 1, &ix);
            s->idle_spark10 =
                (s16)((s32)lerp(c[0x620 + ix], c[0x621 + ix], fraction) * 5L - 200L);
            /* RPM already falling: limit retard so it does not drive an
               undershoot below target. */
            if (s->idle_falling && c[CAL_IDLE_RETARD_FALLING] &&
                s->idle_spark10 < -(s16)c[CAL_IDLE_RETARD_FALLING] * 5)
                s->idle_spark10 = (s16)(-(s16)c[CAL_IDLE_RETARD_FALLING] * 5);
        }
        if (c[0x5D8] != 2 && ecu.iac.state == IAC_READY) {
            /* Well above target the ROM closes the valve about twice as fast
               as it opens it. */
            gain = get16(c + CAL_IDLE_CLOSE_KI);
            if (!gain || error >= -(s32)c[CAL_IDLE_CLOSE_RPM])
                gain = get16(c + 0x632);
            change = error * gain / 100L * (s32)dt / 1000L;
            if (c[0x5D8] == 0) {
                change = 0;
                if (now - s->idle_step_at >= get16(c + CAL_IDLE_STEP_MS)) {
                    change = error > 0 ? 1000L : (error < 0 ? -1000L : 0L);
                    s->idle_step_at = now;
                }
            }
            output = (s32)base + p + s->idle_integral / 1000L;
            if (s->fan_request && !s->fan)
                change = 0; /* Do not integrate away the pending load preload. */
            if (change < 0 && s->idle_fan_floor_valid)
                change = s->idle_integral <= s->idle_fan_floor
                             ? 0L
                             : (s->idle_integral + change < s->idle_fan_floor
                                    ? s->idle_fan_floor - s->idle_integral
                                    : change);
            if ((change > 0 && output < maximum) || (change < 0 && output > (s32)minimum))
                s->idle_integral = clamp32(s->idle_integral + change, -220000L, 220000L);
            if (!error && !s->fan_request && !s->idle_decay_q8) {
                s->idle_settled_integral = s->idle_integral;
                s->idle_settled_valid = 1;
            }
            base = (u16)clamp32((s32)base + p + s->idle_integral / 1000L, minimum, maximum);
        }
    } else if (mode == IDLE_RETURN && s->idle_position > base) {
        /* Bounded dashpot closure. */
        base = (u16)(s->idle_position - 1U);
    }
    if (s->fan_waiting && s->fan_request && base < s->fan_target)
        base = s->fan_target;
    s->idle_position = (u16)clamp32(base, minimum, maximum);
    iac_resync(now, (u8)(mode == IDLE_FEEDBACK && c[0x5D8] != 2 &&
                         r->rpm >= (s32)s->idle_target + IAC_RESYNC_RPM &&
                         s->idle_position <= ecu.iac.position));
    s->idle_fan_steps = fan_steps;
    s->idle_mode = mode;
    s->previous_generation = ecu.cal.generation;
    ecu.iac.target = s->idle_position;
}
