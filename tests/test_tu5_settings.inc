/* Settings after the TU5JP ROM (0xAB8..0xB2F). Zero is firmware 0.0.9. */
static u8 *tu5_setup(void) {
    u8 *c;
    u8 i;
    idle_dfco_setup();
    c = ecu.cal.bytes[0];
    c[0x5D4] = CFG_STFT;
    c[0x600] = 0;
    c[0x8C7] = 0;
    c[0x8C3] = 87; c[0x8C4] = 95; /* 435 / 475 mV */
    c[0x731] = 160; c[0x732] = 96;
    c[CAL_O2_DROP] = 25; c[CAL_O2_SILENT_LOW] = 81; c[CAL_O2_SILENT_HIGH] = 120;
    memset(c + 0x200, 147, 256);
    memset(c + 0x480, 100, 16);
    memset(c + 0x4C0, 0, 16);
    for (i = 0; i < 8; i++) {
        put16(c + CAL_STFT_AXIS + 2 * i, (u16)(500U + 500U * i));
        put16(c + CAL_CLOSED_SPARK_AXIS + 2 * i, (u16)(s16)(-200 + 200 * i));
        c[CAL_STFT_RAMP + i] = 20;    /* 2 %/s */
        c[CAL_STFT_JUMP + i] = 40;    /* 2 % */
        c[CAL_STFT_LOCKOUT + i] = 20; /* 200 ms */
        c[CAL_CLOSED_SPARK + i] = 60; /* 10 deg */
    }
    for (i = 0; i < 16; i++) { c[CAL_ASE_EXTRA + i] = 100; c[CAL_ASE_DECAY + i] = 100; }
    ecu.control.target_afr = 147; ecu.control.warmup = 100;
    ecu.control.afterstart = 100; ecu.control.ae_percent = 100;
    ecu.sensors.oxygen.quality = QUALITY_VALID;
    ecu.sensors.iat.quality = ecu.sensors.map.quality = ecu.sensors.battery.quality = QUALITY_VALID;
    ecu.sensors.map.value = 100; ecu.sensors.iat.value = 0; ecu.sensors.battery.value = 12000;
    return c;
}
/* Runs the trim every 10 ms and returns the time after it. */
static u32 tu5_trim(u32 now, u32 ms, u16 mv, u16 rpm) {
    EnginePlan p;
    u32 end = now + ms;
    memset(&p, 0, sizeof(p));
    p.rpm = rpm;
    ecu.sensors.oxygen_mv = mv;
    for (; now < end; now += 10UL)
        lambda_update(now, cal_active(), &p);
    return now;
}
/* The pass on the stopped engine that precedes every start. */
static void tu5_stopped(u32 now) {
    ecu.control.mode = ENGINE_STOPPED;
    (void)tu5_trim(now, 10, 450, 0);
    ecu.control.mode = ENGINE_RUNNING;
}
static void test_oxygen_ready(void) {
    Controls *s = &ecu.control;
    u8 *c = tu5_setup();
    u32 now;
    /* A cold sensor at the bias voltage never moves the trim. */
    tu5_stopped(990);
    now = tu5_trim(1000, 30000, 450, 1000);
    CHECK(!s->oxygen_ready && !s->trim_enabled && s->applied_trim == 1024 && s->trim_allowed);
    now = tu5_trim(now, 190, 800, 1000); CHECK(!s->oxygen_ready);
    now = tu5_trim(now, 30, 800, 1000); CHECK(s->oxygen_ready && s->oxygen_known && s->trim_enabled);
    now = tu5_trim(now, 1000, 100, 1000); CHECK(s->applied_trim > 1024);
    /* Passing through the window does not drop it; resting there does, and
       the trim goes to neutral at once. */
    now = tu5_trim(now, 2400, 450, 1000); CHECK(s->oxygen_ready && s->trim_enabled);
    now = tu5_trim(now, 20, 100, 1000);
    now = tu5_trim(now, 2400, 450, 1000); CHECK(s->oxygen_ready);
    now = tu5_trim(now, 150, 450, 1000);
    CHECK(!s->oxygen_ready && s->oxygen_known && !s->trim_enabled);
    CHECK(s->trim_q16 == 65536L && s->applied_trim == 1024);
    /* Above 1085 mV is no sensor signal either. */
    now = tu5_trim(now, 1000, 1200, 1000); CHECK(!s->oxygen_ready);
    now = tu5_trim(now, 300, 700, 1000); CHECK(s->oxygen_ready);
    ecu.sensors.oxygen.quality = QUALITY_RANGE;
    now = tu5_trim(now, 10, 700, 1000); CHECK(!s->oxygen_ready);
    ecu.sensors.oxygen.quality = QUALITY_VALID;
    now = tu5_trim(now, 300, 700, 1000); CHECK(s->oxygen_ready);
    s->mode = ENGINE_STOPPED;
    now = tu5_trim(now, 10, 700, 0); CHECK(!s->oxygen_ready && !s->oxygen_known);
    /* 0 = no check, as in 0.0.9. */
    s->mode = ENGINE_RUNNING; c[CAL_O2_DROP] = 0;
    now = tu5_trim(now, 20, 450, 1000); CHECK(s->oxygen_ready && s->trim_enabled);
}
static void test_stft_ramp(void) {
    Controls *s = &ecu.control;
    u8 *c = tu5_setup();
    u32 now;
    s32 before;
    c[CAL_TU5] = CTL_STFT_RAMP;
    tu5_stopped(990);
    now = tu5_trim(1000, 500, 100, 1000); /* ready after 200 ms: no jump at entry */
    CHECK(s->trim_enabled && s->applied_trim > 1024 && s->applied_trim < 1024 + 11);
    before = s->trim_q16;
    now = tu5_trim(now, 1000, 100, 1000); /* 2 %/s in 10 ms steps, nothing lost */
    CHECK(s->trim_q16 - before >= 1309L && s->trim_q16 - before <= 1312L);
    before = s->trim_q16;
    now = tu5_trim(now, 10, 800, 1000); /* 2 % jump and one ramp step */
    CHECK(before - s->trim_q16 >= 1310L + 12L && before - s->trim_q16 <= 1310L + 14L);
    /* Lockout: switches within 200 ms are ignored, the ramp goes on. */
    before = s->trim_q16;
    now = tu5_trim(now, 100, 100, 1000); CHECK(s->rich && s->trim_q16 < before && s->trim_q16 > before - 200L);
    now = tu5_trim(now, 100, 100, 1000); CHECK(!s->rich && s->trim_q16 > before + 900L);
    /* Limits hold. */
    now = tu5_trim(now, 60000, 100, 1000); CHECK(s->applied_trim == 1280);
    /* A wideband keeps its integral. */
    c[0x600] = 1; s->trim_q16 = 65536L; ecu.sensors.wideband_ready = 1; ecu.sensors.afr10 = 147;
    now = tu5_trim(now, 1000, 100, 1000); CHECK(s->trim_enabled && s->applied_trim == 1024);
}
/* Oxygen activity fault: only at the switch point, also for a silent sensor. */
static DiagnosticMonitors tu5_monitors;
static OemDtcState tu5_events;
static void narrowband_test_reset(void) {
    u8 *c = ecu.cal.bytes[0];
    memset(c + CAL_DTC_ENABLE, 0, CAL_DTC_ENABLE_BYTES);
    c[CAL_DTC_ENABLE + 0x2DU / 8U] |= (u8)(1U << (0x2DU & 7U));
    c[CAL_DTC_ENABLE + 0x45U / 8U] |= (u8)(1U << (0x45U & 7U));
    c[CAL_DTC_FAIL_COUNT] = 1;
    memset(&tu5_events, 0, sizeof(tu5_events));
    diagnostic_monitors_init(&tu5_monitors);
}
static void narrowband_test_step(u32 now) {
    diagnostic_monitors_update(&tu5_monitors, &tu5_events, now, cal_active());
}
static u8 narrowband_test_failed(void) {
    u8 failed = (u8)((tu5_events.live[0x2D] & 1U) || (tu5_events.live[0x45] & 1U));
    return failed;
}
static u8 tu5_monitor(u32 *now, u32 ms, u16 mv, u16 rpm) {
    u32 end = *now + ms;
    u8 failed = 0;
    for (; *now < end;) {
        *now = tu5_trim(*now, 10, mv, rpm);
        narrowband_test_step(*now);
        if (narrowband_test_failed()) failed = 1;
    }
    return failed;
}
static void test_oxygen_monitor(void) {
    Controls *s = &ecu.control;
    u8 *c = tu5_setup();
    u32 now = 100000UL;
    put16(c + CAL_STOICH, 147);
    put16(c + CAL_DTC_O2_ACTIVITY_MS, 5000);
    tu5_stopped(now - 10UL);
    s->running_at = now;
    narrowband_test_reset();
    /* Never heard: 60 s to warm up, then a fault. */
    CHECK(!tu5_monitor(&now, 59000, 450, 1000));
    CHECK(tu5_monitor(&now, 7000, 450, 1000));
    /* Rich target: staying on one side is right (owner, 2026-12-28). */
    narrowband_test_reset();
    s->target_afr = 146; CHECK(!tu5_monitor(&now, 60000, 450, 1000));
    s->target_afr = 125; CHECK(!tu5_monitor(&now, 60000, 800, 1000));
    s->target_afr = 147; s->warmup = 120; CHECK(!tu5_monitor(&now, 30000, 450, 1000));
    s->warmup = 100;
    /* A live sensor on one side: no fault before the trim is at its limit. */
    s->trim_q16 = 65536L; s->trim_enabled = 0; s->oxygen_ready = 0;
    c[CAL_TU5] = CTL_STFT_RAMP; /* 25 % at 2 %/s: 12.5 s */
    CHECK(!tu5_monitor(&now, 12000, 100, 1000));
    CHECK(tu5_monitor(&now, 7000, 100, 1000));
    /* A switching sensor passes. */
    narrowband_test_reset();
    {
        u8 i;
        for (i = 0; i < 40U; i++) CHECK(!tu5_monitor(&now, 500, i & 1U ? 800 : 100, 1000));
    }
}
static void test_afterstart_revs(void) {
    Controls *s = &ecu.control;
    EnginePlan p;
    u8 *c = tu5_setup();
    u32 now;
    u16 i;
    memset(&p, 0, sizeof(p)); p.rpm = 6000;
    ecu.rotation.rpm = 6000; ecu.rotation.normal = 0;
    c[CAL_TU5] = CTL_AFTERSTART_REVS;
    memset(c + 0x4B0, 150, 16); memset(c + 0x4C0, 50, 16); /* classic table: unused */
    s->running_at = now = 5000; s->oxygen_ready = 1;
    fuel_plan(now, &ecu.rotation, c, &p); CHECK(s->afterstart == 200);
    ecu.sensors.clt.value = 20; /* the start temperature stays */
    for (i = 0; i < 69U; i++) { now += 10UL; fuel_plan(now, &ecu.rotation, c, &p); }
    CHECK(s->afterstart == 150 && s->ase_clt == 90); /* 0.99^69 = 0.4998 */
    /* Same revolutions at another speed: same factor. */
    s->mode = ENGINE_STOPPED; fuel_plan(now, &ecu.rotation, c, &p); CHECK(s->afterstart == 100);
    s->mode = ENGINE_RUNNING; ecu.sensors.clt.value = 90; s->running_at = now;
    ecu.rotation.rpm = 1200;
    fuel_plan(now, &ecu.rotation, c, &p); CHECK(s->afterstart == 200);
    for (i = 0; i < 345U; i++) { now += 10UL; fuel_plan(now, &ecu.rotation, c, &p); }
    CHECK(s->afterstart == 150);
    /* A stall dip that keeps running_at does not start it again. */
    s->mode = ENGINE_CRANKING; now += 10UL; fuel_plan(now, &ecu.rotation, c, &p); CHECK(s->afterstart == 100);
    s->mode = ENGINE_RUNNING; now += 10UL; fuel_plan(now, &ecu.rotation, c, &p);
    CHECK(s->afterstart >= 149 && s->afterstart <= 150);
    for (i = 0; i < 6000U; i++) { now += 10UL; fuel_plan(now, &ecu.rotation, c, &p); }
    CHECK(s->afterstart == 100 && !s->ase_left);
    /* 255 % extra fits the live frame byte by saturating. */
    memset(c + CAL_ASE_EXTRA, 255, 16); s->running_at = now;
    fuel_plan(now, &ecu.rotation, c, &p); CHECK(s->afterstart == 355);
    /* Off: the table in time, untouched; switching on applies at the next start. */
    c[CAL_TU5] = 0; s->running_at = now;
    fuel_plan(now, &ecu.rotation, c, &p); CHECK(s->afterstart == 150);
    c[CAL_TU5] = CTL_AFTERSTART_REVS;
    fuel_plan(now + 10UL, &ecu.rotation, c, &p); CHECK(s->afterstart == 100);
}
/* A sync loss while driving: inside the recovery window 0x96C the after-start
   goes on where it was; without a window it starts again (0 = as 0.0.9). */
static void test_afterstart_sync_loss(void) {
    u16 window;
    for (window = 0; window <= 500U; window += 500U) {
        u8 *c = tu5_setup();
        Controls *s = &ecu.control;
        EnginePlan p;
        u32 now;
        memset(&p, 0, sizeof(p));
        c[CAL_TU5] = CTL_AFTERSTART_REVS;
        put16(c + CAL_SYNC_RECOVERY_MS, window);
        s->mode = ENGINE_RUNNING; s->key_on = 1; s->running_at = 0;
        ecu.rotation.state = ROT_VALID; ecu.rotation.rpm = 6000;
        for (now = 1000; now < 9000UL; now += 10UL) {
            if (now == 8000UL || now == 8010UL) ecu.rotation.state = ROT_UNSYNCED;
            else ecu.rotation.state = ROT_VALID;
            engine_state_update(now, &ecu.rotation, cal_active());
            if (ecu.rotation.state == ROT_VALID) fuel_plan(now, &ecu.rotation, cal_active(), &p);
            if (now == 7990UL) CHECK(s->mode == ENGINE_RUNNING && s->afterstart <= 101U);
        }
        CHECK(s->mode == ENGINE_RUNNING);
        if (window) CHECK(s->afterstart <= 101U);
        else CHECK(s->afterstart > 130U);
    }
}
static void test_closed_spark(void) {
    Controls *s = &ecu.control;
    EnginePlan p;
    u8 *c = tu5_setup();
    u32 now = 1000;
    u8 i;
    c[0x5D4] = 0;
    memset(c + 0x100, 100, 256); /* 30 deg */
    memset(c + 0x510, 0, 16);
    memset(&p, 0, sizeof(p)); p.rpm = 1000; ecu.rotation.rpm = 1000;
    s->idle_target = 1000; s->idle_spark10 = 0; s->throttle_closed = 1;
    fuel_plan(now, &ecu.rotation, c, &p); CHECK(p.advance10 == 300); /* off */
    c[CAL_TU5] = CTL_CLOSED_SPARK;
    c[CAL_CLOSED_SPARK_MIN] = 20; c[CAL_CLOSED_SPARK_FADE] = 0; /* floor -10 deg */
    now += 10UL; fuel_plan(now, &ecu.rotation, c, &p); CHECK(p.advance10 == 100);
    c[CAL_CLOSED_SPARK + 1] = 50; /* axis -200, 0, 200.. rpm above target */
    fuel_plan(now, &ecu.rotation, c, &p); CHECK(p.advance10 == 50);
    ecu.rotation.rpm = 1100; fuel_plan(now, &ecu.rotation, c, &p); CHECK(p.advance10 == 75);
    ecu.rotation.rpm = 1000;
    s->idle_spark10 = -200; fuel_plan(now, &ecu.rotation, c, &p); CHECK(p.advance10 == -100); /* floor */
    s->idle_spark10 = 400; fuel_plan(now, &ecu.rotation, c, &p); CHECK(p.advance10 == 300);   /* main table */
    s->idle_spark10 = 0;
    /* Fade over 100 ms both ways. */
    c[CAL_CLOSED_SPARK_FADE] = 10; s->throttle_closed = 0;
    for (i = 0; i < 5U; i++) { now += 10UL; fuel_plan(now, &ecu.rotation, c, &p); }
    CHECK(p.advance10 > 165 && p.advance10 < 185);
    for (i = 0; i < 6U; i++) { now += 10UL; fuel_plan(now, &ecu.rotation, c, &p); }
    CHECK(p.advance10 == 300);
    s->throttle_closed = 1; now += 10UL; fuel_plan(now, &ecu.rotation, c, &p);
    CHECK(p.advance10 < 300 && p.advance10 > 250);
    s->mode = ENGINE_CRANKING; now += 10UL; fuel_plan(now, &ecu.rotation, c, &p);
    CHECK(p.advance10 == (s16)get16(c + CAL_CRANK_ADV) && !s->closed_spark);
}
/* Idle spark follows the half-turn speed, the valve the full-turn speed. */
static void test_half_turn_spark(void) {
    extern unsigned fake_plans;
    Controls *s = &ecu.control;
    Rotation r;
    EnginePlan p;
    u8 *c;
    s16 slow, fast;
    s32 integral;
    u16 target;
    unsigned plans;
    idle_dfco_setup(); c = ecu.cal.bytes[0];
    c[0x5D4] = 0; put16(c + 0x630, 0); put16(c + 0x632, 6000); c[0x604] = 5;
    c[CAL_IDLE_TARGET_TAU] = 0;
    (void)idle_dfco_pass(1000, 1000); target = s->idle_target;
    (void)idle_dfco_pass(1010, (u16)(target + 100)); slow = s->idle_spark10;
    (void)idle_dfco_pass(1020, (u16)(target - 100)); fast = s->idle_spark10;
    CHECK(slow < 0 && fast > 0);
    /* Full turn 100 rpm above target, last half turn already 100 below. */
    ecu.rotation.half = (u16)(18750000UL / (u16)(target - 100)); ecu.rotation.half_epoch = ecu.rotation.epoch;
    CHECK(rotation_half_rpm(&ecu.rotation) == target - 100);
    integral = s->idle_integral;
    (void)idle_dfco_pass(1030, (u16)(target + 100));
    CHECK(s->idle_spark10 == fast && s->idle_integral < integral);
    /* On target for the spark only: the valve still closes. */
    ecu.rotation.half = (u16)(18750000UL / target);
    integral = s->idle_integral; (void)idle_dfco_pass(1040, (u16)(target + 100));
    CHECK(s->idle_spark10 > slow && s->idle_spark10 < fast && s->idle_integral < integral);
    /* A half turn from before a sync loss, or none: full-turn speed. */
    ecu.rotation.half = (u16)(18750000UL / (u16)(target - 100)); ecu.rotation.half_epoch = (u16)(ecu.rotation.epoch - 1U);
    (void)idle_dfco_pass(1050, (u16)(target + 100)); CHECK(s->idle_spark10 == slow);
    ecu.rotation.half = 0; ecu.rotation.half_epoch = ecu.rotation.epoch;
    (void)idle_dfco_pass(1060, (u16)(target + 100)); CHECK(s->idle_spark10 == slow);

    /* The closed-throttle table too, but not the main map. */
    c = tu5_setup(); c[0x5D4] = 0; memset(c + 0x100, 100, 256); memset(c + 0x510, 0, 16);
    memset(&p, 0, sizeof(p)); p.rpm = 1000; ecu.rotation.rpm = 1000;
    s->idle_target = 1000; s->idle_spark10 = 0; s->throttle_closed = 1;
    c[CAL_CLOSED_SPARK_MIN] = 20; c[CAL_CLOSED_SPARK_FADE] = 0; c[CAL_CLOSED_SPARK + 1] = 50;
    ecu.rotation.half = 17045U; ecu.rotation.half_epoch = ecu.rotation.epoch; /* 1100 rpm */
    fuel_plan(1000, &ecu.rotation, c, &p); CHECK(p.advance10 == 300 && s->cell_rpm_fraction == 0);
    c[CAL_TU5] = CTL_CLOSED_SPARK;
    fuel_plan(1010, &ecu.rotation, c, &p); CHECK(p.advance10 == 75);

    /* Every control pass hands its plan to the ignition timer. */
    setup(); memset(&r, 0, sizeof(r)); plans = fake_plans;
    controls_update(1000, &r); CHECK(fake_plans == plans + 1U);
}
static void test_idle_valve_limits(void) {
    u8 *c;
    u32 now = 1000;
    u16 i, slow;
    s32 integral;
    idle_dfco_setup(); c = ecu.cal.bytes[0];
    c[0x5D4] = 0; put16(c + 0x630, 0); put16(c + 0x632, 6000); c[0x604] = 5;
    c[CAL_IAC_MIN] = 5;
    /* Closing stops at the minimum and the integral does not wind past it. */
    for (i = 0; i < 6000U; i++, now += 10UL) (void)idle_dfco_pass(now, 1200);
    CHECK(ecu.control.idle_position == 5);
    integral = ecu.control.idle_integral;
    for (i = 0; i < 1000U; i++, now += 10UL) (void)idle_dfco_pass(now, 1200);
    CHECK(ecu.control.idle_position == 5 && ecu.control.idle_integral == integral);
    /* The closing gain applies above its threshold only. */
    idle_dfco_setup(); c = ecu.cal.bytes[0];
    c[0x5D4] = 0; put16(c + 0x630, 0); put16(c + 0x632, 6000); c[0x604] = 5;
    now = 1000; for (i = 0; i < 101U; i++, now += 10UL) (void)idle_dfco_pass(now, 1000);
    integral = ecu.control.idle_integral; CHECK(integral < 0);
    idle_dfco_setup(); c = ecu.cal.bytes[0];
    c[0x5D4] = 0; put16(c + 0x630, 0); put16(c + 0x632, 6000); c[0x604] = 5;
    c[CAL_IDLE_CLOSE_RPM] = 60; put16(c + CAL_IDLE_CLOSE_KI, 12000);
    now = 1000; for (i = 0; i < 101U; i++, now += 10UL) (void)idle_dfco_pass(now, 1000);
    CHECK(ecu.control.idle_integral == integral);
    c[CAL_IDLE_CLOSE_RPM] = 30;
    slow = (u16)-integral;
    integral = ecu.control.idle_integral;
    for (i = 0; i < 100U; i++, now += 10UL) (void)idle_dfco_pass(now, 1000);
    CHECK(integral - ecu.control.idle_integral >= 2L * slow - 200L &&
          integral - ecu.control.idle_integral <= 2L * slow + 200L);
    /* Opening keeps the normal gain. */
    integral = ecu.control.idle_integral;
    for (i = 0; i < 100U; i++, now += 10UL) (void)idle_dfco_pass(now, 900);
    CHECK(ecu.control.idle_integral > integral && ecu.control.idle_integral - integral <= 2L * slow + 200L);
}
static void test_crank_pulse(void) {
    EnginePlan p;
    InjectorTicket t;
    u8 *c = tu5_setup();
    u16 i;
    for (i = 0; i < 16; i++) put16(c + 0x490 + 2 * i, 1000);
    for (i = 0; i < 8; ++i) put16(c + 0x540 + i * 2, 1000);
    put16(c + 0x5DF, 12000); c[0x8D0] = 0; c[0x8CF] = 85;
    memset(&p, 0, sizeof(p)); p.rpm = 220;
    ecu.rotation.rpm = 220; ecu.rotation.normal = 0;
    ecu.control.mode = ENGINE_CRANKING;
    fuel_plan(100, &ecu.rotation, c, &p); /* 60 ms wanted: limited as before */
    CHECK(p.pulse_us == 25000 && !p.long_ticks);
    c[CAL_CRANK_PULSE_MS] = 200;
    fuel_plan(110, &ecu.rotation, c, &p);
    CHECK(p.pulse_us == 61000U && p.long_ticks == 76250UL);
    for (i = 0; i < 16; i++) put16(c + 0x490 + 2 * i, 2000);
    fuel_plan(120, &ecu.rotation, c, &p); /* telemetry saturates */
    CHECK(p.pulse_us == 65535U && p.requested_us == 65535U && p.long_ticks == 151250UL);
    ecu.rotation.rpm = 600; /* 85 % of 100 ms */
    fuel_plan(130, &ecu.rotation, c, &p); CHECK(p.long_ticks == 106250UL);
    ecu.rotation.rpm = 220;
    c[CAL_CRANK_PULSE_MS] = 100;
    fuel_plan(140, &ecu.rotation, c, &p); CHECK(p.long_ticks == 125000UL);
    /* The safety owner passes the full length, prepared or direct. */
    p.epoch = ecu.authority.epoch; p.stamp = 140; p.max_age_ms = 50;
    ecu.authority.inhibits = 0; ecu.rotation.state = ROT_VALID; ecu.milliseconds = 140;
    CHECK(safety_publish(&p));
    CHECK(injector_admit(0) && fake_injector_ticks[0] == 125000UL && fake_injector_ticks[1] == 125000UL);
    injector_done(0); injector_done(1);
    CHECK(injector_prepare(&t) && t.ticks == 125000UL);
    CHECK(injector_commit(1, &t) && fake_injector_ticks[2] == 125000UL);
    injector_done(2); injector_done(3);
    CHECK(!ecu.authority.injector_clamps);
    /* The first running plan is back to the 25 ms limit. */
    ecu.control.mode = ENGINE_RUNNING;
    for (i = 0; i < 256U; i++) c[i] = 255;
    put16(c + 0x5DF, 60000);
    ecu.rotation.rpm = 600;
    fuel_plan(150, &ecu.rotation, c, &p); CHECK(p.pulse_us == 25000 && !p.long_ticks);
}
/* Wideband check: a reading stuck at a plausible AFR. */
static u32 wideband_run(u32 now, u32 ms, u16 afr) {
    ecu.sensors.afr10 = afr;
    return tu5_trim(now, ms, 2000, 2000);
}
static u8 *wideband_setup(u8 travel, u8 span, u8 cut_afr, u8 cut_time) {
    u8 *c = tu5_setup();
    c[0x600] = 1;
    c[CAL_FLAGS] |= EQUIP_UPSTREAM_RELAY_HEATER;
    c[0x601] = 100; c[0x602] = 200;
    c[0x8C1] = 1; c[0x8CD] = 0; c[0x730] = 10;
    put16(c + CAL_STFT_KI, 500);
    c[CAL_WB_TRAVEL] = travel; c[CAL_WB_SPAN] = span;
    c[CAL_WB_CUT_AFR] = cut_afr; c[CAL_WB_CUT_TIME] = cut_time;
    ecu.control.key_on = 1;
    ecu.sensors.wideband_ready = 1;
    tu5_stopped(990);
    return c;
}
static void test_wideband_trim_answer(void) {
    Controls *s = &ecu.control;
    u32 now;
    u16 i;
    /* All zero, as 0.0.9: a stuck lean reading takes the trim to its limit. */
    (void)wideband_setup(0, 0, 0, 0);
    now = wideband_run(1000, 60000, 160);
    CHECK(s->trim_enabled && s->applied_trim == 1280 && !s->wideband_stale);
    /* On: neutral as soon as 12 % and 3 s passed without an answer. */
    (void)wideband_setup(12, 3, 0, 0);
    now = wideband_run(1000, 2900, 160);
    CHECK(s->trim_enabled && s->applied_trim > 1130 && !s->wideband_stale);
    now = wideband_run(now, 300, 160);
    CHECK(s->wideband_stale == WB_STALE_TRIM && !s->trim_enabled);
    CHECK(s->applied_trim == 1024 && s->trim_q16 == 65536L && s->trim_allowed);
    /* Noise within the span is no answer; a real move is, at once. */
    for (i = 0; i < 600; i++) now = wideband_run(now, 100, (u16)(159U + i % 3U));
    CHECK(s->wideband_stale && s->applied_trim == 1024);
    now = wideband_run(now, 10, 155); CHECK(!s->wideband_stale);
    now = wideband_run(now, 500, 155); CHECK(s->trim_enabled && s->applied_trim > 1024);
    /* Stuck rich, the other way. */
    (void)wideband_setup(12, 3, 0, 0);
    now = wideband_run(1000, 4000, 130);
    CHECK(s->wideband_stale == WB_STALE_TRIM && s->applied_trim == 1024);
    /* Stuck, then a stall: still stuck. Key off gives it a new chance. */
    s->mode = ENGINE_STOPPED; now = wideband_run(now, 1000, 130);
    s->mode = ENGINE_RUNNING; now = wideband_run(now, 1000, 130); CHECK(s->wideband_stale);
    s->key_on = 0; now = wideband_run(now, 10, 130); CHECK(!s->wideband_stale);
}
static void test_wideband_healthy(void) {
    Controls *s = &ecu.control;
    u32 now = 1000;
    u16 i;
    (void)wideband_setup(12, 3, 180, 20);
    /* Resting on target for 20 minutes is right. */
    now = wideband_run(now, 1200000UL, 147); CHECK(!s->wideband_stale && s->trim_enabled);
    /* The mixture steps 14 % lean, then 14 % rich: the reading follows. */
    for (i = 0; i < 6000; i++) {
        now = wideband_run(now, 10, (u16)(147UL * 1167UL / s->applied_trim));
        CHECK(!s->wideband_stale);
    }
    CHECK(s->applied_trim > 1150);
    for (i = 0; i < 6000; i++) {
        now = wideband_run(now, 10, (u16)(147UL * 880UL / s->applied_trim));
        CHECK(!s->wideband_stale);
    }
    CHECK(s->applied_trim < 900);
    /* The trim limits change under a resting reading: no trim travel. */
    (void)wideband_setup(12, 3, 0, 0);
    now = wideband_run(1000, 5000, 147);
    s->trim_q16 = 80000L; s->wideband_trim = 80000L;
    ecu.cal.bytes[0][0x731] = 130; now = wideband_run(now, 200, 160);
    CHECK(!s->wideband_stale);
    /* A narrowband is not judged by it. */
    ecu.cal.bytes[0][0x600] = 0; ecu.cal.bytes[0][CAL_O2_DROP] = 0;
    s->wideband_stale = WB_STALE_CUT; now = wideband_run(now, 10, 160);
    CHECK(!s->wideband_stale && s->oxygen_ready);
}
static void test_wideband_overrun(void) {
    Controls *s = &ecu.control;
    u32 now;
    (void)wideband_setup(0, 0, 180, 20);
    now = wideband_run(1000, 1000, 147);
    /* Shorter than the time: not judged, however often. */
    s->dfco = 1; now = wideband_run(now, 1900, 147);
    s->dfco = 0; now = wideband_run(now, 2000, 147);
    s->dfco = 1; now = wideband_run(now, 1900, 147); CHECK(!s->wideband_stale);
    now = wideband_run(now, 200, 147); CHECK(s->wideband_stale == WB_STALE_CUT);
    /* Moving about at normal AFR does not clear it; air does. */
    s->dfco = 0; now = wideband_run(now, 5000, 160); now = wideband_run(now, 5000, 130);
    CHECK(s->wideband_stale == WB_STALE_CUT && !s->trim_enabled && s->applied_trim == 1024);
    s->dfco = 1; now = wideband_run(now, 500, 180); CHECK(!s->wideband_stale);
    s->dfco = 0; now = wideband_run(now, 2000, 150); CHECK(s->trim_enabled);
    /* Pegged at the lean end stop reads as out of range, and is an answer. */
    s->dfco = 1; now = wideband_run(now, 2200, 147); CHECK(s->wideband_stale == WB_STALE_CUT);
    ecu.sensors.oxygen.quality = QUALITY_RANGE; ecu.sensors.wideband_ready = 0;
    now = wideband_run(now, 10, 200); CHECK(!s->wideband_stale);
    /* Without a valid signal there is nothing to judge. */
    now = wideband_run(now, 10000, 100); CHECK(!s->wideband_stale);
    /* Switched off on the running engine. */
    ecu.sensors.oxygen.quality = QUALITY_VALID; ecu.sensors.wideband_ready = 1;
    now = wideband_run(now, 2200, 147); CHECK(s->wideband_stale);
    ecu.cal.bytes[0][CAL_WB_CUT_AFR] = 0; now = wideband_run(now, 10, 147); CHECK(!s->wideband_stale);
}
static void test_wideband_monitor(void) {
    u8 *c = wideband_setup(12, 3, 0, 0);
    u32 now = 1000;
    narrowband_test_reset();
    now = wideband_run(now, 1000, 160); narrowband_test_step(now);
    CHECK(ecu.diagnostics.support[0x2D] && !narrowband_test_failed());
    now = wideband_run(now, 3000, 160); narrowband_test_step(now);
    CHECK(tu5_events.live[0x2D] & 1U);
    CHECK(!ecu.diagnostics.support[0x45] && !ecu.diagnostics.support[0x3F] && !ecu.diagnostics.support[0x40]);
    now = wideband_run(now, 100, 150);
    /* No verdict from an invalid signal, a pass from a live one. */
    ecu.sensors.oxygen.quality = QUALITY_RANGE;
    narrowband_test_step(now); narrowband_test_step(now); narrowband_test_step(now);
    CHECK(tu5_events.live[0x2D] & 1U);
    ecu.sensors.oxygen.quality = QUALITY_VALID;
    narrowband_test_step(now); narrowband_test_step(now); narrowband_test_step(now);
    CHECK(!(tu5_events.live[0x2D] & 1U));
    /* Both checks off: as before, no such fault for a wideband. */
    c[CAL_WB_TRAVEL] = 0; narrowband_test_step(now); CHECK(!ecu.diagnostics.support[0x2D]);
}
static void test_wideband_limits(void) {
    static const struct { u16 at; u8 bad, good; } bytes[] = {
        {CAL_WB_TRAVEL, 2, 12}, {CAL_WB_TRAVEL, 26, 25}, {CAL_WB_TRAVEL, 41, 12},
        {CAL_WB_SPAN, 0, 1}, {CAL_WB_SPAN, 9, 8},
        {CAL_WB_CUT_AFR, 159, 160}, {CAL_WB_CUT_AFR, 200, 199},
        {CAL_WB_CUT_TIME, 4, 5}, {CAL_WB_CUT_TIME, 101, 100}};
    u8 *c = wideband_setup(12, 3, 180, 20);
    u16 error, i;
    CHECK(cal_validate(c, &error));
    for (i = 0; i < sizeof(bytes) / sizeof(bytes[0]); i++) {
        c[bytes[i].at] = bytes[i].bad; CHECK(!cal_validate(c, &error) && error == bytes[i].at);
        c[bytes[i].at] = bytes[i].good; CHECK(cal_validate(c, &error));
    }
    c[CAL_WB_TRAVEL] = 12; c[0x731] = 141; /* +10 % at most */
    CHECK(!cal_validate(c, &error) && error == CAL_WB_TRAVEL);
    c[CAL_WB_TRAVEL] = 0; c[CAL_WB_SPAN] = 99; CHECK(cal_validate(c, &error));
}
static void test_tu5_limits(void) {
    static const struct { u16 at; u8 bad, good; } bytes[] = {
        {CAL_TU5, 8, 7}, {CAL_O2_SILENT_LOW, 9, 81}, {CAL_O2_SILENT_LOW, 120, 81},
        {CAL_CRANK_PULSE_MS, 24, 25}, {CAL_CRANK_PULSE_MS, 251, 250},
        {CAL_CLOSED_SPARK_MIN, 141, 140}, {CAL_CLOSED_SPARK + 7U, 141, 140},
        {CAL_STFT_RAMP + 7U, 0, 1}, {CAL_ASE_DECAY + 15U, 0, 1}};
    u8 *c = tu5_setup();
    u16 error, i;
    CHECK(cal_validate(c, &error));
    for (i = 0; i < sizeof(bytes) / sizeof(bytes[0]); i++) {
        c[CAL_TU5] = 7;
        c[bytes[i].at] = bytes[i].bad; CHECK(!cal_validate(c, &error));
        c[bytes[i].at] = bytes[i].good; CHECK(cal_validate(c, &error));
    }
    c[CAL_IAC_MIN] = 5; CHECK(cal_validate(c, &error));
    put16(c + CAL_STFT_AXIS + 2, 500); CHECK(!cal_validate(c, &error) && error == CAL_STFT_AXIS);
    c[CAL_TU5] = 0; CHECK(cal_validate(c, &error)); /* unused tables are not checked */
    c = tu5_setup(); c[CAL_TU5] = CTL_CLOSED_SPARK;
    put16(c + CAL_CLOSED_SPARK_AXIS, (u16)(s16)-3001);
    CHECK(!cal_validate(c, &error) && error == CAL_CLOSED_SPARK_AXIS);
    /* All zero, as every tune up to 0.0.9 has them. */
    memset(tu5_setup() + CAL_TU5, 0, CAL_TU5_END - CAL_TU5);
    CHECK(cal_validate(ecu.cal.bytes[0], &error));
    /* The new settings may be tuned on the running engine, the reserve on
       both sides of them may not. */
    setup(); ecu.control.mode = ENGINE_RUNNING;
    CHECK(cal_begin()); ecu.cal.bytes[ecu.cal.active ^ 1U][CAL_IAC_MIN] = 3;
    ecu.cal.bytes[ecu.cal.active ^ 1U][CAL_TU5_END - 1U] = 3; CHECK(cal_commit(0));
    CHECK(cal_begin()); ecu.cal.bytes[ecu.cal.active ^ 1U][CAL_TU5 - 1U] ^= 1U;
    CHECK(!cal_commit(0) && ecu.cal.error_offset == CAL_TU5 - 1U);
}
