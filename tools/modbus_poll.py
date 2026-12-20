#!/usr/bin/env python3
"""Modbus-RTU-master voor tests via een USB-RS485-dongle (of FTDI + RS485-module).

Modi:
  sdm      (standaard) Lees de nagebootste SDM-meter van de meterbrug uit.
  growatt  Lees een Growatt-omvormer uit, input-registers 3000+ ("RTU II", MIN TL-X/XH).
  vpp      Lees een Growatt-omvormer uit, input-registers 31000+ (VPP-protocol).
  raw      Toon ruwe registers: --start N --count N [--fc 3|4].

Gebruik:
  python modbus_poll.py COM5                       # SDM-meter (meterbrug)
  python modbus_poll.py COM5 --mode growatt        # omvormer, poort SYN (pin 3 A, 6 B)
  python modbus_poll.py COM5 --mode vpp            # omvormer, poort RS485 (pin 1 A, 2 B)
  python modbus_poll.py COM5 --mode raw --start 3000 --count 60
Opties: --addr 1  --baud 9600  --interval 1  --once
Vereist: pip install pyserial

Registerkaarten van de omvormer komen uit overnames van Growatts protocol-documenten
(niet uit Growatt zelf) en zijn niet geverifieerd: controleer met --mode raw.
"""
import argparse
import struct
import time

import serial


class ModbusError(IOError):
    pass


def crc16_modbus(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def read_regs(port, addr, fc, start, count):
    """Lees `count` 16-bit registers met FC03/FC04; geeft de ruwe payload (bytes)."""
    req = struct.pack(">BBHH", addr, fc, start, count)
    c = crc16_modbus(req)
    req += bytes([c & 0xFF, c >> 8])
    port.reset_input_buffer()
    port.write(req)
    head = port.read(3)
    if len(head) < 3:
        raise ModbusError("geen/kort antwoord (%d bytes): %s" % (len(head), head.hex()))
    if head[0] != addr:
        raise ModbusError("antwoord van ander adres (%d)" % head[0])
    if head[1] == fc | 0x80:
        rest = port.read(2)
        frame = head + rest
        if len(frame) == 5 and crc16_modbus(frame[:-2]) == frame[-2] | (frame[-1] << 8):
            raise ModbusError("exception %d (1=functie, 2=adres, 3=waarde niet toegestaan)" % head[2])
        raise ModbusError("exception-antwoord met fout CRC: %s" % frame.hex())
    if head[1] != fc:
        raise ModbusError("onverwachte functiecode 0x%02x" % head[1])
    n = head[2]
    rest = port.read(n + 2)
    frame = head + rest
    if len(rest) != n + 2:
        raise ModbusError("kort antwoord (%d van %d bytes): %s" % (len(frame), n + 5, frame.hex()))
    if crc16_modbus(frame[:-2]) != frame[-2] | (frame[-1] << 8):
        raise ModbusError("CRC-fout in antwoord")
    if n != 2 * count:
        raise ModbusError("verwacht %d bytes data, kreeg %d" % (2 * count, n))
    return frame[3:-2]


class Regs:
    """Registerblok vanaf `start`; 32-bit waarden staan hoog woord eerst."""

    def __init__(self, start, payload):
        self.start = start
        self.w = struct.unpack(">%dH" % (len(payload) // 2), payload)

    def u16(self, r):
        return self.w[r - self.start]

    def s16(self, r):
        v = self.u16(r)
        return v - 0x10000 if v & 0x8000 else v

    def u32(self, r):
        return (self.u16(r) << 16) | self.u16(r + 1)

    def s32(self, r):
        v = self.u32(r)
        return v - 0x100000000 if v & 0x80000000 else v


# --- SDM-meter (meterbrug) -------------------------------------------------

def poll_sdm(p, a):
    def floats(start, n):
        return struct.unpack(">%df" % n, read_regs(p, a.addr, 0x04, start, 2 * n))

    u, = floats(0x0000, 1)
    i, = floats(0x0006, 1)
    pw, = floats(0x000C, 1)
    imp, exp = floats(0x0048, 2)
    print("U %.1f V  I %.2f A  P %.0f W  import %.2f kWh  export %.2f kWh" % (u, i, pw, imp, exp))


# --- Growatt RTU II, input 3000+ ---------------------------------------------

def poll_growatt(p, a):
    r = Regs(3000, read_regs(p, a.addr, 0x04, 3000, 55))     # 3000..3054
    t = Regs(3093, read_regs(p, a.addr, 0x04, 3093, 16))     # 3093..3108
    st = r.u16(3000)
    print("status 0x%04x (modus %d, weergave %d)  fout %d/%d  waarsch. %d/%d"
          % (st, st >> 8, st & 0xFF, t.u16(3105), t.u16(3107), t.u16(3106), t.u16(3108)))
    print("  PV totaal %.1f W | PV1 %.1f V %.1f A %.1f W | PV2 %.1f V %.1f A %.1f W"
          % (r.u32(3001) / 10,
             r.u16(3003) / 10, r.u16(3004) / 10, r.u32(3005) / 10,
             r.u16(3007) / 10, r.u16(3008) / 10, r.u32(3009) / 10))
    print("  AC %.1f W  net %.1f V %.1f A %.2f Hz | naar huis %.1f W  naar net %.1f W"
          % (r.u32(3023) / 10, r.u16(3026) / 10, r.u16(3027) / 10, r.u16(3025) / 100,
             r.u32(3041) / 10, r.u32(3043) / 10))
    print("  opbrengst vandaag %.1f kWh  totaal %.1f kWh | temp %.1f / %.1f C"
          % (r.u32(3049) / 10, r.u32(3051) / 10, t.s16(3093) / 10, t.s16(3094) / 10))


# --- Growatt VPP, input 31000+ ----------------------------------------------

def poll_vpp(p, a):
    s = Regs(31000, read_regs(p, a.addr, 0x04, 31000, 14))    # 31000..31013
    pv = Regs(31058, read_regs(p, a.addr, 0x04, 31058, 4))    # 31058..31061
    g = Regs(31100, read_regs(p, a.addr, 0x04, 31100, 26))    # 31100..31125
    print("status %d  fout %d/%d  alarm %d/%d"
          % (s.u16(31000), s.u16(31005), s.u16(31006), s.u16(31007), s.u16(31008)))
    print("  PV %.1f W | PV1 %.1f V %.1f A | PV2 %.1f V %.1f A | PV totaal %.1f kWh"
          % (pv.s32(31058) / 10, s.s16(31010) / 10, s.s16(31011) / 10,
             s.s16(31012) / 10, s.s16(31013) / 10, pv.u32(31060) / 10))
    print("  actief %.1f W (+ = export)  net %.1f V %.2f Hz %.1f A | meter %.1f W (+ = import) | temp %.1f C"
          % (g.s32(31100) / 10, g.u16(31106) / 10, g.u16(31105) / 100, g.s16(31109) / 10,
             g.s32(31112) / 10, g.s16(31114) / 10))
    print("  naar huis vandaag %.1f / totaal %.1f kWh | naar net vandaag %.1f / totaal %.1f kWh"
          % (g.u32(31118) / 10, g.u32(31120) / 10, g.u32(31122) / 10, g.u32(31124) / 10))


# --- Ruw ----------------------------------------------------------------------

def poll_raw(p, a):
    r = Regs(a.start, read_regs(p, a.addr, a.fc, a.start, a.count))
    for i in range(0, a.count, 8):
        regs = range(a.start + i, min(a.start + i + 8, a.start + a.count))
        print("%5d: %s" % (a.start + i, " ".join("%5d" % r.u16(x) for x in regs)))
    print()


MODES = {"sdm": poll_sdm, "growatt": poll_growatt, "vpp": poll_vpp, "raw": poll_raw}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port")
    ap.add_argument("--mode", choices=MODES, default="sdm")
    ap.add_argument("--addr", type=int, default=1)
    ap.add_argument("--baud", type=int, default=9600)
    ap.add_argument("--interval", type=float, default=1.0, help="seconden tussen polls")
    ap.add_argument("--once", action="store_true", help="één keer lezen en stoppen")
    ap.add_argument("--start", type=int, default=3000, help="raw: eerste register")
    ap.add_argument("--count", type=int, default=16, help="raw: aantal registers (max 125)")
    ap.add_argument("--fc", type=int, choices=(3, 4), default=4, help="raw: 3 = holding, 4 = input")
    a = ap.parse_args()
    if not 1 <= a.count <= 125:
        ap.error("--count moet 1..125 zijn")
    poll = MODES[a.mode]
    with serial.Serial(a.port, a.baud, bytesize=8, parity="N", stopbits=1, timeout=0.5) as p:
        while True:
            try:
                poll(p, a)
            except ModbusError as e:
                print("fout:", e)
            if a.once:
                break
            time.sleep(a.interval)


if __name__ == "__main__":
    main()
