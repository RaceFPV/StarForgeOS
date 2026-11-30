#!/usr/bin/env python3
"""Node simulator for the StarForge C5 daughterboard link.

Speaks docs/DAUGHTERBOARD_PROTOCOL.md over a serial port, so the host can be
tested before the C5 firmware implements the link. It is also the reference
implementation of the framing - if the two disagree, one of them is wrong.

    ./node_sim.py --port /dev/ttyUSB0
    ./node_sim.py --port COM7 --seats 4 --drop 10   # silent for 10 s after 5 s

Wiring note: this replaces the C5, so it connects to the *host* pins -
host TX (GPIO43) to adapter RX, host RX (GPIO44) to adapter TX, plus GND.
"""

import argparse
import struct
import sys
import time

try:
    import serial
except ImportError:
    sys.exit("pyserial is required: pip install pyserial")

MAGIC0, MAGIC1 = 0xA5, 0x5A
PROTO_VER = 0x01
MAX_PAYLOAD = 48

T_HELLO = 0x01
T_SET_SEATS = 0x02
T_SET_FREQ = 0x03
T_SET_THRESHOLDS = 0x04
T_ARM = 0x05
T_DISARM = 0x06
T_TIME_SYNC = 0x07
T_SET_REPORT = 0x08

T_HELLO_ACK = 0x81
T_PASS = 0x82
T_LEVELS = 0x83
T_STATUS = 0x84
T_TIME_SYNC_ACK = 0x85
T_NAK = 0x86

NAMES = {
    T_HELLO: "HELLO", T_SET_SEATS: "SET_SEATS", T_SET_FREQ: "SET_FREQ",
    T_SET_THRESHOLDS: "SET_THRESHOLDS", T_ARM: "ARM", T_DISARM: "DISARM",
    T_TIME_SYNC: "TIME_SYNC", T_SET_REPORT: "SET_REPORT",
    T_HELLO_ACK: "HELLO_ACK", T_PASS: "PASS", T_LEVELS: "LEVELS",
    T_STATUS: "STATUS", T_TIME_SYNC_ACK: "TIME_SYNC_ACK", T_NAK: "NAK",
}


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def encode(mtype: int, seq: int, payload: bytes = b"") -> bytes:
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload too large")
    body = bytes([PROTO_VER, mtype, seq, len(payload)]) + payload
    return bytes([MAGIC0, MAGIC1]) + body + struct.pack("<H", crc16(body))


class Decoder:
    """Same resynchronising parser the firmware uses, in Python."""

    def __init__(self):
        self.buf = bytearray()

    def push(self, b: int):
        self.buf.append(b)
        while True:
            if len(self.buf) < 2:
                return None
            if self.buf[0] != MAGIC0:
                del self.buf[0]
                continue
            if self.buf[1] != MAGIC1:
                del self.buf[0 if self.buf[1] == MAGIC0 else 2]
                continue
            if len(self.buf) < 6:
                return None
            plen = self.buf[5]
            if plen > MAX_PAYLOAD:
                del self.buf[0:2]
                continue
            need = 6 + plen + 2
            if len(self.buf) < need:
                return None
            want = self.buf[6 + plen] | (self.buf[6 + plen + 1] << 8)
            if crc16(bytes(self.buf[2:6 + plen])) != want:
                del self.buf[0]
                continue
            ver, mtype, seq = self.buf[2], self.buf[3], self.buf[4]
            payload = bytes(self.buf[6:6 + plen])
            del self.buf[0:need]
            return ver, mtype, seq, payload


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True)
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--seats", type=int, default=8, help="seats to advertise (1-8)")
    ap.add_argument("--fw", default="2.1.3", help="firmware version to advertise")
    ap.add_argument("--link", type=int, default=1, help="0=GPIO11/12, 1=GPIO23/24")
    ap.add_argument("--proto", type=int, default=PROTO_VER, help="protocol version")
    ap.add_argument("--drop", type=float, default=0,
                    help="after 5 s, go silent for N seconds (loss-path test)")
    ap.add_argument("--freq", type=float, default=10.0, help="LEVELS rate in Hz")
    args = ap.parse_args()

    fw = tuple(int(x) for x in (args.fw.split(".") + ["0", "0", "0"])[:3])
    ser = serial.Serial(args.port, args.baud, timeout=0.02)
    dec = Decoder()
    started = time.monotonic()
    silent_until = 0.0
    next_levels = 0.0
    seats = max(1, min(8, args.seats))
    levels_hz = args.freq
    seq = 0

    def send(mtype, payload=b""):
        nonlocal seq
        seq = (seq + 1) & 0xFF
        ser.write(encode(mtype, seq, payload))

    print(f"node_sim on {args.port}: proto={args.proto} fw={'.'.join(map(str, fw))} "
          f"seats={seats} link={args.link}", flush=True)

    try:
        while True:
            now = time.monotonic()
            if args.drop and 5.0 <= (now - started) < 5.0 + args.drop:
                silent_until = now
                ser.read(ser.in_waiting or 1)
                continue

            chunk = ser.read(256)
            for b in chunk:
                frame = dec.push(b)
                if not frame:
                    continue
                ver, mtype, rseq, payload = frame
                name = NAMES.get(mtype, f"0x{mtype:02X}")
                print(f"  <- {name} seq={rseq} len={len(payload)} "
                      f"{payload.hex(' ')}", flush=True)

                if mtype == T_HELLO:
                    ack = bytes([args.proto, fw[0], fw[1], fw[2], 8, seats,
                                0x1C, 0x00, args.link])
                    send(T_HELLO_ACK, ack)
                elif mtype == T_SET_SEATS:
                    if payload:
                        seats = max(1, min(8, payload[0]))
                        freqs = [int.from_bytes(payload[1 + i * 2:3 + i * 2], "big")
                                 for i in range(min(len(payload) - 1, seats * 2) // 2)]
                        print(f"     seats -> {seats} {freqs}", flush=True)
                elif mtype == T_SET_FREQ:
                    print(f"     seat {payload[0]} -> {int.from_bytes(payload[1:3], 'big')} MHz",
                          flush=True)
                elif mtype == T_SET_THRESHOLDS:
                    print(f"     seat {payload[0]} enter {payload[1]} exit {payload[2]}",
                          flush=True)
                elif mtype == T_TIME_SYNC:
                    node_us = int((time.monotonic() - started) * 1_000_000) & 0xFFFFFFFF
                    send(T_TIME_SYNC_ACK, payload[:4] + struct.pack("<I", node_us))
                elif mtype == T_SET_REPORT:
                    levels_hz = payload[0] if payload else 10
                    print(f"     levels rate -> {levels_hz} Hz", flush=True)
                elif mtype in (T_ARM, T_DISARM):
                    send(T_STATUS, bytes([1 if mtype == T_ARM else 0, 0]))
                else:
                    send(T_NAK, bytes([0x01]))

            if levels_hz and now >= next_levels:
                next_levels = now + 1.0 / levels_hz
                payload = bytes([seats]) + b"".join(
                    bytes([s, 60 + s]) for s in range(seats))
                send(T_LEVELS, payload)
    except KeyboardInterrupt:
        print("\nstopped")
    finally:
        ser.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
