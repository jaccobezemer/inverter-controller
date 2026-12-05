#!/usr/bin/env python3
"""Lees de nagebootste SDM-meter uit via een USB-RS485-dongle (test zonder omvormer).

Gebruik:  python modbus_poll.py COM5 [--addr 1] [--baud 9600]
Vereist:  pip install pyserial
"""
import argparse
import struct
import time

import serial


def crc16_modbus(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def read_floats(port, addr, start, count_floats):
    req = struct.pack(">BBHH", addr, 0x04, start, count_floats * 2)
    c = crc16_modbus(req)
    req += bytes([c & 0xFF, c >> 8])
    port.reset_input_buffer()
    port.write(req)
    n = 5 + 4 * count_floats
    resp = port.read(n)
    if len(resp) != n:
        raise IOError("geen/kort antwoord (%d bytes): %s" % (len(resp), resp.hex()))
    if crc16_modbus(resp[:-2]) != resp[-2] | (resp[-1] << 8):
        raise IOError("CRC-fout in antwoord")
    return struct.unpack(">%df" % count_floats, resp[3:-2])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("--addr", type=int, default=1)
    ap.add_argument("--baud", type=int, default=9600)
    a = ap.parse_args()
    with serial.Serial(a.port, a.baud, timeout=0.5) as p:
        while True:
            try:
                u, = read_floats(p, a.addr, 0x0000, 1)
                i, = read_floats(p, a.addr, 0x0006, 1)
                pw, = read_floats(p, a.addr, 0x000C, 1)
                imp, exp = read_floats(p, a.addr, 0x0048, 2)
                print("U %.1f V  I %.2f A  P %.0f W  import %.2f kWh  export %.2f kWh" % (u, i, pw, imp, exp))
            except IOError as e:
                print("fout:", e)
            time.sleep(1)


if __name__ == "__main__":
    main()
