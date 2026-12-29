#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Modbus-RTU-master voor tests via een USB-RS485-dongle (of FTDI + RS485-module).

Modi:
  sdm      (standaard) Lees de nagebootste SDM-meter van de controller uit.
  growatt  Lees een Growatt-omvormer uit, input-registers 3000+ ("RTU II", MIN TL-X/XH).
  vpp      Lees een Growatt-omvormer uit, input-registers 31000+ (VPP-protocol).
  raw      Toon ruwe registers: --start N --count N [--fc 3|4].
  listen   Zend niets, toon alles wat er op de lijn voorbijkomt (test van bedrading en A/B).
  meter    Speel zelf de kWh-meter (SDM, 1-fase) en beantwoord de omvormer op poort Meter
           (pin 5 A, 4 B), met dezelfde registers als de firmware. --watt N (+ = afname).
  send     Zend 20 s lang nullen, om met een multimeter te meten of de module zendt. RJ45 LOS van
           de omvormer: A-B hoort dan van plus naar min te gaan.
  scan     Zoek een antwoord op adres 1..--max-addr, bij 9600 en 38400 baud.

Gebruik:
  python modbus_poll.py COM5                       # SDM-meter (controller)
  python modbus_poll.py COM5 --mode growatt        # omvormer, poort SYN (pin 3 A, 6 B)
  python modbus_poll.py COM5 --mode vpp            # omvormer, poort RS485 (pin 1 A, 2 B)
  python modbus_poll.py COM5 --mode raw --start 3000 --count 60
  python modbus_poll.py COM5 --mode meter --watt 500        # de omvormer ziet 500 W afname
Opties: --addr 1  --baud 9600  --interval 1  --once
Vereist: pip install pyserial

Registerkaarten van de omvormer komen uit overnames van Growatts protocol-documenten
(niet uit Growatt zelf) en zijn niet geverifieerd: controleer met --mode raw.
"""
import argparse
import struct
import time

import serial


PAUSE = 1.0   # s tussen twee vragen aan de omvormer (net als de firmware): die kan een snelle master slecht aan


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
        raise ModbusError("geen geldig antwoord, ontvangen: %s" % (head + port.read(256)).hex(" "))
    if head[1] == fc | 0x80:
        rest = port.read(2)
        frame = head + rest
        if len(frame) == 5 and crc16_modbus(frame[:-2]) == frame[-2] | (frame[-1] << 8):
            raise ModbusError("exception %d (1=functie, 2=adres, 3=waarde niet toegestaan)" % head[2])
        raise ModbusError("exception-antwoord met fout CRC: %s" % frame.hex())
    if head[1] != fc:
        raise ModbusError("onverwachte functiecode, ontvangen: %s" % (head + port.read(256)).hex(" "))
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


# --- SDM-meter (controller) -------------------------------------------------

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
    r = Regs(3000, read_regs(p, a.addr, 0x04, 3000, 63))     # 3000..3062
    time.sleep(PAUSE)
    t = Regs(3093, read_regs(p, a.addr, 0x04, 3093, 16))     # 3093..3108
    st = r.u16(3000)
    print("status 0x%04x (modus %d, weergave %d)  fout %d/%d  waarsch. %d/%d"
          % (st, st >> 8, st & 0xFF, t.u16(3105), t.u16(3107), t.u16(3106), t.u16(3108)))
    print("  PV totaal %.1f W | PV1 %.1f V %.1f A %.1f W | PV2 %.1f V %.1f A %.1f W"
          % (r.u32(3001) / 10,
             r.u16(3003) / 10, r.u16(3004) / 10, r.u32(3005) / 10,
             r.u16(3007) / 10, r.u16(3008) / 10, r.u32(3009) / 10))
    print("  AC %.1f W  net %.1f V %.1f A %.2f Hz"
          % (r.u32(3023) / 10, r.u16(3026) / 10, r.u16(3027) / 10, r.u16(3025) / 100))
    print("  opbrengst vandaag %.1f kWh  totaal %.1f kWh | temp %.1f / %.1f C"
          % (r.u32(3049) / 10, r.u32(3051) / 10, t.s16(3093) / 10, t.s16(3094) / 10))
    print("  PV-energie vandaag/totaal: PV1 %.1f/%.1f  PV2 %.1f/%.1f  alles %.1f/%.1f kWh | %.1f bedrijfsuren"
          % (r.u32(3055) / 10, r.u32(3057) / 10, r.u32(3059) / 10, r.u32(3061) / 10,
             (r.u32(3055) + r.u32(3059)) / 10, r.u32(3053) / 10, r.u32(3047) / 7200))


# --- Growatt VPP, input 31000+ ----------------------------------------------

def poll_vpp(p, a):
    s = Regs(31000, read_regs(p, a.addr, 0x04, 31000, 14))    # 31000..31013
    time.sleep(PAUSE)
    pv = Regs(31058, read_regs(p, a.addr, 0x04, 31058, 4))    # 31058..31061
    time.sleep(PAUSE)
    g = Regs(31100, read_regs(p, a.addr, 0x04, 31100, 15))    # 31100..31114
    print("status %d  fout %d/%d  alarm %d/%d"
          % (s.u16(31000), s.u16(31005), s.u16(31006), s.u16(31007), s.u16(31008)))
    print("  PV %.1f W | PV1 %.1f V %.1f A | PV2 %.1f V %.1f A | PV totaal %.1f kWh"
          % (pv.s32(31058) / 10, s.s16(31010) / 10, s.s16(31011) / 10,
             s.s16(31012) / 10, s.s16(31013) / 10, pv.u32(31060) / 10))
    print("  actief %.1f W (+ = export)  net %.1f V %.2f Hz %.1f A | temp %.1f C"
          % (g.s32(31100) / 10, g.u16(31106) / 10, g.u16(31105) / 100, g.s16(31109) / 10,
             g.s16(31114) / 10))


# --- Ruw ----------------------------------------------------------------------

def poll_raw(p, a):
    r = Regs(a.start, read_regs(p, a.addr, a.fc, a.start, a.count))
    for i in range(0, a.count, 8):
        regs = range(a.start + i, min(a.start + i + 8, a.start + a.count))
        print("%5d: %s" % (a.start + i, " ".join("%5d" % r.u16(x) for x in regs)))
    print()


# --- Zoeken naar de fout ---------------------------------------------------------

def listen(p, a):
    """Toon frames (gescheiden door 20 ms stilte) met de uitkomst van de CRC-controle."""
    print("luisteren op %d baud, Ctrl+C stopt" % p.baudrate)
    p.timeout = 0.02
    t_last = time.time()
    while True:
        frame = p.read(256)
        if frame:
            t_last = time.time()
            ok = len(frame) >= 4 and crc16_modbus(frame[:-2]) == frame[-2] | (frame[-1] << 8)
            print("%3d bytes %s  %s" % (len(frame), "CRC goed" if ok else "CRC fout", frame.hex(" ")))
        elif time.time() - t_last > 5:
            t_last = time.time()
            print("... 5 s niets gehoord")


def sdm_registers(a):
    """Input-registers van de nagebootste 1-fase meter; gelijk aan input_float() in main/sdm_core.c."""
    u, w = 230.0, float(a.watt)
    pf = -1.0 if w < 0 else 1.0
    r = {0x00: u, 0x06: abs(w) / u, 0x0C: w, 0x12: abs(w), 0x1E: pf, 0x2A: u / 3, 0x2E: abs(w) / u / 3,
         0x30: abs(w) / u, 0x34: w, 0x38: abs(w), 0x3E: pf, 0x46: 50.0, 0x48: a.kwh_in, 0x4A: a.kwh_out,
         0x54: w, 0x56: w, 0x156: a.kwh_in + a.kwh_out, 0x180: a.kwh_in, 0x182: a.kwh_out}
    for z in (0x02, 0x04, 0x08, 0x0A, 0x0E, 0x10, 0x14, 0x16, 0x18, 0x1A, 0x1C, 0x20, 0x22, 0x24, 0x26,
              0x28, 0x3C, 0x42, 0x4C, 0x4E, 0x158):
        r[z] = 0.0
    return r


def sdm3_registers(a):
    """Idem voor een 3-fase meter (SDM630), het vermogen gelijk verdeeld over de fasen."""
    r = sdm_registers(a)
    w = a.watt / 3.0
    for k in range(3):
        r[0x00 + 2 * k] = 230.0
        r[0x06 + 2 * k] = abs(w) / 230.0
        r[0x0C + 2 * k] = w
        r[0x12 + 2 * k] = abs(w)
        r[0x1E + 2 * k] = -1.0 if w < 0 else 1.0
    r[0x2A] = 230.0
    return r


def sdm_holding(addr):
    """Holding-registers; gelijk aan holding_word() in main/sdm_core.c (zonder serienummer)."""
    return {0x0A: 60.0, 0x12: 0.0, 0x14: float(addr), 0x1C: 2.0}


def sdm_answer(regs, addr, fc, start, count):
    """Antwoord zoals de firmware: onbekende registers zijn 0. Geeft (frame, lijst onbekende registers)."""
    data, unknown = b"", []
    for r in range(start, start + count):
        if r & ~1 not in regs:
            unknown.append(r)
        f = struct.pack(">f", regs.get(r & ~1, 0.0))
        data += f[2:] if r & 1 else f[:2]
    resp = bytes([addr, fc, len(data)]) + data
    c = crc16_modbus(resp)
    return resp + bytes([c & 0xFF, c >> 8]), unknown


# --auto: (adres, wachttijd in ms voor het antwoord), elke zoekronde van de omvormer de volgende.
# Een echte meter antwoordt niet meteen; Modbus vraagt minstens 3,5 teken stilte (4 ms op 9600).
METER_TRIES = [(1, 20), (1, 50), (1, 100), (1, 200), (2, 20), (2, 50), (2, 100), (2, 200)]
ROUND_GAP = 5.0     # s zonder vraag voor ons = nieuwe zoekronde
FOUND_S = 8.0       # s lang alleen nog vragen voor ons = de omvormer heeft de meter gekozen


def meter(p, a):
    tries = METER_TRIES if a.auto else [(a.addr, a.delay)]
    inputs = {1: sdm_registers(a), 2: sdm3_registers(a)}
    k, found = 0, False
    addr, delay = tries[0]
    print("speelt SDM-meter, %d baud: %+d W (+ = afname). Ctrl+C stopt" % (p.baudrate, a.watt))
    print("adres %d, antwoord na %d ms" % (addr, delay))
    p.timeout = 0.05
    buf, seen, n, per_addr = b"", set(), 0, {}
    t0 = t_sum = t_other = time.perf_counter()
    t_own = None
    logfile = open(a.log, "w", encoding="utf-8", buffering=1) if a.log else None

    def log(what, text):
        if logfile:
            logfile.write("%9.3f %s %s\n" % (time.perf_counter() - t0, what, text))

    log("START", "%s adres %d wacht %d ms, %d W" % (time.strftime("%H:%M:%S"), addr, delay, a.watt))
    p.reset_input_buffer()                         # oude bytes van voor de start weggooien
    while True:
        chunk = p.read(max(1, p.in_waiting))
        if chunk:
            log("RX", chunk.hex(" "))
        buf += chunk
        i = 0
        while len(buf) - i >= 8:                   # zoek een vraag van 8 bytes met goede CRC
            f = buf[i:i + 8]
            if f[1] not in (3, 4) or crc16_modbus(f[:6]) != f[6] | (f[7] << 8):
                i += 1
                continue
            i += 8
            now = time.perf_counter()
            to, fc, start, count = struct.unpack(">BBHH", f[:6])
            per_addr[to] = per_addr.get(to, 0) + 1
            if len(tries) > 1 and not found and t_own is not None and now - t_own > ROUND_GAP:
                k = (k + 1) % len(tries)           # vorige ronde niet gekozen: volgende poging
                addr, delay = tries[k]
                t_own, t_other = None, now
                print("%s probeer adres %d, antwoord na %d ms" % (time.strftime("%H:%M:%S"), addr, delay))
                log("TRY", "adres %d wacht %d ms" % (addr, delay))
            if to != addr:
                t_other = now
                if (to, fc, start) not in seen:
                    seen.add((to, fc, start))
                    print("(vraag voor adres %d: fc %d, register 0x%04X, %d stuks)" % (to, fc, start, count))
                continue
            t_own = now
            if not 1 <= count <= 125:
                continue
            table = sdm_holding(addr) if fc == 3 else inputs.get(addr, inputs[1])
            resp, unknown = sdm_answer(table, addr, fc, start, count)
            time.sleep(delay / 1000.0)
            p.write(resp)
            log("TX", resp.hex(" "))
            n += 1
            new = (to, fc, start, "tx") not in seen
            seen.add((to, fc, start, "tx"))
            if new or unknown:
                print("%s fc %d, register 0x%04X, %d stuks -> beantwoord%s"
                      % (time.strftime("%H:%M:%S"), fc, start, count,
                         "  ONBEKEND: " + " ".join("0x%04X" % r for r in unknown) if unknown else ""))
            if not found and now - t_other > FOUND_S:
                found = True
                print("*** HERKEND: de omvormer vraagt alleen nog adres %d (antwoord na %d ms) ***" % (addr, delay))
                log("FOUND", "adres %d wacht %d ms" % (addr, delay))
        buf = buf[i:]
        if time.perf_counter() - t_sum > 20:
            t_sum = time.perf_counter()
            print("--- laatste 20 s, vragen per adres: %s"
                  % (", ".join("%d: %dx" % x for x in sorted(per_addr.items())) or "geen"))
            per_addr.clear()


def send(p, a):
    print("20 s zenden: meet nu gelijkspanning, rood op A, zwart op B")
    t_end = time.time() + 20
    while time.time() < t_end:
        p.write(bytes(96))      # 0x00: de lijn is 90 % van de tijd laag
        p.flush()
    print("klaar")


# (functiecode, register): RTU II, VPP en de oude reeks
SCAN = [(4, 3000), (4, 31000), (4, 0), (3, 0)]


def scan(p, a):
    p.timeout = 0.4
    found = 0
    for baud in (9600, 38400):
        p.baudrate = baud
        for addr in range(1, a.max_addr + 1):
            print("\r%d baud, adres %d   " % (baud, addr), end="", flush=True)
            for fc, reg in SCAN:
                req = struct.pack(">BBHH", addr, fc, reg, 1)
                c = crc16_modbus(req)
                req += bytes([c & 0xFF, c >> 8])
                p.reset_input_buffer()
                p.write(req)
                resp = p.read(16)
                if resp.startswith(req):
                    resp = resp[len(req):]     # echo van de module
                if resp:
                    found += 1
                    print("\r%d baud, adres %d, fc %d, register %d: %s" % (baud, addr, fc, reg, resp.hex(" ")))
                    time.sleep(PAUSE)
    print("\rklaar: %s                    " % ("%d keer iets ontvangen" % found if found else "nergens antwoord"))


MODES = {"listen": listen, "meter": meter, "send": send, "scan": scan, "sdm": poll_sdm, "growatt": poll_growatt, "vpp": poll_vpp, "raw": poll_raw}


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
    ap.add_argument("--max-addr", type=int, default=10, help="scan: hoogste adres (max 247)")
    ap.add_argument("--watt", type=int, default=500, help="meter: gemeld vermogen, + = afname, - = teruglevering")
    ap.add_argument("--kwh-in", type=float, default=0.0, help="meter: meterstand afname")
    ap.add_argument("--kwh-out", type=float, default=0.0, help="meter: meterstand teruglevering")
    ap.add_argument("--delay", type=int, default=50, help="meter: wachttijd voor het antwoord (ms)")
    ap.add_argument("--auto", action="store_true",
                    help="meter: probeer vanzelf adres 1 en 2 met verschillende wachttijden")
    ap.add_argument("--log", default="", help="meter: schrijf alle bytes met tijd (s) naar dit bestand")
    a = ap.parse_args()
    if not 1 <= a.count <= 125:
        ap.error("--count moet 1..125 zijn")
    poll = MODES[a.mode]
    with serial.Serial(a.port, a.baud, bytesize=8, parity="N", stopbits=1, timeout=1.0) as p:
        if a.mode in ("listen", "meter", "send", "scan"):
            try:
                poll(p, a)
            except KeyboardInterrupt:
                print()
            return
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
