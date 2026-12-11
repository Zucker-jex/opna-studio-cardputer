#!/usr/bin/env python3
"""Headless checks for the PC host MIDI import/mapping model."""
import os, tempfile
import mido
from opna_studio_host import Project, T2L


def make_midi(path, tracks=12):
    mf = mido.MidiFile(ticks_per_beat=480)
    for i in range(tracks):
        tr = mido.MidiTrack(); mf.tracks.append(tr)
        tr.append(mido.MetaMessage("track_name", name=f"Part {i+1}"))
        ch = 9 if i == 9 else i % 10
        tr.append(mido.Message("program_change", program=i % 8, channel=ch, time=0))
        tr.append(mido.Message("note_on", note=60 + i, velocity=100, channel=ch, time=0))
        tr.append(mido.Message("note_off", note=60 + i, velocity=0, channel=ch, time=480))
    mf.save(path)


def main():
    fd, path = tempfile.mkstemp(suffix=".mid")
    os.close(fd)
    try:
        make_midi(path)
        p = Project(path)
        assert len(p.tracks) == 12
        assert T2L[p.tracks[0].target] == "FM1"
        assert T2L[p.tracks[9].target] == "DRM"
        assert p.tracks[11].target == 0  # overflow -> OFF by default
        # remap an overflow track and verify channel rewrite
        p.tracks[11].target = 6
        ev = [e for e in p.events() if e[1] == 11]
        assert ev and all(e[2].channel == 5 for e in ev)
        # solo one track
        for t in p.tracks:
            t.solo = False
        p.tracks[0].solo = True
        assert len(p.events()) == 3  # program, note on, note off
        print("host model tests OK")
    finally:
        try: os.unlink(path)
        except OSError: pass


if __name__ == "__main__":
    main()
