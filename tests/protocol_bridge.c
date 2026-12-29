#include "ecu.h"
#include "control.h"
#include "knock.h"
#include "lifecycle.h"
#include "stream.h"
#include <string.h>
extern u8 fake_tx[256];
extern u16 fake_tx_count;
void bridge_reset(void) {
    ecu_init(1);
    cal_example(ecu.cal.bytes[0]);
    ecu.cal.valid = 1;
    ecu.cal.generation = 1;
}
u16 bridge_exchange(const u8 *request, u16 count, u8 *response) {
    u16 i;
    fake_tx_count = 0;
    for (i = 0; i < count; i++)
        protocol_receive(request[i]);
    for (i = 0; i < 200; i++)
        protocol_poll(0);
    memcpy(response, fake_tx, fake_tx_count);
    return fake_tx_count;
}

void bridge_sync_losses(u32 losses) { ecu.rotation.losses = losses; }
/* Command 13 version 4 detail: a recovered IAC fault and a noise loss. */
void bridge_iac_detail(void) {
    ecu.iac.state = IAC_READY;
    ecu.iac.target = 300;
    ecu.iac.last_fault = 7;
    ecu.iac.retries = 2;
    ecu.iac.fault_count = 1000;
    ecu.iac.response = 0xC0;
    ecu.control.idle_mode = IDLE_FEEDBACK;
    ecu.control.idle_integral = -12345L;
    ecu.control.idle_spark10 = -35;
    ecu.rotation.loss_reason = ROT_LOSS_NOISE;
    ecu.rotation.loss_tooth = 11;
    ecu.authority.first_reason = INH_SYNC;
    timing_health.capture_resyncs = 0x1234;
    timing_health.capture_overruns = 3;
}

/* Live stream: one control pass with a random but valid engine state. The
   request path is the raw wire, as on the car: bridge_wire_write queues
   request bytes, bridge_wire_read takes what the ECU sent. */
extern u8 fake_uart_busy, fake_uart_rate;
static u32 noise = 1;
static u32 pick(u32 limit) {
    noise = noise * 1664525UL + 1013904223UL;
    return (noise >> 8) % limit;
}
void bridge_seed(u32 seed) { noise = seed; }
/* wild: 0 = steady values with sensor noise, 1..100 = chance in percent that
   a value jumps anywhere in its range. */
static s32 vary(s32 value, s32 low, s32 high, u8 wild) {
    if (pick(100) < wild)
        return low + (s32)pick((u32)(high - low + 1L));
    return clamp32(value + (s32)pick(7) - 3, low, high);
}
void bridge_pass(u16 elapsed, u8 wild, u8 *frame) {
    Controls *s = &ecu.control;
    Sensors *in = &ecu.sensors;
    const u8 *c = cal_active();
    Rotation r;
    EnginePlan plan;
    u32 now = ecu.milliseconds += elapsed;
    ecu.rotation.rpm = (u16)vary(ecu.rotation.rpm, 0, 12000, wild);
    ecu.rotation.state = pick(50) ? ROT_VALID : ROT_UNSYNCED;
    in->map.value = (s16)vary(in->map.value, 0, 255, wild);
    in->tps.value = (s16)vary(in->tps.value, 0, 1000, wild);
    in->oxygen_mv = (u16)(vary((s32)in->oxygen_mv * 1023L / 5000L, 0, 1023, wild) * 5000L / 1023L);
    in->afr10 = (u16)(c[0x601] + ((u32)in->oxygen_mv * 1023UL + 4999UL) / 5000UL * (c[0x602] - c[0x601]) / 1023UL);
    in->oxygen.quality = pick(20) ? QUALITY_VALID : QUALITY_RANGE;
    in->stamp = now;
    s->mode = pick(30) ? ENGINE_RUNNING : ENGINE_CRANKING;
    s->trim_enabled = (u8)(pick(10) != 0);
    s->applied_trim = (u16)vary(s->applied_trim, 700, 1300, wild);
    s->idle_integral = vary(s->idle_integral / 100, -2200, 2200, wild) * 100L;
    s->idle_spark10 = (s16)vary(s->idle_spark10, -100, 100, wild);
    s->idle_target = (u16)vary(s->idle_target, 600, 2000, wild);
    s->idle_decay_q8 = pick(4) ? 0 : (s32)(700UL + pick(3000)) << 8;
    ecu.iac.position = (u16)vary(ecu.iac.position, 0, 300, wild);
    ecu.iac.target = (u16)vary(ecu.iac.target, 0, 300, wild);
    if (pick(100) < wild) {
        ecu.rotation.losses += pick(3);
        ecu.authority.inhibits = (u16)pick(512);
        ecu.cal.dirty = (u8)pick(2);
        s->idle_mode = (u8)pick(6);
        s->afterstart = (u16)(100 + pick(400));
        s->ae_percent = (u16)(100 + pick(400));
        vehicle.gear = (u8)pick(6);
        s->dfco = (u8)pick(2);
        vehicle.antilag = (u8)pick(2);
    }
    rotation_snapshot(&r);
    memset(&plan, 0, sizeof(plan));
    fuel_plan(now, &r, c, &plan);
    if (pick(100) < wild) { /* after the plan, which recomputes some of these */
        s->plan_pulse_us = (u16)pick(20000);
        s->plan_advance10 = (s16)((s32)pick(700) - 200);
        s->afterstart = (u16)(100 + pick(400));
        s->ae_percent = (u16)(100 + pick(400));
    }
    knock.mv = (u16)vary(knock.mv, 0, 65535, wild);
    knock.valid = 1;
    knock.stamp = now;
    stream_sample(now, &r);
    live_frame(frame, 6);
}
/* The slow values, set apart: they may arrive up to one round later. */
void bridge_slow(void) {
    ecu.sensors.clt.value = (s16)((s32)pick(160) - 40);
    ecu.sensors.iat.value = (s16)((s32)pick(100) - 40);
    ecu.sensors.battery.value = (s16)(9000 + pick(6000));
    ecu.sensors.speed_kph = (u16)pick(300);
    ecu.rotation.loss_reason = (u8)pick(7);
    ecu.rotation.loss_tooth = (u8)pick(60);
    timing_health.capture_resyncs = (u16)pick(65536UL);
    timing_health.capture_overruns = (u16)pick(65536UL);
    ecu.authority.coil_timeouts = (u16)pick(65536UL);
    ecu.authority.injector_clamps = (u16)pick(65536UL);
    ecu.authority.late_events = (u16)pick(65536UL);
    ecu.authority.trip_source = (u8)pick(6);
    ecu.authority.latch_clears = (u8)pick(4);
    ecu.authority.first_reason = (u16)pick(512);
    ecu.iac.state = (u8)pick(4);
    ecu.iac.fault = (u8)pick(8);
    ecu.iac.last_fault = (u8)pick(8);
    ecu.iac.retries = (u8)pick(9);
    ecu.iac.fault_count = pick(400);
    ecu.iac.response = (u8)pick(256);
}
void bridge_generation(u16 value) { ecu.cal.generation = value; }
void bridge_oxygen(u8 type) { ecu.cal.bytes[ecu.cal.active][0x600] = type; }
void bridge_wire_write(const u8 *bytes, u16 count) {
    while (count--)
        protocol_receive(*bytes++);
}
void bridge_service(void) {
    protocol_service(ecu.milliseconds, 1);
    protocol_flush();
}
u16 bridge_wire_read(u8 *out) {
    u16 n = fake_tx_count;
    memcpy(out, fake_tx, n);
    fake_tx_count = 0;
    return n;
}
void bridge_wire_busy(u8 busy) { fake_uart_busy = busy; }
u8 bridge_wire_rate(void) { return ecu.protocol.rate; }
u32 bridge_clock(void) { return ecu.milliseconds; }
