/* Scripted peripheral-owner invariants; live IRQ/timing tests are separate. */
#include "ecu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define LRE_BOARD_H
#define BOARD_RELEASED 1
#define IRQ_HANDLER(vector)
Ecu ecu;
static u16 CCM0, CCM1, CCM5, CCM6, CCM7, T0, T1, T7;
static u16 CC0, CC1, CC2, CC4, CC6, CC9, CC20, CC21, CC23, CC27, CC28, CC29, CC30;
static u16 CC0IR, CC1IR, CC2IR, CC4IR, CC6IR, CC9IR, CC9IE;
static u16 CC20IR, CC21IR, CC23IR, CC27IR, CC28IR, CC29IR, CC30IR;
static u8 PIN_COIL_A, PIN_COIL_B, PIN_INJ_1, PIN_INJ_4, PIN_INJ_3, PIN_INJ_2, PIN_TACH;
/* The OEM pass reads the coil port: a high pin is an idle coil. */
#define P2 ((u16)((PIN_COIL_A ? 1U : 0U) | (PIN_COIL_B ? 2U : 0U)))
static u16 irq_enabled, captured_value, period_value;
volatile u16 capture_schedule_counter;
static u32 clock_value;
static unsigned checks;
#define CHECK(x) do { checks++; assert(x); } while (0)
u16 hal_lock(void) { u16 old = irq_enabled; irq_enabled = 0; return old; }
void hal_unlock(u16 old) { irq_enabled = old; }
u32 hal_capture_clock(void) { return clock_value; }
u16 board_recent_period(u16 *captured) { *captured = captured_value; return period_value; }
u8 board_capture_snapshot(u16 *counter, u16 *captured, u16 *period) {
    *counter = T0; *period = board_recent_period(captured); return 1;
}
void hal_phase_arm(void) { }
void hal_phase_disarm(void) { }
void diagnostic_phase_arm(u32 stamp, u16 epoch, u8 tooth) {
    (void)stamp; (void)epoch; (void)tooth;
}
void diagnostic_rotation_ineligible(void) {}
void diagnostic_rotation_edge(u32 stamp, u16 epoch, u8 tooth, u8 gap, u8 valid) {
    (void)stamp; (void)epoch; (void)tooth; (void)gap; (void)valid;
}
void iac_disable(void) { }
void knock_invalidate(u8 reason) { (void)reason; }
s16 knock_advance(s16 base) { return base > 127 ? 127 : (base < -128 ? -128 : base); }
#include "../target/c167/engine_outputs.c"

static void setup(void) {
    memset(&ecu, 0, sizeof(ecu));
    CCM0 = CCM1 = CCM5 = CCM6 = CCM7 = T0 = T1 = T7 = 0;
    clock_value = captured_value = capture_schedule_counter = 0;
    period_value = 1000; irq_enabled = 1;
    board_outputs_init();
    ecu.rotation.state = ROT_VALID; ecu.rotation.normal = period_value;
    ecu.control.mode = ENGINE_RUNNING;
    ecu.authority.epoch = ecu.authority.plan.epoch = 1;
    ecu.authority.plan.max_age_ms = 1000;
    ecu.authority.plan.dwell_us = 500; ecu.authority.plan.pulse_us = 1000;
    ecu.authority.plan.dwell_feedback = 1;
    ecu.authority.plan.trigger10 = 1140;
    ecu.authority.plan.injection_phase10 = 840;
}
/* One OEM segment pass at boundary tooth 1/31 with its capture at stamp. */
static void segment(u8 tooth, u32 stamp, u16 counter) {
    clock_value = stamp; T1 = T7 = (u16)stamp; T0 = counter;
    capture_schedule_counter = counter;
    board_ignition_segment(tooth, stamp, counter, period_value);
}
/* Tooth period 1000 ticks -> 125 ticks per count before a measured segment;
   trigger 114.0, advance 0 -> fire 144 counts after the tooth-1 boundary. */
static void test_ignition(void) {
    EnginePlan cut;
    setup(); segment(1, 0, 0);
    /* 500 us = 625 ticks = 5 counts: slot 0 charge at 139 counts, coarse tooth
       17 + 3 substeps (CC6 path); fire tooth 17 + 8 substeps, kept until the
       coil charges. */
    CHECK(start_stage[0].mode == STAGE_COARSE && (CCM1 & 0xF00U) == 0x400U && CC6 == 17U);
    CHECK(start_stage[0].fraction == 3U && start_stage[0].cc6);
    CHECK(fire_stage[0].mode == STAGE_COARSE && fire_stage[0].value == 17U && fire_stage[0].fraction == 8U);
    CHECK(fire_pending[0] && PIN_COIL_A && !ecu.authority.coil_active[0]);
    T0 = 17; captured_value = 17000; T1 = captured_value; coil0_isr();
    CHECK((CCM1 & 0xF00U) == 0xC00U && CC6 == 17375U);    /* ROM fine: 3 x 125 */
    clock_value = T1 = T7 = CC6; coil0_isr();
    CHECK(!PIN_COIL_A && ecu.authority.coil_active[0] && CC9IE);
    CHECK((CCM0 & 15U) == 4U && CC0 == 17U && CC0IR);     /* stored coarse fire installed */
    CC0IR = 0; spark0_isr();
    CHECK((CCM0 & 15U) == 13U && CC0 == 18000U);           /* 8 x 125: toggle on T1 */
    T1 = CC9 = (u16)(charge_at[0] + 450U); dwell_feedback_isr();
    CHECK(feedback_seen[0] && feedback_interval[0] == 450 && !CC9IE);
    T1 = CC0; spark0_isr();
    CHECK(PIN_COIL_A && !ecu.authority.coil_active[0] && feedback_ready[0] && !fire_pending[0]);
    CHECK(!(CCM0 & 15U) && !(CCM5 & 15U));

    /* Revocation: nothing armed survives; no pass while inhibited. */
    setup(); segment(1, 0, 0); safety_inhibit(INH_SYNC, 0);
    coil0_isr(); spark0_isr();
    CHECK(PIN_COIL_A && PIN_COIL_B && !(CCM0 & 0x0FFU) && !(CCM1 & 0xF0FU));
    CHECK(start_stage[0].mode == STAGE_NONE && fire_stage[0].mode == STAGE_NONE && !CC9IE);
    segment(31, 30000, 30);
    CHECK(start_stage[0].mode == STAGE_NONE && start_stage[1].mode == STAGE_NONE);
    safety_conditions(0, 0); ecu.authority.plan.epoch = ecu.authority.epoch;
    segment(1, 60000, 58); CHECK(start_stage[0].mode == STAGE_COARSE);
    cut = ecu.authority.plan; cut.spark_cut = CUT_REV; cut.fuel_cut = CUT_REV;
    CHECK(safety_publish(&cut));
    CHECK(start_stage[0].mode == STAGE_NONE && !(CCM1 & 0xF0FU) && !(CCM7 & 0xFFFU));

    /* A coarse charge serviced two teeth late is dropped and counted. */
    setup(); segment(1, 0, 0); T0 = 19; coil0_isr();
    CHECK(PIN_COIL_A && !ecu.authority.inhibits && ecu.authority.late_events == 1);
    /* Soft spark cut: the shared owner refuses the charge without a fault. */
    setup(); segment(1, 0, 0); ecu.authority.plan.soft_spark = 100;
    T0 = 17; T1 = captured_value = 17000; coil0_isr();
    clock_value = T1 = T7 = CC6; coil0_isr();
    CHECK(PIN_COIL_A && start_stage[0].mode == STAGE_NONE && !ecu.authority.inhibits);
}
static void test_injection(void) {
    setup(); board_schedule(0);
    CHECK(injector_phase[0] == 1 && PIN_INJ_1 && PIN_INJ_4);
    CHECK(CC30 == 14000 && CC28 == 14000);
    T7 = CC30; PIN_INJ_1 = PIN_INJ_4 = 0; /* hardware start */
    injector0_isr(); injector1_isr();
    CHECK(CC30 == 15250 && CC28 == 15250 && injector_phase[0] == 2);
    T7 = CC30; PIN_INJ_1 = PIN_INJ_4 = 1; /* hardware end */
    injector0_isr(); injector1_isr();
    CHECK(!ecu.authority.injector_active[0] && !(CCM7 & 0xF0FU));
    setup(); board_schedule(0); safety_inhibit(INH_SYNC, 0);
    CHECK(PIN_INJ_1 && PIN_INJ_4 && !(CCM7 & 0xFFFU));
    /* 0.0.8: a deadline disarms starts not yet begun ... */
    setup(); board_schedule(0); safety_inhibit(INH_DEADLINE, 0);
    CHECK(PIN_INJ_1 && PIN_INJ_4 && !(CCM7 & 0xFFFU) && !injector_phase[0]);
    CHECK(!ecu.authority.injector_active[0] && !ecu.authority.injector_active[1]);
    /* ... but an open pulse keeps its end compare and closes on time. */
    setup(); board_schedule(0);
    T7 = CC30; PIN_INJ_1 = PIN_INJ_4 = 0; injector0_isr(); injector1_isr();
    CHECK(injector_phase[0] == 2 && CC30 == 15250);
    safety_inhibit(INH_DEADLINE, 0);
    CHECK(!PIN_INJ_1 && !PIN_INJ_4 && injector_phase[0] == 2 && (CCM7 & 0xF0FU));
    CHECK(ecu.authority.injector_active[0] && ecu.authority.injector_active[1]);
    T7 = CC30; PIN_INJ_1 = PIN_INJ_4 = 1; injector0_isr(); injector1_isr();
    CHECK(!ecu.authority.injector_active[0] && !(CCM7 & 0xF0FU) && !injector_phase[0]);
    /* Any other reason still closes an open pulse at once. */
    setup(); board_schedule(0);
    T7 = CC30; PIN_INJ_1 = PIN_INJ_4 = 0; injector0_isr(); injector1_isr();
    safety_inhibit(INH_DEADLINE | INH_SYNC, 0);
    CHECK(PIN_INJ_1 && PIN_INJ_4 && !(CCM7 & 0xFFFU) && !ecu.authority.injector_active[0]);
}
/* A cranking pulse over 25 ms: the end compare lets whole T7 rounds pass with
   the toggle disabled, then closes the injector in hardware. */
static void long_pulse(u32 ticks, u8 rounds, u16 tail) {
    u8 i;
    setup(); ecu.control.mode = ENGINE_CRANKING;
    ecu.authority.plan.dwell_us = 0;
    ecu.rotation.normal = period_value = 6000; /* 208 rpm */
    ecu.authority.plan.pulse_us = 65535U; ecu.authority.plan.long_ticks = ticks;
    ecu.rotation.tooth = 0; capture_schedule_counter = 0;
    board_schedule(0);
    if (injector_phase[0] != 1U) { /* phase too far ahead: start it directly */
        injection_at = 5000; injection_window = ticks;
        CHECK(hal_injector_start(0, ticks) == 1U && hal_injector_start(1, ticks) == 1U);
        CHECK(hal_injector_start(2, ticks) == 1U && hal_injector_start(3, ticks) == 1U);
        for (i = 0; i < 4U; i++) ecu.authority.injector_active[i] = 1;
    }
    CHECK(injector_rounds[0] == rounds && (u16)(injector_end[0] - injection_at) == tail);
    T7 = injection_at; PIN_INJ_1 = PIN_INJ_4 = PIN_INJ_3 = PIN_INJ_2 = 0;
    injector0_isr(); injector1_isr(); injector2_isr(); injector3_isr();
    for (i = rounds; i > 1U; i--) {
        CHECK((CCM7 & 0xFFFU) == 0x444U && (CCM5 & 0xF000U) == 0x4000U); /* no toggle */
        CHECK(CC30 == injector_end[0] && CC23 == injector_end[3]);
        CHECK(ecu.authority.injector_active[0] && !PIN_INJ_1 && injector_phase[0] == 2);
        T7 = CC30; injector0_isr(); injector1_isr(); injector2_isr(); injector3_isr();
    }
    CHECK((CCM7 & 0xFFFU) == 0x555U && (CCM5 & 0xF000U) == 0x5000U);
    CHECK(!PIN_INJ_1 && !PIN_INJ_2 && ecu.authority.injector_active[0]);
}
static void long_pulse_end(void) {
    T7 = CC30; PIN_INJ_1 = PIN_INJ_4 = PIN_INJ_3 = PIN_INJ_2 = 1;
    injector0_isr(); injector1_isr(); injector2_isr(); injector3_isr();
    CHECK(!(CCM7 & 0xFFFU) && !(CCM5 & 0xF000U) && !injector_phase[0] && !injector_phase[3]);
    CHECK(!ecu.authority.injector_active[0] && !ecu.authority.injector_active[3]);
    CHECK(!ecu.authority.late_events && !ecu.authority.inhibits);
}
static void test_long_injection(void) {
    long_pulse(31251UL, 1, 31251U); long_pulse_end();
    long_pulse(60000UL, 1, 60000U); long_pulse_end();
    long_pulse(65536UL, 2, INJECTOR_ROUND_MIN); long_pulse_end(); /* tail kept clear of the start */
    long_pulse(125000UL, 2, 59464U); long_pulse_end();
    long_pulse(312500UL, 5, 50356U); long_pulse_end();
    /* Sync loss closes it at once in every round. */
    long_pulse(125000UL, 2, 59464U); safety_inhibit(INH_SYNC, 0);
    CHECK(PIN_INJ_1 && PIN_INJ_4 && PIN_INJ_3 && PIN_INJ_2 && !(CCM7 & 0xFFFU) && !(CCM5 & 0xF000U));
    CHECK(!injector_phase[0] && !ecu.authority.injector_active[0]);
    /* The engine catches: the running plan does not touch the open pulse. */
    long_pulse(312500UL, 5, 50356U);
    ecu.control.mode = ENGINE_RUNNING; ecu.authority.plan.long_ticks = 0; ecu.authority.plan.pulse_us = 5000;
    CHECK(injector_phase[0] == 2 && ecu.authority.injector_active[0]); long_pulse_end();
    /* Without a long plan the 25 ms limit stands. */
    setup(); injection_at = 5000; injection_window = INJECTOR_LONG_TICKS;
    CHECK(!hal_injector_start(0, 31251UL) && hal_injector_start(0, 31250UL) == 1U);
    CHECK(!injector_rounds[0] && injector_end[0] == (u16)(5000U + 31250U));
    ecu.authority.plan.long_ticks = 40000UL; CHECK(!hal_injector_start(1, INJECTOR_LONG_TICKS + 1UL));
}
static void queue_injection(u32 origin) {
    setup();
    ecu.authority.plan.dwell_us = 0; /* isolate the injector owner */
    ecu.rotation.normal = period_value = 500;
    ecu.authority.plan.pulse_us = 20000; /* 83.3% of a 24 ms revolution */
    clock_value = origin; T7 = (u16)origin;
    board_schedule(origin);
    CHECK(CC30 == (u16)(origin + 7000UL));
    clock_value = origin + 7000UL; T7 = (u16)clock_value;
    PIN_INJ_1 = PIN_INJ_4 = 0; injector0_isr(); injector1_isr();
    CHECK(CC30 == (u16)(origin + 32000UL));
    ecu.rotation.tooth = 30; capture_schedule_counter = 30;
    clock_value = origin + 15000UL; T7 = (u16)clock_value;
    board_schedule(clock_value);
    CHECK(pending_injection[0].ready && pending_injection[0].clock == origin + 37000UL);
    CHECK(CC30 == (u16)(origin + 32000UL) && injector_phase[0] == 2);
    /* Repeated scheduling cannot overwrite or consume the queued start. */
    board_schedule(clock_value);
    CHECK(!ecu.authority.inhibits && pending_injection[0].ready);
}
static void finish_pair(u32 clock) {
    clock_value = clock; T7 = (u16)clock;
    PIN_INJ_1 = 1; injector0_isr();
    CHECK(pending_injection[0].ready && !ecu.authority.injector_active[0]);
    PIN_INJ_4 = 1; injector1_isr();
}
static void test_pending_injection(void) {
    static const u32 origins[] = {0, 50000UL, 0xFFFFC000UL};
    unsigned i;
    EnginePlan cut;
    for (i = 0; i < sizeof(origins) / sizeof(origins[0]); i++) {
        u32 origin = origins[i];
        queue_injection(origin); finish_pair(origin + 32000UL);
        CHECK(!ecu.authority.inhibits && !pending_injection[0].ready);
        CHECK(injector_phase[0] == 1 && injector_phase[1] == 1);
        CHECK(CC30 == (u16)(origin + 37000UL) && CC28 == CC30);
        CHECK(PIN_INJ_1 && PIN_INJ_4 && ecu.authority.injector_active[0]);
        clock_value = origin + 37000UL; T7 = (u16)clock_value;
        PIN_INJ_1 = PIN_INJ_4 = 0; injector0_isr(); injector1_isr();
        CHECK(CC30 == (u16)(origin + 62000UL) && CC28 == CC30);
    }
    queue_injection(0); ecu.authority.plan.soft_fuel = 100;
    finish_pair(32000);
    CHECK(!pending_injection[0].ready && !ecu.authority.injector_active[0]);
    CHECK(ecu.authority.fuel_accumulator[0] == 0 && !ecu.authority.inhibits);
    queue_injection(0); ecu.milliseconds = 1001; finish_pair(32000);
    CHECK(!pending_injection[0].ready && !ecu.authority.injector_active[0]);
    queue_injection(0); ecu.authority.epoch++; finish_pair(32000);
    CHECK(!pending_injection[0].ready && !ecu.authority.injector_active[0]);
    queue_injection(0); finish_pair(37000);
    /* 0.0.8: a late queued start goes out at once (OEM), 128 ticks ahead,
       its window shortened by the delay; counted, no deadline latch. */
    CHECK(!ecu.authority.inhibits && !pending_injection[0].ready && ecu.authority.late_events == 1);
    CHECK(injector_phase[0] == 1 && injector_phase[1] == 1 && ecu.authority.injector_active[0]);
    CHECK(CC30 == 37128U && CC28 == CC30 && (u16)(injector_end[0] - CC30) == 25000U);
    CHECK(injection_window == 28125U - 128U);
    /* A start delayed past its whole window is skipped: it would overrun
       the pair's next event. */
    queue_injection(0); finish_pair(37000UL + 28000UL);
    CHECK(!ecu.authority.inhibits && !pending_injection[0].ready && ecu.authority.late_events == 1);
    CHECK(PIN_INJ_1 && PIN_INJ_4 && !(CCM7 & 0xF0FU)); /* pair 1 keeps its own event */
    /* A late start keeps only what remains of its window. */
    queue_injection(0); finish_pair(37000UL + 5000UL);
    CHECK(ecu.authority.late_events == 1 && ecu.authority.injector_active[0]);
    CHECK((u16)(injector_end[0] - CC30) == 28125U - 5128U && ecu.authority.injector_clamps == 1);
    queue_injection(0); safety_inhibit(INH_SYNC, 0);
    CHECK(!pending_injection[0].ready && !ecu.authority.injector_active[0]);
    queue_injection(0); cut = ecu.authority.plan; cut.fuel_cut = CUT_REV;
    CHECK(safety_publish(&cut) && !pending_injection[0].ready);
    CHECK(PIN_INJ_1 && PIN_INJ_4 && !(CCM7 & 0xFFFU));
}
static void test_fine_and_reschedule(void) {
    u16 at;
    /* ROM fine stage on the latest interval, used as measured. */
    setup(); period_value = 1000; captured_value = 9000; T0 = 5;
    CHECK(fine(8, 0, 0, 5, &at) && at == 10000);
    CHECK(fine(3, 100, 1, 5, &at) && at == 9275);          /* 3 x 125 - 100 */
    CHECK(fine(1, 100, 1, 5, &at) && at == 9250);          /* max(125 - 100, 2 x 125) */
    setup(); period_value = 3000; captured_value = 9000; T0 = 5;
    CHECK(fine(8, 0, 0, 5, &at) && at == 12000 && !ecu.authority.inhibits);
    setup(); period_value = 40; captured_value = 9000; T0 = 5;
    CHECK(fine(8, 0, 0, 5, &at) && at == 9040 && !ecu.authority.inhibits);
    /* No interval at all: only this stage is dropped. */
    setup(); period_value = 0; T0 = 5;
    CHECK(!fine(8, 0, 0, 5, &at) && !ecu.authority.inhibits && ecu.authority.late_events == 1);
    /* One tooth late never revokes angle either. */
    setup(); period_value = 40; T0 = 6;
    (void)fine(8, 0, 0, 5, &at);
    CHECK(!ecu.authority.inhibits);
    /* A lost charge compare is not a fault: the next pass cancels and
       reprograms both charge compares (38036), as the ROM does. */
    setup(); segment(1, 0, 0);
    CCM1 &= 0xF0FFU;                                       /* compare lost */
    segment(31, 30000, 30);
    CHECK(!ecu.authority.inhibits && start_stage[0].mode == STAGE_NONE);
    segment(1, 60000, 58);
    CHECK(!ecu.authority.inhibits && start_stage[0].mode == STAGE_COARSE && CC6 == 75U);
}
static void charge_first_coil(void) {
    setup(); ecu.authority.plan.dwell_us = 3000;
    segment(1, 0, 0);
    T0 = CC6; T1 = captured_value = (u16)(T0 * period_value);
    coil0_isr();
    clock_value = T1 = T7 = CC6; coil0_isr();
    CHECK(!PIN_COIL_A && ecu.authority.coil_active[0]);
}
static void test_charge_revocation(void) {
    static const u16 reasons[] = {INH_SYNC, INH_STALE, INH_POWER, INH_CAL, INH_SERVICE, INH_DEADLINE};
    unsigned i;
    for (i = 0; i < sizeof(reasons) / sizeof(reasons[0]); i++) {
        u16 original_fire;
        charge_first_coil(); original_fire = active_fire_at[0];
        safety_inhibit(reasons[i], 0);
        CHECK(!PIN_COIL_A && ecu.authority.coil_active[0] && ecu.authority.spark_draining == 1);
        CHECK(start_stage[0].mode == STAGE_NONE && start_stage[1].mode == STAGE_NONE);
        CHECK(!CC9IE && !coil_admit(1, ecu.authority.epoch, 3000));
        if (reasons[i] & (INH_SYNC | INH_DEADLINE))
            CHECK(active_fire_timed[0] && CC0 == original_fire);
        if (!active_fire_timed[0]) {
            T0 = active_fire_counter[0]; T1 = captured_value = (u16)(T0 * period_value);
            spark0_isr();
            CHECK(!PIN_COIL_A);
        }
        T1 = CC0; spark0_isr();
        CHECK(PIN_COIL_A && !ecu.authority.coil_active[0] && !ecu.authority.spark_draining);
        CHECK(!feedback_ready[0] && !(CCM5 & 15U));
    }
    charge_first_coil(); safety_inhibit(INH_OUTPUT, 0);
    CHECK(PIN_COIL_A && !ecu.authority.coil_active[0] && !ecu.authority.spark_draining);
    charge_first_coil();
    { EnginePlan cut = ecu.authority.plan; cut.spark_cut = CUT_REV;
      CHECK(safety_publish(&cut) && !PIN_COIL_A && ecu.authority.spark_draining == 1); }
    CHECK(!service_enter(0));
}
static void test_feedback_policy(void) {
    charge_first_coil();
    CC9 = (u16)(charge_at[0] - 1U); dwell_feedback_isr();
    CHECK(!feedback_seen[0] && feedback_bad[0] && ecu.authority.feedback_invalid[0] == 1);
    setup(); ecu.authority.plan.dwell_us = 3000;
    dwell_state[0].correction = 1875; dwell_state[0].duration = 5625; dwell_base[0] = 3750;
    feedback_ready[0] = 1; completed_missing[0] = 1; completed_bad[0] = completed_fallback[0] = 0;
    board_schedule(0);
    CHECK(dwell_state[0].correction == 0 && ecu.authority.feedback_missing[0] == 1);
    CHECK(next_dwell[0] == 3750 && ecu.authority.feedback_correction[0] == 0);
    setup(); ecu.authority.plan.dwell_feedback = 0;
    dwell_state[0].correction = 1875; dwell_state[0].duration = 2500; dwell_base[0] = 625;
    board_schedule(0);
    CHECK(next_dwell[0] == 625 && !ecu.authority.feedback_correction[0]);
    CHECK(!ecu.authority.feedback_missing[0]);
    setup(); segment(1, 0, 0); T0 = (u16)(CC6 + 2U); coil0_isr();
    CHECK(start_stage[0].mode == STAGE_NONE && !ecu.authority.inhibits && ecu.authority.late_events == 1);
}
static void test_split(void) {
    u32 n;
    OemAngleStage s;
    for (n = 0; n <= 65535UL; n++) {
        oem_angle_split((u16)n, &s);
        CHECK((u32)s.teeth * 8UL + s.fraction == n);
        CHECK(s.fraction <= 9 && (!s.teeth || s.fraction >= 2));
        CHECK(us_ticks((u16)n) == (u16)((n * 5UL + 3UL) / 4UL));
    }
}

static void test_rotation_boundaries(void) {
    u32 normal, dt, stamp = 0x30UL;
    u32 points[9];
    unsigned i, state;
    s16 offset;
    u8 noise, gap, irregular, expected;
    /* Independent widened ratios exercise both sides of every decoder
       threshold, the 7281 fast-path boundary, timeout and timestamp wrap. */
    for (normal = 0; normal <= 7283UL; normal++) {
        points[0] = 100; points[1] = normal / 2;
        points[2] = normal * 5 / 2; points[3] = normal * 9 / 2;
        points[4] = normal * 3 / 5; points[5] = normal * 9 / 5;
        points[6] = 7281; points[7] = 250000; points[8] = 12500;
        for (i = 0; i < 9; i++) for (offset = -1; offset <= 1; offset++) {
            if (!points[i] && offset < 0) continue;
            dt = points[i] + (u32)(s32)offset;
            gap = (u8)(normal && dt * 2 > normal * 5 && dt * 2 < normal * 9);
            irregular = (u8)(normal && (dt * 5 < normal * 3 || dt * 5 > normal * 9));
            for (state = ROT_UNSYNCED; state <= ROT_VALID; state++) {
                /* Without angle the search has no ratio limits of its own. */
                u8 valid = (u8)(state == ROT_VALID);
                noise = (u8)(dt < 100 || (valid && dt < normal / 2));
                memset(&ecu.rotation, 0, sizeof(ecu.rotation));
                ecu.rotation.state = (u8)state;
                ecu.rotation.seen = 1; ecu.rotation.tooth = 13;
                ecu.rotation.normal = normal; ecu.rotation.last = stamp - dt;
                ecu.authority.inhibits = 0;
                expected = noise ? (u8)state : dt > 250000 ? ROT_UNSYNCED :
                    !valid ? (u8)state : gap ? ROT_ACQUIRING : irregular ? ROT_UNSYNCED : (u8)state;
                CHECK(rotation_edge(stamp) == (u8)(!noise && expected == ROT_VALID));
                CHECK(ecu.rotation.state == expected);
                CHECK(ecu.rotation.last == (noise ? stamp - dt : stamp));
                CHECK(ecu.rotation.normal == (noise ? normal : dt > 250000 ? 0 : (valid && gap) ? normal : dt));
                CHECK(ecu.rotation.tooth == (noise || dt > 250000 ? 13 : (valid && gap) ? 0 : 14));
            }
        }
    }
}

/* 0.0.8: per-event output faults lose that event only. */
static void test_output_faults(void) {
    u16 epoch;
    /* Coil watchdog: that coil off, its stored fire dropped, no latch. */
    charge_first_coil(); watchdog0_isr();
    CHECK(PIN_COIL_A && !ecu.authority.coil_active[0] && !ecu.authority.inhibits);
    CHECK(fire_stage[0].mode == STAGE_NONE && !fire_pending[0] && !(CCM5 & 15U));
    CHECK(ecu.authority.coil_timeouts == 1 && ecu.authority.coil_timeout_run[0] == 1);
    /* The third trip in a row on one coil while running latches. */
    charge_first_coil(); ecu.authority.coil_timeout_run[0] = 2; watchdog0_isr();
    CHECK((ecu.authority.inhibits & INH_OUTPUT) && ecu.authority.trip_source == TRIP_COIL_WATCHDOG);
    CHECK(PIN_COIL_A && PIN_COIL_B);
    /* Not while cranking, and a normal fire resets the run. */
    charge_first_coil(); ecu.control.mode = ENGINE_CRANKING;
    ecu.authority.coil_timeout_run[0] = 2; watchdog0_isr();
    CHECK(!ecu.authority.inhibits && !ecu.authority.coil_timeout_run[0]);
    charge_first_coil(); ecu.authority.coil_timeout_run[0] = 2;
    if (!active_fire_timed[0]) {
        T0 = active_fire_counter[0]; T1 = captured_value = (u16)(T0 * period_value);
        spark0_isr();
    }
    T1 = CC0; spark0_isr();
    CHECK(PIN_COIL_A && !ecu.authority.coil_timeout_run[0]);
    /* Injector end already passed at the start edge: closed now, counted. */
    setup(); board_schedule(0);
    T7 = (u16)(CC30 + 2000U); PIN_INJ_1 = PIN_INJ_4 = 0;
    injector0_isr(); injector1_isr();
    CHECK(PIN_INJ_1 && PIN_INJ_4 && !ecu.authority.inhibits && ecu.authority.late_events == 2);
    CHECK(!injector_phase[0] && !ecu.authority.injector_active[0] && !ecu.authority.injector_active[1]);
    /* 0.0.8: a pulse longer than the pair's injection interval (one
       revolution less 1/16) is shortened so it ends before the next event:
       400-tick teeth -> 24000-tick revolution -> 22500-tick window. */
    setup(); ecu.authority.plan.dwell_us = 0;
    ecu.rotation.normal = period_value = 400; ecu.authority.plan.pulse_us = 20000;
    board_schedule(0);
    CHECK(!ecu.authority.inhibits && injector_phase[0] == 1);
    CHECK((u16)(injector_end[0] - CC30) == 22500U && (u16)(injector_end[1] - CC28) == 22500U);
    CHECK((u16)(injector_end[2] - CC29) == 22500U);
    CHECK(ecu.authority.injector_clamps == 2); /* once per pair, both pairs due */
    /* A pulse over the compare limit is clamped and counted. */
    setup(); ecu.rotation.normal = period_value = 2000; ecu.authority.plan.pulse_us = 30000;
    board_schedule(0);
    CHECK(!ecu.authority.inhibits && ecu.authority.injector_clamps >= 1);
    CHECK((u16)(injector_end[0] - CC30) == INJECTOR_MAX_TICKS);
    /* Cranking: skip a charge whose fire is more than 6 ms away, measured on
       the crank: one tooth and 4/8 at 6000 ticks a tooth, 2000 ticks into
       this tooth, is 7000 ticks. The boundary prediction is not used. */
    setup(); ecu.control.mode = ENGINE_CRANKING; oem.dwell[0] = 3750;
    epoch = ecu.authority.epoch;
    fire_stage[0].mode = STAGE_COARSE; fire_stage[0].epoch = epoch;
    fire_stage[0].value = 21; fire_stage[0].fraction = 4;
    T0 = 20; period_value = 6000; captured_value = 1000; T1 = 3000;
    fire_stage[0].predicted = (u16)(T1 + 20000U);
    charge(0, 0, epoch);
    CHECK(!PIN_COIL_A && ecu.authority.coil_active[0] && !ecu.authority.late_events);
    /* The same angle on a crank that has almost stopped: 11000 ticks. */
    setup(); ecu.control.mode = ENGINE_CRANKING; oem.dwell[0] = 3750;
    epoch = ecu.authority.epoch;
    fire_stage[0].mode = STAGE_COARSE; fire_stage[0].epoch = epoch;
    fire_stage[0].value = 21; fire_stage[0].fraction = 4;
    T0 = 20; period_value = 8000; captured_value = 1000; T1 = 2000;
    fire_stage[0].predicted = (u16)(T1 + 3000U);
    charge(0, 0, epoch);
    CHECK(PIN_COIL_A && !ecu.authority.coil_active[0] && ecu.authority.late_events == 1);
    /* A timed fire is judged by its compare time. */
    fire_stage[0].mode = STAGE_TIMED; fire_stage[0].value = (u16)(T1 + 7600U);
    charge(0, 0, epoch);
    CHECK(PIN_COIL_A && ecu.authority.late_events == 2);
    fire_stage[0].value = (u16)(T1 + 4000U);
    charge(0, 0, epoch);
    CHECK(!PIN_COIL_A && ecu.authority.coil_active[0]);
    /* Running: no such limit. */
    setup(); ecu.control.mode = ENGINE_RUNNING; oem.dwell[0] = 3750;
    epoch = ecu.authority.epoch;
    fire_stage[0].mode = STAGE_TIMED; fire_stage[0].epoch = epoch;
    T1 = 2000; fire_stage[0].value = (u16)(T1 + 9000U);
    charge(0, 0, epoch);
    CHECK(!PIN_COIL_A && ecu.authority.coil_active[0] && !ecu.authority.late_events);
    /* Read-back used by the stall recovery. */
    setup(); CHECK(hal_outputs_off());
    charge_first_coil(); CHECK(!hal_outputs_off());
    safety_inhibit(INH_OUTPUT, 0); CHECK(hal_outputs_off());
}
/* The half turn timed between boundaries, and the hand-over of the advance:
   a plan published between two boundaries is used at the second one. */
static void test_half_turn_and_advance(void) {
    EnginePlan next;
    setup(); segment(1, 0, 0);
    CHECK(!ecu.rotation.half);                             /* nothing timed yet */
    segment(31, 30000, 30);
    CHECK(ecu.rotation.half == 15000U && ecu.rotation.half_epoch == ecu.rotation.epoch);
    ecu.rotation.rpm = 1111;
    CHECK(rotation_half_rpm(&ecu.rotation) == 1250);
    segment(1, 70000, 58);                                 /* the slower half with the gap: 28 edges */
    CHECK(ecu.rotation.half == 20000U && rotation_half_rpm(&ecu.rotation) == 937);
    ecu.rotation.epoch++;                                  /* sync lost and found: not the old half turn */
    CHECK(rotation_half_rpm(&ecu.rotation) == 1111);
    segment(31, 100000, 88);                               /* first boundary of the new epoch */
    CHECK(!ecu.rotation.half && rotation_half_rpm(&ecu.rotation) == 1111);
    segment(1, 130000, 116);
    CHECK(ecu.rotation.half == 15000U && rotation_half_rpm(&ecu.rotation) == 1250);
    ecu.rotation.rpm = 0;                                  /* stopped */
    CHECK(!rotation_half_rpm(&ecu.rotation));
    /* Too slow for the 16-bit half turn. */
    setup(); segment(1, 0, 0); segment(31, 131072UL, 30); ecu.rotation.rpm = 280;
    CHECK(!ecu.rotation.half && rotation_half_rpm(&ecu.rotation) == 280);
    /* An edge count that does not fit a half turn is not a speed. */
    setup(); segment(1, 0, 0); segment(31, 30000, 29); CHECK(!ecu.rotation.half);

    setup(); oem_prepare(); segment(1, 0, 0);
    CHECK(oem.adv[0] == 0U);
    next = ecu.authority.plan; next.advance10 = 150;
    CHECK(safety_publish(&next)); hal_plan_published();
    CHECK(irq_enabled);
    segment(31, 30000, 30);
    CHECK((s8)oem.adv[0] == 20);                           /* 15 deg in 0.75 deg counts */
    next.advance10 = -98; CHECK(safety_publish(&next)); hal_plan_published();
    segment(1, 60000, 58);
    CHECK((s8)oem.adv[0] == -13);
    oem_prepare(); CHECK((s8)next_advance == -13);         /* decode and foreground agree */
}
int main(void) {
    test_ignition(); test_injection(); test_long_injection(); test_pending_injection(); test_fine_and_reschedule();
    test_charge_revocation(); test_feedback_policy(); test_output_faults();
    test_split(); test_rotation_boundaries(); test_half_turn_and_advance();
    printf("PASS %u staged-output/decoder assertions\n", checks);
    return 0;
}
