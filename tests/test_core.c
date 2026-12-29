#include "control.h"
#include "oem.h"
#include "oem_history.h"
#include "diagnostic_monitors.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
extern u8 fake_eeprom[8192], fake_injectors[4], fake_coils[2], fake_iac_ok, fake_iac_response;
extern u16 fake_irq;
extern u32 fake_injector_ticks[4];
extern s32 fake_write_budget;
extern u32 fake_watchdog_services;
extern u8 fake_iac_command, fake_fan, fake_heaters;
extern u8 fake_eeprom_status, fake_eeprom_read_fail;
extern u8 fake_hold_fault, fake_hold_active, fake_hold_high, fake_hold_reset_busy;
extern u32 fake_iac_transfers, fake_starts;
static unsigned tests;
extern unsigned test_lifecycle(void);
extern unsigned test_faults(void);
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        tests++;                                                                                   \
        assert(x);                                                                                 \
    } while (0)
static void setup(void) {
    ecu_init(1);
    ecu.key_input = 1; /* Explicit test fixture; target now waits for P4.4. */
    cal_example(ecu.cal.bytes[0]);
    ecu.cal.valid = 1;
    ecu.cal.generation = 1;
    fake_iac_ok = 1;
    fake_iac_response = 0xC0;
    fake_hold_fault = fake_hold_active = fake_hold_reset_busy = 0;
    fake_heaters = 0;
}
static void feed(const u8 *p, u16 n, u32 now) {
    u16 i;
    for (i = 0; i < n; i++)
        protocol_receive(p[i]);
    protocol_poll(now);
}
static void test_math_cal(void) {
    u16 error, i;
    setup();
    CHECK(cal_validate(cal_active(), &error));
    CHECK(us_ticks(5000) == 6250);
    CHECK(us_ticks(25000) == 31250);
    CHECK(scale32(0xFFFFFFFFUL, 2, 1) == 0xFFFFFFFFUL);
    CHECK(lerp(255, 0, 256) == 0);
    CHECK(cal_begin());
    ecu.cal.bytes[1][0x401] = 1;
    CHECK(cal_commit(1));
    CHECK(ecu.cal.generation == 2);
    CHECK(cal_begin());
    put16(ecu.cal.bytes[0] + 0x7B2, 0);
    CHECK(!cal_commit(1));
    CHECK(ecu.cal.active == 1);
    cal_abort();
    CHECK(cal_begin());
    put16(ecu.cal.bytes[0] + CAL_IAC_MAX, 200);
    CHECK(!cal_commit(0));
    cal_abort();
    for (i = 0; i < 16; i++) {
        setup();
        put16(ecu.cal.bytes[0] + 0x400 + 2 * i, 65535);
        CHECK(!cal_validate(cal_active(), &error));
    }
    /* Running edits retain the pre-optimization protected-byte contract.
       Validate each mutation first to distinguish schema rejection from
       structural rejection, including both sides of every range boundary. */
    for (i = 0; i < CAL_SIZE; i++) {
        u8 protected_byte = (u8)((i >= 0x460 && i < 0x480) ||
            (i >= 0x550 && i < 0x5B4) || i == 0x5D4 || i == 0x5E4 ||
            (i >= 0x600 && i < 0x603) || (i >= 0x605 && i < 0x607) ||
            (i >= 0x7A1 && i < 0x7AF) || (i >= 0x7B0 && i < 0x7B4) ||
            (i >= 0x900 && (i < CAL_DFCO_EXIT_RPM || i >= CAL_DFCO_EXIT_RPM + 2U) &&
             (i < CAL_SYNC_RECOVERY_MS || i >= CAL_IDLE_TARGET_TAU + 1U) &&
             (i < CAL_TU5 || i >= CAL_TU5_END)));
        setup(); CHECK(cal_begin()); ecu.cal.bytes[1][i] ^= 1;
        if (!cal_validate(ecu.cal.bytes[1], &error)) continue;
        CHECK(cal_commit(0) == !protected_byte);
        CHECK(ecu.cal.active == !protected_byte);
        if (protected_byte) CHECK(ecu.cal.error_offset == i);
    }
}
static void test_rotation(void) {
    u16 rev, tooth;
    u32 stamp = 0;
    setup();
    rotation_edge(stamp);
    for (rev = 0; rev < 4; rev++) {
        for (tooth = 0; tooth < 57; tooth++) {
            stamp += 1250;
            rotation_edge(stamp);
        }
        stamp += 3750;
        rotation_edge(stamp);
    }
    CHECK(ecu.rotation.state == ROT_VALID);
    CHECK(ecu.rotation.rpm == 1000);
    CHECK(ecu.rotation.tooth == 0);
    ecu.control.mode = ENGINE_RUNNING;
    stamp += 2500;
    rotation_edge(stamp);
    CHECK(ecu.rotation.state == ROT_UNSYNCED);
    CHECK(ecu.authority.inhibits & INH_SYNC);
    CHECK(ecu.rotation.losses == 1 && ecu.rotation.loss_reason == ROT_LOSS_IRREGULAR);
    CHECK(ecu.rotation.loss_tooth == 0);
}
static u32 synchronize(u32 stamp);
/* 0.0.8: a stopping crank drops sync without counting a loss; acquisition
   never counts; a speed-up (noise-like short tooth) still counts. */
static void test_rotation_stall_losses(void) {
    u32 stamp;
    u16 tooth;
    setup();
    stamp = synchronize(0);
    ecu.control.mode = ENGINE_CRANKING; /* below the cranking re-entry rpm */
    for (tooth = 0; tooth < 15; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 2500);
    CHECK(ecu.rotation.state == ROT_UNSYNCED && !ecu.rotation.losses);
    CHECK(ecu.rotation.loss_reason == ROT_LOSS_NONE && (ecu.authority.inhibits & INH_SYNC));
    setup();
    rotation_edge(0);
    rotation_edge(1250); rotation_edge(2500);
    rotation_edge(2500 + 3750); /* the long interval alone proves nothing */
    CHECK(ecu.rotation.state == ROT_UNSYNCED);
    rotation_edge(6250 + 1250); /* short/long/short: sync, as ROM 68976 */
    CHECK(ecu.rotation.state == ROT_VALID && !ecu.rotation.losses && ecu.rotation.tooth == 1);
    CHECK(ecu.rotation.gap_stamp == 6250 && ecu.rotation.rpm == 1000);
    setup();
    stamp = synchronize(0);
    ecu.control.mode = ENGINE_CRANKING;
    for (tooth = 0; tooth < 15; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 700);
    CHECK(ecu.rotation.state == ROT_UNSYNCED && ecu.rotation.losses == 1);
    CHECK(ecu.rotation.loss_reason == ROT_LOSS_IRREGULAR);
}
static u32 synchronize(u32 stamp) {
    u16 rev, tooth;
    rotation_edge(stamp);
    for (rev = 0; rev < 3; rev++) {
        for (tooth = 0; tooth < 57; tooth++)
            rotation_edge(stamp += 1250);
        rotation_edge(stamp += 3750);
    }
    CHECK(ecu.rotation.state == ROT_VALID);
    return stamp;
}
/* Cranking with compression ripple and one firing cylinder (log of 9 Nov:
   340 -> 786 rpm inside one 0.2 s sample). Speed per 6 degree pitch: 240 rpm
   at each TDC (pitches 19 and 49 after the gap), 360 rpm between them; the
   cylinder at pitch 49 of turn 3 fires and from 30 degrees later the speed
   climbs to 2.6 times that over 48 degrees, across the gap, then sags back
   over a turn and a half. */
static u16 crank_pitch_rpm(u16 pitch) {
    u16 in_stroke = (u16)((pitch + 11U) % 30U), fired = 3U * 60U + 54U, since;
    u32 rpm = 240U + 8U * (in_stroke < 15U ? in_stroke : 30U - in_stroke);
    if (pitch > fired) {
        since = (u16)(pitch - fired);
        if (since <= 8U) rpm += rpm * 20U * since / 100U;
        else if (since < 100U) rpm += rpm * 160U * (100U - since) / 9200U;
    }
    return (u16)rpm;
}
/* Edge times of `turns` turns of the 60-2 wheel; returns the smallest
   gap / previous-tooth ratio in percent. */
static u16 crank_stream(u32 *stamps, u16 turns, u32 stamp) {
    u16 turn, tooth, n = 0, ratio, lowest = 0xFFFFU;
    u32 dt, before = 0;
    for (turn = 0; turn < turns; turn++)
        for (tooth = 0; tooth < 58U; tooth++) {
            dt = 1250000UL / crank_pitch_rpm((u16)(turn * 60U + tooth));
            if (tooth == 0 && turn) { /* the interval closing on tooth 0 spans the gap */
                dt += 1250000UL / crank_pitch_rpm((u16)(turn * 60U - 1U));
                dt += 1250000UL / crank_pitch_rpm((u16)(turn * 60U - 2U));
                ratio = (u16)(dt * 100UL / before);
                if (ratio < lowest) lowest = ratio;
            }
            before = dt;
            stamps[n++] = stamp += dt;
        }
    return lowest;
}
static void test_rotation_cranking_kick(void) {
    static u32 stamps[8 * 58];
    Rotation edge;
    u16 caps[7], i, n = 8 * 58;
    u32 fastest;
    s8 shift;
    u8 k;
    /* The fired turn's gap is under the 2.5 tooth periods a running engine needs. */
    CHECK(crank_stream(stamps, 8, 1000) < 250U);
    setup();
    ecu.control.mode = ENGINE_CRANKING;
    for (i = 0; i < n; i++) {
        rotation_edge(stamps[i]);
        if (i >= 2U * 58U) /* synchronized from the second gap on, and it stays */
            CHECK(ecu.rotation.state == ROT_VALID && ecu.rotation.tooth == i % 58U);
    }
    CHECK(!ecu.rotation.losses && ecu.rotation.cycle == 7);
    edge = ecu.rotation;
    /* The same edges in capture blocks decode to the same state. */
    setup();
    ecu.control.mode = ENGINE_CRANKING;
    for (i = 0; i < n; i += 7U) {
        for (k = 0; k < 7U && i + k < n; k++)
            caps[k] = (u16)stamps[i + k];
        rotation_block(caps, k, stamps[i + k - 1U], 1, ROT_NO_BOUNDARY, &fastest, &shift);
    }
    CHECK(!memcmp(&edge, &ecu.rotation, sizeof(Rotation)));
    /* Unchanged for a running engine: that gap interval is irregular. */
    setup();
    ecu.control.mode = ENGINE_RUNNING;
    for (i = 0; i < n && !ecu.rotation.losses; i++)
        rotation_edge(stamps[i]);
    CHECK(i == 4U * 58U + 1U && ecu.rotation.state == ROT_UNSYNCED);
    CHECK(ecu.rotation.loss_reason == ROT_LOSS_IRREGULAR && ecu.rotation.loss_tooth == 57);
}
/* While cranking the gap is found by tooth count: 1.5..9 tooth periods at
   tooth 57. A tooth count that disagrees with the gap still loses sync, and
   so does a crank that stops. */
static void test_rotation_cranking_gap(void) {
    u32 stamp;
    u16 tooth;
    setup();
    stamp = synchronize(0);
    ecu.control.mode = ENGINE_CRANKING;
    for (tooth = 0; tooth < 57; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 2000); /* 1.6 tooth periods: speeding up */
    CHECK(ecu.rotation.state == ROT_VALID && ecu.rotation.tooth == 0 && !ecu.rotation.losses);
    CHECK(ecu.rotation.gap_stamp == stamp && ecu.rotation.normal == 666);
    rotation_edge(stamp += 500); /* judged against the speed across the gap */
    CHECK(ecu.rotation.state == ROT_VALID && ecu.rotation.tooth == 1);
    for (tooth = 1; tooth < 57; tooth++)
        rotation_edge(stamp += 500);
    rotation_edge(stamp += 4000); /* 8 tooth periods: slowing into compression */
    CHECK(ecu.rotation.state == ROT_VALID && ecu.rotation.tooth == 0 && !ecu.rotation.losses);
    setup();
    stamp = synchronize(0);
    ecu.control.mode = ENGINE_CRANKING;
    for (tooth = 0; tooth < 57; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 1800); /* under 1.5: a tooth where the gap belongs */
    CHECK(ecu.rotation.state == ROT_UNSYNCED && ecu.rotation.losses == 1);
    CHECK(ecu.rotation.loss_reason == ROT_LOSS_GAP_MISSING && ecu.rotation.loss_tooth == 57);
    setup();
    stamp = synchronize(0);
    ecu.control.mode = ENGINE_CRANKING;
    for (tooth = 0; tooth < 56; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 3750); /* gap one tooth early: count mismatch */
    CHECK(ecu.rotation.state == ROT_ACQUIRING && ecu.rotation.losses == 1);
    CHECK(ecu.rotation.loss_reason == ROT_LOSS_GAP_EARLY && ecu.rotation.loss_tooth == 56);
    setup();
    stamp = synchronize(0);
    ecu.control.mode = ENGINE_CRANKING;
    for (tooth = 0; tooth < 57; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 12000); /* over 9 tooth periods: stopping, not counted */
    CHECK(ecu.rotation.state == ROT_UNSYNCED && !ecu.rotation.losses);
    setup();
    stamp = synchronize(0);
    ecu.control.mode = ENGINE_CRANKING;
    for (tooth = 0; tooth < 57; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 250001UL); /* 200 ms timeout */
    CHECK(ecu.rotation.state == ROT_UNSYNCED && !ecu.rotation.rpm && (ecu.authority.inhibits & INH_SYNC));
    /* Running: the same 1.6 period interval at tooth 57 is still a loss. */
    setup();
    stamp = synchronize(0);
    ecu.control.mode = ENGINE_RUNNING;
    for (tooth = 0; tooth < 57; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 2000);
    CHECK(ecu.rotation.state == ROT_UNSYNCED && ecu.rotation.losses == 1);
}
/* Each counted loss records its cause and tooth, so a log separates
   electrical noise from a damaged trigger wheel. */
static void test_rotation_loss_reason(void) {
    u16 tooth, caps[3];
    u32 stamp, fastest;
    s8 shift;
    setup();
    stamp = synchronize(0);
    for (tooth = 0; tooth < 20; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 3750); /* gap at tooth 20 */
    CHECK(ecu.rotation.loss_reason == ROT_LOSS_GAP_EARLY && ecu.rotation.loss_tooth == 20);
    setup();
    stamp = synchronize(0);
    for (tooth = 0; tooth < 57; tooth++)
        rotation_edge(stamp += 1250);
    rotation_edge(stamp += 1250); /* tooth 58, no gap */
    CHECK(ecu.rotation.loss_reason == ROT_LOSS_GAP_MISSING && ecu.rotation.loss_tooth == 57);
    setup();
    stamp = synchronize(0);
    for (tooth = 0; tooth < 10; tooth++)
        rotation_edge(stamp += 1250);
    /* An interference spike 40 ticks after a tooth, inside one capture block. */
    caps[0] = (u16)(stamp + 1250);
    caps[1] = (u16)(stamp + 1290);
    caps[2] = (u16)(stamp + 2500);
    rotation_block(caps, 3, stamp + 2500, 1, ROT_NO_BOUNDARY, &fastest, &shift);
    CHECK(ecu.rotation.state == ROT_UNSYNCED && ecu.rotation.losses == 1);
    CHECK(ecu.rotation.loss_reason == ROT_LOSS_NOISE && ecu.rotation.loss_tooth == 11);
}
/* Fill one aligned block of regular teeth. The word at `gap` closes a gap
   interval and the word at `odd` closes an interval of `odd_ticks`. */
static u32 aligned_words(u16 *caps, u8 n, u32 stamp, s16 gap, s16 odd, u16 odd_ticks) {
    u8 i;
    for (i = 0; i < n; i++) {
        stamp += (s16)i == gap ? 3750U : ((s16)i == odd ? odd_ticks : 1250U);
        caps[i] = (u16)stamp;
    }
    return stamp;
}
/* Aligned half-turn blocks follow sub_68678: teeth are not judged, the last
   three intervals of the block ending on tooth 1 decide everything. */
static void test_boundary_block(void) {
    u16 caps[31];
    u32 stamp, fastest, first, edge;
    s8 shift;
    /* Regular half turn: labelled from the plan, no correction. */
    setup();
    stamp = synchronize(0);
    stamp = aligned_words(caps, 30, stamp, -1, -1, 0);
    CHECK(rotation_block(caps, 30, stamp, 1, 31, &fastest, &shift) == 1);
    CHECK(ecu.rotation.state == ROT_VALID && ecu.rotation.tooth == 31 && !shift);
    CHECK(ecu.rotation.last == stamp && ecu.rotation.normal == 1250 && fastest == 1250);
    /* A doubled interval (lost capture) or a short one (spike) is not a loss,
       and the carried tooth period ignores it. */
    stamp = aligned_words(caps, 30, stamp, -1, 28, 2500);
    CHECK(rotation_block(caps, 30, stamp, 1, 31, &fastest, &shift) == 1);
    CHECK(ecu.rotation.state == ROT_VALID && !ecu.rotation.losses && ecu.rotation.normal == 1250);
    stamp = aligned_words(caps, 30, stamp, -1, 28, 200);
    CHECK(rotation_block(caps, 30, stamp, 1, 31, &fastest, &shift) == 1);
    CHECK(ecu.rotation.state == ROT_VALID && !ecu.rotation.losses && ecu.rotation.normal == 1250);
    CHECK(fastest == 200);
    /* The gap where the plan expects it. */
    setup();
    first = synchronize(0);
    stamp = aligned_words(caps, 28, first, 26, -1, 0);
    CHECK(rotation_block(caps, 28, stamp, 1, 1, &fastest, &shift) == 1);
    edge = stamp - 1250UL;
    CHECK(ecu.rotation.state == ROT_VALID && ecu.rotation.tooth == 1 && !shift);
    CHECK(ecu.rotation.gap_stamp == edge && ecu.rotation.revolution == edge - first);
    CHECK(ecu.rotation.normal == 1250);
    /* One interval late: keep sync, the next block takes one more word. */
    setup();
    stamp = aligned_words(caps, 28, synchronize(0), 27, -1, 0);
    CHECK(rotation_block(caps, 28, stamp, 1, 1, &fastest, &shift) == 1);
    CHECK(ecu.rotation.state == ROT_VALID && shift == 1 && ecu.rotation.gap_stamp == stamp);
    CHECK(ecu.rotation.normal == 1250 && !ecu.rotation.losses);
    /* One interval early: keep sync, the next block takes one less. */
    setup();
    stamp = aligned_words(caps, 28, synchronize(0), 25, -1, 0);
    CHECK(rotation_block(caps, 28, stamp, 1, 1, &fastest, &shift) == 1);
    CHECK(ecu.rotation.state == ROT_VALID && shift == -1 && ecu.rotation.gap_stamp == stamp - 2500UL);
    CHECK(ecu.rotation.normal == 1250 && !ecu.rotation.losses);
    /* No gap in the three intervals: the only way to lose sync here. */
    setup();
    stamp = aligned_words(caps, 28, synchronize(0), 10, -1, 0);
    CHECK(rotation_block(caps, 28, stamp, 1, 1, &fastest, &shift) == 0);
    CHECK(ecu.rotation.state == ROT_UNSYNCED && !shift && ecu.rotation.losses == 1);
    CHECK(ecu.rotation.loss_reason == ROT_LOSS_GAP_MISSING && (ecu.authority.inhibits & INH_SYNC));
    /* Without asserted angle a block goes through the per-edge search. */
    setup();
    stamp = aligned_words(caps, 28, 1000, 26, -1, 0);
    rotation_block(caps, 28, stamp, 1, 1, &fastest, &shift);
    CHECK(ecu.rotation.state == ROT_VALID && ecu.rotation.tooth == 1 && !shift && !ecu.rotation.losses);
    setup();
    stamp = aligned_words(caps, 28, 1000, -1, -1, 0);
    rotation_block(caps, 28, stamp, 1, 1, &fastest, &shift);
    CHECK(ecu.rotation.state == ROT_UNSYNCED && !shift && !ecu.rotation.losses);
}
/* rotation_block must equal the original XP1 decode: every edge through
   rotation_edge in order, a rejected edge revoking synchronization, and the
   smallest accepted interval. Randomized 60-2 input with jitter, noise,
   extra/missing teeth, stalls, 16-bit wraps and slow/fast rotation, split into
   random 1..30-edge blocks; misfire eligibility is fixed per block. States are
   compared after every block. */
typedef struct {
    Rotation rot;
    MisfireObservation mis;
    u16 inhibits, epoch;
    u32 faults, fastest;
    u8 accepted;
} BlockState;
static void block_reference(const u32 *stamps, u8 n, u32 *fastest, u8 *accepted) {
    u8 i, valid;
    u32 interval;
    *fastest = 0xFFFFFFFFUL;
    *accepted = 0;
    for (i = 0; i < n; i++) {
        interval = stamps[i] - ecu.rotation.last;
        if (interval >= 100UL && interval < *fastest) *fastest = interval;
        valid = rotation_edge(stamps[i]);
        *accepted |= valid;
        if (!valid && ecu.rotation.state == ROT_VALID) {
            ecu.rotation.state = ROT_UNSYNCED; ecu.rotation.have_gap = 0;
            ecu.rotation.epoch++; ecu.rotation.losses++;
            ecu.rotation.loss_reason = ROT_LOSS_NOISE; ecu.rotation.loss_tooth = ecu.rotation.tooth;
            safety_inhibit(INH_SYNC, ecu.milliseconds);
        }
    }
}
static u16 block_run(u32 seed, u8 candidate, BlockState *out, u16 max_out) {
    u32 stamp = 1000, r = seed, stamps[30];
    s8 shift;
    u16 caps[30], normal = 1250, slot = 0, blocks = 0, edges = 0;
    u8 n, i;
    setup();
    memset(&misfire_observation, 0, sizeof(misfire_observation));
    ecu.authority.inhibits = 0;
    while (blocks < max_out) {
        r = r * 1103515245UL + 12345UL;
        n = (u8)(1U + ((r >> 16) % 30U));
        ecu.control.mode = ((r >> 8) & 7U) ? ENGINE_RUNNING : ENGINE_CRANKING;
        for (i = 0; i < n; i++) {
            u32 dt;
            r = r * 1103515245UL + 12345UL;
            if (((r >> 16) & 1023U) == 7U) normal = (u16)(80U + ((r >> 8) & 8191U));
            dt = slot ? normal : 3UL * normal;
            switch ((r >> 24) & 255U) {
            case 0: dt = dt / 3U; break;
            case 1: dt = dt * 2U; break;
            case 2: dt = dt + (dt >> 1); break;
            case 3: dt = dt - (dt >> 2); break;
            case 4: if (((r >> 8) & 63U) == 0U) dt = 300000UL; break;
            default: dt = dt + ((r >> 4) & 15U) - 8U; break;
            }
            stamp += dt;
            slot = (u16)((slot + 1U) % 58U);
            caps[i] = (u16)stamp;
            stamps[i] = stamp;
        }
        /* The XP1 worker reconstructs earlier stamps from 16-bit differences. */
        for (i = (u8)(n - 1U); i; i--)
            stamps[i - 1U] = stamps[i] - (u16)(caps[i] - caps[i - 1U]);
        if (candidate)
            out[blocks].accepted = rotation_block(caps, n, stamp, diagnostic_edge_eligible(), ROT_NO_BOUNDARY,
                                                  &out[blocks].fastest, &shift);
        else
            block_reference(stamps, n, &out[blocks].fastest, &out[blocks].accepted);
        out[blocks].rot = ecu.rotation;
        out[blocks].mis = misfire_observation;
        out[blocks].inhibits = ecu.authority.inhibits;
        out[blocks].epoch = ecu.authority.epoch;
        out[blocks].faults = ecu.authority.faults;
        edges += n;
        blocks++;
    }
    return edges;
}
static void test_rotation_block(void) {
    static BlockState a[400], b[400];
    u32 seed;
    u16 i, fast_blocks = 0;
    for (seed = 1; seed <= 60; seed++) {
        block_run(seed * 7919UL, 0, a, 400);
        block_run(seed * 7919UL, 1, b, 400);
        for (i = 0; i < 400; i++) {
            CHECK(!memcmp(&a[i].rot, &b[i].rot, sizeof(Rotation)));
            CHECK(!memcmp(&a[i].mis, &b[i].mis, sizeof(MisfireObservation)));
            CHECK(a[i].inhibits == b[i].inhibits && a[i].epoch == b[i].epoch && a[i].faults == b[i].faults);
            CHECK(a[i].fastest == b[i].fastest && a[i].accepted == b[i].accepted);
            if (b[i].rot.state == ROT_VALID) fast_blocks++;
        }
    }
    CHECK(fast_blocks > 1000U); /* synchronized blocks, where the fast path applies */
}
/* Table math must be bit-identical to the original implementations. */
static s16 ref_lerp(s16 a, s16 b, u16 f) {
    return (s16)((s32)a + ((s32)b - a) * f / 256L);
}
static u16 ref_axis(const u8 *axis, u8 n, s16 x, u8 signed_axis, u8 *index) {
    u8 i;
    s32 a, b;
    a = signed_axis ? (s32)(s16)get16(axis) : (s32)get16(axis);
    if (x <= a) { *index = 0; return 0; }
    for (i = 0; i < n - 1; i++) {
        a = signed_axis ? (s32)(s16)get16(axis + 2U * i) : (s32)get16(axis + 2U * i);
        b = signed_axis ? (s32)(s16)get16(axis + 2U * (i + 1U)) : (s32)get16(axis + 2U * (i + 1U));
        if (x < b) { *index = i; return b > a ? (u16)(((s32)x - a) * 256L / (b - a)) : 0; }
    }
    *index = (u8)(n - 2);
    return 256;
}
static u16 ref_table1(const u8 *c, u16 offset, s16 t, u8 wide) {
    u8 i; u16 f; s16 a, b;
    f = ref_axis(c + 0x460, 16, t, 1, &i);
    a = wide ? (s16)get16(c + offset + 2U * i) : c[offset + i];
    b = wide ? (s16)get16(c + offset + 2U * (i + 1U)) : c[offset + i + 1U];
    return (u16)ref_lerp(a, b, f);
}
static u8 ref_table2(const u8 *c, u16 offset, u16 rpm, u16 load, u16 load_axis) {
    u8 x, y; u16 fx, fy; s16 a, b;
    fx = ref_axis(c + 0x400, 16, (s16)rpm, 0, &x);
    fy = ref_axis(c + load_axis, 16, (s16)load, 0, &y);
    a = ref_lerp(c[offset + 16U * y + x], c[offset + 16U * y + x + 1U], fx);
    b = ref_lerp(c[offset + 16U * (y + 1U) + x], c[offset + 16U * (y + 1U) + x + 1U], fx);
    return (u8)ref_lerp(a, b, fy);
}
static void test_table_math(void) {
    static u8 c[CAL_SIZE];
    u32 r = 12345, trial, i;
    s32 a, b;
    u16 f;
    u8 x1, x2;
    for (a = -32768L; a <= 32767L; a += 257L)
        for (b = -32768L; b <= 32767L; b += 263L)
            for (f = 0; f <= 256U; f = (u16)(f + 13U))
                CHECK(lerp((s16)a, (s16)b, f) == ref_lerp((s16)a, (s16)b, f));
    for (trial = 0; trial < 8000UL; trial++) {
        u8 mono = (u8)(trial & 1U);
        u16 v = 0;
        for (i = 0; i < CAL_SIZE; i++) { r = r * 1103515245UL + 12345UL; c[i] = (u8)(r >> 16); }
        if (!mono) {
            /* Unordered axes: cal_validate rejects them, so only the bounds
               matter. axis_fraction starts at the previous cell and promises
               the full search's result for rising axes. */
            for (i = 0; i < 40U; i++) {
                r = r * 1103515245UL + 12345UL;
                CHECK(axis_fraction(c + 0x460, 16, (s16)(r >> 16), 1, &x1) <= 256U && x1 <= 14U);
                CHECK(axis_fraction(c + 0x400, 16, (s16)(r >> 16), 0, &x1) <= 256U && x1 <= 14U);
            }
            continue;
        }
        {
            /* Rising axes, equal neighbours included. Hints left by other
               axes and earlier trials are part of the test. */
            for (i = 0; i < 16U; i++) {
                r = r * 1103515245UL + 12345UL; v = (u16)(v + ((r >> 16) & 1023U));
                put16(c + 0x400 + 2U * i, v); put16(c + 0x420 + 2U * i, (u16)(v / 16U));
                put16(c + 0x440 + 2U * i, (u16)(v * 2U));
                put16(c + 0x460 + 2U * i, (u16)(s16)((s32)v / 4 - 2000));
            }
        }
        for (i = 0; i < 40U; i++) {
            s16 t; u16 rpm, load;
            r = r * 1103515245UL + 12345UL; t = (s16)(r >> 16);
            r = r * 1103515245UL + 12345UL; rpm = (u16)((r >> 16) & 0x7FFFU);
            r = r * 1103515245UL + 12345UL; load = (u16)((r >> 16) & 0x7FFFU);
            CHECK(axis_fraction(c + 0x460, 16, t, 1, &x1) == ref_axis(c + 0x460, 16, t, 1, &x2) && x1 == x2);
            CHECK(axis_fraction(c + 0x400, 16, (s16)rpm, 0, &x1) == ref_axis(c + 0x400, 16, (s16)rpm, 0, &x2) && x1 == x2);
            CHECK(table1(c, 0x490, t, 1) == ref_table1(c, 0x490, t, 1));
            CHECK(table1(c, 0x480, t, 0) == ref_table1(c, 0x480, t, 0));
            CHECK(table2(c, 0x100, rpm, load, 0x420) == ref_table2(c, 0x100, rpm, load, 0x420));
            CHECK(table2(c, 0x200, rpm, load, 0x440) == ref_table2(c, 0x200, rpm, load, 0x440));
        }
    }
}
static void test_authority(void) {
    EnginePlan p;
    setup();
    memset(&p, 0, sizeof(p));
    ecu.rotation.state = ROT_VALID;
    ecu.authority.inhibits = 0;
    p.epoch = ecu.authority.epoch;
    p.pulse_us = 5000;
    p.dwell_us = 3000;
    CHECK(safety_publish(&p));
    CHECK(injector_admit(0));
    CHECK(fake_injector_ticks[0] == 6250);
    CHECK(!injector_admit(0));
    CHECK(coil_admit(0, p.epoch, 3000));
    safety_inhibit(INH_SYNC, 0);
    CHECK(!fake_injectors[0] && fake_coils[0] && ecu.authority.spark_draining == 1);
    coil_done(0);
    CHECK(!fake_coils[0] && !ecu.authority.spark_draining);
    CHECK(!safety_publish(&p));
    CHECK(!coil_admit(0, p.epoch, 3000));
    CHECK(fake_irq == 1);
    fake_irq = 0;
    safety_inhibit(INH_SYNC, 0);
    CHECK(fake_irq == 0);
    fake_irq = 1;
    ecu.milliseconds = 100;
    p.epoch = ecu.authority.epoch;
    ecu.authority.inhibits = 0;
    safety_publish(&p);
    CHECK(!injector_admit(0));
}
/* injector_prepare/injector_commit must admit exactly what injector_admit
   admits in the same state, and never act on a ticket from an older
   generation of inhibits, epoch or plan. */
static void ticket_state(u32 r) {
    Authority *a = &ecu.authority;
    a->inhibits = (r & 7U) ? 0 : INH_SYNC;
    a->plan.epoch = (u16)(a->epoch + ((r >> 3) % 7U == 0U));
    ecu.rotation.state = (u8)((r >> 6) % 5U ? ROT_VALID : ROT_ACQUIRING);
    a->plan.fuel_cut = (u16)((r >> 9) % 9U == 0U);
    a->plan.pulse_us = (u16)((r >> 12) % 6U ? 20U + (r >> 4) % 30000U : (r >> 4) % 20U);
    a->plan.soft_fuel = (u8)((r >> 15) % 3U ? 0U : (r >> 5) % 101U);
    a->plan.max_age_ms = (u16)((r >> 18) % 40U);
    a->plan.stamp = 1000UL;
    ecu.milliseconds = 1000UL + (r >> 20) % 50U;
    a->injector_active[0] = (u8)((r >> 26) % 7U == 0U);
    a->injector_active[1] = (u8)((r >> 27) % 7U == 0U);
    a->fuel_accumulator[0] = (u16)((r >> 8) % 100U);
}
static void test_injector_ticket(void) {
    EnginePlan p;
    InjectorTicket t;
    Authority before;
    u32 r = 12345UL, trial, starts;
    u32 ticks;
    u16 g, acc;
    u8 admitted;
    setup();
    memset(&p, 0, sizeof(p));
    ecu.rotation.state = ROT_VALID;
    ecu.authority.inhibits = 0;
    p.epoch = ecu.authority.epoch;
    p.pulse_us = 5000;
    p.max_age_ms = 50;
    g = ecu.authority.generation;
    CHECK(safety_publish(&p) && ecu.authority.generation == (u16)(g + 1U));
    CHECK(injector_prepare(&t) && t.ticks == 6250);
    CHECK(injector_commit(0, &t) && fake_injector_ticks[0] == 6250 && fake_injector_ticks[1] == 6250);
    CHECK(ecu.authority.injector_active[0] && ecu.authority.injector_active[1]);
    starts = fake_starts;
    CHECK(!injector_commit(0, &t) && fake_starts == starts); /* pair busy */
    injector_done(0); injector_done(1);
    /* An inhibit between prepare and commit: the ticket is stale. */
    CHECK(injector_prepare(&t));
    g = ecu.authority.generation;
    safety_inhibit(INH_SYNC, 0);
    CHECK(ecu.authority.generation != g);
    CHECK(!injector_commit(0, &t) && fake_starts == starts);
    /* A republished plan between prepare and commit: the new pulse is used. */
    g = ecu.authority.generation;
    safety_conditions(0, 0);
    CHECK(ecu.authority.generation != g && !ecu.authority.inhibits);
    p.epoch = ecu.authority.epoch;
    CHECK(safety_publish(&p) && injector_prepare(&t) && t.ticks == 6250);
    p.pulse_us = 2000;
    CHECK(safety_publish(&p));
    CHECK(injector_commit(1, &t) && fake_injector_ticks[2] == us_ticks(2000) && fake_injector_ticks[3] == us_ticks(2000));
    injector_done(2); injector_done(3);
    /* Plan age is not covered by the generation: commit re-checks it. */
    CHECK(injector_prepare(&t));
    ecu.milliseconds += 51UL;
    starts = fake_starts;
    CHECK(!injector_commit(1, &t) && fake_starts == starts);
    /* Randomized equivalence with injector_admit from the same state. */
    for (trial = 0; trial < 200000UL; trial++) {
        r = r * 1103515245UL + 12345UL;
        ticket_state(r);
        before = ecu.authority;
        starts = fake_starts;
        admitted = injector_admit(0);
        ticks = fake_injector_ticks[0];
        acc = ecu.authority.fuel_accumulator[0];
        ecu.authority = before;
        fake_starts = starts;
        fake_injector_ticks[0] = 0;
        injector_prepare(&t);
        CHECK(injector_commit(0, &t) == admitted);
        CHECK(ecu.authority.fuel_accumulator[0] == acc);
        CHECK(!admitted || fake_injector_ticks[0] == ticks);
        CHECK(fake_starts == starts + (admitted ? 2U : 0U));
    }
}
static void test_parser(void) {
    static const u8 malformed[] = {0xAA, 4, 5, 0, 0x20, 0x20, 0x49};
    u8 old[32];
    u16 i;
    setup();
    memcpy(old, cal_active() + 32, 32);
    feed(malformed, sizeof(malformed), 0);
    CHECK(!memcmp(old, cal_active() + 32, 32));
    CHECK(ecu.protocol.rejected == 1);
    CHECK(!ecu.cal.staging);
    setup();
    protocol_receive(0xAA);
    protocol_poll(0);
    protocol_poll(101);
    CHECK(ecu.protocol.state == 0);
    for (i = 0; i < 200; i++)
        protocol_receive((u8)i);
    protocol_poll(102);
    CHECK(ecu.protocol.dropped == 1);
}
static void test_iac(void) {
    u32 now;
    setup();
    iac_home(0);
    CHECK(ecu.iac.state == IAC_HOMING);
    iac_service(4000);
    CHECK(ecu.iac.state == IAC_FAULT);
    CHECK(ecu.iac.fault == 5);
    setup();
    iac_home(0);
    for (now = 0; now <= 2500; now += 5)
        iac_service(now);
    CHECK(ecu.iac.state == IAC_READY);
    CHECK(ecu.iac.position == 0);
    iac_disable();
    CHECK(ecu.iac.state == IAC_UNKNOWN);
    /* Calibrated homing travel: zero keeps 250; the count must cover the
       maximum position and fit the home timeout at 12 ms per step. */
    {
        u16 error;
        setup();
        CHECK(get16(cal_active() + CAL_IAC_HOME_STEPS) == 0);
        put16(ecu.cal.bytes[0] + CAL_IAC_HOME_STEPS, 300);
        CHECK(cal_validate(cal_active(), &error));
        iac_home(0);
        CHECK(ecu.iac.remaining == 300);
        for (now = 0; now < 2995; now += 5)
            iac_service(now);
        CHECK(ecu.iac.state == IAC_HOMING && ecu.iac.remaining == 1);
        iac_service(2995);
        CHECK(ecu.iac.state == IAC_READY && ecu.iac.position == 0);
        put16(ecu.cal.bytes[0] + CAL_IAC_HOME_STEPS, 179); /* below IAC maximum 180 */
        CHECK(!cal_validate(cal_active(), &error) && error == CAL_IAC_HOME_STEPS);
        put16(ecu.cal.bytes[0] + CAL_IAC_HOME_STEPS, 180);
        CHECK(cal_validate(cal_active(), &error));
        put16(ecu.cal.bytes[0] + CAL_IAC_HOME_STEPS, 801);
        CHECK(!cal_validate(cal_active(), &error) && error == CAL_IAC_HOME_STEPS);
        put16(ecu.cal.bytes[0] + CAL_IAC_HOME_STEPS, 334); /* 4008 ms > 4000 ms timeout */
        CHECK(!cal_validate(cal_active(), &error) && error == CAL_IAC_HOME_STEPS);
        put16(ecu.cal.bytes[0] + CAL_IAC_HOME_STEPS, 333);
        CHECK(cal_validate(cal_active(), &error));
        put16(ecu.cal.bytes[0] + CAL_IAC_HOME_STEPS, 0);
        put16(ecu.cal.bytes[0] + CAL_HOME_MS, 3000); /* default 250 x 12 fits exactly */
        CHECK(cal_validate(cal_active(), &error));
    }
    setup();
    iac_home(0);
    fake_iac_ok = 0;
    iac_service(0);
    CHECK(ecu.iac.state == IAC_FAULT);
}
static void test_iac_direction_and_status(void) {
    u32 now, transfers;
    u8 i;
    static const u8 closing[4] = {0x01, 0x09, 0x08, 0x00};
    setup();
    ecu.iac.position = 72;
    iac_home(0);
    CHECK(ecu.iac.position == 72); /* No fabricated zero before reference. */
    for (i = 0; i < 4; i++) {
        iac_service((u32)i * 10UL);
        CHECK(fake_iac_command == closing[i]);
        CHECK(ecu.iac.remaining == 250U - i);
        iac_service((u32)i * 10UL + 5UL);
        CHECK(ecu.iac.remaining == 249U - i);
        CHECK(fake_iac_command == closing[i]); /* qualified at drive current */
    }
    iac_service(4000);
    CHECK(ecu.iac.fault == 5 && ecu.iac.position == 72);
    setup();
    ecu.iac.state = IAC_READY;
    ecu.iac.target = 1;
    iac_service(0);
    CHECK(fake_iac_command == 0x08); /* Opening reverses table traversal. */
    CHECK(ecu.iac.position == 0 && ecu.iac.pending == 1);
    iac_service(5);
    CHECK(ecu.iac.position == 1);
    /* No hold modulation: the OEM phase byte stays latched. */
    CHECK(!ecu.iac.holding && !fake_hold_active && fake_iac_command == 0x08);
    ecu.iac.target = 0;
    iac_service(10);
    CHECK(!ecu.iac.pending && ecu.iac.position == 1); /* reversal wait */
    iac_service(25);
    CHECK(fake_iac_command == 0x00 && ecu.iac.pending == 2);
    iac_service(30);
    CHECK(ecu.iac.position == 0);

    setup();
    iac_home(0);
    fake_iac_response = 0x40;
    for (now = 0; now < 45; now += 5) {
        iac_service(now);
        CHECK(ecu.iac.state == IAC_HOMING);
    }
    CHECK(ecu.iac.open_count == 8);
    iac_service(45); /* Ninth qualified drive response; the off echo is ignored. */
    CHECK(ecu.iac.state == IAC_FAULT && ecu.iac.fault == 2);
    CHECK(fake_iac_command == 0x3F);
    CHECK(ecu.iac.remaining == 0 && !ecu.iac.pending);

    setup();
    iac_home(0);
    iac_service(0);
    fake_iac_response = 0x40;
    iac_service(5);
    CHECK(ecu.iac.open_count == 1);
    fake_iac_response = 0xC0;
    iac_service(10); /* A healthy drive response resets the count. */
    CHECK(ecu.iac.open_count == 0);
    fake_iac_response = 0x80;
    iac_service(15); /* Short indication is actionable. */
    CHECK(ecu.iac.fault == 3);

    setup();
    fake_iac_ok = 0;
    CHECK(!service_enter(0));
    CHECK(ecu.service && ecu.iac.off_pending && ecu.iac.fault == 6);
    transfers = fake_iac_transfers;
    iac_service(0);
    CHECK(fake_iac_transfers == transfers + 1);
    iac_service(1);
    CHECK(fake_iac_transfers == transfers + 1);
    fake_iac_ok = 1;
    iac_service(10);
    CHECK(!ecu.iac.off_pending && ecu.iac.fault == 6);
    CHECK(ecu.iac.state == IAC_FAULT && fake_iac_command == 0x3F);
    setup();
    ecu.iac.state = IAC_READY;
    ecu.iac.holding = 1;
    fake_hold_fault = 7;
    iac_service(0);
    CHECK(ecu.iac.fault == 7 && ecu.iac.state == IAC_FAULT);
    CHECK(!ecu.iac.holding && fake_iac_command == 0x3F);
}
/* OEM 0x40FA6/0x41040 cadence: 5 ms per closing step, 4 ms after an
   opening step, five-call (25 ms) wait before a reversal. */
static void test_iac_oem_timing(void) {
    u32 transfers;
    setup();
    ecu.iac.state = IAC_READY;
    ecu.iac.position = 10;
    ecu.iac.target = 12;
    iac_service(0);
    CHECK(ecu.iac.pending == 1);
    iac_service(3);
    CHECK(ecu.iac.position == 10);
    iac_service(4); /* qualifies the step and opens the next at once */
    CHECK(ecu.iac.position == 11 && ecu.iac.pending == 1);
    iac_service(8);
    CHECK(ecu.iac.position == 12 && !ecu.iac.pending);
    ecu.iac.target = 11;
    transfers = fake_iac_transfers;
    iac_service(20);
    iac_service(28);
    CHECK(fake_iac_transfers == transfers && ecu.iac.position == 12);
    iac_service(29); /* 25 ms after the last opening step */
    CHECK(ecu.iac.pending == 2);
    iac_service(33);
    CHECK(ecu.iac.position == 12);
    iac_service(34);
    CHECK(ecu.iac.position == 11);
    /* Same direction never waits. */
    ecu.iac.target = 9;
    iac_service(39);
    CHECK(ecu.iac.pending == 2);
    iac_service(44);
    CHECK(ecu.iac.position == 10 && ecu.iac.pending == 2);
}
/* OEM 0x41258 re-sync: 5 s of qualified overspeed adds 5 counts, so the
   valve closes 5 more steps than counted; 40 per key cycle at most. */
static void test_iac_resync(void) {
    u8 i;
    setup();
    ecu.iac.state = IAC_READY;
    ecu.iac.position = ecu.iac.target = 0;
    iac_resync(0, 0);
    iac_resync(4999, 1);
    CHECK(ecu.iac.position == 0);
    iac_resync(5000, 1);
    CHECK(ecu.iac.position == 5 && ecu.iac.resyncs == 1);
    iac_service(5000);
    CHECK(ecu.iac.pending == 2); /* drives toward the unchanged target */
    ecu.iac.position = ecu.iac.pending = 0;
    iac_resync(6000, 0); /* any unqualified pass restarts the 5 s */
    iac_resync(10999, 1);
    CHECK(ecu.iac.position == 0);
    iac_resync(11000, 1);
    CHECK(ecu.iac.position == 5);
    ecu.iac.state = IAC_FAULT;
    iac_resync(20000, 1);
    CHECK(ecu.iac.position == 5);
    ecu.iac.state = IAC_READY;
    for (i = 2; i < 45; i++)
        iac_resync(20000UL + i * 5000UL, 1);
    CHECK(ecu.iac.resyncs == IAC_RESYNC_LIMIT && ecu.iac.position == 5U * (IAC_RESYNC_LIMIT - 1U));
    ecu.control.mode = ENGINE_STOPPED;
    iac_home(0);
    CHECK(ecu.iac.resyncs == 0);
}
/* Field log ecu_log_20261007_150809: one sync loss at idle left the IAC
   frozen at 45 steps for 157 s, until the engine stalled. A driver fault
   must recover instead of latching until reset. */
static void iac_running_fault(u32 now) {
    fake_hold_fault = 7;
    iac_service(now);
    CHECK(ecu.iac.state == IAC_FAULT && ecu.iac.fault == 7 && ecu.iac.last_fault == 7);
}
static void test_iac_recovery(void) {
    u32 count;
    setup();
    ecu.control.key_on = 1;
    ecu.control.mode = ENGINE_RUNNING;
    ecu.iac.state = IAC_READY;
    ecu.iac.position = ecu.iac.target = 45;
    ecu.iac.holding = 1;
    iac_running_fault(1000);
    count = ecu.iac.fault_count;
    iac_service(1010); /* arms the retry */
    iac_service(1209);
    CHECK(ecu.iac.state == IAC_FAULT && !ecu.iac.retries);
    iac_service(1210);
    CHECK(ecu.iac.state == IAC_READY && !ecu.iac.fault && ecu.iac.last_fault == 7);
    CHECK(ecu.iac.retries == 1 && ecu.iac.fault_count == count);
    CHECK(ecu.iac.position == 45); /* running: counted position, never homing */
    CHECK(fake_iac_command == 0x3F && !fake_hold_fault);
    /* Idle control moves the valve again. */
    ecu.iac.target = 43;
    iac_service(1215);
    iac_service(1220);
    CHECK(ecu.iac.position == 44);

    /* A repeat fault is retried no more often than every 10 s. */
    iac_running_fault(2000);
    CHECK(ecu.iac.fault_count == count + 1);
    iac_service(2010);
    iac_service(5000);
    iac_service(11209);
    CHECK(ecu.iac.state == IAC_FAULT && ecu.iac.retries == 1);
    iac_service(11210);
    CHECK(ecu.iac.state == IAC_READY && ecu.iac.retries == 2);

    /* No retry while the hold session still owns the bus, key off, or service. */
    iac_running_fault(30000);
    fake_hold_reset_busy = 1;
    iac_service(30010);
    iac_service(30300);
    CHECK(ecu.iac.state == IAC_FAULT && fake_hold_fault == 7);
    fake_hold_reset_busy = 0;
    ecu.control.key_on = 0;
    iac_service(30400);
    CHECK(ecu.iac.state == IAC_FAULT);
    ecu.control.key_on = 1;
    ecu.service = 1;
    iac_service(30500);
    CHECK(ecu.iac.state == IAC_FAULT);
    ecu.service = 0;
    ecu.authority.inhibits = INH_DEADLINE;
    iac_service(30600);
    CHECK(ecu.iac.state == IAC_FAULT);
    /* 0.0.8: neither a sync loss nor an output latch blocks recovery (the
       OEM idle driver runs whatever the ignition/injection state). */
    ecu.authority.inhibits = INH_SYNC | INH_OUTPUT;
    iac_service(30700);
    CHECK(ecu.iac.state == IAC_READY && ecu.iac.retries == 3);

    /* A failing driver re-faults; the retry spacing bounds the attempts. */
    iac_running_fault(41000);
    fake_iac_ok = 0;
    iac_service(41010);
    iac_service(41210);
    CHECK(ecu.iac.state == IAC_FAULT && ecu.iac.fault == 1 && ecu.iac.retries == 4);
    iac_service(41220);
    iac_service(45000);
    CHECK(ecu.iac.retries == 4);
    fake_iac_ok = 1;

    /* Stopped engine: recovery re-references by homing. */
    setup();
    ecu.control.key_on = 1;
    ecu.control.mode = ENGINE_STOPPED;
    ecu.iac.state = IAC_READY;
    ecu.iac.position = 45;
    iac_running_fault(0);
    iac_service(10);
    iac_service(210);
    CHECK(ecu.iac.state == IAC_HOMING && !ecu.iac.fault && ecu.iac.remaining);

    /* Key-on is a fresh reference even with a fault from the last drive. */
    setup();
    ecu.iac.state = IAC_FAULT;
    ecu.iac.fault = ecu.iac.last_fault = 2;
    iac_home(0);
    CHECK(ecu.iac.state == IAC_HOMING && !ecu.iac.fault && ecu.iac.last_fault == 2);
    setup();
    ecu.iac.state = IAC_FAULT;
    ecu.iac.fault = 2;
    fake_hold_reset_busy = 1;
    iac_home(0);
    CHECK(ecu.iac.state == IAC_FAULT && ecu.iac.fault == 2);
}
static void fan_pass(u32 now, Rotation *r) {
    const u8 *c = cal_active();
    engine_state_update(now, r, c);
    fan_update(c);
    idle_update(now, 10, r, c);
    auxiliary_update(now, r, c);
}
static void setup_fan(Rotation *r) {
    setup();
    memset(r, 0, sizeof(*r));
    r->state = ROT_VALID;
    r->rpm = 950;
    ecu.control.key_on = 1;
    ecu.control.mode = ENGINE_RUNNING;
    ecu.control.idle_position = 30;
    ecu.sensors.clt.quality = ecu.sensors.tps.quality = QUALITY_VALID;
    ecu.sensors.clt.value = 90;
    ecu.iac.state = IAC_READY;
    ecu.iac.position = 30;
    fan_pass(10000, r);
    CHECK(!fake_fan && ecu.iac.target == 30);
    ecu.sensors.clt.value = 95;
}
static void test_fan_preload(void) {
    Rotation r;
    setup_fan(&r);
    fan_pass(10010, &r);
    CHECK(ecu.control.fan_request && !fake_fan);
    CHECK(ecu.control.fan_waiting && ecu.iac.target == 34);
    ecu.iac.position = 33;
    fan_pass(10020, &r);
    CHECK(!fake_fan);
    ecu.iac.position = 34;
    ecu.iac.pending = 1;
    fan_pass(10030, &r);
    CHECK(!fake_fan);
    ecu.iac.pending = 0;
    fan_pass(10040, &r);
    CHECK(fake_fan && !ecu.control.fan_waiting);
    ecu.sensors.clt.value = 92;
    fan_pass(10050, &r);
    CHECK(fake_fan); /* Demand hysteresis survives relay sequencing. */
    ecu.sensors.clt.value = 90;
    fan_pass(10060, &r);
    CHECK(!fake_fan && !ecu.control.fan_request && ecu.iac.target == 30);

    setup_fan(&r);
    fan_pass(0xFFFFFF00UL, &r);
    fan_pass(0x000000F3UL, &r);
    CHECK(!fake_fan);
    fan_pass(0x000000F4UL, &r); /* 500 ms timeout across u32 wrap. */
    CHECK(fake_fan);

    setup_fan(&r);
    fan_pass(10010, &r);
    ecu.sensors.clt.value = 90;
    fan_pass(10020, &r);
    CHECK(!fake_fan && !ecu.control.fan_waiting);
    ecu.sensors.clt.quality = QUALITY_STALE;
    fan_pass(10030, &r);
    CHECK(fake_fan); /* Failed coolant input bypasses preload delay. */

    setup_fan(&r);
    fan_pass(10010, &r);
    ecu.iac.state = IAC_FAULT;
    fan_pass(10020, &r);
    CHECK(fake_fan);

    setup_fan(&r);
    ecu.cal.generation++; /* Feedforward survives bumpless gain reseeding. */
    fan_pass(10010, &r);
    CHECK(ecu.iac.target == 34 && !fake_fan);
    r.rpm = 1000;
    fan_pass(10020, &r);
    CHECK(ecu.iac.target >= 34 && !fake_fan);
    put16(ecu.cal.bytes[0] + CAL_IAC_MAX, 30);
    fan_pass(10030, &r);
    CHECK(fake_fan && ecu.iac.target == 30);
}
static void test_fan_reserve(void) {
    Rotation r;
    u8 *c;
    s32 settled;
    u32 now;
    u16 preloaded;
    setup_fan(&r);
    c = ecu.cal.bytes[0];
    c[0x5D8] = 1;
    put16(c + 0x630, 500);
    put16(c + 0x632, 10000);
    ecu.sensors.clt.value = 90;
    r.rpm = ecu.control.idle_target;
    fan_pass(10010, &r);
    fan_pass(10020, &r);
    CHECK(ecu.control.idle_settled_valid && !ecu.control.fan_request);
    settled = ecu.control.idle_settled_integral;
    ecu.sensors.clt.value = 95;
    for (now = 10030; now < 10600; now += 10)
        fan_pass(now, &r);
    CHECK(fake_fan && ecu.control.idle_fan_floor_valid && ecu.control.idle_fan_floor == settled);
    preloaded = ecu.iac.target;
    r.rpm = (u16)(ecu.control.idle_target + 200U); /* Preload lifts rpm until the load arrives. */
    for (; now < 15000; now += 10)
        fan_pass(now, &r);
    /* Only the proportional term (-200 rpm * 0.05) may take air back. */
    CHECK(ecu.control.idle_integral == settled && ecu.iac.target + 10U == preloaded);
    r.rpm = (u16)(ecu.control.idle_target - 200U); /* Load arrives: feedback still opens. */
    fan_pass(now, &r);
    CHECK(ecu.control.idle_integral > settled);
    ecu.sensors.clt.value = 85;
    r.rpm = (u16)(ecu.control.idle_target + 200U);
    for (now += 10; now < 20000; now += 10)
        fan_pass(now, &r);
    CHECK(!ecu.control.idle_fan_floor_valid && ecu.control.idle_integral < settled);
}
static void test_fuel_percentages(void) {
    u8 *c;
    u16 i, error;
    Rotation r;
    EnginePlan p;
    setup();
    c = ecu.cal.bytes[0];
    memset(&r, 0, sizeof(r));
    memset(&p, 0, sizeof(p));
    r.rpm = p.rpm = 1000;
    ecu.sensors.iat.value = 0;
    ecu.sensors.map.value = 100;
    ecu.sensors.clt.value = 20;
    ecu.sensors.battery.value = 12000;
    ecu.control.mode = ENGINE_CRANKING;
    for (i = 0; i < 16; i++) put16(c + 0x490 + 2 * i, 80);
    fuel_plan(0, &r, c, &p);
    CHECK(ecu.control.ve == 80 && p.requested_us == 2850); /* 5000*.8/2 + 850 */
    ecu.sensors.map.value = 50;
    fuel_plan(0, &r, c, &p);
    CHECK(p.requested_us == 1850);
    c[0x5D4] = CFG_ALPHA_N;
    fuel_plan(0, &r, c, &p);
    CHECK(p.requested_us == 2850);
    put16(c + 0x5DF, 10000);
    fuel_plan(0, &r, c, &p);
    CHECK(p.requested_us == 4850);
    put16(c + 0x5DF, 5000);
    for (i = 0; i < 16; i++) put16(c + 0x490 + 2 * i, 400);
    fuel_plan(0, &r, c, &p);
    CHECK(ecu.control.ve == 400 && p.requested_us == 10850);
    for (i = 0; i < 16; i++) put16(c + 0x490 + 2 * i, 0);
    fuel_plan(0, &r, c, &p);
    CHECK(p.requested_us == 0 && p.pulse_us == 0); /* No dead time on zero fuel. */
    for (i = 0; i < 16; i++) {
        put16(c + 0x490 + 2 * i, 80);
        c[0x4B0 + i] = 150;
        c[0x4C0 + i] = 10;
    }
    memset(c, 100, 256);
    ecu.control.mode = ENGINE_RUNNING;
    ecu.control.running_at = 0xFFFFFF00UL;
    fuel_plan(0xFFFFFF00UL, &r, c, &p);
    CHECK(ecu.control.afterstart == 150 && p.requested_us == 4600);
    fuel_plan(244, &r, c, &p); /* Halfway, across clock wrap. */
    CHECK(ecu.control.afterstart == 125 && p.requested_us == 3975);
    fuel_plan(744, &r, c, &p);
    CHECK(ecu.control.afterstart == 100 && p.requested_us == 3350);
    memset(c + 0x4C0, 0, 16);
    fuel_plan(ecu.control.running_at, &r, c, &p);
    CHECK(ecu.control.afterstart == 100 && p.requested_us == 3350);
    ecu.control.ae_percent = 150;
    fuel_plan(744, &r, c, &p);
    CHECK(p.requested_us == 4600); /* Multiplies fuel; dead time stays 850. */
    put16(c + 0x5DF, 10000);
    fuel_plan(744, &r, c, &p);
    CHECK(p.requested_us == 8350); /* AE scales with base fuel. */
    put16(c + 0x5DF, 5000);
    memset(c + 0x4C0, 10, 16);
    fuel_plan(ecu.control.running_at, &r, c, &p);
    CHECK(p.requested_us == 6475); /* 2500 * 1.5 * 1.5 + 850. */
    ecu.control.mode = ENGINE_CRANKING;
    fuel_plan(ecu.control.running_at, &r, c, &p);
    CHECK(p.requested_us == 2850); /* No running enrichments while cranking. */

    ecu.control.mode = ENGINE_RUNNING;
    ecu.sensors.tps.quality = QUALITY_VALID;
    ecu.sensors.tps.value = 0;
    ecu.control.ae_percent = ecu.control.ae_peak = 100;
    memset(c + 0x759, 200, 48);
    memset(c + 0x799, 50, 8);
    c[0x758] = 1;
    acceleration_update(0xFFFFFF00UL, 10, 1000, c);
    ecu.sensors.tps.value = 100;
    acceleration_update(0xFFFFFF0AUL, 10, 1000, c);
    CHECK(ecu.control.ae_percent == 150); /* RPM scales only excess above 100. */
    acceleration_update(4, 10, 1000, c);
    CHECK(ecu.control.ae_percent == 125);
    acceleration_update(254, 10, 1000, c);
    CHECK(ecu.control.ae_percent == 100);
    memset(c + 0x799, 0, 8);
    ecu.sensors.tps.value = 200;
    acceleration_update(264, 10, 1000, c);
    CHECK(ecu.control.ae_percent == 100);
    memset(c + 0x799, 255, 8);
    memset(c + 0x759, 255, 48);
    ecu.sensors.tps.value = 300;
    acceleration_update(274, 10, 1000, c);
    CHECK(ecu.control.ae_percent == 495);
    ecu.sensors.tps.quality = QUALITY_RANGE;
    acceleration_update(284, 10, 1000, c);
    CHECK(ecu.control.ae_percent == 100 && ecu.control.ae_peak == 100);
    ecu.sensors.tps.quality = QUALITY_VALID;
    acceleration_update(294, 10, 1000, c);
    acceleration_update(304, 10, 1000, c);
    CHECK(ecu.control.ae_percent == 100); /* Old enrichment cannot resurrect. */

    CHECK(cal_validate(c, &error));
    put16(c + CAL_MAGIC + 2, 3);
    CHECK(!cal_validate(c, &error) && error == CAL_MAGIC);
    put16(c + CAL_MAGIC + 2, CAL_SCHEMA);
    put16(c + 0x490, 4001);
    CHECK(!cal_validate(c, &error));
    put16(c + 0x490, 4000);
    CHECK(cal_validate(c, &error));
    put16(c + 0x490, 1000);
    c[0x4B0] = 99;
    CHECK(!cal_validate(c, &error));
    c[0x4B0] = 100;
    c[0x759] = 99;
    CHECK(!cal_validate(c, &error));
    c[0x759] = 100;
    CHECK(cal_validate(c, &error));
}
static void test_controls(void) {
    u8 *c;
    Rotation r;
    EnginePlan p;
    u32 now;
    u8 step;
    setup();
    c = ecu.cal.bytes[0];
    memset(&r, 0, sizeof(r));
    r.state = ROT_VALID;
    r.rpm = 700;
    ecu.control.key_on = 1;
    engine_state_update(0, &r, c);
    CHECK(ecu.control.mode == ENGINE_CRANKING);
    engine_state_update(299, &r, c);
    CHECK(ecu.control.mode == ENGINE_CRANKING);
    engine_state_update(300, &r, c);
    CHECK(ecu.control.mode == ENGINE_RUNNING);

    /* In wideband mode the upstream heater output powers the Spartan
       controller across the owner's OEM 12 V/ground wiring. This is independent
       of whether analog-only closed-loop qualification is enabled. */
    c[0x600] = 1;
    c[CAL_FLAGS] |= EQUIP_UPSTREAM_RELAY_HEATER;
    safety_conditions(INH_SYNC, 300); /* valid tune; key-on power does not require sync */
    auxiliary_update(300, &r, c);
    CHECK(fake_heaters & 1);
    ecu.service = 1;
    auxiliary_update(300, &r, c);
    CHECK(!(fake_heaters & 1));
    ecu.service = 0;
    c[0x600] = 0;

    r.rpm = 400;
    engine_state_update(301, &r, c);
    CHECK(ecu.control.mode == ENGINE_CRANKING);
    ecu.control.mode = ENGINE_RUNNING;
    ecu.sensors.tps.quality = QUALITY_VALID;
    ecu.sensors.tps.value = 200;
    acceleration_update(10, 10, 700, c);
    acceleration_update(20, 10, 700, c);
    CHECK(ecu.control.ae_percent == 100);
    CHECK(ecu.control.tps_rate == 0);
    memset(&p, 0, sizeof(p));
    p.rpm = 1000;
    ecu.control.target_afr = 147;
    ecu.control.mode = ENGINE_RUNNING;
    ecu.control.running_at = 0;
    c[0x5D4] = CFG_STFT;
    c[0x600] = 1;
    c[0x8C7] = 0;
    ecu.sensors.wideband_ready = 1;
    ecu.sensors.oxygen.quality = QUALITY_VALID;
    ecu.sensors.clt.quality = QUALITY_VALID;
    ecu.sensors.clt.value = 90;
    ecu.sensors.tps.quality = QUALITY_VALID;
    put16(c + CAL_STFT_KI, 400);
    c[0x731] = 192;
    for (now = 500; now < 60000; now += 500) {
        ecu.sensors.afr10 = (u16)(176400UL / ecu.control.applied_trim * 1024UL / 1000UL);
        lambda_update(now, c, &p);
    }
    CHECK(ecu.control.applied_trim > 1170 && ecu.control.applied_trim < 1280);
    /* Overrun fuel cut (DFCO flag): the correction is held and none is
       applied, during the cut and for STFT_OVERRUN_HOLD_MS after it. A lean
       reading must not ramp it up. */
    {
        s32 held = ecu.control.trim_q16;
        u32 at = now;
        ecu.sensors.afr10 = 179;
        ecu.control.dfco = 1;
        for (; now < at + 5000UL; now += 100) {
            lambda_update(now, c, &p);
            CHECK(!ecu.control.trim_enabled && ecu.control.applied_trim == 1024);
            CHECK(ecu.control.trim_q16 == held);
        }
        ecu.control.dfco = 0;
        at = now - 100UL; /* last pass with the flag set */
        for (; now < at + STFT_OVERRUN_HOLD_MS; now += 100) {
            lambda_update(now, c, &p);
            CHECK(!ecu.control.trim_enabled && ecu.control.trim_q16 == held);
        }
        lambda_update(at + STFT_OVERRUN_HOLD_MS, c, &p);
        CHECK(ecu.control.trim_enabled && ecu.control.applied_trim == (u16)(held / 64L));
        lambda_update(at + STFT_OVERRUN_HOLD_MS + 500UL, c, &p);
        CHECK(ecu.control.trim_q16 > held); /* closed loop again */
        /* Closed throttle without the flag is not held. */
        ecu.control.throttle_closed = 1; p.rpm = 2500;
        lambda_update(at + STFT_OVERRUN_HOLD_MS + 1000UL, c, &p);
        CHECK(ecu.control.trim_enabled);
        ecu.control.throttle_closed = 0; p.rpm = 1000;
        ecu.control.trim_q16 = held; ecu.control.applied_trim = (u16)(held / 64L);
        now = at + STFT_OVERRUN_HOLD_MS + 1500UL;
    }
    /* Turning closed loop off must neutralize telemetry immediately, including
       the gap between a calibration commit and the next control pass. */
    c[0x5D4] = (u8)(c[0x5D4] & ~CFG_STFT);
    {
        static const u8 live[] = {0xAA, 1, 0x13, 0x14};
        static const u8 legacy[] = {0xAA, 1, 0x10, 0x11};
        feed(live, sizeof(live), now);
        CHECK(get16(ecu.protocol.tx + 2 + 13) == 1024);
        CHECK(!(ecu.protocol.tx[2 + 31] & 16));
        while (ecu.protocol.tx_length) protocol_poll(now);
        feed(legacy, sizeof(legacy), now + 1);
        CHECK(ecu.protocol.tx[2 + 19] == 128 && ecu.protocol.tx[2 + 20] == 0);
        CHECK(!(ecu.protocol.tx[2 + 49] & 32));
    }
    ecu.sensors.afr10 = 200; /* Persistent lean feedback must not accumulate trim. */
    for (step = 0; step < 5; ++step) {
        lambda_update(now + (u32)step * 500UL, c, &p);
        CHECK(ecu.control.applied_trim == 1024 && !ecu.control.trim_enabled);
        CHECK(ecu.control.trim_q16 == 65536L);
    }
    c[0x5D4] |= CFG_STFT;
    lambda_update(now + 2001, c, &p);
    CHECK(ecu.control.trim_enabled && ecu.control.applied_trim == 1024);
    lambda_update(now + 2501, c, &p);
    CHECK(ecu.control.trim_enabled && ecu.control.applied_trim > 1024);
    ecu.sensors.oxygen.quality = QUALITY_STALE;
    lambda_update(now, c, &p);
    CHECK(ecu.control.applied_trim == 1024 && !ecu.control.trim_enabled);
    ecu.control.trim_q16 = 90000;
    c[0x731] = 128;
    lambda_update(now + 1, c, &p);
    CHECK(ecu.control.trim_q16 == 65536);
}
static void test_closed_loop_pulse_width(void) {
    u8 *c;
    Rotation r;
    EnginePlan p;
    u16 i;
    setup();
    c = ecu.cal.bytes[0];
    memset(&r, 0, sizeof(r));
    memset(&p, 0, sizeof(p));
    r.rpm = p.rpm = 1000;
    memset(c, 100, 256); /* 100% VE */
    memset(c + 0x200, 147, 256);
    memset(c + 0x480, 100, 16);
    memset(c + 0x4C0, 0, 16);
    for (i = 0; i < 8; ++i) put16(c + 0x540 + i * 2, 850);
    put16(c + 0x5DF, 5000);
    c[0x5D4] = CFG_STFT;
    c[0x600] = 1;
    c[0x8C7] = 0;
    c[0x731] = 192;
    c[0x732] = 64;
    ecu.control.mode = ENGINE_RUNNING;
    ecu.control.lambda_type = 1;
    ecu.control.ae_percent = 100;
    ecu.sensors.iat.value = 0;
    ecu.sensors.map.value = 100;
    ecu.sensors.clt.value = 90;
    ecu.sensors.battery.value = 12000;
    ecu.sensors.clt.quality = ecu.sensors.tps.quality = ecu.sensors.oxygen.quality = QUALITY_VALID;
    ecu.sensors.wideband_ready = 1;
    ecu.sensors.afr10 = 147; /* No new integral correction while testing application. */
    ecu.control.trim_q16 = 65536L;
    fuel_plan(100, &r, c, &p);
    CHECK(ecu.control.trim_enabled && p.requested_us == 3350 && p.pulse_us == 3350);
    ecu.control.trim_q16 = 81920L; /* +25% fuel: dead time remains unscaled. */
    fuel_plan(101, &r, c, &p);
    CHECK(ecu.control.applied_trim == 1280 && p.requested_us == 3975 && p.pulse_us == 3975);
    p.epoch = ecu.authority.epoch;
    p.stamp = 101;
    p.max_age_ms = 50;
    ecu.authority.inhibits = 0;
    ecu.rotation.state = ROT_VALID;
    ecu.milliseconds = 101;
    CHECK(safety_publish(&p));
    CHECK(injector_admit(0) && fake_injector_ticks[0] == us_ticks(3975));
    injector_done(0);
    ecu.control.trim_q16 = 49152L; /* -25% fuel */
    fuel_plan(102, &r, c, &p);
    CHECK(ecu.control.applied_trim == 768 && p.requested_us == 2725 && p.pulse_us == 2725);
    c[0x5D4] = (u8)(c[0x5D4] & ~CFG_STFT);
    fuel_plan(103, &r, c, &p);
    CHECK(ecu.control.applied_trim == 1024 && p.requested_us == 3350 && p.pulse_us == 3350);
    /* A duty clamp can hide trim changes in the limited command, but not the request. */
    c[0x5D4] |= CFG_STFT;
    c[0x8CF] = 10;
    put16(c + 0x7BC, 12000);
    r.rpm = p.rpm = 6000;
    ecu.control.trim_q16 = 65536L;
    fuel_plan(104, &r, c, &p);
    CHECK(p.requested_us == 3350 && p.pulse_us == 1000);
    ecu.control.trim_q16 = 81920L;
    fuel_plan(105, &r, c, &p);
    CHECK(p.requested_us == 3975 && p.pulse_us == 1000);
    /* 0.0.8: the duty limit uses the fresher tooth period when the
       per-revolution rpm lags a fast rise (log nieuwedag.csv: plan at
       <= 2794 rpm delivered at ~3269 rpm, 103% duty). 88% of a 2794 rpm
       revolution allows 18.9 ms; the tooth period of 382 ticks (3272 rpm)
       limits it to 88% of 382 x 48 us = 16.1 ms. */
    c[0x8CF] = 88;
    put16(c + 0x5DF, 20000);
    ecu.sensors.map.value = 200; /* 20000 us request plus dead time */
    ecu.control.trim_q16 = 65536L;
    r.rpm = p.rpm = 2794;
    fuel_plan(106, &r, c, &p);
    CHECK(p.requested_us > 20000 && p.pulse_us == 60000000UL / 2794 * 88 / 100);
    r.normal = 382;
    fuel_plan(107, &r, c, &p);
    CHECK(p.pulse_us == 382UL * 48UL * 88UL / 100UL);
    r.normal = 1000; /* slower tooth than the revolution: revolution governs */
    fuel_plan(108, &r, c, &p);
    CHECK(p.pulse_us == 60000000UL / 2794 * 88 / 100);
    /* 0.0.8: required fuel up to the 60000 us demand cap is accepted. */
    setup(); c = ecu.cal.bytes[0];
    put16(c + 0x5DF, 23000); CHECK(cal_validate(c, &i));
    put16(c + 0x5DF, 60000); CHECK(cal_validate(c, &i));
    put16(c + 0x5DF, 60001); CHECK(!cal_validate(c, &i) && i == 0x5DB);
    put16(c + 0x5DF, 0); CHECK(!cal_validate(c, &i));
}
static void test_storage(void) {
    u32 now, cut;
    u8 baseline[8192];
    setup();
    memset(fake_eeprom, 0xFF, 8192);
    CHECK(storage_save(0));
    for (now = 0; ecu.storage.phase && now < 1000; now++)
        storage_poll(now);
    CHECK(ecu.storage.result == 1);
    memcpy(baseline, fake_eeprom, 8192);
    for (cut = 0; cut < 205; cut++) {
        memcpy(fake_eeprom, baseline, 8192);
        ecu_init(1);
        storage_load();
        CHECK(ecu.cal.valid);
        CHECK(cal_active()[0] == 60);
        ecu.cal.bytes[ecu.cal.active][0] = 70;
        CHECK(storage_save(0));
        for (now = 0; now < cut; now++)
            storage_poll(now);
        ecu_init(1);
        storage_load();
        CHECK(ecu.cal.valid);
        CHECK(cal_active()[0] == 60 || cal_active()[0] == 70);
        CHECK(cal_validate(cal_active(), &ecu.cal.error_offset));
    }
    /* Tear each possible byte of invalidate, payload, header and commit writes.
       Reset immediately; never rely on the writer observing an error. */
    for (cut = 0; cut <= 3106; cut++) {
        memcpy(fake_eeprom, baseline, 8192);
        ecu_init(1);
        storage_load();
        ecu.cal.bytes[ecu.cal.active][0] = 70;
        CHECK(storage_save(0));
        fake_write_budget = (s32)cut;
        for (now = 0; ecu.storage.phase && fake_write_budget && now < 300; now++)
            storage_poll(now);
        fake_write_budget = -1;
        ecu_init(1);
        storage_load();
        CHECK(ecu.cal.valid);
        CHECK(cal_active()[0] == 60 || cal_active()[0] == 70);
    }
}
static void test_history_storage(void) {
    u8 baseline[8192], old_payload[OEM_HISTORY_SIZE], new_payload[OEM_HISTORY_SIZE];
    OemHistory h;
    OemDiagnostics state, restored;
    u32 now, cut;
    u16 i;
    setup();
    memset(&h, 0, sizeof(h));
    memset(&state, 0, sizeof(state));
    memset(fake_eeprom, 0xFF, sizeof(fake_eeprom));
    CHECK(storage_save(0));
    for (now = 0; ecu.storage.phase && now < 300; now++)
        storage_poll(now);
    CHECK(ecu.storage.result == 1);
    state.events.live[0x61] = 0x2403;
    state.events.timestamp = 42;
    CHECK(oem_history_encode(&state, old_payload));
    CHECK(oem_history_save(&h, &state, 0));
    for (now = 0; h.phase && now < 200; now++)
        oem_history_poll(&h, now);
    CHECK(h.result == OEM_HISTORY_OK && h.valid && h.sequence == 1);
    memcpy(baseline, fake_eeprom, sizeof(baseline));
    state.events.timestamp = 99;
    state.events.live[0x61] = 0x2002;
    CHECK(oem_history_encode(&state, new_payload));
    /* Tear every byte in invalidate/payload/header/commit. A reset may see
       only the previous complete snapshot or the new complete snapshot. */
    for (cut = 0; cut <= OEM_HISTORY_SIZE + 34UL; cut++) {
        memcpy(fake_eeprom, baseline, sizeof(baseline));
        setup();
        memset(&h, 0, sizeof(h));
        memset(&restored, 0, sizeof(restored));
        CHECK(oem_history_load(&h, &restored));
        CHECK(restored.events.timestamp == 42);
        CHECK(oem_history_save(&h, &state, 0));
        fake_write_budget = (s32)cut;
        for (now = 0; h.phase && fake_write_budget && now < 200; now++)
            oem_history_poll(&h, now);
        fake_write_budget = -1;
        setup(); /* Simulated reset also discards the foreground EEPROM lease. */
        memset(&h, 0, sizeof(h));
        CHECK(oem_history_load(&h, &restored));
        CHECK(oem_history_encode(&restored, h.payload));
        CHECK(!memcmp(h.payload, old_payload, OEM_HISTORY_SIZE) ||
              !memcmp(h.payload, new_payload, OEM_HISTORY_SIZE));
        CHECK(!memcmp(fake_eeprom, baseline, OEM_HISTORY_SLOT0));
        CHECK(!memcmp(fake_eeprom + 4096, baseline + 4096, OEM_HISTORY_SLOT0));
        storage_load();
        CHECK(ecu.cal.valid && cal_active()[0] == 60);
    }
    /* The snapshot is immutable while queued, even if live history changes. */
    memset(&h, 0, sizeof(h));
    CHECK(oem_history_load(&h, &restored));
    CHECK(oem_history_save(&h, &state, 0));
    state.events.timestamp = 1234;
    for (now = 0; h.phase && now < 200; now++)
        oem_history_poll(&h, now);
    CHECK(oem_history_load(&h, &restored));
    CHECK(restored.events.timestamp == 99);
    /* Repeated calibration saves must not erase either history journal. */
    memcpy(baseline, fake_eeprom, sizeof(baseline));
    for (i = 0; i < 2; i++) {
        CHECK(storage_save(0));
        for (now = 0; ecu.storage.phase && now < 300; now++)
            storage_poll(now);
        CHECK(ecu.storage.result == 1);
        CHECK(!memcmp(fake_eeprom + OEM_HISTORY_SLOT0, baseline + OEM_HISTORY_SLOT0, 800));
        CHECK(!memcmp(fake_eeprom + OEM_HISTORY_SLOT1, baseline + OEM_HISTORY_SLOT1, 800));
    }
    /* Corruption of the newest committed payload falls back to the older slot. */
    fake_eeprom[(h.active_slot ? OEM_HISTORY_SLOT1 : OEM_HISTORY_SLOT0) + 50] ^= 1;
    memset(&h, 0, sizeof(h));
    CHECK(oem_history_load(&h, &restored));
    CHECK(restored.events.timestamp == 99);
    /* Service admission and failed/expired writes never invalidate the old slot. */
    ecu.control.mode = ENGINE_RUNNING;
    CHECK(!oem_history_save(&h, &state, 0));
    ecu.control.mode = ENGINE_STOPPED;
    CHECK(oem_history_save(&h, &state, 0xFFFFFF00UL));
    oem_history_poll(&h, (u32)(0xFFFFFF00UL + 10000UL));
    CHECK(h.result == OEM_HISTORY_TIMEOUT && !h.phase);
    state.events.store.count = 21;
    CHECK(!oem_history_save(&h, &state, 0));
    CHECK(h.result == OEM_HISTORY_INVALID);
    state.events.store.count = 0;
    CHECK(oem_history_save(&h, &state, 0));
    fake_eeprom_status = 1;
    oem_history_poll(&h, 1);
    CHECK(h.phase == 1 && h.result == 0);
    fake_eeprom_status = 2;
    oem_history_poll(&h, 2);
    CHECK(h.phase == 0 && h.result == OEM_HISTORY_IO);
    fake_eeprom_status = 0;
    fake_eeprom_read_fail = 1;
    restored.events.timestamp = 777;
    CHECK(!oem_history_load(&h, &restored));
    CHECK(h.result == OEM_HISTORY_IO && restored.events.timestamp == 777);
    fake_eeprom_read_fail = 0;
    /* Serial-number comparison must select the committed zero after FFFFFFFF. */
    memset(fake_eeprom, 0xFF, sizeof(fake_eeprom));
    memset(&h, 0, sizeof(h));
    h.sequence = 0xFFFFFFFEUL;
    state.events.timestamp = 1111;
    CHECK(oem_history_save(&h, &state, 0));
    for (now = 0; h.phase && now < 200; now++)
        oem_history_poll(&h, now);
    CHECK(h.sequence == 0xFFFFFFFFUL);
    state.events.timestamp = 2222;
    CHECK(oem_history_save(&h, &state, 0));
    for (now = 0; h.phase && now < 200; now++)
        oem_history_poll(&h, now);
    CHECK(h.sequence == 0);
    memset(&h, 0, sizeof(h));
    CHECK(oem_history_load(&h, &restored));
    CHECK(h.sequence == 0 && restored.events.timestamp == 2222);
}
static void history_schema1(u16 at) {
    u8 *header = fake_eeprom + at;
    u8 *payload = header + 32;
    /* A CRC-valid development schema1 snapshot: original717 retained bytes,
       then nineteen zero padding bytes. It contains no completion state. */
    memset(payload + 749, 0, 19);
    put16(header + 4, 1);
    put16(header + 12, crc16(0xFFFFU, payload, OEM_HISTORY_SIZE));
    put16(header + 20, crc16(0xFFFFU, header, 20));
}
static void test_history_schema(void) {
    OemHistory h;
    OemDiagnostics state, restored, before;
    u32 now;
    setup();
    memset(&h, 0, sizeof(h));
    memset(&state, 0, sizeof(state));
    memset(fake_eeprom, 0xFF, sizeof(fake_eeprom));
    state.events.timestamp = 111;
    state.readiness.pending = 0x6D;
    state.readiness.count[0] = 43;
    CHECK(oem_history_save(&h, &state, 0));
    for (now = 0; h.phase && now < 200; now++)
        oem_history_poll(&h, now);
    CHECK(h.result == OEM_HISTORY_OK && h.active_slot == 0);
    state.events.timestamp = 222;
    CHECK(oem_history_save(&h, &state, 0));
    for (now = 0; h.phase && now < 200; now++)
        oem_history_poll(&h, now);
    CHECK(h.result == OEM_HISTORY_OK && h.active_slot == 1);
    /* A newer incompatible slot does not hide a valid schema2 fallback. */
    history_schema1(OEM_HISTORY_SLOT1);
    memset(&h, 0, sizeof(h));
    memset(&restored, 0, sizeof(restored));
    CHECK(oem_history_load(&h, &restored));
    CHECK(restored.events.timestamp == 111 && restored.readiness.pending == 0x6D);
    CHECK(restored.readiness.count[0] == 43 && h.active_slot == 0);
    history_schema1(OEM_HISTORY_SLOT0);
    memset(&h, 0, sizeof(h));
    before = restored;
    CHECK(!oem_history_load(&h, &restored));
    CHECK(h.result == OEM_HISTORY_INVALID && !h.valid && !ecu.storage_owner);
    CHECK(!memcmp(&before, &restored, sizeof(restored)));
}
static void test_persistence_owner(void) {
    OemHistoryOwner owner, reboot;
    OemHistory other;
    OemDiagnostics state, restored;
    u32 now, writes;
    u8 phase, action, baseline[8192];
    extern u32 fake_writes;
    extern u8 fake_write_fail;
    setup();
    memset(&owner, 0, sizeof(owner));
    memset(&state, 0, sizeof(state));
    memset(&other, 0, sizeof(other));
    memset(fake_eeprom, 0xFF, sizeof(fake_eeprom));
    CHECK(!oem_history_owner_load(&owner, &state));
    CHECK(owner.ready && owner.dirty && !ecu.storage_owner);
    CHECK(!oem_history_owner_settled(&owner));
    /* Both admission orders, a second history handle, and boot readers must
       respect the complete transaction, even between individual SSC calls. */
    CHECK(storage_save(0));
    writes = fake_writes;
    CHECK(!oem_history_owner_save(&owner, &state, 0));
    CHECK(!oem_history_load(&other, &state));
    storage_release(&other);
    CHECK(ecu.storage_owner == &ecu.storage && fake_writes == writes);
    for (now = 0; ecu.storage.phase && now < 300; now++)
        storage_poll(now);
    CHECK(ecu.storage.result == 1 && !ecu.storage_owner);
    state.events.timestamp = 42;
    CHECK(oem_history_owner_save(&owner, &state, 0));
    CHECK(!storage_save(0));
    CHECK(!oem_history_save(&other, &state, 0));
    ecu.cal.bytes[ecu.cal.active][0] = 71;
    storage_load();
    CHECK(cal_active()[0] == 71 && ecu.storage_owner == &owner.journal);
    for (now = 0; owner.journal.phase && now < 200; now++)
        oem_history_owner_poll(&owner, now);
    CHECK(oem_history_owner_settled(&owner) && !ecu.storage_owner);
    writes = fake_writes;
    CHECK(!oem_history_owner_save(&owner, &state, now));
    CHECK(fake_writes == writes);
    memcpy(baseline, fake_eeprom, sizeof(baseline));
    /* A retained mutation or a later clear at EVERY writer phase must survive
       completion of the earlier immutable snapshot as outstanding work. */
    for (action = 0; action < 2; action++) {
        for (phase = 1; phase <= 8; phase++) {
            setup();
            memcpy(fake_eeprom, baseline, sizeof(baseline));
            memset(&owner, 0, sizeof(owner));
            CHECK(oem_history_owner_load(&owner, &state));
            CHECK(state.events.timestamp == 42 && oem_history_owner_settled(&owner));
            state.events.timestamp = 99;
            oem_history_owner_cleared(&owner);
            CHECK(oem_history_owner_save(&owner, &state, 0));
            for (now = 0; owner.journal.phase != phase && now < 200; now++)
                oem_history_owner_poll(&owner, now);
            CHECK(owner.journal.phase == phase);
            state.events.timestamp = 123;
            if (action)
                oem_history_owner_cleared(&owner);
            else
                oem_history_owner_changed(&owner);
            for (; owner.journal.phase && now < 200; now++)
                oem_history_owner_poll(&owner, now);
            CHECK(owner.journal.result == OEM_HISTORY_OK && owner.dirty);
            CHECK(!oem_history_owner_settled(&owner) && !ecu.storage_owner);
            CHECK(owner.clear_pending == action && owner.clear_durable == (u8)!action);
            /* The completed snapshot really predates the later mutation. */
            memset(&other, 0, sizeof(other));
            CHECK(oem_history_load(&other, &restored));
            CHECK(restored.events.timestamp == 99);
            CHECK(oem_history_owner_save(&owner, &state, now));
            for (; owner.journal.phase && now < 400; now++)
                oem_history_owner_poll(&owner, now);
            CHECK(oem_history_owner_settled(&owner));
            CHECK(owner.clear_durable && !owner.clear_pending);
            memset(&reboot, 0, sizeof(reboot));
            CHECK(oem_history_owner_load(&reboot, &restored));
            CHECK(restored.events.timestamp == 123 && oem_history_owner_settled(&reboot));
            /* Clear completion is a session acknowledgement, never fabricated
               from a snapshot loaded after reset. */
            CHECK(!reboot.clear_durable);
        }
    }
    /* Failed writes and wraparound timeout cannot acknowledge a clear. */
    oem_history_owner_cleared(&owner);
    CHECK(oem_history_owner_save(&owner, &state, 0));
    fake_write_fail = 1;
    oem_history_owner_poll(&owner, 1);
    fake_write_fail = 0;
    CHECK(owner.journal.result == OEM_HISTORY_IO && !ecu.storage_owner);
    CHECK(owner.dirty && owner.clear_pending && !owner.clear_durable);
    CHECK(oem_history_owner_save(&owner, &state, 0xFFFFFF00UL));
    fake_eeprom_status = 1;
    oem_history_owner_poll(&owner, 0xFFFFFF01UL);
    CHECK(owner.journal.phase && ecu.storage_owner == &owner.journal);
    oem_history_owner_poll(&owner, (u32)(0xFFFFFF00UL + 10000UL));
    CHECK(owner.journal.result == OEM_HISTORY_TIMEOUT && !ecu.storage_owner);
    CHECK(owner.dirty && owner.clear_pending && !owner.clear_durable);
    fake_eeprom_status = 0;
    CHECK(oem_history_owner_save(&owner, &state, 0));
    for (now = 0; owner.journal.phase && now < 200; now++)
        oem_history_owner_poll(&owner, now);
    CHECK(oem_history_owner_settled(&owner) && owner.clear_durable);
    /* Unreadable boot history blocks replacement until a successful retry. */
    memset(&reboot, 0, sizeof(reboot));
    restored.events.timestamp = 777;
    fake_eeprom_read_fail = 1;
    CHECK(!oem_history_owner_load(&reboot, &restored));
    CHECK(!reboot.ready && restored.events.timestamp == 777 && !ecu.storage_owner);
    CHECK(!oem_history_owner_save(&reboot, &restored, 0));
    fake_eeprom_read_fail = 0;
    CHECK(oem_history_owner_load(&reboot, &restored));
    CHECK(reboot.ready && restored.events.timestamp == 123);
    /* Every failed admission releases only its own lease. */
    oem_history_owner_changed(&owner);
    ecu.control.mode = ENGINE_RUNNING;
    CHECK(!storage_save(0) && !ecu.storage_owner);
    CHECK(!oem_history_owner_save(&owner, &state, 0) && !ecu.storage_owner);
    ecu.control.mode = ENGINE_STOPPED;
    state.events.store.count = 21;
    CHECK(!oem_history_owner_save(&owner, &state, 0) && !ecu.storage_owner);
    state.events.store.count = 0;
    CHECK(storage_save(0));
    storage_poll(10000UL);
    CHECK(ecu.storage.result == 2 && !ecu.storage_owner);
    CHECK(storage_save(0));
    fake_eeprom_status = 2;
    storage_poll(0);
    fake_eeprom_status = 0;
    CHECK(ecu.storage.result == 3 && !ecu.storage_owner);
    CHECK(storage_save(0));
    fake_write_fail = 1;
    storage_poll(0);
    fake_write_fail = 0;
    CHECK(ecu.storage.result == 3 && !ecu.storage_owner);
}
static void test_inputs_and_configuration(void) {
    u16 error, i;
    u8 *c;
    setup();
    c = ecu.cal.bytes[0];
    c[0x600] = 1;
    CHECK(!cal_validate(c, &error));
    c[CAL_FLAGS] |= EQUIP_UPSTREAM_RELAY_HEATER;
    c[0x62C] = 0;
    /* User-supplied wiring: Spartan 0-5 V on AN6. No ready wire is invented;
       with qualification off (policy 0) a valid sample is used at once. */
    for (i = 10; i < 1010; i += 10) {
        adc_publish((u16)(0x6000U | i), i);
        sensors_update(i);
        CHECK(ecu.sensors.afr10 == (u16)(100U + (u32)i * 100UL / 1023UL));
        CHECK(ecu.sensors.wideband_ready == (ecu.sensors.oxygen.quality == QUALITY_VALID));
    }
    adc_publish(0x6000U, 1100);
    sensors_update(1100);
    CHECK(ecu.sensors.oxygen.quality == QUALITY_RANGE);
    adc_publish(0x6200U, 1110);
    sensors_update(1200);
    CHECK(ecu.sensors.oxygen.quality == QUALITY_STALE);
    put16(c + CAL_INJ_PHASE, 1680);
    CHECK(!cal_validate(c, &error));
    put16(c + CAL_INJ_PHASE, 1620);
    CHECK(cal_validate(c, &error));
    CHECK(cal_begin());
    put16(ecu.cal.bytes[1] + CAL_IAC_MAX, 200);
    ecu.iac.state = IAC_HOMING;
    CHECK(!cal_commit(1));
    CHECK(ecu.cal.active == 0);
    ecu.iac.state = IAC_READY;
    ecu.sensors.seeded[6] = 1;
    CHECK(cal_commit(1));
    CHECK(!ecu.sensors.seeded[6]);
    CHECK(ecu.iac.state == IAC_UNKNOWN);
}
static void test_clock_health(void) {
    u32 feeds;
    setup();
    fake_watchdog_services = 0;
    ecu_tick();
    ecu_poll();
    feeds = fake_watchdog_services;
    CHECK(feeds == 1);
    ecu_poll();
    ecu_poll();
    CHECK(fake_watchdog_services == feeds);
    ecu_tick_elapsed(4);
    CHECK(ecu.authority.inhibits & INH_DEADLINE);
    ecu_poll();
    CHECK(fake_watchdog_services == feeds + 1);
    CHECK(ecu.authority.inhibits & INH_DEADLINE);
    safety_inhibit(INH_OUTPUT, ecu.milliseconds);
    ecu_tick(); ecu_poll();
    CHECK(fake_watchdog_services == feeds + 2);
    CHECK(ecu.authority.inhibits & INH_OUTPUT);
    ecu_poll(); CHECK(fake_watchdog_services == feeds + 2);
    setup();
    ecu.foreground_stamp = 0;
    ecu.milliseconds = 50;
    ecu_tick();
    CHECK(ecu.authority.inhibits & INH_DEADLINE);
}
static void test_native_adc_frontend(void) {
    OemAdc native;
    u16 ch, word;
    setup();
    memset(&native, 0xA5, sizeof(native));
    CHECK(oem_adc_snapshot(&native, 0, 20) == 0);
    for (ch = 0; ch < 16; ch++) {
        word = (u16)((ch << 12) | 0x0C00U | (ch * 61U));
        adc_publish(word, 0xFFFFFFFCUL);
        CHECK(ecu.adc[ch].raw == ch * 61U);
        CHECK(ecu.adc[ch].result == word);
    }
    CHECK(oem_adc_snapshot(&native, 4, 8) == 65535U);
    for (ch = 0; ch < 16; ch++)
        CHECK(native.scan[15U - ch] == (u16)((ch << 12) | 0x0C00U | (ch * 61U)));
    CHECK(native.input[OEM_ADC_COOLANT] == 0xAE62U);
    CHECK(native.iat == 167U);
    CHECK(native.battery == 76U);
    CHECK(oem_adc_snapshot(&native, 4, 7) == 0);
    CHECK(native.input[OEM_ADC_COOLANT] == 0xAE62U); /* stale never becomes a passing value */
    adc_publish(0xB003U, 4);
    CHECK(oem_adc_snapshot(&native, 4, 0) == 0x0800U);
    CHECK(native.iat == 0);
    fake_irq = 0;
    CHECK(oem_adc_snapshot(&native, 4, 0) == 0x0800U);
    CHECK(!fake_irq);
    fake_irq = 1;
    /* Tunable sensor filtering/calibration cannot alter the native raw path. */
    sensors_update(4);
    CHECK(oem_adc_snapshot(&native, 4, 0) == 0x0800U);
    CHECK(native.iat == 0 && native.input[OEM_ADC_COOLANT] == 0xAE62U);
    /* An ISR publication after the caller's release timestamp is fresh. */
    ecu.milliseconds = 101;
    adc_publish(0x6200U, 101);
    adc_publish(0xB200U, 101);
    CHECK(oem_adc_snapshot(&native, 100, 0) == 0x0840U);
    CHECK(native.iat == 128U);
    sensors_update(100);
    CHECK(ecu.sensors.oxygen.quality == QUALITY_VALID);
    CHECK(ecu.sensors.iat.quality == QUALITY_VALID);
    /* A delayed pass must also recognize age measured at the actual read. */
    ecu.milliseconds = 201;
    CHECK(oem_adc_snapshot(&native, 101, 20) == 0);
    sensors_update(101);
    CHECK(ecu.sensors.oxygen.quality == QUALITY_STALE);
    CHECK(ecu.sensors.iat.quality == QUALITY_STALE);
    ecu.milliseconds = 1;
    adc_publish(0x6200U, 1);
    CHECK(oem_adc_snapshot(&native, 0xFFFFFFFFUL, 0) == 0x0040U);
    sensors_update(0xFFFFFFFFUL);
    CHECK(ecu.sensors.oxygen.quality == QUALITY_VALID);
}
static void test_standalone_dtc_controls(void) {
    DiagnosticMonitors monitors;
    OemDtcState events;
    u8 *cal;
    setup();
    cal = ecu.cal.bytes[0];
    memset(cal + CAL_DTC_ENABLE, 0, CAL_DTC_ENABLE_BYTES);
    memset(cal + CAL_DTC_SUBTYPE_ENABLE, 0, 107U);
    cal[CAL_DTC_ENABLE + 0x1BU / 8U] = (u8)(1U << (0x1BU & 7U));
    cal[CAL_DTC_SUBTYPE_ENABLE + 0x1BU] = 1U;
    memset(&events, 0, sizeof(events));
    diagnostic_monitors_init(&monitors);
    ecu.sensors.tps.quality = QUALITY_RANGE;
    ecu.adc[8].seen = 1;
    ecu.adc[8].raw = 900U;
    diagnostic_monitors_update(&monitors, &events, 10, cal);
    diagnostic_monitors_update(&monitors, &events, 20, cal);
    diagnostic_monitors_update(&monitors, &events, 30, cal);
    CHECK((events.live[0x1B] & 0x0F01U) == 0x0101U); /* P0123 */
    CHECK(diagnostic_monitor_subtype_enabled(cal, 0x1B, 1U));
    CHECK(!diagnostic_monitor_subtype_enabled(cal, 0x1B, 2U));
    cal[CAL_DTC_SUBTYPE_ENABLE + 0x1BU] = 8U;
    ecu.sensors.tps.quality = QUALITY_VALID;
    ecu.sensors.tps.value = 1000;
    diagnostic_monitors_update(&monitors, &events, 40, cal);
    ecu.sensors.tps.value = 0;
    diagnostic_monitors_update(&monitors, &events, 50, cal);
    ecu.sensors.tps.value = 1000;
    diagnostic_monitors_update(&monitors, &events, 60, cal);
    CHECK((events.live[0x1B] & 0x0F01U) == 0x0801U); /* P0121 */
    cal[CAL_DTC_SUBTYPE_ENABLE + 0x1BU] = 2U;
    ecu.sensors.tps.value = 0;
    diagnostic_monitors_update(&monitors, &events, 70, cal);
    CHECK(!(events.live[0x1B] & 1U));
    cal[CAL_DTC_ENABLE + 0x1BU / 8U] = 0;
    diagnostic_monitors_update(&monitors, &events, 80, cal);
    CHECK(!ecu.diagnostics.support[0x1B]);
    cal[CAL_DTC_ENABLE + 0x2DU / 8U] = (u8)(1U << (0x2DU & 7U));
    cal[0x600] = 1; /* wideband */
    diagnostic_monitors_update(&monitors, &events, 90, cal);
    CHECK(!ecu.diagnostics.support[0x2D]);

    setup();
    cal = ecu.cal.bytes[0];
    memset(cal + CAL_DTC_ENABLE, 0, CAL_DTC_ENABLE_BYTES);
    cal[CAL_DTC_ENABLE + 0x1AU / 8U] |= (u8)(1U << (0x1AU & 7U));
    cal[CAL_DTC_ENABLE + 0x4BU / 8U] |= (u8)(1U << (0x4BU & 7U));
    memset(&events, 0, sizeof(events));
    diagnostic_monitors_init(&monitors);
    ecu.control.mode = ENGINE_RUNNING;
    ecu.rotation.epoch = 7;
    ecu.rotation.state = ROT_VALID;
    diagnostic_phase_arm(1000, 7, 0);
    diagnostic_phase_capture(1100); /* valid delay, establishes previous */
    diagnostic_monitors_update(&monitors, &events, 10, cal);
    CHECK(!monitors.phase_valid);
    diagnostic_phase_arm(2000, 7, 0);
    diagnostic_phase_capture(2120); /* +20 ticks, over the OEM 18-tick delta */
    diagnostic_monitors_update(&monitors, &events, 20, cal);
    CHECK(monitors.phase_valid && monitors.phase_cylinder_one);
    diagnostic_phase_arm(3000, 7, 0);
    diagnostic_phase_arm(3100, 7, 0); /* unconsumed arm is a missing capture */
    diagnostic_monitors_update(&monitors, &events, 30, cal);
    CHECK(monitors.fail[0x1A] == 1U && !monitors.phase_valid);
}
unsigned test_audit_regressions(void);
static void test_capture_detail_packet(void) {
    static const u8 request[] = {0xAA, 2, 0x2F, 2, 0x33};
    u8 i;
    setup();
    timing_health.pass_max_ms = 21;
    timing_health.capture_overruns = 4;
    timing_health.capture_resyncs = 3;
    timing_health.capture_counter = 0;
    timing_health.capture_expected = 65535;
    timing_health.capture_last = 0x1234;
    timing_health.capture_latest = 0x5678;
    timing_health.capture_irq = 0x00FE;
    timing_health.capture_pec = 0x0200;
    timing_health.capture_dest = 0xF65A;
    timing_health.capture_head = 2;
    timing_health.capture_tail = 1;
    timing_health.capture_next = 0;
    timing_health.capture_count = 30;
    for (i = 0; i < 30U; i++) timing_health.capture_words[i] = (u16)(0x8000U + i);
    timing_health.capture_reason = 2;
    feed(request, sizeof(request), 0);
    CHECK(ecu.protocol.tx[1] == 96 && ecu.protocol.tx[2] == 2);
    CHECK(get16(ecu.protocol.tx + 4) == 21);
    CHECK(get16(ecu.protocol.tx + 12) == 4);
    CHECK(get16(ecu.protocol.tx + 16) == 2);
    CHECK(get16(ecu.protocol.tx + 18) == 0);
    CHECK(get16(ecu.protocol.tx + 20) == 65535);
    CHECK(get16(ecu.protocol.tx + 22) == 0x1234);
    CHECK(get16(ecu.protocol.tx + 24) == 0x5678);
    CHECK(get16(ecu.protocol.tx + 26) == 0x00FE);
    CHECK(get16(ecu.protocol.tx + 28) == 0x0200);
    CHECK(get16(ecu.protocol.tx + 30) == 0xF65A);
    CHECK(ecu.protocol.tx[32] == 2 && ecu.protocol.tx[33] == 1);
    CHECK(ecu.protocol.tx[34] == 0 && ecu.protocol.tx[35] == 30);
    CHECK(get16(ecu.protocol.tx + 36) == 3);
    CHECK(get16(ecu.protocol.tx + 38) == 0x8000 && get16(ecu.protocol.tx + 96) == 0x801D);
    CHECK(timing_health.pass_max_ms == 21 && timing_health.capture_reason == 2);
    setup();
    timing_health.capture_resyncs = 5;
    timing_health.capture_counter = 123; /* unpublished snapshot must stay hidden */
    timing_health.capture_words[0] = 77;
    feed(request, sizeof(request), 0);
    CHECK(get16(ecu.protocol.tx + 16) == 0 && get16(ecu.protocol.tx + 18) == 0);
    CHECK(get16(ecu.protocol.tx + 36) == 5 && get16(ecu.protocol.tx + 38) == 0);
}
#include "test_idle_dfco.inc"
#include "test_knock.inc"
#include "test_tu5_settings.inc"
int main(void) {
    test_oxygen_ready();
    test_stft_ramp();
    test_oxygen_monitor();
    test_afterstart_revs();
    test_afterstart_sync_loss();
    test_closed_spark();
    test_half_turn_spark();
    test_idle_valve_limits();
    test_crank_pulse();
    test_wideband_trim_answer();
    test_wideband_healthy();
    test_wideband_overrun();
    test_wideband_monitor();
    test_wideband_limits();
    test_tu5_limits();
    test_knock();
    test_idle_dfco();
    test_overrun_recovery();
    test_idle_step_mode();
    test_sync_recovery();
    test_engine_state_009();
    test_live_frame_v6();
    test_idle_spark_rpm();
    test_service_release();
    test_idle_008();
    test_latch_recovery();
    test_math_cal();
    test_rotation();
    test_rotation_block();
    test_boundary_block();
    test_table_math();
    test_authority();
    test_injector_ticket();
    test_parser();
    test_iac();
    test_iac_direction_and_status();
    test_iac_oem_timing();
    test_iac_resync();
    test_iac_recovery();
    test_rotation_loss_reason();
    test_rotation_stall_losses();
    test_rotation_cranking_kick();
    test_rotation_cranking_gap();
    test_fan_preload();
    test_fan_reserve();
    test_controls();
    test_closed_loop_pulse_width();
    test_fuel_percentages();
    test_inputs_and_configuration();
    test_clock_health();
    test_capture_detail_packet();
    test_native_adc_frontend();
    test_standalone_dtc_controls();
    test_storage();
    test_history_storage();
    test_history_schema();
    test_persistence_owner();
    tests += test_lifecycle();
    tests += test_faults();
    tests += test_audit_regressions();
    printf("PASS %u assertions\n", tests);
    return 0;
}
