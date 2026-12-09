#!/usr/bin/env python3
"""A Modbus TCP slave for trying the "Modbus" plugin without a PLC. Python 3, standard library only.

    python3 tools/modbus_sim.py [--port 5020] [--unit 1]

Connect the Modbus device of the application to TCP 127.0.0.1:5020. What it has (addresses count from 0):
  holding 0       setpoint (u16, writable)          holding 1..2  temperature_setpoint (f32, writable)
  holding 10      counter (u16, counts up)          holding 11..12 a float that moves (f32)
  input   0       a sine wave 0..1000 (u16)         input 1..2    the same as f32
  coil    0..7    switches (writable)               discrete 0..7 coil n XOR 1
Anything else answers "illegal data address" (exception 2), the unit id other than --unit is ignored (no answer).
"""
import argparse
import math
import socketserver
import struct
import threading
import time

lock = threading.Lock()
holding = {i: 0 for i in range(0, 100)}
inputs = {i: 0 for i in range(0, 100)}
coils = {i: 0 for i in range(0, 64)}
UNIT = 1


def f32_words(x):
    raw = struct.pack(">f", x)
    return struct.unpack(">HH", raw)


def ticker():
    t0 = time.time()
    while True:
        t = time.time() - t0
        with lock:
            holding[10] = int(t * 10) & 0xFFFF
            hi, lo = f32_words(20.0 + 5.0 * math.sin(t / 3))
            holding[11], holding[12] = hi, lo
            inputs[0] = int(500 + 500 * math.sin(t))
            hi, lo = f32_words(math.sin(t))
            inputs[1], inputs[2] = hi, lo
        time.sleep(0.05)


def handle(pdu):
    fn = pdu[0]
    exc = lambda code: bytes([fn | 0x80, code])
    if fn in (1, 2, 3, 4):
        if len(pdu) != 5:
            return exc(3)
        addr, qty = struct.unpack(">HH", pdu[1:5])
        table = {1: coils, 2: {k: v ^ 1 for k, v in coils.items()}, 3: holding, 4: inputs}[fn]
        limit = 2000 if fn in (1, 2) else 125
        if qty < 1 or qty > limit:
            return exc(3)
        if any(addr + i not in table for i in range(qty)):
            return exc(2)
        if fn in (1, 2):
            data = bytearray((qty + 7) // 8)
            for i in range(qty):
                if table[addr + i]:
                    data[i // 8] |= 1 << (i % 8)
            return bytes([fn, len(data)]) + bytes(data)
        return bytes([fn, qty * 2]) + b"".join(struct.pack(">H", table[addr + i]) for i in range(qty))
    if fn == 5:
        addr, v = struct.unpack(">HH", pdu[1:5])
        if v not in (0, 0xFF00):
            return exc(3)
        if addr not in coils:
            return exc(2)
        coils[addr] = 1 if v else 0
        return pdu
    if fn == 6:
        addr, v = struct.unpack(">HH", pdu[1:5])
        if addr not in holding:
            return exc(2)
        holding[addr] = v
        return pdu
    if fn == 15:
        addr, qty, n = struct.unpack(">HHB", pdu[1:6])
        if qty < 1 or n != (qty + 7) // 8 or len(pdu) != 6 + n:
            return exc(3)
        if any(addr + i not in coils for i in range(qty)):
            return exc(2)
        for i in range(qty):
            coils[addr + i] = (pdu[6 + i // 8] >> (i % 8)) & 1
        return pdu[:5]
    if fn == 16:
        addr, qty, n = struct.unpack(">HHB", pdu[1:6])
        if qty < 1 or n != qty * 2 or len(pdu) != 6 + n:
            return exc(3)
        if any(addr + i not in holding for i in range(qty)):
            return exc(2)
        for i in range(qty):
            holding[addr + i] = struct.unpack(">H", pdu[6 + i * 2:8 + i * 2])[0]
        return pdu[:5]
    if fn == 22:
        addr, a, o = struct.unpack(">HHH", pdu[1:7])
        if addr not in holding:
            return exc(2)
        holding[addr] = (holding[addr] & a) | (o & ~a & 0xFFFF)
        return pdu
    return exc(1)


class Handler(socketserver.BaseRequestHandler):
    def recv(self, n):
        data = b""
        while len(data) < n:
            chunk = self.request.recv(n - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    def handle(self):
        try:
            while True:
                head = self.recv(7)
                tid, proto, length, unit = struct.unpack(">HHHB", head)
                pdu = self.recv(length - 1)
                if proto != 0 or unit != UNIT:
                    continue
                with lock:
                    reply = handle(pdu)
                self.request.sendall(struct.pack(">HHHB", tid, 0, len(reply) + 1, unit) + reply)
        except (ConnectionError, OSError):
            pass


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=5020)
    ap.add_argument("--unit", type=int, default=1)
    args = ap.parse_args()
    UNIT = args.unit
    holding[0] = 50
    hi, lo = f32_words(25.0)
    holding[1], holding[2] = hi, lo
    threading.Thread(target=ticker, daemon=True).start()
    with Server(("127.0.0.1", args.port), Handler) as s:
        print(f"Modbus TCP slave, unit {UNIT}, 127.0.0.1:{args.port} (Ctrl+C to stop)")
        try:
            s.serve_forever()
        except KeyboardInterrupt:
            pass
