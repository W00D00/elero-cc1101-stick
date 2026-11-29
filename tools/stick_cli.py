#!/usr/bin/env python3
"""Talk to an Elero Transmitter Stick (original or this emulator) over serial.

Use it to compare the old stick with the new one, byte for byte:

    python3 stick_cli.py /dev/ttyUSB0 check
    python3 stick_cli.py /dev/ttyUSB0 info 1
    python3 stick_cli.py /dev/ttyUSB0 send 1 up
    python3 stick_cli.py /dev/ttyACM0 console      # '$' commands (emulator only)

In console mode everything the stick prints is shown as it arrives, so
$SNIFF, $LEARN and $PAIR messages appear live. Commands can be typed with or
without the leading '$'.

Requires: pip install pyserial
"""
import argparse
import sys
import threading
import time

import serial  # type: ignore

COMMANDS = {"stop": 0x10, "up": 0x20, "tilt": 0x24, "down": 0x40, "int": 0x44}
STATUS = {
    0x00: "no information", 0x01: "top", 0x02: "bottom", 0x03: "intermediate",
    0x04: "tilt/ventilation", 0x05: "blocking", 0x06: "overheated", 0x07: "timeout",
    0x08: "start moving up", 0x09: "start moving down", 0x0A: "moving up",
    0x0B: "moving down", 0x0D: "stopped", 0x0E: "top tilt", 0x0F: "bottom intermediate",
    0x10: "switched off", 0x11: "switched on",
}


def checksum(data: bytes) -> int:
    return (0x100 - sum(data)) & 0xFF


def frame(cmd: int, payload: bytes = b"") -> bytes:
    body = bytes([0xAA, len(payload) + 2, cmd]) + payload
    return body + bytes([checksum(body)])


def mask(channels):
    m = 0
    for ch in channels:
        if not 1 <= ch <= 15:
            raise SystemExit("channel must be 1..15")
        m |= 1 << (ch - 1)
    return bytes([m >> 8, m & 0xFF])


def channels_of(hi: int, lo: int):
    m = (hi << 8) | lo
    return [i + 1 for i in range(15) if m & (1 << i)]


def read_frames(port, timeout):
    """Yield complete frames until `timeout` seconds pass without data."""
    buf = b""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        chunk = port.read(64)
        if chunk:
            buf += chunk
            deadline = time.monotonic() + timeout
        while len(buf) >= 2:
            start = buf.find(b"\xAA")
            if start < 0:
                buf = b""
                break
            buf = buf[start:]
            if len(buf) < 2 or len(buf) < buf[1] + 2:
                break
            f, buf = buf[: buf[1] + 2], buf[buf[1] + 2:]
            yield f


def describe(f: bytes) -> str:
    ok = checksum(f[:-1]) == f[-1]
    hexs = " ".join(f"{b:02X}" for b in f)
    if f[2] == 0x4B and len(f) >= 6:
        return f"{hexs}  confirm: learned channels {channels_of(f[3], f[4])} (checksum {'ok' if ok else 'BAD'})"
    if f[2] == 0x4D and len(f) >= 7:
        st = STATUS.get(f[5], "?")
        return f"{hexs}  ack: channels {channels_of(f[3], f[4])} status 0x{f[5]:02X} {st} (checksum {'ok' if ok else 'BAD'})"
    return f"{hexs}  (unknown)"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port")
    ap.add_argument("action", choices=["check", "info", "send", "console"])
    ap.add_argument("args", nargs="*")
    ap.add_argument("--timeout", type=float, default=3.0, help="seconds to wait for replies")
    a = ap.parse_args()

    with serial.Serial(a.port, 38400, timeout=0.05) as port:
        time.sleep(0.2)
        port.reset_input_buffer()
        if a.action == "console":
            print("Type '$' commands (e.g. $HELP), Ctrl-D or Ctrl-C to quit.")
            stop = threading.Event()

            def reader():
                while not stop.is_set():
                    data = port.read(256)
                    if data:
                        sys.stdout.write(data.decode(errors="replace"))
                        sys.stdout.flush()

            threading.Thread(target=reader, daemon=True).start()
            try:
                for line in sys.stdin:
                    line = line.strip()
                    if not line:
                        continue
                    if not line.startswith("$"):
                        line = "$" + line
                    port.write(line.encode() + b"\n")
                time.sleep(1.0)  # let the last answer arrive
            except KeyboardInterrupt:
                pass
            stop.set()
            return
        if a.action == "check":
            out = frame(0x4A)
        elif a.action == "info":
            out = frame(0x4E, mask(int(c) for c in a.args))
        else:
            if len(a.args) < 2 or a.args[-1].lower() not in COMMANDS:
                raise SystemExit("usage: send <ch> [<ch>...] up|down|stop|tilt|int")
            out = frame(0x4C, mask(int(c) for c in a.args[:-1]) + bytes([COMMANDS[a.args[-1].lower()]]))
        t0 = time.monotonic()
        print("->", " ".join(f"{b:02X}" for b in out))
        port.write(out)
        for f in read_frames(port, a.timeout):
            print(f"<- +{(time.monotonic() - t0) * 1000:5.0f} ms  {describe(f)}")


if __name__ == "__main__":
    main()
