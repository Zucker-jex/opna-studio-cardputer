#!/usr/bin/env python3
"""Small PC companion for OPNA Studio Cardputer.

Two USB interfaces are expected:
  * OPNA Studio MIDI    -- standard USB-MIDI
  * OPNA Studio Console -- CDC ACM log stream

This tool is intentionally dependency-light: mido + python-rtmidi + pyserial.
It is a transport/synth diagnostic, not a DAW replacement.
"""
from __future__ import annotations

import queue
import threading
import tkinter as tk
from tkinter import ttk, messagebox

import serial
from serial.tools import list_ports

try:
    import mido
except Exception:  # pragma: no cover - shown in the GUI
    mido = None

KEY_NOTES = {
    "a": 60, "w": 61, "s": 62, "e": 63, "d": 64, "f": 65,
    "t": 66, "g": 67, "y": 68, "h": 69, "u": 70, "j": 71,
    "k": 72, "o": 73, "l": 74, "p": 75,
}


class HostApp:
    def __init__(self, root: tk.Tk):
        self.root = root
        root.title("OPNA Studio Cardputer Host")
        root.geometry("900x600")

        self.midi_out = None
        self.ser = None
        self.reader_stop = threading.Event()
        self.reader_thread = None
        self.logq: queue.Queue[str] = queue.Queue()
        self.held: set[int] = set()

        top = ttk.Frame(root, padding=8)
        top.pack(fill="x")

        ttk.Label(top, text="MIDI out").grid(row=0, column=0, sticky="w")
        self.midi_var = tk.StringVar()
        self.midi_box = ttk.Combobox(top, textvariable=self.midi_var, width=34)
        self.midi_box.grid(row=0, column=1, padx=4)

        ttk.Label(top, text="Console").grid(row=0, column=2, sticky="w")
        self.serial_var = tk.StringVar()
        self.serial_box = ttk.Combobox(top, textvariable=self.serial_var, width=24)
        self.serial_box.grid(row=0, column=3, padx=4)

        ttk.Button(top, text="Refresh", command=self.refresh_ports).grid(row=0, column=4, padx=4)
        ttk.Button(top, text="Connect", command=self.connect).grid(row=0, column=5, padx=4)
        ttk.Button(top, text="Disconnect", command=self.disconnect).grid(row=0, column=6, padx=4)

        ctl = ttk.Frame(root, padding=(8, 0))
        ctl.pack(fill="x")
        ttk.Label(ctl, text="Channel").pack(side="left")
        self.channel = tk.IntVar(value=1)
        ttk.Spinbox(ctl, from_=1, to=16, width=4, textvariable=self.channel).pack(side="left", padx=4)
        ttk.Label(ctl, text="Velocity").pack(side="left")
        self.velocity = tk.IntVar(value=100)
        ttk.Spinbox(ctl, from_=1, to=127, width=5, textvariable=self.velocity).pack(side="left", padx=4)
        ttk.Label(ctl, text="Patch").pack(side="left")
        self.program = tk.IntVar(value=1)
        ttk.Spinbox(ctl, from_=1, to=8, width=4, textvariable=self.program).pack(side="left", padx=4)
        ttk.Button(ctl, text="Send program", command=self.send_program).pack(side="left", padx=4)
        ttk.Button(ctl, text="Test C4", command=lambda: self.test_note(60)).pack(side="left", padx=4)
        ttk.Button(ctl, text="Test BD", command=self.test_drum).pack(side="left", padx=4)
        ttk.Button(ctl, text="All notes off", command=self.all_notes_off).pack(side="left")

        body = ttk.PanedWindow(root, orient=tk.HORIZONTAL)
        body.pack(fill="both", expand=True, padx=8, pady=8)

        keys = ttk.LabelFrame(body, text="Piano keys (A W S E D F T G Y H U J K)")
        body.add(keys, weight=1)
        self.key_label = ttk.Label(keys, text="No MIDI connection", anchor="center")
        self.key_label.pack(fill="both", expand=True, padx=8, pady=8)

        logf = ttk.LabelFrame(body, text="CDC console")
        body.add(logf, weight=2)
        self.log_text = tk.Text(logf, state="disabled", wrap="none", font=("Consolas", 9))
        self.log_text.pack(fill="both", expand=True)

        root.bind("<KeyPress>", self.key_down)
        root.bind("<KeyRelease>", self.key_up)
        root.after(50, self.poll_log)

        self.refresh_ports()

    def refresh_ports(self):
        mids = mido.get_output_names() if mido else []
        self.midi_box["values"] = mids
        if mids and not self.midi_var.get():
            self.midi_var.set(mids[0])
        ports = [p.device for p in list_ports.comports()]
        self.serial_box["values"] = ports
        if ports and not self.serial_var.get():
            self.serial_var.set(ports[0])

    def connect(self):
        self.disconnect()
        if not mido:
            messagebox.showerror("mido missing", "Install requirements.txt first.")
            return
        try:
            if self.midi_var.get():
                self.midi_out = mido.open_output(self.midi_var.get())
            if self.serial_var.get():
                self.ser = serial.Serial(self.serial_var.get(), 115200, timeout=0.2)
                self.reader_stop.clear()
                self.reader_thread = threading.Thread(target=self.read_serial, daemon=True)
                self.reader_thread.start()
            self.key_label.config(text="Connected\nUse the piano keys")
            self.append_log(f"MIDI: {self.midi_var.get()}\nCOM: {self.serial_var.get()}\n")
        except Exception as e:
            messagebox.showerror("Connect failed", str(e))

    def disconnect(self):
        self.reader_stop.set()
        self.reader_thread = None
        try:
            if self.ser:
                self.ser.close()
        except Exception:
            pass
        self.ser = None
        try:
            if self.midi_out:
                self.midi_out.close()
        except Exception:
            pass
        self.midi_out = None

    def read_serial(self):
        while not self.reader_stop.is_set() and self.ser:
            try:
                data = self.ser.read(256)
                if data:
                    self.logq.put(data.decode("utf-8", "replace"))
            except Exception:
                self.logq.put("[console read error]\n")
                return

    def poll_log(self):
        try:
            while True:
                self.append_log(self.logq.get_nowait())
        except queue.Empty:
            pass
        self.root.after(50, self.poll_log)

    def append_log(self, text: str):
        self.log_text.configure(state="normal")
        self.log_text.insert("end", text)
        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    def send_note(self, note: int, on: bool, channel=None):
        if not self.midi_out:
            return
        ch = self.channel.get() - 1 if channel is None else channel
        ch = max(0, min(15, ch))
        vel = max(1, min(127, self.velocity.get())) if on else 0
        self.midi_out.send(mido.Message("note_on" if on else "note_off",
                                        note=note, velocity=vel, channel=ch))

    def send_program(self):
        if not self.midi_out:
            return
        ch = max(0, min(15, self.channel.get() - 1))
        prog = max(0, min(7, self.program.get() - 1))
        self.midi_out.send(mido.Message("program_change", program=prog, channel=ch))

    def test_drum(self):
        # GM Bass Drum on channel 10 (zero-based 9)
        self.send_note(36, True, 9)
        self.root.after(150, lambda: self.send_note(36, False, 9))

    def test_note(self, note: int):
        self.send_note(note, True)
        self.root.after(250, lambda: self.send_note(note, False))

    def all_notes_off(self):
        if not self.midi_out:
            return
        for ch in range(16):
            self.midi_out.send(mido.Message("control_change", control=123,
                                            value=0, channel=ch))
            self.midi_out.send(mido.Message("control_change", control=120,
                                            value=0, channel=ch))

    def key_down(self, event):
        if event.keysym.lower() in ("a", "w", "s", "e", "d", "f", "t", "g", "y", "h", "u", "j", "k", "o", "l", "p"):
            self.root.focus_set()
        k = event.keysym.lower()
        if k in KEY_NOTES and KEY_NOTES[k] not in self.held:
            n = KEY_NOTES[k]
            self.held.add(n)
            self.send_note(n, True)

    def key_up(self, event):
        k = event.keysym.lower()
        if k in KEY_NOTES:
            n = KEY_NOTES[k]
            if n in self.held:
                self.held.discard(n)
                self.send_note(n, False)


def main():
    root = tk.Tk()
    HostApp(root)
    root.mainloop()


if __name__ == "__main__":
    main()
