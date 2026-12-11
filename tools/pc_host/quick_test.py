#!/usr/bin/env python3
"""Automated USB-MIDI smoke test for OPNA Studio Cardputer.

Usage:
  python quick_test.py                 # auto-select OPNA Studio MIDI
  python quick_test.py -p "OPNA Studio MIDI 1"
  python quick_test.py -p "OPNA Studio MIDI" -s COM9
  python quick_test.py --list

The test covers:
  CH1-6   FM patches 0-5, three notes each
  CH7-9   SSG1-3
  CH10    GM drums BD/SD/HH/TOM/TOP/RIM
  CC123/120 all-notes/all-sound off
"""
from __future__ import annotations

import argparse
import sys
import threading
import time

try:
    import mido
except Exception as e:
    print("ERROR: mido is required.  pip install -r requirements.txt")
    print(e)
    sys.exit(2)


def find_port(want: str | None):
    names = mido.get_output_names()
    if want:
        for n in names:
            if want.lower() in n.lower():
                return n
        print("Requested port not found. Available:")
        for n in names:
            print("  ", n)
        return None
    for n in names:
        if "OPNA Studio MIDI" in n:
            return n
    if len(names) == 1:
        return names[0]
    print("Multiple MIDI outputs; choose one with -p:")
    for n in names:
        print("  ", n)
    return None


class SerialTail:
    def __init__(self, port: str | None):
        self.port = port
        self.stop = threading.Event()
        self.thread = None
        self.ser = None

    def start(self):
        if not self.port:
            return
        try:
            import serial
        except Exception as e:
            print("serial unavailable:", e)
            return
        try:
            self.ser = serial.Serial(self.port, 115200, timeout=0.2)
        except Exception as e:
            print("serial open failed:", e)
            return
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()

    def _run(self):
        while not self.stop.is_set() and self.ser:
            try:
                data = self.ser.read(256)
                if data:
                    sys.stdout.write(data.decode("utf-8", "replace"))
                    sys.stdout.flush()
            except Exception:
                return

    def close(self):
        self.stop.set()
        try:
            if self.ser:
                self.ser.close()
        except Exception:
            pass


def send_program(out, ch, prog):
    out.send(mido.Message("program_change", program=prog, channel=ch))


def note(out, ch, n, vel=100, seconds=0.45):
    out.send(mido.Message("note_on", note=n, velocity=vel, channel=ch))
    time.sleep(seconds * 0.82)
    out.send(mido.Message("note_off", note=n, velocity=0, channel=ch))
    time.sleep(seconds * 0.18)


def all_off(out):
    for ch in range(16):
        out.send(mido.Message("control_change", control=123, value=0, channel=ch))
        out.send(mido.Message("control_change", control=120, value=0, channel=ch))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-p", "--port", help="MIDI output name or substring")
    ap.add_argument("-s", "--serial", help="optional CDC COM port for board logs")
    ap.add_argument("--list", action="store_true", help="list MIDI outputs")
    args = ap.parse_args()

    if args.list:
        for n in mido.get_output_names():
            print(n)
        return

    name = find_port(args.port)
    if not name:
        return 2
    print("MIDI:", name)
    out = mido.open_output(name)

    tail = SerialTail(args.serial)
    tail.start()

    try:
        print("\n[1] FM CH1-6: program 0..5, C-E-G")
        for ch in range(6):
            send_program(out, ch, ch)
            print(f"  CH{ch+1} program {ch}")
            note(out, ch, 60, 100, 0.38)
            note(out, ch, 64, 100, 0.38)
            note(out, ch, 67, 100, 0.55)

        print("\n[2] SSG CH7-9")
        for ch in range(6, 9):
            print(f"  CH{ch+1} SSG{ch-5}")
            note(out, ch, 60, 100, 0.45)
            note(out, ch, 67, 100, 0.45)
            note(out, ch, 72, 100, 0.55)

        print("\n[1b] CH1 pitch bend / CC7 / CC10")
        out.send(mido.Message("program_change", program=1, channel=0))
        out.send(mido.Message("note_on", note=60, velocity=100, channel=0))
        for bend in (-8192, -4096, 0, 4096, 8191):
            out.send(mido.Message("pitchwheel", pitch=bend, channel=0))
            time.sleep(0.22)
        out.send(mido.Message("note_off", note=60, velocity=0, channel=0))
        out.send(mido.Message("pitchwheel", pitch=0, channel=0))
        for val in (30, 80, 127):
            out.send(mido.Message("control_change", control=7, value=val, channel=0))
            out.send(mido.Message("note_on", note=64, velocity=100, channel=0))
            time.sleep(0.25)
            out.send(mido.Message("note_off", note=64, velocity=0, channel=0))
        out.send(mido.Message("control_change", control=7, value=127, channel=0))
        for pan in (0, 64, 127):
            out.send(mido.Message("control_change", control=10, value=pan, channel=0))
            out.send(mido.Message("note_on", note=67, velocity=100, channel=0))
            time.sleep(0.25)
            out.send(mido.Message("note_off", note=67, velocity=0, channel=0))
        out.send(mido.Message("control_change", control=10, value=64, channel=0))

        print("\n[1c] CH1 modulation / aftertouch / sustain / expression")
        out.send(mido.Message("note_on", note=72, velocity=100, channel=0))
        for mod in (0, 64, 127):
            out.send(mido.Message("control_change", control=1, value=mod, channel=0))
            time.sleep(0.5)
        for press in (0, 64, 127):
            out.send(mido.Message("aftertouch", value=press, channel=0))
            time.sleep(0.4)
        out.send(mido.Message("control_change", control=64, value=127, channel=0))
        time.sleep(0.2)
        out.send(mido.Message("control_change", control=64, value=0, channel=0))
        for expr in (30, 127):
            out.send(mido.Message("control_change", control=11, value=expr, channel=0))
            time.sleep(0.4)
        out.send(mido.Message("note_off", note=72, velocity=0, channel=0))
        out.send(mido.Message("control_change", control=121, value=0, channel=0))
        print("\n[3] Channel 10 drums")
        drums = [(36, "BD"), (38, "SD"), (42, "HH"), (45, "TOM"),
                 (49, "TOP"), (37, "RIM")]
        for n, label in drums:
            print(f"  {n} {label}")
            out.send(mido.Message("note_on", note=n, velocity=110, channel=9))
            time.sleep(0.22)

        print("\n[4] Realtime transport")
        out.send(mido.Message("start"))
        for _ in range(24):
            out.send(mido.Message("clock"))
        out.send(mido.Message("stop"))
        time.sleep(0.2)
        print("\n[5] All notes/sound off")
        all_off(out)
        time.sleep(0.5)
    finally:
        try:
            all_off(out)
        except Exception:
            pass
        tail.close()
        out.close()
        print("\nDone.")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
