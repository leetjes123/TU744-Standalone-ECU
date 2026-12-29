"""Reference decoder for the live stream (include/stream_format.h).

Written from the format description, apart from the Tuning Wizard's decoder,
so the two check each other. rebuild() gives the 76-byte live frame version 6.
"""
from pathlib import Path
import re

FORMAT = {n: int(v.rstrip('UL'), 0) for n, v in re.findall(
    r'^#define (\w+) (0x[0-9A-Fa-f]+|\d+(?:UL)?)\b', (Path(__file__).resolve().parents[1] / 'include/stream_format.h').read_text(), re.M)}
F = FORMAT
SLOTS, DELTA, FAST = F['STREAM_SLOTS'], F['STREAM_DELTA_SLOTS'], F['STREAM_FAST_SLOTS']
GROUPS, GROUP = F['STREAM_GROUPS'], F['STREAM_GROUP_SLOTS']


def crc8(data):
    c = F['STREAM_CRC_START']
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c << 1 ^ F['STREAM_CRC_POLY']) & 255 if c & 128 else c << 1 & 255
    return c


def parse(b, at):
    """('record'|'turn', fields, length), None = more bytes needed, False = not valid here."""
    if at >= len(b): return None
    head = b[at]
    if head & 0xC0 == F['STREAM_TURN']:
        if len(b) < at + 3: return None
        return ('turn', b[at + 1], 3) if crc8(b[at:at + 2]) == b[at + 2] else False
    if head & 0xC0 != F['STREAM_RECORD'] or head & 63 >= SLOTS: return False
    p, change = at + 4, {}
    if len(b) < p: return None
    mask, base, bits = b[at + 2] << 8 | b[at + 3], 0, FAST
    for part in range(2):
        for i in range(bits):
            if mask >> i & 1:
                if p >= len(b): return None
                if b[p] == F['STREAM_ESCAPE']:
                    if p + 3 > len(b): return None
                    change[base + i] = b[p + 1] << 8 | b[p + 2]; p += 3
                else: change[base + i] = b[p] - (b[p] >> 7 << 8); p += 1
        if part or not mask & 0x8000: break
        if p >= len(b): return None
        mask, base, bits = b[p], FAST + GROUP * (head % GROUPS), GROUP; p += 1
        if mask >> bits: return False
    if p + 3 > len(b): return None
    if crc8(b[at:p + 2]) != b[p + 2]: return False
    return 'record', dict(slot=head & 63, time=b[at + 1], change=change, value=b[p] << 8 | b[p + 1]), p + 3 - at


class Decoder:
    """Values come out once certain: feed() returns [(ecu_ms, slot values)]."""

    def __init__(self, start):
        assert len(start) == F['STREAM_START_BYTES'] and start[0] == F['STREAM_VERSION'] and start[1] == SLOTS
        self.start, self.ms = start, int.from_bytes(start[4:8], 'big')
        self.now, self.unknown = [0] * SLOTS, set()
        self.warm = GROUPS - 1  # records before every slow group has been sent once
        self.held, self.buffer, self.next = [], b'', 0
        self.lost = self.turns = 0
        self.hunting = self.resync = False

    def loss(self):
        self.lost += 1
        self.held, self.resync = [], True  # one correction must not span two losses
        self.unknown |= set(range(DELTA)) | {F['SLOT_CLOCK']}

    def feed(self, data):
        self.buffer += data
        out = []
        while self.buffer:
            item = parse(self.buffer, 0)
            if item and self.hunting:
                follow = parse(self.buffer, item[2])
                if follow is None and item[0] == 'record': break
                if follow is False: item = False
            if item is None: break
            if item is False:
                if not self.hunting: self.loss(); self.hunting = True
                self.buffer = self.buffer[1:]
                continue
            self.hunting, self.buffer = False, self.buffer[item[2]:]
            if item[0] == 'turn': self.turns += 1
            else: out += self.record(item[1])
        return out

    def record(self, r):
        slot = r['slot']
        if slot != self.next and not self.resync: self.loss()
        self.resync = False
        self.next = (slot + 1) % SLOTS
        self.ms += (r['time'] - self.ms) & 255
        for i, d in r['change'].items(): self.now[i] = (self.now[i] + d) & 65535
        self.held.append([self.ms, list(self.now)])
        if slot == F['SLOT_CLOCK']:
            error = ((r['value'] - (self.ms >> 8) + 0x8000) & 65535) - 0x8000
            for h in self.held: h[0] += error * 256
            self.ms += error * 256
            self.unknown.discard(slot)
        if slot < DELTA and slot not in self.unknown: assert self.now[slot] == r['value'], ('drift', slot)
        elif slot in self.unknown:
            error = r['value'] - self.now[slot]
            for h in self.held: h[1][slot] = (h[1][slot] + error) & 65535
            self.unknown.discard(slot)
        self.now[slot] = self.held[-1][1][slot] = r['value']
        if self.unknown: return []
        done, self.held = self.held, []
        if self.warm: self.warm -= 1; return []
        return [(ms, v) for ms, v in done]


def axis(points, x):
    if x <= points[0]: return 0, 0
    for i in range(15):
        if x < points[i + 1]: return i, (x - points[i]) * 256 // (points[i + 1] - points[i])
    return 14, 256


def rebuild(start, v):
    """The 76 bytes of live frame version 6 from one set of slot values."""
    S = lambda n: v[F['SLOT_' + n]]
    word = lambda b, at, x: b.__setitem__(slice(at, at + 2), (x & 65535).to_bytes(2, 'big'))
    points = lambda at: [int.from_bytes(start[at + 2 * i:at + 2 * i + 2], 'big') for i in range(16)]
    b = bytearray(76); b[0] = 6
    for at, n in [(1, 'RPM'), (3, 'MAP'), (5, 'TPS'), (13, 'TRIM'), (15, 'VE'), (17, 'PULSE'), (19, 'ADVANCE'), (31, 'STATE_FLAGS'),
                  (34, 'INHIBITS'), (38, 'LOSSES'), (40, 'KNOCK_MV'), (42, 'KNOCK'), (45, 'IAC_STATE'),
                  (47, 'IAC_HISTORY'), (49, 'IAC_COUNT'), (52, 'IDLE_INTEGRAL'), (54, 'IDLE_SPARK'), (56, 'LOSS_DETAIL'),
                  (58, 'FIRST_INHIBIT'), (60, 'RESYNCS'), (62, 'OVERRUNS'), (64, 'TRIP'), (66, 'COIL_TIMEOUTS'), (68, 'CLAMPS'),
                  (70, 'LATE_EVENTS'), (7, 'TEMPERATURES')]: word(b, at, S(n))
    b[36:38] = start[2:4]
    b[9], b[26] = S('BATTERY_SPEED') >> 8, S('BATTERY_SPEED') & 255
    mv, valid = S('OXYGEN_MV') & 0x7FFF, S('OXYGEN_MV') & F['STREAM_OXYGEN_VALID']
    word(b, 72, mv)
    wide, low, high = start[9:12]; lean, rich = start[12:14]
    raw = (mv * 1023 + 4999) // 5000
    if valid and wide: b[10] = min(255, low + raw * (high - low) // 1023)
    b[11] = min(255, mv // 5)
    b[12], b[21] = S('TARGETS') & 255, S('TARGETS') >> 8
    b[22], b[23] = min(255, S('AFTERSTART')), min(255, S('ACCEL'))
    b[24], b[44] = S('IAC_POSITION'), S('IAC_TARGET')
    b[25] = min(255, (S('IDLE_TARGET') & 8191) // 10); b[51] = S('IDLE_TARGET') >> 13
    b[27], f = axis(points(14), S('RPM')); b[28] = min(255, f)
    b[29], f = axis(points(46), S('TPS') // 10 if start[8] & 1 else S('MAP')); b[30] = min(255, f)
    b[33] = (S('GEAR') >> 8) << 4 & 255
    if valid and not wide: b[33] |= 1 if mv < lean * 5 else 4 if mv > rich * 5 else 2
    rich_by = b[21] * S('AFTERSTART') * S('ACCEL')
    b[74] = min(255, b[12] * 1000000 // rich_by if b[31] & 4 and rich_by else b[12])
    b[75] = 1 if S('GEAR') & F['STREAM_KNOCK_FALLBACK'] else 0
    return bytes(b)
