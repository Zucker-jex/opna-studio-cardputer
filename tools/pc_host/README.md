# OPNA Studio Cardputer PC Host

## Main host

`opna_studio_host.py` is the track-mapping host, styled after the OPNA Studio
firmware palette (dark navy, gold/cyan pixel UI).

```bash
cd tools/pc_host
python -m pip install -r requirements.txt
python opna_studio_host.py
```

Workflow:

1. Select `OPNA Studio MIDI` and press `CONNECT`.
2. Press `IMPORT MIDI` and open a standard `.mid`/`.midi`, or a file generated
   by this project.
3. Every source track is listed with its source MIDI channels and note count.
4. Select a track, choose a target:

```text
OFF   FM1 FM2 FM3 FM4 FM5 FM6   SSG1 SSG2 SSG3   DRM
```

5. `APPLY` stores that mapping.
6. `MUTE` / `SOLO` choose which tracks play.
7. `AUTO MAP` distributes tracks across the ten board channels.
8. `PLAY` streams the mapped tracks to USB-MIDI; `STOP` and `ALL OFF` silence
   the board.

The bottom `PLAYBACK STREAM` pane shows every event as source track, target,
source channel and note/CC data, so each mapped track's stream is visible.

Standard MIDI files with more tracks than the board are supported: extra
tracks default to `OFF`, and the user explicitly maps or solos the tracks they
want. Multiple tracks can share a target if desired.

## Diagnostic host

`opna_host.py` is the older simple MIDI/CDC diagnostic.

`quick_test.py` is the automated firmware regression test.

## Dependencies

```text
mido
python-rtmidi
pyserial
```

## Model test

```bash
python test_host.py
```

Checks import, auto mapping, overflow-to-OFF, remap channel rewrite, and solo.
