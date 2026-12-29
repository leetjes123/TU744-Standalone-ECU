"""Live stream against the actual C encoder: every value must come back exactly.

The stream is decoded by tools/stream_client.py and rebuilt into the 76-byte
live frame version 6, then compared with the frame the firmware itself builds
in the same control pass; for slow values, in the last pass that sent their
group. Run after build.py oem-library.
"""
from pathlib import Path
import ctypes as C
import os
import random
import sys
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from tune_client import frame
from stream_client import FORMAT as F, SLOTS, Decoder, rebuild
lib = C.CDLL(str(ROOT / 'build/oem' / ('oem.dll' if os.name == 'nt' else 'oem.so')))
lib.bridge_clock.restype = C.c_uint32
lib.bridge_seed.argtypes = [C.c_uint32]
random.seed(1)
GROUP_BYTES = [{7, 8, 25, 34, 35, 38, 39, 51, 56, 57, 64, 65}, {9, 22, 26, 42, 43, *range(58, 64)},
               {23, 75, *range(66, 72)}, set(range(45, 51))]  # live frame bytes of each slow group
assert len(GROUP_BYTES) == F['STREAM_GROUPS']


def send(payload):
    b = frame(payload); lib.bridge_wire_write(b, len(b)); lib.bridge_service()


def read():
    b = C.create_string_buffer(256); n = lib.bridge_wire_read(b); return b.raw[:n]


def ask(payload):
    send(payload); b = read(); assert b[0] == 0x55 and len(b) == b[1] + 3 and sum(b[1:-1]) & 255 == b[-1], b
    return b[2:-1]


def step(ms, wild):
    b = C.create_string_buffer(76); lib.bridge_pass(ms, wild, b); return lib.bridge_clock(), b.raw


def session(wild, seed, records=4000, lease=25, corrupt=0.0, wideband=1, busy=0.0, slow=False):
    """Returns true frames, received frames, stream bytes, lost count."""
    lib.bridge_reset(); lib.bridge_seed(seed); lib.bridge_oxygen(wideband); lib.bridge_wire_busy(0); lib.bridge_slow()
    step(10, wild)
    d = Decoder(ask(b'\x37\x01')); truth, got, size, quiet, turns = {}, [], 0, 0, 0
    send(bytes([0x37, 2, lease])); size += len(data := read()); got += d.feed(data)
    for n in range(records):
        if slow and n % 200 == 0: lib.bridge_slow()
        ms, b = step(random.choice([10, 11, 12, 13, 14, 19]), wild); truth[ms] = b
        lib.bridge_wire_busy(int(random.random() < busy)); lib.bridge_service()
        data = read(); size += len(data)
        quiet = 0 if data else quiet + 1
        if corrupt and data and random.random() < corrupt:
            data = bytearray(data); at = random.randrange(len(data)); kind = random.randrange(3)
            if kind == 0: data[at] ^= 1 << random.randrange(8)
            elif kind == 1: del data[at]
            else: del data[at:]
            data = bytes(data)
        got += d.feed(data)
        if d.turns != turns or quiet > 5:   # the host's turn, or a lost turn mark
            turns, quiet = d.turns, 0; lib.bridge_wire_busy(0); send(bytes([0x37, 2, lease]))
    return truth, [(ms, rebuild(d.start, v)) for ms, v in got], size, d


def compare(truth, got):
    """Pass number k made record number k, so group k % 4 was sent in pass k."""
    frames, number = list(truth.values()), {ms: k for k, ms in enumerate(truth)}
    assert got and all(ms in number for ms, _ in got), 'time stamps do not match'
    for ms, b in got:
        k = number[ms]; t = bytearray(frames[k])
        for g, which in enumerate(GROUP_BYTES):
            source = frames[k - (k - g) % len(GROUP_BYTES)]
            for i in which: t[i] = source[i]
        t[33] = t[33] & 15 | frames[k - (k - 2) % 4][33] & 240   # gear, slow : narrowband band, fast
        if frames[k][74] != b[74]:   # worked out from fast and slow values: may lag with the slow ones
            assert any(frames[k][i] != frames[max(0, k - 3)][i] or t[i] != frames[k][i] or t[i] == 255 for i in (22, 23)), ms
            t[74] = b[74]
        bad = [i for i in range(76) if b[i] != t[i]]
        assert not bad, (ms, bad, [(b[i], t[i]) for i in bad])


sizes = []
for wild, wideband in [(0, 1), (0, 0), (5, 1), (40, 0), (100, 1)]:
    truth, got, size, d = session(wild, 100 + wild, wideband=wideband)
    compare(truth, got)
    assert len(got) >= len(truth) - 3 * SLOTS and d.lost == 0, (len(got), len(truth), d.lost)
    sizes.append(f'{size / len(truth):.1f} B at {wild}% jumps')
truth, got, _, d = session(5, 7, slow=True)
compare(truth, got)
truth, got, _, d = session(5, 8, busy=0.5)    # transmitter often busy: ring and wrap
compare(truth, got); assert d.lost == 0 and len(got) > len(truth) - 3 * SLOTS
# One damaged block costs its own records only; everything delivered is exact.
truth, got, _, d = session(5, 9, records=8000, corrupt=0.01)
compare(truth, got)
share = len(got) / len(truth); assert d.lost > 40 and share > 0.9, (d.lost, share)

# Requests, refusals and time-outs.
lib.bridge_reset(); step(10, 0)
assert ask(b'\x37\x02\x19') == b'\x01'                 # no session yet
assert len(ask(b'\x37\x01')) == F['STREAM_START_BYTES']
for bad in (b'\x37\x02\x00', b'\x37\x02\x33', b'\x37', b'\x37\x01\x01', b'\x37\x03'): assert ask(bad) == b'\x01', bad
send(b'\x37\x02\x32'); step(10, 0); lib.bridge_service(); assert read()[0] == 0x80
assert ask(b'\x13\x06')[0] == 6                        # a request takes the line back
step(10, 0); lib.bridge_service(); assert read() == b''
assert ask(b'\x37\x00') == b'\x00' and ask(b'\x37\x02\x19') == b'\x01'
ask(b'\x37\x01')
for _ in range(120): step(10, 0)
assert ask(b'\x37\x02\x19') == b'\x01'                 # recording ends when nobody listens
# Another calibration ends the session: the start message no longer fits.
first = ask(b'\x37\x01'); step(10, 0); lib.bridge_generation(2); step(10, 0)
assert ask(b'\x37\x02\x19') == b'\x01' and ask(b'\x37\x01')[2:4] == b'\x00\x02' != first[2:4]
lib.bridge_generation(1)
# Baud rate: answered at the old rate, then used; falls back by itself.
assert lib.bridge_wire_rate() == F['RATE_BASE'] and ask(b'\x36\x05') == b'\x01'
for rate in ('RATE_39K', 'RATE_62K', 'RATE_125K'):
    assert ask(bytes([0x36, F[rate]])) == b'\x00' and lib.bridge_wire_rate() == F['RATE_BASE']
    lib.bridge_service(); assert lib.bridge_wire_rate() == F[rate]
    step(299, 0); lib.bridge_service(); assert lib.bridge_wire_rate() == F[rate]
    step(1, 0); lib.bridge_service(); assert lib.bridge_wire_rate() == F['RATE_BASE']
ask(bytes([0x36, F['RATE_62K']])); lib.bridge_service(); ask(b'\x20')
step(999, 0); lib.bridge_service(); assert lib.bridge_wire_rate() == F['RATE_62K']
assert ask(b'\x01') == b'\x01'                         # firmware update only at the base rate
step(1000, 0); lib.bridge_service(); assert lib.bridge_wire_rate() == F['RATE_BASE']
print(f'PASS live stream: {"; ".join(sizes)}; {100 * share:.1f}% of samples kept with a damaged block in every 100')
