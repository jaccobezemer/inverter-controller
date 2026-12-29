#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Stuur elke seconde een nep-DSMR5-telegram (met geldige CRC) naar de Inverter Controller.

Gebruik:  python p1_udp_test.py <ip-van-controller> [--port 5005] [--net -800]
--net: netto vermogen in W (negatief = teruglevering). Met --sweep loopt het
vermogen op en neer tussen -2000 en +2000 W om de regeling van de omvormer te testen.
"""
import argparse
import math
import socket
import time


def crc16_arc(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def telegram(net_w: float) -> bytes:
    imp = max(net_w, 0) / 1000.0
    exp = max(-net_w, 0) / 1000.0
    lines = [
        "/ISK5\\2M550T-1012", "",
        "1-3:0.2.8(50)",
        "0-0:1.0.0(%sW)" % time.strftime("%y%m%d%H%M%S"),
        "1-0:1.8.1(001234.567*kWh)", "1-0:1.8.2(002000.433*kWh)",
        "1-0:2.8.1(000500.000*kWh)", "1-0:2.8.2(000700.250*kWh)",
        "1-0:1.7.0(%06.3f*kW)" % imp, "1-0:2.7.0(%06.3f*kW)" % exp,
        "1-0:32.7.0(231.0*V)", "1-0:52.7.0(230.0*V)", "1-0:72.7.0(229.0*V)",
        "1-0:21.7.0(%06.3f*kW)" % imp, "1-0:41.7.0(00.000*kW)", "1-0:61.7.0(00.000*kW)",
        "1-0:22.7.0(%06.3f*kW)" % exp, "1-0:42.7.0(00.000*kW)", "1-0:62.7.0(00.000*kW)",
    ]
    body = ("\r\n".join(lines) + "\r\n!").encode()
    return body + ("%04X\r\n" % crc16_arc(body)).encode()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("host")
    ap.add_argument("--port", type=int, default=5005)
    ap.add_argument("--net", type=float, default=-800.0)
    ap.add_argument("--sweep", action="store_true")
    a = ap.parse_args()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    t0 = time.time()
    while True:
        net = 2000 * math.sin((time.time() - t0) / 20.0) if a.sweep else a.net
        s.sendto(telegram(net), (a.host, a.port))
        print("verstuurd: netto %.0f W" % net)
        time.sleep(1.0)


if __name__ == "__main__":
    main()
