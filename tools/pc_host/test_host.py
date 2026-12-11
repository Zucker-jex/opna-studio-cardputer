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

        # Type-0 multi-channel file must split into one track per channel
        mf0 = mido.MidiFile(type=0, ticks_per_beat=480)
        tr0 = mido.MidiTrack(); mf0.tracks.append(tr0)
        tr0.append(mido.Message("note_on", note=60, velocity=90, channel=0, time=0))
        tr0.append(mido.Message("note_off", note=60, velocity=0, channel=0, time=240))
        tr0.append(mido.Message("note_on", note=36, velocity=90, channel=9, time=0))
        tr0.append(mido.Message("note_off", note=36, velocity=0, channel=9, time=240))
        fd0, path0 = tempfile.mkstemp(suffix=".mid"); os.close(fd0)
        mf0.save(path0)
        p0 = Project(path0)
        assert len(p0.tracks) == 2
        assert T2L[p0.tracks[0].target] == "FM1"
        assert T2L[p0.tracks[1].target] == "DRM"
        os.unlink(path0)
        print("type0_split OK")

        # segment override: note-on and note-off must stay on the same channel
        p.tracks[0].solo = False
        p.tracks[0].overrides.append((0, 240, 6))
        saved = path + ".edited.mid"
        p.save(saved)
        q = Project(saved)
        first = q.tracks[0]
        assert sorted(first.chans) == [6], first.chans
        assert all(m.channel == 5 for _, m in first.msgs
                   if m.type == "note_on"), "segment note channel"
        print("host model tests OK")
        try: os.unlink(saved)
        except OSError: pass
    finally:
        try: os.unlink(path)
        except OSError: pass


if __name__ == "__main__":
    main()
