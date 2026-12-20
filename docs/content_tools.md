# Content pipeline tools

Two small Python tools for the art and audio a game generates rather
than records. Sprite work needs Pillow; audio doesn't.

## One loudness convention

`tools/audio_tools.py` holds the only `write_wav`. It scales mono
samples to a target RMS in dBFS, measured over every sample handed
in, silence included. If the peak would pass 0.92 of full scale it
scales back down and says so in the report, which names the RMS and
peak that actually landed on disk.

```python
from audio_tools import write_wav
report = write_wav("resources/audio/step.wav", samples, 22050, rms_db=-20)
```

Cartographer had fourteen of these. Eight clipped whatever the caller
scaled, five normalized to a peak of 0.85 or 0.6, and one used RMS
with a ceiling, which is the one that survived. Peak level doesn't
say how loud a footstep sounds next to a quack, and a clip hides a
generator that went wrong. Moving a peak-normalized script over will
change its levels, so pick `rms_db` per sound and listen once. Empty,
silent, and non-finite input fails instead of writing a file a game
would ship.

## Sprite dimensions and cutouts

`tools/sprite_tools.py dims` writes a header of sprite aspects read
from the PNGs, because a headless build that never loads a texture
still has to clamp wide art to the screen, and hand-copied aspects
rot. Naming the source that indexes the sprites makes order drift a
build failure rather than a wrong character on screen.

```sh
python3 tools/sprite_tools.py dims --out generated/ \
    --sprite SPRITE_ASPECT_PUMPKIN=resources/sprites/pumpkin.png \
    --order-source src/rules.h \
    --order-regex '"resources/sprites/([^"]+\.png)"'
```

A directory `--out` gets `sprite_dims.h` inside it, since Zig hands a
system command its output directory while make passes the file.

`cut` turns opaque near-white generations into transparent PNGs. The
fill starts at the corners, so white enclosed by an outline stays
put. It then drops the anti-aliased fringe, zeroes RGB under the
transparency so bilinear sampling doesn't halo, and trims to content.

```sh
python3 tools/sprite_tools.py cut generated.png sprites/pumpkin.png --max-width 640
```
