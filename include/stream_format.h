#ifndef TU744_STREAM_FORMAT_H
#define TU744_STREAM_FORMAT_H
/* Wire format of the live stream (commands 36 and 37), shared by the firmware
   and the Tuning Wizard. Every multi-byte value is big endian.

   One record per control pass, up to 100 a second. Fast slots can change in
   every record. The slow ones form four groups that take turns, so each is
   looked at in every fourth record (25 times a second):
     0x80|slot   the slot whose absolute value closes this record. It counts
                 0..STREAM_SLOTS-1 round and round, so it is also the
                 sequence number that shows a lost record; its low two bits
                 are the slow group of this record
     time        low byte of the ECU millisecond clock
     mask        u16: bits 0..14 = fast slots changed since the last record,
                 bit 15 = a slow mask follows the fast changes
     change ...  per set bit, lowest first: a signed byte, or 0x80 and a u16
                 for a larger step. Always a difference, modulo 65536
     [mask, change ...]  u8, bits 0..5: the same for the slow group
     value       u16: absolute value of the slot named in byte 0
     check       CRC-8 (0x2F, start 0xFF) of everything before it

   Because every change is a difference, a lost record shifts a slot by one
   constant until its absolute value comes round. The receiver then corrects
   the records it held in the meantime: one lost record costs one sample.

   The K-line has one wire, so the ECU sends only while it holds the turn.
   It gives the turn back with 0xC0|state, skipped samples, check. */
#define STREAM_VERSION 1
#define STREAM_FAST_SLOTS 15
#define STREAM_GROUPS 4
#define STREAM_GROUP_SLOTS 6
#define STREAM_DELTA_SLOTS 39 /* 15 fast + 4 groups of 6 */
#define STREAM_SLOTS 40       /* plus the clock; a multiple of STREAM_GROUPS */
#define STREAM_RECORD_MAX 71  /* 4 + 15 * 3 + 1 + 6 * 3 + 2 + 1 */
#define STREAM_RECORD 0x80
#define STREAM_TURN 0xC0
#define STREAM_TURN_BYTES 3
#define STREAM_ESCAPE 0x80
#define STREAM_CRC_START 0xFF
#define STREAM_CRC_POLY 0x2F

/* Fast: compared on every control pass. */
#define SLOT_RPM 0
#define SLOT_MAP 1
#define SLOT_TPS 2
#define SLOT_OXYGEN_MV 3      /* millivolts, bit 15 = input valid */
#define SLOT_PULSE 4
#define SLOT_ADVANCE 5
#define SLOT_VE 6
#define SLOT_TRIM 7
#define SLOT_KNOCK_MV 8
#define SLOT_IDLE_INTEGRAL 9
#define SLOT_IDLE_SPARK 10
#define SLOT_IAC_POSITION 11
#define SLOT_IAC_TARGET 12
#define SLOT_STATE_FLAGS 13   /* live frame bytes 31 and 32 */
#define SLOT_TARGETS 14       /* warm-up percent : target AFR */
/* Slow group 0 */
#define SLOT_INHIBITS 15
#define SLOT_LOSSES 16
#define SLOT_IDLE_TARGET 17   /* idle mode in bits 13..15, rpm below */
#define SLOT_TEMPERATURES 18  /* coolant + 40 : intake + 40 */
#define SLOT_LOSS_DETAIL 19   /* sync loss reason : tooth */
#define SLOT_TRIP 20          /* trip source : latch clears */
/* Slow group 1 */
#define SLOT_KNOCK 21         /* flags : retard */
#define SLOT_AFTERSTART 22
#define SLOT_BATTERY_SPEED 23
#define SLOT_RESYNCS 24
#define SLOT_OVERRUNS 25
#define SLOT_FIRST_INHIBIT 26
/* Slow group 2 */
#define SLOT_GEAR 27          /* gear : STREAM_KNOCK_FALLBACK */
#define SLOT_ACCEL 28
#define SLOT_COIL_TIMEOUTS 29
#define SLOT_CLAMPS 30
#define SLOT_LATE_EVENTS 31
#define SLOT_SPARE_A 32       /* reserved, zero */
/* Slow group 3 */
#define SLOT_IAC_STATE 33     /* state : fault */
#define SLOT_IAC_HISTORY 34   /* last fault : retries */
#define SLOT_IAC_COUNT 35     /* fault count : driver response */
#define SLOT_SPARE_B 36       /* reserved, zero */
#define SLOT_SPARE_C 37
#define SLOT_SPARE_D 38
#define SLOT_CLOCK 39         /* ECU milliseconds, bits 8..23 */

#define STREAM_OXYGEN_VALID 0x8000
#define STREAM_KNOCK_FALLBACK 1

/* Answer to 37 01: what the receiver needs to work out the values that are
   not sent. It is valid for one calibration generation: when that changes,
   the ECU records nothing more and refuses the next turn. */
#define STREAM_START_BYTES 78
#define START_VERSION 0
#define START_SLOTS 1
#define START_GENERATION 2
#define START_CLOCK 4        /* u32 ECU milliseconds */
#define START_LOAD_FLAGS 8   /* calibration byte 5D4 */
#define START_OXYGEN 9       /* calibration bytes 600..602 */
#define START_NARROWBAND 12  /* calibration bytes 8C3, 8C4 */
#define START_RPM_AXIS 14    /* 16 x u16 */
#define START_LOAD_AXIS 46   /* 16 x u16, the axis in use */

/* Command 36: baud rate, as the C167 reload value (625000/(value + 1)). */
#define RATE_BASE 0x1F   /* 19531, used after reset */
#define RATE_39K 0x0F    /* 39062 */
#define RATE_62K 0x09    /* 62500 */
#define RATE_125K 0x04   /* 125000 */
#define RATE_TRIAL_MS 300UL   /* a new rate without a valid request */
#define RATE_SILENCE_MS 1000UL /* later: silence before 19531 returns */
#define STREAM_LEASE_MAX 50   /* longest turn, in 10 ms */
#define STREAM_GRACE_MS 1000UL /* recording continues this long unasked */
#endif
