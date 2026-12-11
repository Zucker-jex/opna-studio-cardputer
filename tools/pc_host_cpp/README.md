# OPNA Studio Cardputer MIDI Host (C++)

Native Win32/GDI version of the DAW-style host. It uses the same P2 palette
and is intended for lower UI overhead than the Python/Tk version.

## Build

```bat
build.bat
```

or:

```bat
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build
```

Output: `opna_studio_host_cpp.exe` (statically linked; no MinGW DLLs needed).

## Scheme B: register stream

In PMD mode, `OUTPUT: LOCAL` can be changed to a board COM port. The host then
keeps rendering the PMD driver silently, captures every OPNA register write and
sends binary frames over USB CDC. The firmware's `remote_opna` applies the
registers to its own OPNA and renders them to I2S. `STOP` / pause / panic send
the matching control frames. The PMD panel also shows the outgoing register log
(`REGISTER OUT`), and the board displays a 64-bin spectrum plus its received
register stream.

## PMD playback

`IMPORT PMD` (or a `.M` / `.PMD` command-line argument) loads a PMD song into
the host. It uses the same `pmd_core` driver as the firmware, renders through
the local OPNA engine and plays directly through `waveOut`, with no MIDI device.
`PLAY` / `PAUSE` / `STOP` control the PMD transport; the embedded Shift-JIS
title is converted to Unicode for display, and the PMD panel shows a live
22-channel spectrum/peak meter.

## Local OPNA synth

The default MIDI device is `LOCAL OPNA SYNTH`. It links the same OPNA core,
patches (`components/studio/patches.c`), note tables and rhythm samples used by
the firmware, renders at 55 466 Hz and resamples to 48 kHz through `waveOut`.
No USB MIDI device is required for preview or composition playback.

BPM is adjusted with `BPM-` / `BPM+`; changes restart the scheduler at the
current playhead and are written into the MIDI tempo track on save.

## Threading

The MIDI scheduler and MIDI output run in a dedicated worker thread. UI drawing,
scrolling and zooming do not run MIDI scheduling; they only publish commands and
read a playback position snapshot. Pause/seek invalidate the old generation
instead of joining the worker from the UI thread.

## Live changes

While PLAYING, MUTE / SOLO / TARGET / segment routing / AUTO MAP / PROGRAM
changes take effect immediately: the scheduler is rebuilt from the current
playhead with the new routing, and active notes are re-triggered on the new
target. Each track can use `FILE` program changes or a fixed `PROGRAM 0..7`
from the toolbar / context menu; the override is written by SAVE/SAVE AS.

## Controls

- `IMPORT MIDI` / `SAVE` / `SAVE AS`;
- `AUTO MAP`;
- left click a track header to select; click M/S boxes;
- right-click a track header or clip for target routing;
- drag on the timeline to select a range; right-click for `RANGE -> ...`;
- `Alt + wheel`: horizontal zoom;
- `Ctrl + wheel`: vertical zoom;
- middle-drag: pan the arrangement;
- `PLAY` / `PAUSE` / `STOP` / `ALL OFF`;
- click the BPM field and type 30–300, or use `BPM-` / `BPM+`; changes restart playback at the current position;
- click the time ruler to seek; while playing it continues from the new point,
  while paused/stopped it only moves the playhead (press Space/PLAY to start);
- `Space`: play/pause;
- `Home` / `End`: seek start/end;
- `Left` / `Right`: seek ±5 s;
- `Up` / `Down`: select track;
- `Ctrl+O`, `Ctrl+S`, `Ctrl+Shift+S`, `Ctrl+A`;
- `M` mute selected, `S` solo selected, `Esc` stop;
- MIDI device popup in the toolbar.

Segment overrides are saved as channel changes in the exported MIDI. Note-on
and note-off pairs keep the same target channel.
