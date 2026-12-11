#!/usr/bin/env python3
"""OPNA Studio Cardputer MIDI host.

Retro OPNA Studio UI. Imports standard/project .mid, maps each source track to
FM1-6 / SSG1-3 / DRM (or OFF), and streams it to the USB-MIDI composite device.
"""
import queue, threading, time, tkinter as tk
from dataclasses import dataclass, field
from tkinter import filedialog, messagebox, ttk
import mido

BG="#101826"; BG2="#182438"; PANEL="#202e42"; PANEL2="#2c3e56"; LINE="#465a72"
TEXT="#d8dce8"; DIM="#98a4b8"; DIMMER="#687688"; GOLD="#e0b060"; CYAN="#70b8c8"; WHITE="#f0f0e8"
TARGETS=[("OFF",0),("FM1",1),("FM2",2),("FM3",3),("FM4",4),("FM5",5),("FM6",6),
         ("SSG1",7),("SSG2",8),("SSG3",9),("DRM",10)]
T2L={v:k for k,v in TARGETS}; L2T=dict(TARGETS)

@dataclass
class Track:
    index:int; name:str
    msgs:list=field(default_factory=list)
    chans:set=field(default_factory=set)
    notes:int=0; end:int=0; target:int=0; mute:bool=False; solo:bool=False

class Project:
    def __init__(self,path):
        self.mf=mido.MidiFile(path); self.tpb=self.mf.ticks_per_beat
        self.tracks=[]; self.tempos=[(0,500000)]; self._load()
    def _load(self):
        ts=[]
        for i,tr in enumerate(self.mf.tracks):
            name=f"Track {i+1}"; tick=0; msgs=[]; chans=set(); notes=0
            for m in tr:
                tick+=m.time
                if m.is_meta:
                    if m.type=="track_name" and str(m.name).strip(): name=str(m.name).strip()
                    elif m.type=="set_tempo": ts.append((tick,m.tempo))
                    continue
                if not hasattr(m,"channel"): continue
                msgs.append((tick,m)); chans.add(m.channel+1)
                if m.type=="note_on" and m.velocity: notes+=1
            if msgs: self.tracks.append(Track(i+1,name,msgs,chans,notes,tick))
        d={}
        for t,v in [(0,500000)]+sorted(ts): d[t]=v
        self.tempos=sorted(d.items()); self.auto()
    def tempo(self,tick):
        v=500000
        for t,x in self.tempos:
            if t>tick: break
            v=x
        return v
    def sec(self,tick): return mido.tick2second(tick,self.tpb,self.tempo(tick))
    def duration(self): return self.sec(max((t.end for t in self.tracks),default=0))
    def auto(self):
        used=set()
        for t in self.tracks:
            t.mute=False; t.solo=False
            if 10 in t.chans: t.target=10; continue
            c=0
            for ch in sorted(t.chans):
                if 1<=ch<=9 and ch not in used: c=ch; break
            if not c:
                for ch in range(1,10):
                    if ch not in used: c=ch; break
            t.target=c
            if c: used.add(c)
    def active(self,t):
        solo=any(x.solo for x in self.tracks)
        return not t.mute and (not solo or t.solo) and t.target!=0
    def events(self):
        ev=[]
        for i,t in enumerate(self.tracks):
            if not self.active(t): continue
            for tick,m in t.msgs:
                if m.type in ("note_on","note_off","polytouch","control_change",
                              "program_change","aftertouch","pitchwheel"):
                    ev.append((self.sec(tick),i,m.copy(channel=t.target-1)))
        return sorted(ev,key=lambda x:(x[0],x[1]))

class App:
    def __init__(self,r):
        self.r=r; r.title("OPNA STUDIO // MIDI HOST"); r.geometry("1120x680")
        r.configure(bg=BG); r.minsize(900,560)
        self.p=None; self.out=None; self.stop_ev=threading.Event(); self.thread=None
        self.sq=queue.Queue()
        self.port=tk.StringVar(); self.target=tk.StringVar(); self.mute=tk.BooleanVar(); self.solo=tk.BooleanVar()
        self.status=tk.StringVar(value="IMPORT A MIDI FILE")
        self._style(); self._ui(); self.refresh(); r.after(50,self.poll_stream)
    def _style(self):
        s=ttk.Style()
        try: s.theme_use("clam")
        except tk.TclError: pass
        s.configure(".",background=BG,foreground=TEXT,fieldbackground=PANEL,bordercolor=LINE)
        s.configure("TButton",background=PANEL,foreground=TEXT,bordercolor=LINE,padding=(8,4))
        s.map("TButton",background=[("active",PANEL2)],foreground=[("active",WHITE)])
        s.configure("TCombobox",fieldbackground=PANEL,background=PANEL,foreground=TEXT,arrowcolor=GOLD)
        s.configure("Treeview",background=BG,fieldbackground=BG,foreground=TEXT,rowheight=23,bordercolor=LINE)
        s.configure("Treeview.Heading",background=PANEL2,foreground=GOLD,bordercolor=LINE)
        s.map("Treeview",background=[("selected",PANEL2)],foreground=[("selected",WHITE)])
    def _ui(self):
        top=tk.Frame(self.r,bg=PANEL); top.pack(fill="x")
        tk.Label(top,text="OPNA STUDIO",bg=PANEL,fg=GOLD,font=("Consolas",18,"bold")).pack(side="left",padx=12,pady=8)
        tk.Label(top,text="// MIDI HOST",bg=PANEL,fg=CYAN,font=("Consolas",13)).pack(side="left",pady=10)
        tk.Frame(self.r,bg=GOLD,height=2).pack(fill="x")
        bar=tk.Frame(self.r,bg=BG); bar.pack(fill="x",padx=8,pady=7)
        tk.Label(bar,text="MIDI",bg=BG,fg=DIM).pack(side="left")
        self.port_box=ttk.Combobox(bar,textvariable=self.port,width=28,state="readonly"); self.port_box.pack(side="left",padx=4)
        ttk.Button(bar,text="REFRESH",command=self.refresh).pack(side="left",padx=3)
        ttk.Button(bar,text="CONNECT",command=self.connect).pack(side="left",padx=3)
        ttk.Button(bar,text="IMPORT MIDI",command=self.import_file).pack(side="left",padx=(14,3))
        ttk.Button(bar,text="AUTO MAP",command=self.auto).pack(side="left",padx=3)
        ttk.Button(bar,text="PLAY",command=self.play).pack(side="left",padx=3)
        ttk.Button(bar,text="STOP",command=self.stop).pack(side="left",padx=3)
        ttk.Button(bar,text="ALL OFF",command=self.alloff).pack(side="left",padx=3)
        tf=tk.Frame(self.r,bg=BG); tf.pack(fill="both",expand=True,padx=8,pady=4)
        cols=("n","name","ch","notes","target","m","s")
        self.tree=ttk.Treeview(tf,columns=cols,show="headings",selectmode="browse")
        for c,text,w in [("n","#",38),("name","TRACK",430),("ch","CH",90),("notes","NOTES",65),
                         ("target","TARGET",85),("m","M",32),("s","S",32)]:
            self.tree.heading(c,text=text)
            self.tree.column(c,width=w,anchor="w" if c=="name" else "center")
        self.tree.tag_configure("m",foreground=DIMMER); self.tree.tag_configure("s",foreground=GOLD)
        vs=ttk.Scrollbar(tf,orient="vertical",command=self.tree.yview); self.tree.configure(yscrollcommand=vs.set)
        self.tree.grid(row=0,column=0,sticky="nsew"); vs.grid(row=0,column=1,sticky="ns")
        tf.rowconfigure(0,weight=1); tf.columnconfigure(0,weight=1)
        self.tree.bind("<<TreeviewSelect>>",self.select)
        ed=tk.Frame(self.r,bg=PANEL,padx=8,pady=7); ed.pack(fill="x",padx=8,pady=(0,4))
        tk.Label(ed,text="TARGET",bg=PANEL,fg=DIM).pack(side="left")
        ttk.Combobox(ed,textvariable=self.target,values=[x[0] for x in TARGETS],width=8,state="readonly").pack(side="left",padx=5)
        tk.Checkbutton(ed,text="MUTE",variable=self.mute,bg=PANEL,fg=TEXT,selectcolor=PANEL2,activebackground=PANEL).pack(side="left",padx=6)
        tk.Checkbutton(ed,text="SOLO",variable=self.solo,bg=PANEL,fg=TEXT,selectcolor=PANEL2,activebackground=PANEL).pack(side="left",padx=2)
        ttk.Button(ed,text="APPLY",command=self.apply).pack(side="right")
        tk.Label(self.r,textvariable=self.status,bg=BG,fg=CYAN,anchor="w",font=("Consolas",9)).pack(fill="x",padx=8,pady=(0,2))
        tk.Label(self.r,text="PLAYBACK STREAM  //  SOURCE TRACK -> BOARD TARGET",bg=BG,fg=GOLD,font=("Consolas",10,"bold")).pack(anchor="w",padx=8)
        self.stream=tk.Text(self.r,bg=BG2,fg=TEXT,relief=tk.FLAT,borderwidth=0,wrap="none",height=9,font=("Consolas",9),state="disabled")
        self.stream.pack(fill="x",padx=8,pady=(2,6))
    def refresh(self):
        names=mido.get_output_names()
        self.port_box["values"]=names
        if names and not self.port.get():
            self.port.set(next((n for n in names if "OPNA Studio MIDI" in n),names[0]))
    def connect(self):
        if self.out:
            try: self.out.close()
            except Exception: pass
        self.out=None
        try:
            if self.port.get(): self.out=mido.open_output(self.port.get())
            self.status.set("CONNECTED "+self.port.get())
        except Exception as e: messagebox.showerror("Connect failed",str(e))
    def import_file(self):
        p=filedialog.askopenfilename(filetypes=[("MIDI","*.mid *.midi *.MID *.MIDI"),("All","*.*")])
        if not p: return
        try:
            self.stop(); self.p=Project(p); self.fill(); self.stream_clear()
            self.status.set(f"{p.split('/')[-1]}  {len(self.p.tracks)} tracks  {self.p.duration():.1f}s")
        except Exception as e: messagebox.showerror("MIDI import failed",str(e))
    def fill(self):
        self.tree.delete(*self.tree.get_children())
        if not self.p: return
        for i,t in enumerate(self.p.tracks):
            tag=("m",) if t.mute else (("s",) if t.solo else ())
            self.tree.insert("","end",iid=str(i),values=(t.index,t.name,",".join(map(str,sorted(t.chans))),
                             t.notes,T2L.get(t.target,"OFF"),"M" if t.mute else "","S" if t.solo else ""),tags=tag)
        kids=self.tree.get_children()
        if kids: self.tree.selection_set(kids[0]); self.select()
    def selected(self):
        s=self.tree.selection()
        try: return self.p.tracks[int(s[0])] if s and self.p else None
        except Exception: return None
    def select(self,_=None):
        t=self.selected()
        if t: self.target.set(T2L.get(t.target,"OFF")); self.mute.set(t.mute); self.solo.set(t.solo)
    def apply(self):
        t=self.selected()
        if not t: return
        keep=str(self.p.tracks.index(t))
        t.target=L2T.get(self.target.get(),0); t.mute=self.mute.get(); t.solo=self.solo.get()
        self.fill()
        if self.tree.exists(keep):
            self.tree.selection_set(keep); self.tree.focus(keep); self.select()
        self.status.set(f"MAP Track {t.index} -> {self.target.get()}")
    def auto(self):
        if self.p: self.p.auto(); self.fill(); self.status.set("AUTO MAP")
    def alloff(self):
        if not self.out: return
        if self.out:
            for ch in range(16):
                try:
                    self.out.send(mido.Message("control_change",control=123,value=0,channel=ch))
                    self.out.send(mido.Message("control_change",control=120,value=0,channel=ch))
                except Exception: pass
    def stop(self):
        self.stop_ev.set(); self.alloff(); self.status.set("STOPPED")
    def play(self):
        if not self.p: messagebox.showinfo("MIDI","Import a .mid first"); return
        if not self.out: self.connect()
        if not self.out: return
        ev=self.p.events()
        if not ev: messagebox.showwarning("MIDI","No mapped tracks"); return
        self.stop(); self.stop_ev.clear(); self.stream_clear(); self.status.set("PLAYING")
        self.thread=threading.Thread(target=self.run,args=(ev,),daemon=True); self.thread.start()
    def run(self,ev):
        t0=time.monotonic()
        try:
            for sec,ev_ti,m in ev:
                wait=t0+sec-time.monotonic()
                if wait>0 and self.stop_ev.wait(wait): return
                if self.stop_ev.is_set(): return
                self.out.send(m)
                self.stream_event(ev_ti, m)
            self.status.set("DONE")
        except Exception:
            self.status.set("MIDI ERROR")
        finally:
            self.alloff()

    def note_name(self,n):
        names=("C","C#","D","D#","E","F","F#","G","G#","A","A#","B")
        return f"{names[n%12]}{n//12-1}"

    def stream_event(self,ti,m):
        if not self.p or ti>=len(self.p.tracks): return
        t=self.p.tracks[ti]
        typ=m.type
        if typ=="note_on" and m.velocity: what=f"NOTE ON  {self.note_name(m.note)} V{m.velocity}"
        elif typ=="note_off" or (typ=="note_on" and not m.velocity): what=f"NOTE OFF {self.note_name(m.note)}"
        elif typ=="program_change": what=f"PROGRAM  {m.program}"
        elif typ=="control_change": what=f"CC {m.control}={m.value}"
        elif typ=="pitchwheel": what=f"PITCH {m.pitch}"
        elif typ=="aftertouch": what=f"AFTERTOUCH {m.value}"
        elif typ=="polytouch": what=f"POLY {self.note_name(m.note)} {m.value}"
        else: what=typ.upper()
        target=T2L.get(t.target,"OFF")
        self.sq.put(f"TRK{t.index:02d} {target:<4} CH{m.channel+1:<2} {what}\n")
    def stream_clear(self):
        self.stream.configure(state="normal"); self.stream.delete("1.0","end"); self.stream.configure(state="disabled")
    def write_stream(self,text):
        self.stream.configure(state="normal"); self.stream.insert("end",text)
        lines=int(self.stream.index("end-1c").split(".")[0])
        if lines>400: self.stream.delete("1.0",f"{lines-400}.0")
        self.stream.see("end"); self.stream.configure(state="disabled")
    def poll_stream(self):
        try:
            while True: self.write_stream(self.sq.get_nowait())
        except queue.Empty: pass
        self.r.after(50,self.poll_stream)

def main():
    r=tk.Tk(); App(r); r.mainloop()
if __name__=="__main__": main()
