# OPNA Studio Cardputer PC Host

## Main host

`opna_studio_host.py` is a DAW-style arrangement host using the exact OPNA
Studio P2 palette: dark navy background, gold transport, cyan/green accents,
track colours from DESIGN.md.

```bash
cd tools/pc_host
python -m pip install -r requirements.txt
python opna_studio_host.py
```

Workflow:

1. Select `OPNA Studio MIDI` and press `CONNECT`.
2. Press `IMPORT MIDI` and open a standard `.mid`/`.midi`, or a file generated
   by this project.
3. Every source track is listed in the left track header and drawn as a
   coloured clip on the timeline; the ruler and playhead follow transport.
4. Select a track, choose a target:

```text
OFF   FM1 FM2 FM3 FM4 FM5 FM6   SSG1 SSG2 SSG3   DRM
```

5. `APPLY` stores that mapping; `MUTE` / `SOLO` choose what plays.
6. `AUTO MAP` distributes tracks across the ten board channels.
7. Edit a section's channel:
   - drag on the timeline to select a tick range, or
   - right-click a clip to select the whole clip,
   - choose `RANGE ... -> FM1..DRM` from the context menu.
   The clip is split at the override boundaries and each part is drawn
   directly in the target colour (no translucent overlay), labelled with its
   target.
8. Right-click a track header for a whole-track target menu, MUTE/SOLO, or
   `SAVE AS...`.
9. `SAVE` writes back to the imported file; `SAVE AS` writes a new `.mid`.
   Note-on/off pairs inside a segment keep the same target even if the note
   ends outside the selected range.
10. `PLAY` streams the mapped tracks to USB-MIDI; the red playhead moves over
    the arrangement; `STOP` and `ALL OFF` silence the board.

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


## Timeline navigation

- `Alt + mouse wheel`: zoom the timeline horizontally around the pointer.
- Middle-drag: pan the whole arrangement (timeline + track headers).
- Mouse wheel over the timeline: vertical scroll.
- Track header and timeline use pixel-offset sync, so Cursor/clips/ruler stay aligned after scrolling.
- Clip/header colours follow the current target (FM1-6 / SSG1-3 / DRM); segment overrides use the override target colour.
