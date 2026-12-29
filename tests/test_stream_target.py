"""The linked firmware's K-line set-up, in the emulator after a dirty start.

Two mistakes that the PC tests cannot see: C166 turns the near address of
fast_ram into a far one in page 0 (flash) for memset and memcpy, and a wrong
PEC control word moves words instead of bytes.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from oem_repo import oem_repo
sys.path.insert(0, str(oem_repo() / 'src'))
from c167re.emu.machine import Machine

BUILD = ROOT / 'build/stock-95080'
RX_RING, TX_SIZE, RING = 64, 132, 1536  # FastRam in include/ecu.h
listing = (BUILD / 'TU5JP.m66').read_text(errors='replace')
label = {n: int(a, 16) for a, n in re.findall(r'\n\s+([0-9A-F]{6})H\s+(\w+)\s+LABEL', listing)}
machine = Machine((BUILD / 'TU5JP_STOCK95080_EXPERIMENTAL.bin').read_bytes())
machine.mem.xram[:] = b'\xff' * len(machine.mem.xram)
polls = 0
while polls < 5:
    stop = machine.run(max_instructions=3000000, breakpoints={label['ecu_poll']}, stop_on_trap=True)
    assert stop == 'breakpoint', (stop, hex(machine.cpu.pc()), machine.cpu.traps)
    polls += 1
    machine.step()
xram, pec, read = machine.mem.xram, machine.pec.pecc, machine.mem.read16
state = bytes(xram[RX_RING + TX_SIZE:2048])
ring = state.find(b'\xff' * RING)
assert ring > 60 and not any(state[:ring]), 'stream state not cleared at start: ' + state[:ring].hex()
# Bit 8 = byte, bit 9 = destination + 1, bit 10 = source + 1, low byte = count.
assert pec[6] == 0x0300 | RX_RING, hex(pec[6])
assert read(0xFCE0 + 4 * 6) == 0xFEB2 and read(0xFCE2 + 4 * 6) == 0xE000  # S0RBUF -> ring
source = (ROOT / 'target/c167/board.c').read_text(encoding='utf-8')
assert re.search(r'#define UART_TX_PEC 0x0500U', source)
for path in (ROOT / 'src').glob('*.*'):
    text = path.read_text(encoding='utf-8', errors='replace')
    assert not re.search(r'mem(set|cpy|cmp)\([^;]*fast_ram', text), f'{path.name}: far conversion of fast_ram'
print('PASS linked K-line set-up: stream state cleared from dirty RAM, byte transfers, no far access to on-chip RAM')
