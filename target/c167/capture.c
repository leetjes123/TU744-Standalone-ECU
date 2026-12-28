#include "board.h"
#include "lifecycle.h"
#include "diagnostic_monitors.h"
/* Nominal OEM half-turn PEC blocks, ending as the ROM's on teeth 1 and 31
   (sub_68678: 30 captures, then 28 across the gap). Acquisition and slow
   rotation retain one-capture delivery.
   Segment-zero buffers are required by the C167 PEC address registers.
   The linker reserves F600..F7FF for these, below the F800 system stack. */
static volatile u16 sdata capture_buffer[3][31]; /* 30 + the OEM +1 boundary move */
static volatile u16 SYSTEM_RAM block_count[3], block_counter[3];
static volatile u8 SYSTEM_RAM capture_head, capture_tail, capture_fault, batch_enabled, capture_started,
                                capture_resync;
static volatile u16 SYSTEM_RAM crank_activity;
static volatile u16 SYSTEM_RAM phase_counter, previous_counter, previous_capture, previous_period;
static volatile u8 SYSTEM_RAM phase_tooth, phase_valid, block_tooth[3];
/* block_end: tooth an aligned block ends on, or ROT_NO_BOUNDARY.
   tick_due: the CC3 T0 compare ran; idle_*: last seen T0 movement.
   Touched once per block end, so ordinary RAM: sdata (F600..F7FF) is full. */
static volatile u32 block_stamp[3];
static volatile u8 block_end[3], tick_due;
static u16 idle_counter;
static u32 idle_clock;
volatile u16 capture_schedule_counter, capture_overruns, capture_blocks;

static void capture_arm(u8 slot, u16 count, u8 end) {
    block_count[slot] = count;
    block_end[slot] = end;
    DSTP2 = (u16)&capture_buffer[slot][0];
    PECC2 = 0x0200U | count;
}
void board_capture_init(void) {
    capture_head = capture_tail = capture_fault = batch_enabled = 0;
    capture_started = capture_resync = 0;
    capture_overruns = capture_blocks = 0;
    previous_counter = T0;
    previous_capture = previous_period = 0;
    SRCP2 = 0xFE9EU; /* CC15 */
    tick_due = 0;
    CCM0 = (CCM0 & 0x0FFFU) | 0x4000U; /* CC3: interrupt-only compare on T0 */
    CC3IC = IRQ(9, 3); CC3IE = 0;
    capture_arm(0, 1, ROT_NO_BOUNDARY);
}
/* Stable latest pair even at a buffer boundary or before a pending PEC word
   is copied. Called by board_capture_snapshot under hal_hard_lock. */
u16 board_recent_period(u16 *captured) {
    u16 base = (u16)&capture_buffer[capture_head][0], dest = DSTP2;
    u16 last, before;
    if (dest == base) { last = previous_capture; before = last - previous_period; }
    else {
        last = *((u16 volatile sdata *)(dest - 2U));
        before = dest == (u16)(base + 2U) ? previous_capture :
                 *((u16 volatile sdata *)(dest - 4U));
    }
    if (CC15IR && CC15 != last) { before = last; last = CC15; }
    *captured = last;
    return (u16)(last - before);
}
u8 board_capture_snapshot(u16 *counter, u16 *captured, u16 *period) {
    u8 attempt, result = 0;
    u16 lock = hal_hard_lock(); /* PEC and the level-14 handler move these words */
    /* Masking CPU interrupts does not stop T0 or CC15. Reject a torn pair,
       and retry only a bounded number of times before the caller skips or
       finishes the event against its retained time deadline. */
    for (attempt = 0; attempt < 3U; attempt++) {
        *counter = T0;
        *period = board_recent_period(captured);
        if (*counter == T0) { result = 1; break; }
    }
    hal_hard_unlock(lock);
    return result;
}
static void capture_failure_snapshot(u16 reason, u16 counter, u16 expected,
                                     u16 captured, u8 slot, u8 next, u16 count) {
    u8 i;
    if (timing_health.capture_reason) return;
    timing_health.capture_counter = counter;
    timing_health.capture_expected = expected;
    timing_health.capture_last = captured;
    timing_health.capture_latest = CC15;
    timing_health.capture_irq = CC15IC;
    timing_health.capture_pec = PECC2;
    timing_health.capture_dest = DSTP2;
    timing_health.capture_head = slot;
    timing_health.capture_tail = capture_tail;
    timing_health.capture_next = next;
    timing_health.capture_count = (u8)count;
    for (i = 0; i < 30U; i++) /* a 31-word block loses only its last word here */
        timing_health.capture_words[i] = i < count ? capture_buffer[slot][i] : 0U;
    timing_health.capture_reason = reason; /* publish immutable snapshot last */
}
u16 hal_crank_activity(void) SHARED { return crank_activity; }
/* Lose this block's tooth relation and reacquire: discard the block,
   reseed from T0 as at acquisition, and let the worker revoke angle before
   it decodes anything newer. Sync then needs two consistent gaps. This is
   also the response to a starved worker or an unseeded acquisition: the
   OEM drops sync and resynchronizes (XP1 2B18C), it has no capture latch. */
static void capture_restart(u8 slot, u8 fault) {
    if (timing_health.capture_resyncs != 65535U) timing_health.capture_resyncs++;
    capture_started = 0; batch_enabled = 0; phase_valid = 0;
    if (fault) capture_fault = 1;
    capture_resync = 1;
    capture_arm(slot, 1, ROT_NO_BOUNDARY);
    XP1IR = 1;
}
void capture_isr(void) IRQ_HANDLER(0x1F) {
    u8 slot = capture_head, next = (u8)(slot + 1U), attempt, pending, aligned, mismatch, anchor, end;
    u16 count = block_count[slot], captured, current, high, counter, distance, tooth;
    u32 stamp;
    board_knock_crank_seen();
    crank_activity++;
    if (next == 3U) next = 0;
    counter = (u16)(previous_counter + count);
    current = T0;
    captured = capture_buffer[slot][count - 1U];
    if (!capture_started) {
        /* Boot can read storage with interrupts disabled while T0 already
           counts a turning crank. The first one-word PEC capture begins
           acquisition; those pre-acquisition edges are not lost transfers.
           Seed its counter coherently, excluding one newer pending edge. */
        for (attempt = 0; attempt < 3U; attempt++) {
            current = T0;
            pending = (u8)(CC15IR && CC15 != captured);
            if (T0 == current) break;
        }
        if (attempt == 3U) {
            capture_failure_snapshot(4U, current, counter, captured, slot, next, count);
            capture_overruns++;
            if (timing_health.capture_overruns != 65535U) timing_health.capture_overruns++;
            capture_restart(slot, 1);
            return;
        }
        counter = (u16)(current - pending);
        capture_started = 1;
    }
    /* Aligned half-turn block: the ROM's path (2B0B6). It never compares T0
       with the PEC count; each block end re-samples T0 as the new reference
       and only the gap pattern (68678) can drop sync. */
    aligned = (u8)(block_end[slot] != ROT_NO_BOUNDARY && batch_enabled == 2U && phase_valid);
    /* An edge after this block's last transfer belongs to the next one, so
       this block's reference excludes it. In an aligned block that includes
       an edge whose request was lost: CC15 holds it with CC15IR clear. */
    pending = (u8)((u16)(current - counter) == 1U && (CC15IR || aligned) && CC15 != captured &&
                   T0 == current);
    mismatch = (u8)(current != counter && !pending);
    /* One count either way is what the OEM boundary correction can absorb.
       A larger difference would fail its next gap check anyway, with half a
       turn of events on the wrong tooth in between: resynchronize at once. */
    anchor = (u8)(mismatch && aligned &&
                  ((u16)(current - counter) == 1U || (u16)(counter - current) == 1U));
    if (next == capture_tail || (mismatch && !anchor)) {
        capture_failure_snapshot((u16)(next == capture_tail ? 1U : 2U),
                                 current, counter, captured, slot, next, count);
        capture_overruns++;
        if (timing_health.capture_overruns != 65535U) timing_health.capture_overruns++;
        /* Worker starved (queue full), or T0 counted an edge that no PEC
           transfer delivered (two edges within one service latency). The
           hardware still works; only the tooth relation is lost. */
        capture_restart(slot, (u8)(next == capture_tail));
        return;
    }
    if (anchor) {
        /* Kept only as evidence of what reached the two inputs. */
        capture_failure_snapshot((u16)((u16)(current - counter) == 1U ? 5U : 6U),
                                 current, counter, captured, slot, next, count);
        if (timing_health.capture_repairs[0] != 65535U) timing_health.capture_repairs[0]++;
        counter = current; /* ROM F7A6: T0 sampled at the block end */
    }
    /* The pending edge stays out of this block's counter. */
    high = CLOCK_HIGH(captured);
    stamp = ((u32)high << 16) | captured;
    if (T1 >= 0x8000U) t1_wrap_seen = 0; /* also the 1 ms tick (ROM 2B3FA) */
    previous_period = count > 1U ? (u16)(captured - capture_buffer[slot][count - 2U]) :
                                  (u16)(captured - previous_capture);
    previous_capture = captured; previous_counter = counter;
    block_stamp[slot] = stamp; block_counter[slot] = counter;
    /* Tooth of this block's last edge, from the last decoded angle, so the
       worker can run the segment scheduler before decoding (as the ROM runs
       sub_37CA0 straight after CC15INT). 0xFF: no asserted angle. */
    tooth = 0xFFU;
    if (aligned) {
        tooth = block_end[slot]; /* the ROM's fixed segment plan, not T0 distance */
    } else if (phase_valid) {
        distance = (u16)(counter - phase_counter);
        tooth = (u16)(phase_tooth + distance);
        while (tooth >= 58U) tooth -= 58U;
    }
    block_tooth[slot] = (u8)tooth;
    count = 1;
    end = ROT_NO_BOUNDARY;
    if (batch_enabled == 1U) count = 30;
    else if (batch_enabled == 2U && tooth < 58U) {
        count = tooth < 1U ? 1U - tooth : (tooth < 31U ? 31U - tooth : 59U - tooth);
        end = (u8)(tooth >= 1U && tooth < 31U ? 31U : 1U);
    }
    capture_arm(next, count, end);
    capture_head = next; /* publish only after metadata and next PEC destination */
    capture_blocks++;
    XP1IR = 1;
}
/* IEN=0 sections also stop PEC: two edges inside one lose a capture. Keep
   them to a few register moves, far below a tooth period (166 us at
   6000 rpm); safety_inhibit runs afterwards under hal_lock, which level 14
   and PEC still preempt. Angle is already invalid when it runs. */
static void capture_timeout(void) {
    u16 lock, counter = T0;
    u32 now = hal_capture_clock();
    /* A half-turn block can take longer than this at cranking speed, so the
       crank counts as stopped when T0 stops, not when a block is overdue. */
    if (counter != idle_counter) { idle_counter = counter; idle_clock = now; return; }
    if (!ecu.rotation.seen || now - idle_clock <= 250000UL) return;
    lock = hal_hard_lock();
    ecu.rotation.state = ROT_UNSYNCED; ecu.rotation.rpm = 0;
    ecu.rotation.normal = 0; ecu.rotation.have_gap = ecu.rotation.seen = 0;
    ecu.rotation.epoch++; batch_enabled = 0; phase_valid = 0;
    previous_counter = T0;
    capture_arm(capture_head, 1, ROT_NO_BOUNDARY); /* discard an incomplete old block */
    hal_hard_unlock(lock);
    safety_inhibit(INH_SYNC, ecu.milliseconds);
}
/* Angle is lost: no later edge may extend the old tooth relation. Without
   this a latched capture left the last rpm and ROT_VALID in place, so a
   stopped engine stayed RUNNING and its monitors kept evaluating it. */
static void capture_rotation_lost(u8 reason) {
    u16 lock = hal_hard_lock();
    if (ecu.rotation.state == ROT_VALID) {
        ecu.rotation.losses++;
        ecu.rotation.loss_reason = reason;
        ecu.rotation.loss_tooth = ecu.rotation.tooth;
    }
    ecu.rotation.state = ROT_UNSYNCED; ecu.rotation.rpm = 0;
    ecu.rotation.normal = 0; ecu.rotation.have_gap = ecu.rotation.seen = 0;
    ecu.rotation.epoch++; batch_enabled = 0; phase_valid = 0;
    hal_hard_unlock(lock);
    safety_inhibit(INH_SYNC, ecu.milliseconds);
}
/* Injection targets further ahead than T7 can reach are retried from a T0
   compare between block ends. Only when a block outlasts that reach. Standalone:
   the ROM's injection is angle driven through its own compare stages. */
static void tick_arm(u16 from) {
    u32 normal = ecu.rotation.normal;
    if (ecu.rotation.state != ROT_VALID || normal <= 1000UL) { CC3IE = 0; return; }
    CC3IR = 0;
    CC3 = (u16)(from + (normal >= 15000UL ? 1U : (u16)(15000UL / normal)));
    CC3IE = 1;
    if ((s16)(CC3 - T0) <= 0) CC3IR = 1;
}
void segment_tick_isr(void) IRQ_HANDLER(0x13) {
    tick_due = 1;
    XP1IR = 1;
}
static void capture_tick(void) {
    u16 counter, low, period, lock;
    u32 stamp;
    u8 tooth;
    lock = hal_hard_lock();
    if (ecu.rotation.state != ROT_VALID || !phase_valid || capture_tail != capture_head ||
        !board_capture_snapshot(&counter, &low, &period)) {
        hal_hard_unlock(lock);
        return;
    }
    tooth = (u8)(((u16)phase_tooth + (u16)(counter - phase_counter)) % 58U);
    stamp = ((u32)CLOCK_HIGH(low) << 16) | low;
    tick_arm(counter);
    hal_hard_unlock(lock);
    board_schedule_tick(stamp, tooth);
}
static void capture_resynchronize(void) {
    u8 fault;
    u16 lock = hal_hard_lock();
    capture_resync = 0;
    fault = capture_fault; capture_fault = 0;
    capture_tail = capture_head; /* queued blocks straddle the lost edge */
    hal_hard_unlock(lock);
    capture_rotation_lost(fault ? ROT_LOSS_CAPTURE_FAULT : ROT_LOSS_CAPTURE);
}
void engine_work_isr(void) IRQ_HANDLER(0x41) {
    u8 slot, accepted;
    s8 shift;
    u16 count, lock;
    u32 fastest;
    if (capture_resync) capture_resynchronize();
    if (tick_due) { tick_due = 0; capture_tick(); }
    if (capture_tail == capture_head) { capture_timeout(); return; }
    slot = capture_tail; count = block_count[slot];
    /* OEM order: the segment ignition pass runs on the boundary capture
       before the block is decoded. Decoding (up to ~1 ms for 30 teeth)
       would otherwise delay every charge start near the boundary. */
    if ((block_tooth[slot] == 1U || block_tooth[slot] == 31U) && ecu.rotation.state == ROT_VALID) {
        board_knock_reference(block_counter[slot], block_stamp[slot]);
        board_ignition_segment(block_tooth[slot], block_stamp[slot], block_counter[slot],
                               count > 1U ? (u16)(capture_buffer[slot][count - 1U] -
                                                  capture_buffer[slot][count - 2U]) :
                                            (u16)ecu.rotation.normal);
    }
    /* The whole block is decoded at one instant: one misfire-window
       eligibility, one rotation-state write-back for regular teeth. */
    accepted = rotation_block(capture_buffer[slot], (u8)count, block_stamp[slot],
                              diagnostic_edge_eligible(), block_end[slot], &fastest, &shift);
    lock = hal_hard_lock(); /* shared with capture_isr (level 14) */
    if (capture_resync) {
        /* A lost edge arrived during decode: batch/phase state from this
           block would be applied to the reseeded counter. */
        hal_hard_unlock(lock);
        capture_resynchronize();
        return;
    }
    /* As the ROM, angle valid means half-turn blocks at every speed. Without
       angle the search is per edge, except that a fast crank keeps 30-word
       blocks: one-word completions while a large block decodes can fill the
       3-slot queue and latch DEADLINE. Hysteresis: <=1092 ticks in, >=1250 out.
       A block holding only the post-gap edge has the gap as its fastest
       interval, so take the smaller of that and the carried tooth period. */
    if (ecu.rotation.normal && ecu.rotation.normal < fastest)
        fastest = ecu.rotation.normal;
    batch_enabled = ecu.rotation.state == ROT_VALID ? 2U :
                    (fastest <= 1092UL || (batch_enabled && fastest < 1250UL)) ? 1U : 0U;
    phase_tooth = ecu.rotation.tooth; phase_counter = block_counter[slot];
    phase_valid = (u8)(ecu.rotation.state == ROT_VALID);
    capture_schedule_counter = block_counter[slot];
    if (ecu.rotation.state != ROT_VALID && block_end[capture_head] != ROT_NO_BOUNDARY) {
        /* Sync dropped with an aligned block in flight: abandon it and search
           per edge from the next edge, as ROM B18C restarts its capture. */
        capture_arm(capture_head, 1, ROT_NO_BOUNDARY);
        capture_tail = capture_head;
        capture_started = 0;
        CC3IE = 0;
        hal_hard_unlock(lock);
        return;
    }
    /* Gap one tooth off: move the boundary of the block in flight, as ROM
       68870/688A2 (ATOMIC ADD/SUB PECC2,#1). Only if that block directly
       follows this one and still has a transfer to spare; otherwise the next
       gap sees the same offset and corrects it. */
    if (shift && (u8)(slot == 2U ? 0U : slot + 1U) == capture_head &&
        block_end[capture_head] != ROT_NO_BOUNDARY && (PECC2 & 0x00FFU) > 1U) {
        PECC2 = (u16)(PECC2 + (u16)(s16)shift);
        block_count[capture_head] = (u16)(block_count[capture_head] + (u16)(s16)shift);
        if (timing_health.capture_repairs[1] != 65535U) timing_health.capture_repairs[1]++;
    }
    hal_hard_unlock(lock);
    if (accepted && ecu.rotation.state == ROT_VALID) board_schedule(ecu.rotation.last);
    lock = hal_hard_lock(); /* shared with capture_isr (level 14) */
    capture_tail = slot == 2U ? 0U : (u8)(slot + 1U);
    if (capture_tail != capture_head) XP1IR = 1;
    tick_arm(block_counter[slot]);
    hal_hard_unlock(lock);
    capture_timeout();
}
