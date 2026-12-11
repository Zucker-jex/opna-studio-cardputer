#!/usr/bin/env python3
"""OPNA Studio Cardputer MIDI host / arrangement view.

DAW-style host using the OPNA Studio P2 palette. Imports standard or project
.mid files, shows every source track on a timeline, maps each track to
FM1-6 / SSG1-3 / DRM or OFF, and streams playback to USB-MIDI.
"""
import queue, threading, time, tkinter as tk
from dataclasses import dataclass, field
from tkinter import filedialog, messagebox, ttk
import mido

# OPNA Studio P2 palette (DESIGN.md, RGB565 -> #RRGGBB)
BG      = "#080A12"
PANEL   = "#141A2E"
PANEL2  = "#1E2642"
LINE    = "#2A3456"
TEXT    = "#D6DEF3"
DIM     = "#7E8AAA"
DIMMER  = "#444E6A"
GOLD    = "#FFD45E"
CYAN    = "#63D9FF"
GREEN   = "#63F2A6"
RED     = "#FF5C6E"
ORANGE  = "#FF9B45"
PURPLE  = "#B88CFF"
WHITE   = "#FFFFFF"
TRACK_COLORS = [GOLD, ORANGE, RED, PURPLE, CYAN, GREEN,
                "#53C7E8", "#4CC6D8", "#5BC0BE", "#FF6B3D"]
TARGETS = [("OFF",0),("FM1",1),("FM2",2),("FM3",3),("FM4",4),("FM5",5),
           ("FM6",6),("SSG1",7),("SSG2",8),("SSG3",9),("DRM",10)]
TARGET_COLORS = {0: DIMMER, 1: GOLD, 2: ORANGE, 3: RED, 4: PURPLE,
                 5: CYAN, 6: GREEN, 7: "#53C7E8", 8: "#4CC6D8",
                 9: "#5BC0BE", 10: "#FF6B3D"}
T2L = {v:k for k,v in TARGETS}
L2T = dict(TARGETS)

def target_color(target):
    return TARGET_COLORS.get(target, DIMMER)


@dataclass
class Track:
    index: int
    name: str
    msgs: list = field(default_factory=list)
    chans: set = field(default_factory=set)
    notes: int = 0
    end: int = 0
    target: int = 0
    mute: bool = False
    solo: bool = False
    color: str = GOLD
    clips: list = field(default_factory=list)
    overrides: list = field(default_factory=list)


class Project:
    def __init__(self, path):
        self.mf = mido.MidiFile(path)
        self.path = path
        self.tpb = self.mf.ticks_per_beat
        self.tracks = []
        self.tempos = [(0, 500000)]
        self._load()

    def _load(self):
        ts = []
        for i, tr in enumerate(self.mf.tracks):
            name = f"Track {i+1}"
            tick = 0
            msgs = []
            chans = set()
            notes = 0
            for m in tr:
                tick += m.time
                if m.is_meta:
                    if m.type == "track_name" and str(m.name).strip():
                        name = str(m.name).strip()
                    elif m.type == "set_tempo":
                        ts.append((tick, m.tempo))
                    continue
                if not hasattr(m, "channel"):
                    continue
                msgs.append((tick, m))
                chans.add(m.channel + 1)
                if m.type == "note_on" and m.velocity:
                    notes += 1
            if msgs:
                t = Track(i + 1, name, msgs, chans, notes, tick)
                t.color = TRACK_COLORS[len(self.tracks) % len(TRACK_COLORS)]
                self.tracks.append(t)
        merged = [t for t in self.tracks if len(t.chans) > 1]
        if merged:
            out = []
            for src in self.tracks:
                if len(src.chans) <= 1:
                    src.index = len(out) + 1
                    out.append(src)
                    continue
                for ch in sorted(src.chans):
                    msgs = [(tick, m) for tick, m in src.msgs if m.channel + 1 == ch]
                    name = f"CH{ch}" if src.name.startswith("Track ") else f"{src.name} CH{ch}"
                    end = max((tick for tick, _ in msgs), default=0)
                    notes = sum(1 for _, m in msgs if m.type == "note_on" and m.velocity)
                    out.append(Track(len(out) + 1, name, msgs, {ch}, notes, end))
            self.tracks = out
        d = {}
        for tick, tempo in [(0, 500000)] + sorted(ts):
            d[tick] = tempo
        self.tempos = sorted(d.items())
        self.auto()
        for t in self.tracks:
            t.clips = self.make_clips(t)

    def tempo(self, tick):
        v = 500000
        for t, x in self.tempos:
            if t > tick:
                break
            v = x
        return v

    def sec(self, tick):
        return mido.tick2second(tick, self.tpb, self.tempo(tick))

    def duration(self):
        return self.sec(max((t.end for t in self.tracks), default=0))

    def bpm(self):
        return round(60_000_000 / self.tempo(0), 1)

    def auto(self):
        used = set()
        for t in self.tracks:
            t.mute = False
            t.solo = False
            if 10 in t.chans:
                t.target = 10
                continue
            c = 0
            for ch in sorted(t.chans):
                if 1 <= ch <= 9 and ch not in used:
                    c = ch
                    break
            if not c:
                for ch in range(1, 10):
                    if ch not in used:
                        c = ch
                        break
            t.target = c
            if c:
                used.add(c)

    def target_at(self, t, tick):
        for start, end, target in reversed(t.overrides):
            if start <= tick < end:
                return target
        return t.target

    def targets_for(self, t):
        """Pair note-on/off so a segment override cannot orphan a note-off."""
        open_notes = {}
        out = []
        for tick, m in t.msgs:
            if m.type == "note_on" and m.velocity:
                target = self.target_at(t, tick)
                open_notes.setdefault((m.channel, m.note), []).append(target)
            elif m.type == "note_off" or (m.type == "note_on" and not m.velocity):
                q = open_notes.get((m.channel, m.note))
                target = q.pop(0) if q else self.target_at(t, tick)
            else:
                target = self.target_at(t, tick)
            out.append((tick, m, target))
        return out

    def active(self, t):
        solo = any(x.solo for x in self.tracks)
        return not t.mute and (not solo or t.solo)

    def events(self):
        ev = []
        for i, t in enumerate(self.tracks):
            if not self.active(t):
                continue
            for tick, m, target in self.targets_for(t):
                if m.type in ("note_on", "note_off", "polytouch", "control_change",
                              "program_change", "aftertouch", "pitchwheel") and target:
                    ev.append((self.sec(tick), i, m.copy(channel=target - 1)))
        return sorted(ev, key=lambda x: (x[0], x[1]))

    def max_tick(self):
        return max((t.end for t in self.tracks), default=self.tpb * 4)

    def tick_at_seconds(self, sec):
        lo, hi = 0, self.max_tick()
        for _ in range(24):
            mid = (lo + hi) // 2
            if self.sec(mid) < sec:
                lo = mid + 1
            else:
                hi = mid
        return lo

    def save(self, path):
        out = mido.MidiFile(type=1, ticks_per_beat=self.tpb)
        tempo = mido.MidiTrack()
        out.tracks.append(tempo)
        last = 0
        for tick, tpo in self.tempos:
            tempo.append(mido.MetaMessage("set_tempo", tempo=tpo, time=max(0, tick - last)))
            last = tick
        tempo.append(mido.MetaMessage("end_of_track", time=0))
        for t in self.tracks:
            tr = mido.MidiTrack()
            out.tracks.append(tr)
            tr.append(mido.MetaMessage("track_name", name=t.name, time=0))
            last = 0
            for tick, m, target in self.targets_for(t):
                if m.type not in ("note_on", "note_off", "polytouch", "control_change",
                                  "program_change", "aftertouch", "pitchwheel"):
                    continue
                if not target:
                    continue
                mm = m.copy(channel=target - 1)
                mm.time = max(0, tick - last)
                tr.append(mm)
                last = tick
            tr.append(mido.MetaMessage("end_of_track", time=0))
        out.save(path)
        self.path = path
        return path

    def make_clips(self, t):
        spans = []
        open_notes = {}
        for tick, m in t.msgs:
            if m.type == "note_on" and m.velocity:
                open_notes.setdefault(m.note, []).append(tick)
            elif m.type in ("note_off",) or (m.type == "note_on" and not m.velocity):
                q = open_notes.get(m.note)
                if q:
                    start = q.pop(0)
                    spans.append((start, max(tick, start + 1), m.note))
        for note, q in open_notes.items():
            for start in q:
                spans.append((start, max(start + self.tpb // 2, start + 1), note))
        spans.sort()
        if not spans:
            return []
        clips = []
        cur = [spans[0][0], spans[0][1], [spans[0]]]
        for s, e, n in spans[1:]:
            if s - cur[1] > self.tpb * 4:
                clips.append(tuple(cur))
                cur = [s, e, [(s, e, n)]]
            else:
                cur[1] = max(cur[1], e)
                cur[2].append((s, e, n))
        clips.append(tuple(cur))
        return clips


class App:
    ROW_H = 44
    RULER_H = 26
    HEADER_W = 286
    PPS = 74.0

    def __init__(self, r):
        self.r = r
        r.title("OPNA STUDIO // MIDI HOST")
        r.geometry("1320x820")
        r.configure(bg=BG)
        r.minsize(980, 620)
        self.p = None
        self.out = None
        self.stop_ev = threading.Event()
        self.thread = None
        self.play_start = 0.0
        self.sq = queue.Queue()
        self.port = tk.StringVar()
        self.target = tk.StringVar()
        self.mute = tk.BooleanVar()
        self.solo = tk.BooleanVar()
        self.status = tk.StringVar(value="IMPORT A MIDI FILE")
        self.timevar = tk.StringVar(value="00:00.000")
        self.bpmvar = tk.StringVar(value="-- BPM")
        self.selected = 0
        self.range_start = None
        self.range_end = None
        self.range_track = 0
        self.drag_start = None
        self.pan_active = False
        self.pan_x = 0.0
        self.pan_y = 0.0
        self.pan_cx = 0.0
        self.pan_cy = 0.0
        self._style()
        self._ui()
        self.refresh()
        r.after(30, self.tick)
        r.after(50, self.poll_stream)
        r.protocol("WM_DELETE_WINDOW", self.close)

    # ------------------------------------------------------------------ style
    def _style(self):
        s = ttk.Style()
        try:
            s.theme_use("clam")
        except tk.TclError:
            pass
        s.configure(".", background=BG, foreground=TEXT, fieldbackground=PANEL,
                    bordercolor=LINE, lightcolor=LINE, darkcolor=LINE)
        s.configure("TButton", background=PANEL2, foreground=TEXT,
                    bordercolor=LINE, padding=(9, 4))
        s.map("TButton", background=[("active", "#2A3858")],
              foreground=[("active", "#FFFFFF")])
        s.configure("TCombobox", fieldbackground=PANEL, background=PANEL,
                    foreground=TEXT, arrowcolor=GOLD)
        s.map("TCombobox",
              fieldbackground=[("readonly", PANEL), ("disabled", PANEL)],
              foreground=[("readonly", TEXT), ("disabled", DIMMER)],
              selectbackground=[("readonly", PANEL2)],
              selectforeground=[("readonly", WHITE)])
        self.r.option_add("*TCombobox*Listbox.background", PANEL)
        self.r.option_add("*TCombobox*Listbox.foreground", TEXT)
        self.r.option_add("*TCombobox*Listbox.selectBackground", PANEL2)
        self.r.option_add("*TCombobox*Listbox.selectForeground", WHITE)
        s.configure("TLabel", background=BG, foreground=TEXT)
        s.configure("TFrame", background=BG)
        s.configure("TScrollbar", background=PANEL, troughcolor=BG,
                    bordercolor=LINE, arrowcolor=DIM)
        s.configure("TProgressbar", background=GOLD, troughcolor=PANEL)

    # -------------------------------------------------------------------- ui
    def _ui(self):
        top = tk.Frame(self.r, bg=PANEL, height=56)
        top.pack(fill="x")
        tk.Label(top, text="OPNA STUDIO", bg=PANEL, fg=GOLD,
                 font=("Segoe UI", 16, "bold")).pack(side="left", padx=(14, 8), pady=8)
        tk.Label(top, text="// MIDI HOST", bg=PANEL, fg=CYAN,
                 font=("Segoe UI", 11)).pack(side="left", pady=10)
        tk.Label(top, text="ARRANGEMENT", bg=PANEL, fg=DIM,
                 font=("Segoe UI", 9)).pack(side="left", padx=16, pady=12)

        tk.Label(top, text="TIME", bg=PANEL, fg=DIM).pack(side="left", padx=(18, 2))
        tk.Label(top, textvariable=self.timevar, bg=PANEL, fg=GOLD,
                 font=("Consolas", 16, "bold"), width=10, anchor="w").pack(side="left")
        tk.Label(top, textvariable=self.bpmvar, bg=PANEL, fg=CYAN,
                 font=("Consolas", 9), width=9).pack(side="left", padx=4)

        ttk.Button(top, text="PLAY", command=self.play).pack(side="right", padx=3)
        ttk.Button(top, text="STOP", command=self.stop).pack(side="right", padx=3)
        ttk.Button(top, text="ALL OFF", command=self.alloff).pack(side="right", padx=3)
        ttk.Button(top, text="IMPORT MIDI", command=self.import_file).pack(side="right", padx=(10, 3))
        ttk.Button(top, text="SAVE AS", command=self.save_as).pack(side="right", padx=3)
        ttk.Button(top, text="SAVE", command=self.save).pack(side="right", padx=3)
        ttk.Button(top, text="AUTO MAP", command=self.auto).pack(side="right", padx=3)

        tk.Frame(self.r, bg=GOLD, height=2).pack(fill="x")

        bar = tk.Frame(self.r, bg=PANEL)
        bar.pack(fill="x")
        tk.Label(bar, text="MIDI", bg=PANEL, fg=DIM).pack(side="left", padx=(10, 3))
        self.port_box = ttk.Combobox(bar, textvariable=self.port, width=30, state="readonly")
        self.port_box.pack(side="left", padx=3, pady=5)
        ttk.Button(bar, text="REFRESH", command=self.refresh).pack(side="left", padx=3)
        ttk.Button(bar, text="CONNECT", command=self.connect).pack(side="left", padx=3)
        tk.Label(bar, text="   TARGET", bg=PANEL, fg=DIM).pack(side="left")
        ttk.Combobox(bar, textvariable=self.target, values=[x[0] for x in TARGETS],
                     width=7, state="readonly").pack(side="left", padx=3)
        tk.Checkbutton(bar, text="MUTE", variable=self.mute, bg=PANEL, fg=TEXT,
                       selectcolor=PANEL2, activebackground=PANEL).pack(side="left", padx=5)
        tk.Checkbutton(bar, text="SOLO", variable=self.solo, bg=PANEL, fg=TEXT,
                       selectcolor=PANEL2, activebackground=PANEL).pack(side="left", padx=2)
        ttk.Button(bar, text="APPLY", command=self.apply).pack(side="left", padx=5)

        body = tk.Frame(self.r, bg=BG)
        body.pack(fill="both", expand=True, padx=0, pady=0)
        body.rowconfigure(0, weight=1)
        body.columnconfigure(0, weight=0)
        body.columnconfigure(1, weight=1)

        self.header = tk.Canvas(body, width=self.HEADER_W, bg=PANEL, highlightthickness=0)
        self.header.grid(row=0, column=0, sticky="ns")
        right = tk.Frame(body, bg=BG)
        right.grid(row=0, column=1, sticky="nsew")
        right.rowconfigure(1, weight=1)
        right.columnconfigure(0, weight=1)
        self.ruler = tk.Canvas(right, height=self.RULER_H, bg=PANEL, highlightthickness=0)
        self.ruler.grid(row=0, column=0, sticky="ew")
        self.timeline = tk.Canvas(right, bg=BG, highlightthickness=0)
        self.timeline.grid(row=1, column=0, sticky="nsew")
        self.vbar = ttk.Scrollbar(right, orient="vertical", command=self._yset)
        self.vbar.grid(row=1, column=1, sticky="ns")
        self.hbar = ttk.Scrollbar(right, orient="horizontal", command=self._xset)
        self.hbar.grid(row=2, column=0, sticky="ew")
        self.timeline.configure(yscrollcommand=self._on_yview, xscrollcommand=self._on_xview)
        self.header.bind("<Button-1>", self.on_header_click)
        self.timeline.bind("<ButtonPress-1>", self.on_tl_press)
        self.timeline.bind("<B1-Motion>", self.on_tl_drag)
        self.timeline.bind("<ButtonRelease-1>", self.on_tl_release)
        self.timeline.bind("<Button-3>", self.on_tl_right)
        self.header.bind("<Button-3>", self.on_header_right)
        for w in (self.timeline, self.ruler, self.header):
            w.bind("<MouseWheel>", self.on_wheel)
            w.bind("<Alt-MouseWheel>", self.on_zoom)
            w.bind("<Control-MouseWheel>", self.on_zoom_y)
            w.bind("<ButtonPress-2>", self.on_pan_start)
            w.bind("<B2-Motion>", self.on_pan_move)
            w.bind("<ButtonRelease-2>", self.on_pan_end)

        bottom = tk.Frame(self.r, bg=BG)
        bottom.pack(fill="x")
        tk.Label(bottom, text="PLAYBACK STREAM", bg=BG, fg=GOLD,
                 font=("Segoe UI", 9, "bold")).pack(anchor="w", padx=10, pady=(5, 2))
        self.stream = tk.Text(bottom, height=6, bg=PANEL, fg=TEXT, relief=tk.FLAT,
                              borderwidth=0, wrap="none", font=("Consolas", 9),
                              state="disabled")
        self.stream.pack(fill="x", padx=10, pady=(0, 4))
        tk.Label(bottom, textvariable=self.status, bg=BG, fg=CYAN,
                 anchor="w", font=("Segoe UI", 9)).pack(fill="x", padx=10, pady=(0, 5))

    # ------------------------------------------------------------- scrolling
    def _yset(self, *args):
        self.timeline.yview(*args)
        self.sync_header()

    def sync_header(self):
        first, last = self.timeline.yview()
        self.vbar.set(first, last)
        total = max(1, self.total_h)
        hh = max(1, self.header.winfo_height())
        top = max(0.0, self.timeline.canvasy(0))
        self.header.yview_moveto(max(0.0, min(1.0, top / max(1, total - hh))))

    def _on_yview(self, first, last):
        self.sync_header()

    def _xset(self, *args):
        self.timeline.xview(*args)
        self.ruler.xview(*args)

    def _on_xview(self, first, last):
        self.hbar.set(first, last)
        self.ruler.xview_moveto(first)

    def on_wheel(self, e):
        if e.state & (0x20000 | 0x8):
            return self.on_zoom(e)
        if e.state & 0x4:
            return self.on_zoom_y(e)
        self._yset("scroll", -1 if e.delta > 0 else 1, "units")
        return "break"

    def set_x_pixels(self, px):
        total = max(1, self.total_w)
        view = max(1, self.timeline.winfo_width())
        f = max(0.0, min(1.0, px / max(1, total - view)))
        self.timeline.xview_moveto(f)
        self.ruler.xview_moveto(f)

    def set_y_pixels(self, px):
        total = max(1, self.total_h)
        view = max(1, self.timeline.winfo_height())
        f = max(0.0, min(1.0, px / max(1, total - view)))
        self.timeline.yview_moveto(f)
        self.sync_header()

    def on_zoom(self, e):
        if not self.p:
            return "break"
        old = self.PPS
        factor = 1.18 if e.delta > 0 else 1 / 1.18
        new = max(12.0, min(320.0, old * factor))
        if abs(new - old) < 0.01:
            return "break"
        x = self.timeline.canvasx(e.x)
        sec = max(0.0, (x - 8) / old)
        self.PPS = new
        self.redraw()
        self.set_x_pixels(sec * new + 8 - e.x)
        return "break"

    def on_zoom_y(self, e):
        if not self.p:
            return "break"
        old = self.ROW_H
        factor = 1.16 if e.delta > 0 else 1 / 1.16
        new = max(24.0, min(84.0, old * factor))
        if abs(new - old) < 0.01:
            return "break"
        y = self.timeline.canvasy(e.y)
        row = y / old
        frac = row - int(row)
        self.ROW_H = new
        self.redraw()
        self.set_y_pixels(row * new + frac * new - e.y)
        return "break"

    def on_pan_start(self, e):
        self.pan_active = True
        self.pan_x, self.pan_y = e.x, e.y
        self.pan_cx = self.timeline.canvasx(e.x)
        self.pan_cy = self.timeline.canvasy(e.y)
        return "break"

    def on_pan_move(self, e):
        if not self.pan_active:
            return "break"
        self.set_x_pixels(self.pan_cx - (e.x - self.pan_x))
        self.set_y_pixels(self.pan_cy - (e.y - self.pan_y))
        return "break"

    def on_pan_end(self, _e):
        self.pan_active = False
        return "break"

    # ------------------------------------------------------------------ data
    def refresh(self):
        names = mido.get_output_names()
        self.port_box["values"] = names
        if names and not self.port.get():
            self.port.set(next((n for n in names if "OPNA Studio MIDI" in n), names[0]))

    def connect(self):
        if self.out:
            try:
                self.out.close()
            except Exception:
                pass
        self.out = None
        try:
            if self.port.get():
                self.out = mido.open_output(self.port.get())
            self.status.set("CONNECTED " + self.port.get())
        except Exception as e:
            messagebox.showerror("Connect failed", str(e))

    def import_file(self):
        p = filedialog.askopenfilename(filetypes=[("MIDI", "*.mid *.midi *.MID *.MIDI"),
                                                  ("All", "*.*")])
        if not p:
            return
        try:
            self.stop()
            self.p = Project(p)
            self.selected = 0
            self.stream_clear()
            self.bpmvar.set(f"{self.p.bpm():.0f} BPM")
            self.status.set(f"{p.split('/')[-1]}   {len(self.p.tracks)} tracks   {self.p.duration():.1f}s")
            self.redraw()
        except Exception as e:
            messagebox.showerror("MIDI import failed", str(e))

    def auto(self):
        if not self.p:
            return
        self.p.auto()
        self.redraw()
        self.status.set("AUTO MAP")

    def selected_track(self):
        if not self.p or not self.p.tracks:
            return None
        self.selected = max(0, min(self.selected, len(self.p.tracks) - 1))
        return self.p.tracks[self.selected]

    def select_track(self, i):
        if not self.p or not self.p.tracks:
            return
        self.selected = max(0, min(i, len(self.p.tracks) - 1))
        t = self.p.tracks[self.selected]
        self.target.set(T2L.get(t.target, "OFF"))
        self.mute.set(t.mute)
        self.solo.set(t.solo)
        self.redraw()

    def on_header_click(self, e):
        y = self.header.canvasy(e.y)
        i = int(y // self.ROW_H)
        if 0 <= i < len(self.p.tracks) if self.p else False:
            t = self.p.tracks[i]
            if self.HEADER_W - 60 <= e.x <= self.HEADER_W - 42:
                t.mute = not t.mute
                self.select_track(i)
                return
            if self.HEADER_W - 38 <= e.x <= self.HEADER_W - 20:
                t.solo = not t.solo
                self.select_track(i)
                return
        self.select_track(i)

    def on_timeline_click(self, e):
        y = self.timeline.canvasy(e.y)
        self.select_track(int(y // self.ROW_H))

    def apply(self):
        t = self.selected_track()
        if not t:
            return
        t.target = L2T.get(self.target.get(), 0)
        t.mute = self.mute.get()
        t.solo = self.solo.get()
        self.redraw()
        self.status.set(f"MAP {t.name} -> {self.target.get()}")

    def stream_clear(self):
        self.stream.configure(state="normal")
        self.stream.delete("1.0", "end")
        self.stream.configure(state="disabled")

    def stream_event(self, ti, m):
        if not self.p or ti >= len(self.p.tracks):
            return
        t = self.p.tracks[ti]
        if m.type == "note_on" and m.velocity:
            what = f"NOTE ON  {self.note_name(m.note)} V{m.velocity}"
        elif m.type == "note_off" or (m.type == "note_on" and not m.velocity):
            what = f"NOTE OFF {self.note_name(m.note)}"
        elif m.type == "program_change":
            what = f"PROGRAM {m.program}"
        elif m.type == "control_change":
            what = f"CC{m.control}={m.value}"
        elif m.type == "pitchwheel":
            what = f"PITCH {m.pitch}"
        elif m.type == "aftertouch":
            what = f"AFTERTOUCH {m.value}"
        else:
            what = m.type.upper()
        self.sq.put(f"{t.index:02d} {t.name[:20]:<20} {T2L.get(t.target,'OFF'):<4} "
                    f"CH{m.channel+1:<2} {what}\n")

    def note_name(self, n):
        nn = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")
        return f"{nn[n%12]}{n//12-1}"

    def poll_stream(self):
        try:
            while True:
                msg = self.sq.get_nowait()
                self.stream.configure(state="normal")
                self.stream.insert("end", msg)
                lines = int(self.stream.index("end-1c").split(".")[0])
                if lines > 400:
                    self.stream.delete("1.0", f"{lines-400}.0")
                self.stream.see("end")
                self.stream.configure(state="disabled")
        except queue.Empty:
            pass
        self.r.after(50, self.poll_stream)

    # ------------------------------------------------------------------ draw
    def redraw(self):
        self.timeline.delete("all")
        self.header.delete("all")
        self.ruler.delete("all")
        self.timeline.configure(scrollregion=(0, 0, self.total_w, max(1, self.total_h)))
        self.header.configure(scrollregion=(0, 0, self.HEADER_W, max(1, self.total_h)))
        self.ruler.configure(scrollregion=(0, 0, self.total_w, self.RULER_H))
        self.draw_ruler()
        self.draw_tracks()
        self.draw_range()
        self.draw_playhead()
        self.sync_header()

    @property
    def total_h(self):
        return max(1, (len(self.p.tracks) if self.p else 0) * self.ROW_H)

    @property
    def total_w(self):
        dur = self.p.duration() if self.p else 0
        return max(900, int(dur * self.PPS) + 80)

    def draw_ruler(self):
        w = self.total_w
        self.ruler.create_rectangle(0, 0, w, self.RULER_H, fill=PANEL, outline="")
        if not self.p:
            return
        tpb = self.p.tpb
        bar = max(1, tpb * 4)
        end = max((t.end for t in self.p.tracks), default=bar)
        for tick in range(0, end + bar, bar):
            x = self.p.sec(tick) * self.PPS + 8
            self.ruler.create_line(x, 0, x, self.RULER_H, fill=LINE)
            self.ruler.create_text(x + 3, 4, text=str(tick // bar + 1),
                                   fill=DIM, anchor="nw", font=("Consolas", 8))
        self.ruler.create_line(0, self.RULER_H - 1, w, self.RULER_H - 1, fill=LINE)

    def draw_tracks(self):
        if not self.p:
            return
        w = self.total_w
        self.header.create_rectangle(0, 0, self.HEADER_W, self.total_h, fill=PANEL, outline="")
        for i, t in enumerate(self.p.tracks):
            y = i * self.ROW_H
            sel = i == self.selected
            hbg = PANEL2 if sel else PANEL
            col = target_color(t.target)
            self.header.create_rectangle(0, y, self.HEADER_W, y + self.ROW_H,
                                         fill=hbg, outline=LINE)
            self.header.create_rectangle(0, y, 4, y + self.ROW_H, fill=col, outline="")
            self.header.create_text(12, y + 5, text=f"{t.index:02d}", fill=DIM,
                                    anchor="nw", font=("Consolas", 9))
            self.header.create_text(42, y + 4, text=t.name[:24], fill=TEXT,
                                    anchor="nw", font=("Segoe UI", 9, "bold"))
            self.header.create_text(42, y + 22,
                                    text=f"CH {','.join(map(str, sorted(t.chans))):<7}  {T2L.get(t.target,'OFF')}",
                                    fill=CYAN if t.target else DIMMER,
                                    anchor="nw", font=("Consolas", 8))
            self.header.create_rectangle(self.HEADER_W - 60, y + 8,
                                         self.HEADER_W - 42, y + 24,
                                         fill=RED if t.mute else PANEL, outline=LINE)
            self.header.create_text(self.HEADER_W - 51, y + 16, text="M",
                                    fill=BG if t.mute else DIM, font=("Consolas", 8))
            self.header.create_rectangle(self.HEADER_W - 38, y + 8,
                                         self.HEADER_W - 20, y + 24,
                                         fill=GOLD if t.solo else PANEL, outline=LINE)
            self.header.create_text(self.HEADER_W - 29, y + 16, text="S",
                                    fill=BG if t.solo else DIM, font=("Consolas", 8))

            self.timeline.create_rectangle(0, y, w, y + self.ROW_H,
                                           fill=BG if i % 2 == 0 else "#0B0E18", outline="")
            self.timeline.create_line(0, y + self.ROW_H - 1, w, y + self.ROW_H - 1, fill=LINE)
            self.draw_grid(y)
            for (s, e, notes) in t.clips:
                # Split the clip at override boundaries. Each part is drawn in
                # the target colour itself, not as a translucent overlay.
                cuts = {s, e}
                for a, b, _target in t.overrides:
                    if s < a < e:
                        cuts.add(a)
                    if s < b < e:
                        cuts.add(b)
                cuts = sorted(cuts)
                for ci in range(len(cuts) - 1):
                    a, b = cuts[ci], cuts[ci + 1]
                    if b <= a:
                        continue
                    mid = (a + b) // 2
                    tgt = self.p.target_at(t, mid)
                    oc = target_color(tgt)
                    x1 = self.p.sec(a) * self.PPS + 8
                    x2 = max(x1 + 3, self.p.sec(b) * self.PPS + 8)
                    self.timeline.create_rectangle(x1, y + 6, x2, y + self.ROW_H - 6,
                                                   fill=oc, outline=TEXT)
                    part = [n for n in notes if n[0] < b and n[1] > a]
                    if part:
                        lo = min(n[2] for n in part)
                        hi = max(n[2] for n in part)
                        span = max(1, hi - lo)
                        for ns, ne, n in part[:240]:
                            nx1 = self.p.sec(max(ns, a)) * self.PPS + 8
                            nx2 = max(nx1 + 1, self.p.sec(min(ne, b)) * self.PPS + 8)
                            ny = y + self.ROW_H - 9 - int((n - lo) * (self.ROW_H - 18) / span)
                            self.timeline.create_line(nx1, ny, nx2, ny, fill=TEXT)
                    self.timeline.create_text(x1 + 4, y + 7,
                                              text=T2L.get(tgt, "OFF"),
                                              fill=BG, anchor="nw", font=("Consolas", 8))
            if i == self.selected:
                self.timeline.create_rectangle(0, y, w, y + self.ROW_H,
                                               outline=GOLD, width=1)

    def draw_grid(self, y):
        if not self.p:
            return
        tpb = self.p.tpb
        end = max((t.end for t in self.p.tracks), default=0)
        for tick in range(0, end + tpb, tpb):
            x = self.p.sec(tick) * self.PPS + 8
            self.timeline.create_line(x, y, x, y + self.ROW_H,
                                      fill="#171D30" if (tick // tpb) % 4 else LINE)

    def draw_range(self):
        if self.range_start is None or self.range_end is None or not self.p:
            return
        a, b = sorted((self.range_start, self.range_end))
        x1 = self.p.sec(a) * self.PPS + 8
        x2 = self.p.sec(b) * self.PPS + 8
        y1 = self.range_track * self.ROW_H
        self.timeline.create_rectangle(x1, y1 + 2, x2, y1 + self.ROW_H - 2,
                                       outline=GOLD, width=2, dash=(4, 3), tags="range")

    def tick_at_x(self, x):
        sec = max(0.0, (x - 8) / self.PPS)
        return self.p.tick_at_seconds(sec) if self.p else 0

    def clear_range(self):
        self.range_start = self.range_end = None
        self.drag_start = None
        self.redraw()

    def on_tl_press(self, e):
        if not self.p:
            return
        y = self.timeline.canvasy(e.y)
        self.range_track = max(0, min(len(self.p.tracks) - 1, int(y // self.ROW_H)))
        self.select_track(self.range_track)
        self.drag_start = self.tick_at_x(self.timeline.canvasx(e.x))
        self.range_start = self.range_end = self.drag_start

    def on_tl_drag(self, e):
        if self.drag_start is None:
            return
        tick = self.tick_at_x(self.timeline.canvasx(e.x))
        self.range_start = min(self.drag_start, tick)
        self.range_end = max(self.drag_start, tick)
        self.redraw()

    def on_tl_release(self, e):
        if self.drag_start is None:
            return
        if self.range_end is None or abs(self.range_end - self.range_start) < self.p.tpb // 8:
            self.range_start = self.range_end = None
        self.drag_start = None
        self.redraw()

    def on_header_right(self, e):
        if not self.p:
            return
        y = self.header.canvasy(e.y)
        i = max(0, min(len(self.p.tracks) - 1, int(y // self.ROW_H)))
        self.select_track(i)
        self.context_menu(i, e.x_root, e.y_root, range_mode=False)

    def on_tl_right(self, e):
        if not self.p:
            return
        y = self.timeline.canvasy(e.y)
        i = max(0, min(len(self.p.tracks) - 1, int(y // self.ROW_H)))
        self.select_track(i)
        self.range_track = i
        if self.range_start is None:
            tick = self.tick_at_x(self.timeline.canvasx(e.x))
            for (s0, e0, _notes) in self.p.tracks[i].clips:
                if s0 <= tick < e0:
                    self.range_start, self.range_end = s0, e0
                    break
        self.context_menu(i, e.x_root, e.y_root,
                          range_mode=(self.range_start is not None))

    def context_menu(self, track_i, x, y, range_mode):
        m = tk.Menu(self.r, tearoff=0, bg=PANEL, fg=TEXT,
                    activebackground=PANEL2, activeforeground=WHITE)
        if range_mode:
            a, b = sorted((self.range_start, self.range_end or self.range_start))
            for label, target in TARGETS:
                m.add_command(label=f"RANGE {a}..{b} -> {label}", command=lambda t=target: self.assign_range(t))
            m.add_separator()
        for label, target in TARGETS:
            m.add_command(label=f"TRACK -> {label}", command=lambda t=target: self.assign_track(t))
        m.add_separator()
        m.add_command(label="MUTE", command=lambda: self.toggle_mute(track_i))
        m.add_command(label="SOLO", command=lambda: self.toggle_solo(track_i))
        m.add_separator()
        m.add_command(label="SAVE AS...", command=self.save_as)
        m.tk_popup(x, y)

    def assign_range(self, target):
        if not self.p or self.range_start is None or self.range_end is None:
            return
        a, b = sorted((self.range_start, self.range_end))
        t = self.p.tracks[self.range_track]
        t.overrides.append((a, b, target))
        self.range_start = self.range_end = None
        self.redraw()
        self.status.set(f"RANGE {t.name} {a}..{b} -> {T2L.get(target, 'OFF')}")

    def assign_track(self, target):
        t = self.selected_track()
        if not t:
            return
        t.target = target
        self.target.set(T2L.get(target, "OFF"))
        self.redraw()
        self.status.set(f"TRACK {t.name} -> {T2L.get(target, 'OFF')}")

    def toggle_mute(self, i):
        t = self.p.tracks[i]
        t.mute = not t.mute
        self.redraw()

    def toggle_solo(self, i):
        t = self.p.tracks[i]
        t.solo = not t.solo
        self.redraw()

    def save_as(self):
        if not self.p:
            return
        path = filedialog.asksaveasfilename(defaultextension=".mid",
                                            filetypes=[("MIDI", "*.mid"), ("All", "*.*")])
        if not path:
            return
        self.save_to(path)

    def save(self):
        if not self.p:
            return
        self.save_to(self.p.path)

    def save_to(self, path):
        try:
            self.p.save(path)
            self.status.set("SAVED " + path)
        except Exception as e:
            messagebox.showerror("Save failed", str(e))

    def draw_playhead(self):
        self.timeline.delete("playhead")
        self.ruler.delete("playhead")
        if not self.p:
            return
        elapsed = self.elapsed()
        x = elapsed * self.PPS + 8
        self.timeline.create_line(x, 0, x, self.total_h, fill=RED, width=1, tags="playhead")
        self.ruler.create_line(x, 0, x, self.RULER_H, fill=RED, width=1, tags="playhead")

    def elapsed(self):
        if self.thread and self.thread.is_alive() and self.play_start:
            return max(0.0, min(self.p.duration() if self.p else 0,
                                time.monotonic() - self.play_start))
        return 0.0

    def tick(self):
        e = self.elapsed()
        self.timevar.set(f"{int(e//60):02d}:{e%60:06.3f}")
        if self.p:
            self.draw_playhead()
            if self.thread and self.thread.is_alive():
                total = max(1, self.total_w)
                x = e * self.PPS + 8
                if x > self.timeline.canvasx(0) + self.timeline.winfo_width() - 80:
                    self.timeline.xview_moveto(max(0, (x - 80) / total))
                    self.ruler.xview_moveto(max(0, (x - 80) / total))
        self.r.after(30, self.tick)

    # --------------------------------------------------------------- playback
    def alloff(self):
        if not self.out:
            return
        for ch in range(16):
            try:
                self.out.send(mido.Message("control_change", control=123, value=0, channel=ch))
                self.out.send(mido.Message("control_change", control=120, value=0, channel=ch))
            except Exception:
                pass

    def stop(self):
        self.stop_ev.set()
        self.thread = None
        self.play_start = 0.0
        self.alloff()
        self.status.set("STOPPED")
        self.draw_playhead()

    def play(self):
        if not self.p:
            messagebox.showinfo("MIDI", "Import a .mid first")
            return
        if not self.out:
            self.connect()
        if not self.out:
            return
        ev = self.p.events()
        if not ev:
            messagebox.showwarning("MIDI", "No mapped tracks")
            return
        self.stop()
        self.stop_ev.clear()
        self.stream_clear()
        self.play_start = time.monotonic()
        self.status.set("PLAYING")
        self.thread = threading.Thread(target=self.run, args=(ev,), daemon=True)
        self.thread.start()

    def run(self, ev):
        t0 = self.play_start
        try:
            for sec, ti, m in ev:
                wait = t0 + sec - time.monotonic()
                if wait > 0 and self.stop_ev.wait(wait):
                    return
                if self.stop_ev.is_set():
                    return
                self.out.send(m)
                self.stream_event(ti, m)
            self.status.set("DONE")
        except Exception as e:
            self.status.set("MIDI ERROR")
            self.sq.put(f"[PLAY ERROR] {e}\n")
        finally:
            self.alloff()
            self.play_start = 0.0

    def close(self):
        self.stop()
        if self.out:
            try:
                self.out.close()
            except Exception:
                pass
        self.r.destroy()


def main():
    r = tk.Tk()
    App(r)
    r.mainloop()


if __name__ == "__main__":
    main()
