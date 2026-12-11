# OPNA Studio Cardputer PC Host

USB composite device exposes two interfaces:

```text
OPNA Studio MIDI
OPNA Studio Console
```

Install:

```bash
python -m pip install -r requirements.txt
python opna_host.py
```

The host is a transport/synth diagnostic:

- select the MIDI output and CDC console;
- send notes from the PC keyboard;
- send test note / all-notes-off;
- see the board's CDC logs.

The firmware currently logs incoming MIDI events. Sound 
