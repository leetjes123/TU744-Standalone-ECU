#ifndef TU744_STREAM_H
#define TU744_STREAM_H
#include "ecu.h"
#include "stream_format.h"
void stream_init(void);
u8 stream_start(u8 *out, u32 now);  /* fills STREAM_START_BYTES */
void stream_stop(void);
u8 stream_turn(u8 lease, u32 now);  /* lease in 10 ms */
void stream_yield(void);
void stream_sample(u32 now, const Rotation *r);
void stream_service(u32 now);
/* Shared with the live frame (protocol.c), so both always agree. */
u8 monitor_state(const Rotation *r);
u8 monitor_flags(void);
u16 monitor_applied_trim(void);
u8 live_frame(u8 *out, u8 version); /* command 13, returns its length */
#endif
