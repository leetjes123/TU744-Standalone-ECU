#include "ecu.h"
#include "knock.h"
#include "lifecycle.h"
#include "stream.h"
#include <string.h>
/* Live stream: one delta-coded record per control pass (stream_format.h).

   Cost is the design goal. A record is built once, straight into the ring in
   on-chip RAM, from values the control pass has just written. A slot that did
   not change costs one comparison and no bytes. Slow values are fetched one
   per record. The transmitter is a PEC transfer from the ring itself, so a
   byte on the wire costs no instruction. */
#ifndef __C166__
FastRam fast_ram;
#endif
static const u8 crc_table[256] = {
    0x00, 0x2F, 0x5E, 0x71, 0xBC, 0x93, 0xE2, 0xCD, 0x57, 0x78, 0x09, 0x26, 0xEB, 0xC4, 0xB5, 0x9A,
    0xAE, 0x81, 0xF0, 0xDF, 0x12, 0x3D, 0x4C, 0x63, 0xF9, 0xD6, 0xA7, 0x88, 0x45, 0x6A, 0x1B, 0x34,
    0x73, 0x5C, 0x2D, 0x02, 0xCF, 0xE0, 0x91, 0xBE, 0x24, 0x0B, 0x7A, 0x55, 0x98, 0xB7, 0xC6, 0xE9,
    0xDD, 0xF2, 0x83, 0xAC, 0x61, 0x4E, 0x3F, 0x10, 0x8A, 0xA5, 0xD4, 0xFB, 0x36, 0x19, 0x68, 0x47,
    0xE6, 0xC9, 0xB8, 0x97, 0x5A, 0x75, 0x04, 0x2B, 0xB1, 0x9E, 0xEF, 0xC0, 0x0D, 0x22, 0x53, 0x7C,
    0x48, 0x67, 0x16, 0x39, 0xF4, 0xDB, 0xAA, 0x85, 0x1F, 0x30, 0x41, 0x6E, 0xA3, 0x8C, 0xFD, 0xD2,
    0x95, 0xBA, 0xCB, 0xE4, 0x29, 0x06, 0x77, 0x58, 0xC2, 0xED, 0x9C, 0xB3, 0x7E, 0x51, 0x20, 0x0F,
    0x3B, 0x14, 0x65, 0x4A, 0x87, 0xA8, 0xD9, 0xF6, 0x6C, 0x43, 0x32, 0x1D, 0xD0, 0xFF, 0x8E, 0xA1,
    0xE3, 0xCC, 0xBD, 0x92, 0x5F, 0x70, 0x01, 0x2E, 0xB4, 0x9B, 0xEA, 0xC5, 0x08, 0x27, 0x56, 0x79,
    0x4D, 0x62, 0x13, 0x3C, 0xF1, 0xDE, 0xAF, 0x80, 0x1A, 0x35, 0x44, 0x6B, 0xA6, 0x89, 0xF8, 0xD7,
    0x90, 0xBF, 0xCE, 0xE1, 0x2C, 0x03, 0x72, 0x5D, 0xC7, 0xE8, 0x99, 0xB6, 0x7B, 0x54, 0x25, 0x0A,
    0x3E, 0x11, 0x60, 0x4F, 0x82, 0xAD, 0xDC, 0xF3, 0x69, 0x46, 0x37, 0x18, 0xD5, 0xFA, 0x8B, 0xA4,
    0x05, 0x2A, 0x5B, 0x74, 0xB9, 0x96, 0xE7, 0xC8, 0x52, 0x7D, 0x0C, 0x23, 0xEE, 0xC1, 0xB0, 0x9F,
    0xAB, 0x84, 0xF5, 0xDA, 0x17, 0x38, 0x49, 0x66, 0xFC, 0xD3, 0xA2, 0x8D, 0x40, 0x6F, 0x1E, 0x31,
    0x76, 0x59, 0x28, 0x07, 0xCA, 0xE5, 0x94, 0xBB, 0x21, 0x0E, 0x7F, 0x50, 0x9D, 0xB2, 0xC3, 0xEC,
    0xD8, 0xF7, 0x86, 0xA9, 0x64, 0x4B, 0x3A, 0x15, 0x8F, 0xA0, 0xD1, 0xFE, 0x33, 0x1C, 0x6D, 0x42,
};
/* Never pass a fast_ram address to memset or memcpy: C166 turns the near
   pointer into a far one with page 0, which points into flash. */
void stream_init(void) {
    u8 SYSTEM_RAM *p = (u8 SYSTEM_RAM *)&fast_ram.stream;
    u16 count = (u16)(sizeof(fast_ram.stream) - sizeof(fast_ram.stream.ring));
    while (count--)
        *p++ = 0;
}
/* The ring keeps every record in one piece: a record that starts before
   STREAM_RING may run into the spare bytes behind it, `wrap` marks its end
   and the next one starts at 0. A PEC block then never has to split one. */
static u8 room(StreamState SYSTEM_RAM *s) {
    if (s->head >= s->tail)
        return (u8)(s->tail || s->head + STREAM_RECORD_MAX < STREAM_RING);
    return (u8)(s->head + STREAM_RECORD_MAX < s->tail);
}
static void commit(StreamState SYSTEM_RAM *s, u8 SYSTEM_RAM *end) {
    u8 SYSTEM_RAM *p = s->ring + s->head;
    u8 crc = STREAM_CRC_START;
    while (p != end)
        crc = crc_table[(u8)(crc ^ *p++)];
    *p++ = crc;
    s->head = (u16)(p - s->ring);
    if (s->head >= STREAM_RING) {
        s->wrap = s->head;
        s->head = 0;
    }
}
u8 stream_start(u8 *out, u32 now) {
    StreamState SYSTEM_RAM *s = &fast_ram.stream;
    const u8 *c = cal_active();
    if (!ecu.cal.valid || !hal_uart_ready())
        return 0;
    stream_init();
    s->open = 1;
    s->generation = ecu.cal.generation;
    s->sampled_at = now;
    s->close_at = now + STREAM_GRACE_MS;
    out[START_VERSION] = STREAM_VERSION;
    out[START_SLOTS] = STREAM_SLOTS;
    put16(out + START_GENERATION, ecu.cal.generation);
    put32(out + START_CLOCK, now);
    out[START_LOAD_FLAGS] = c[0x5D4];
    memcpy(out + START_OXYGEN, c + 0x600, 3);
    memcpy(out + START_NARROWBAND, c + 0x8C3, 2);
    memcpy(out + START_RPM_AXIS, c + 0x400, 32);
    memcpy(out + START_LOAD_AXIS, c + ((c[0x5D4] & CFG_ALPHA_N) ? 0x440 : 0x420), 32);
    return 1;
}
void stream_stop(void) {
    fast_ram.stream.open = fast_ram.stream.turn = 0;
}
u8 stream_turn(u8 lease, u32 now) {
    StreamState SYSTEM_RAM *s = &fast_ram.stream;
    if (!s->open || s->generation != ecu.cal.generation || !lease || lease > STREAM_LEASE_MAX)
        return 0;
    s->turn = STREAM_SENDING;
    s->turn_until = now + (u16)lease * 10U;
    s->close_at = s->turn_until + STREAM_GRACE_MS;
    return 1;
}
/* A request arrived while the ECU had the turn: the host has restarted or
   lost count. Stop after the block in flight and listen. */
void stream_yield(void) {
    fast_ram.stream.turn = 0;
}
static u16 pair(u16 high, u16 low) {
    return (u16)((high > 255U ? 0xFF00U : high << 8) | (low > 255U ? 255U : low));
}
/* Differences of `count` slots; returns the new end of the record and leaves
   the mask in s->mask. Kept this small so that everything stays in registers:
   an unchanged slot costs two on-chip reads and a branch. */
static u8 SYSTEM_RAM *encode(u8 SYSTEM_RAM *out, u16 SYSTEM_RAM *last, u8 count) {
    u16 flag = 1, mask = 0, value, change;
    do {
        value = last[STREAM_DELTA_SLOTS]; /* s->now follows s->last */
        change = value;
        change -= *last;
        if (change) {
            *last = value;
            mask |= flag;
            if ((u16)(change + 127U) > 254U) {
                *out++ = STREAM_ESCAPE;
                *out++ = (u8)(change >> 8);
            }
            *out++ = (u8)change;
        }
        last++;
        flag <<= 1;
    } while (--count);
    fast_ram.stream.mask = mask;
    return out;
}
#define NOW fast_ram.stream.now
static void gather_fast(const Rotation *r) {
    const Controls *s = &ecu.control;
    const Sensors *in = &ecu.sensors;
    NOW[SLOT_RPM] = r->rpm;
    NOW[SLOT_MAP] = in->map.value < 0 ? 0U : (u16)in->map.value;
    NOW[SLOT_TPS] = (u16)in->tps.value;
    NOW[SLOT_OXYGEN_MV] = in->oxygen.quality == QUALITY_VALID ? (u16)(in->oxygen_mv | STREAM_OXYGEN_VALID)
                                                              : in->oxygen_mv;
    NOW[SLOT_PULSE] = s->plan_pulse_us;
    NOW[SLOT_ADVANCE] = (u16)s->plan_advance10;
    NOW[SLOT_VE] = s->ve;
    NOW[SLOT_TRIM] = monitor_applied_trim();
    NOW[SLOT_KNOCK_MV] = knock.mv;
    NOW[SLOT_IDLE_INTEGRAL] = (u16)(s->idle_integral / 100L);
    NOW[SLOT_IDLE_SPARK] = (u16)s->idle_spark10;
    NOW[SLOT_IAC_POSITION] = ecu.iac.position > 255U ? 255U : ecu.iac.position;
    NOW[SLOT_IAC_TARGET] = ecu.iac.target > 255U ? 255U : ecu.iac.target;
    NOW[SLOT_STATE_FLAGS] = (u16)(((u16)monitor_state(r) << 8) | monitor_flags());
    NOW[SLOT_TARGETS] = (u16)(((u16)s->warmup << 8) | s->target_afr);
}
static void gather_slow(u8 group, u32 now, const Rotation *r) {
    const Controls *s = &ecu.control;
    const Sensors *in = &ecu.sensors;
    const Authority *a = &ecu.authority;
    const Iac *iac = &ecu.iac;
    u8 values[4];
    u16 rpm;
    switch (group) {
    case 0:
        NOW[SLOT_INHIBITS] = a->inhibits;
        NOW[SLOT_LOSSES] = r->losses > 65535UL ? 65535U : (u16)r->losses;
        rpm = s->idle_decay_q8 ? (u16)(s->idle_decay_q8 >> 8) : s->idle_target;
        NOW[SLOT_IDLE_TARGET] = (u16)(((u16)s->idle_mode << 13) | (rpm > 8191U ? 8191U : rpm));
        NOW[SLOT_TEMPERATURES] = pair((u16)clamp32((s32)in->clt.value + 40, 0, 255),
                                      (u16)clamp32((s32)in->iat.value + 40, 0, 255));
        NOW[SLOT_LOSS_DETAIL] = pair(r->loss_reason, r->loss_tooth);
        NOW[SLOT_TRIP] = pair(a->trip_source, a->latch_clears);
        return;
    case 1:
        knock_monitor(values, now);
        NOW[SLOT_KNOCK] = get16(values + 2);
        NOW[SLOT_AFTERSTART] = s->afterstart;
        NOW[SLOT_BATTERY_SPEED] =
            pair((u16)clamp32(in->battery.value / 100, 0, 255), in->speed_kph);
        NOW[SLOT_RESYNCS] = timing_health.capture_resyncs;
        NOW[SLOT_OVERRUNS] = timing_health.capture_overruns;
        NOW[SLOT_FIRST_INHIBIT] = a->first_reason;
        return;
    case 2:
        NOW[SLOT_GEAR] = (u16)(((u16)vehicle.gear << 8) |
                               (knock_fallback_active() ? STREAM_KNOCK_FALLBACK : 0U));
        NOW[SLOT_ACCEL] = s->ae_percent;
        NOW[SLOT_COIL_TIMEOUTS] = a->coil_timeouts;
        NOW[SLOT_CLAMPS] = a->injector_clamps;
        NOW[SLOT_LATE_EVENTS] = a->late_events;
        return;
    default:
        NOW[SLOT_IAC_STATE] = pair(iac->state, iac->fault);
        NOW[SLOT_IAC_HISTORY] = pair(iac->last_fault, iac->retries);
        NOW[SLOT_IAC_COUNT] =
            pair((u16)(iac->fault_count > 255UL ? 255UL : iac->fault_count), iac->response);
    }
}
/* Called right after a control pass, with the rotation snapshot it used. */
void stream_sample(u32 now, const Rotation *r) {
    StreamState SYSTEM_RAM *s = &fast_ram.stream;
    u8 SYSTEM_RAM *record;
    u8 SYSTEM_RAM *out;
    u8 SYSTEM_RAM *second;
    u8 group;
    u16 value;
    if (!s->open || s->generation != ecu.cal.generation)
        return;
    if ((s32)(now - s->close_at) >= 0 || now - s->sampled_at > 200UL) {
        /* Nobody is listening, or a gap the time byte cannot express. */
        stream_stop();
        return;
    }
    if (!room(s)) {
        if (s->skipped != 255U)
            s->skipped++;
        return;
    }
    s->sampled_at = now;
    group = (u8)(s->slot & (STREAM_GROUPS - 1U));
    gather_fast(r);
    gather_slow(group, now, r);
    record = s->ring + s->head;
    record[0] = (u8)(STREAM_RECORD | s->slot);
    record[1] = (u8)now;
    second = encode(record + 4, s->last, STREAM_FAST_SLOTS);
    value = s->mask;
    /* A slow group usually has no change; its mask is then left out. */
    out = encode(second + 1, s->last + STREAM_FAST_SLOTS + STREAM_GROUP_SLOTS * group,
                 STREAM_GROUP_SLOTS);
    if (s->mask) {
        *second = (u8)s->mask;
        value |= 0x8000U;
    } else
        out = second;
    record[2] = (u8)(value >> 8);
    record[3] = (u8)value;
    value = s->slot == SLOT_CLOCK ? (u16)(now >> 8) : s->last[s->slot];
    *out++ = (u8)(value >> 8);
    *out++ = (u8)value;
    commit(s, out);
    if (++s->slot == STREAM_SLOTS)
        s->slot = 0;
}
/* Once per foreground pass: hand the next block to the transmitter. */
void stream_service(u32 now) {
    StreamState SYSTEM_RAM *s = &fast_ram.stream;
    u16 end;
    if (!hal_uart_ready())
        return;
    /* The previous block is out; its ring space is free only now. */
    s->tail = s->sent;
    if (s->tail >= STREAM_RING)
        s->tail = s->sent = 0;
    if (!s->turn)
        return;
    if (!s->open) {
        s->turn = 0;
        return;
    }
    if (s->turn == STREAM_SENDING && (s32)(now - s->turn_until) >= 0) {
        /* Everything recorded so far, then the turn goes to the host. */
        if (room(s)) {
            u8 SYSTEM_RAM *p = s->ring + s->head;
            p[0] = STREAM_TURN;
            p[1] = s->skipped;
            s->skipped = 0;
            commit(s, p + 2);
        }
        s->limit = s->head;
        s->turn = STREAM_LAST;
    }
    if (s->turn == STREAM_LAST && s->tail == s->limit) {
        s->turn = 0;
        return;
    }
    end = s->turn == STREAM_LAST ? s->limit : s->head;
    if (end < s->tail)
        end = s->wrap;
    if (end == s->tail)
        return;
    if (end - s->tail > HAL_UART_BLOCK)
        end = (u16)(s->tail + HAL_UART_BLOCK);
    s->sent = end;
    hal_uart_write(s->ring + s->tail, (u16)(end - s->tail));
}
