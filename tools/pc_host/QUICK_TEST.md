# Quick MIDI test

```bash
cd tools/pc_host
python -m pip install -r requirements.txt
python quick_test.py
```

Optional:

```bash
python quick_test.py --list
python quick_test.py -p "OPNA" -s COM9
```

Expected:

- CH1–6: six different FM patches;
- CH7–9: three clean SSG voices;
- CH10: BD, SD, HH, TOM, TOP, RIM;
- final CC123/120 silences everything.
