# Content pipeline tools

Sprite work needs Pillow; audio does not.

## One loudness convention

`tools/audio_tools.py` scales mono samples to target RMS dBFS over every sample, silence included. Peak above 0.92 scales back and report names actual RMS/peak.

```python
from audio_tools import write_wav
report = write_wav("resources/audio/step.wav", samples, 22050, rms_db=-20)
```

Moving peak-normalized sounds changes levels: pick `rms_db` per sound and listen once. Empty, silent, and non-finite input fails.

## Sprite dimensions and cutouts

`dims` reads PNG aspects for headless builds; naming indexing source makes order drift fail.

```sh
python3 tools/sprite_tools.py dims --out generated/ \
    --sprite SPRITE_ASPECT_PUMPKIN=resources/sprites/pumpkin.png \
    --order-source src/rules.h \
    --order-regex '"resources/sprites/([^"]+\.png)"'
```

Directory `--out` gets `sprite_dims.h` inside. `cut` flood-fills corners so enclosed white stays, drops fringe, zeroes transparent RGB against halos, and trims.

```sh
python3 tools/sprite_tools.py cut generated.png sprites/pumpkin.png --max-width 640
```
