#!/usr/bin/env python3
"""RMS-normalized write_wav; silence counts, peak ceiling reported."""

import math
import os
import struct
import wave

PEAK_CEILING = 0.92


def write_wav(path, samples, sample_rate, rms_db=-20.0,
              peak_ceiling=PEAK_CEILING):
    """Write mono 16-bit PCM; quieter sounds use rms_db, not clipping."""
    samples = [float(s) for s in samples]
    if not samples:
        raise ValueError(f"no samples for {path}")
    if sample_rate <= 0:
        raise ValueError("sample rate must be positive")
    if not 0 < peak_ceiling <= 1.0:
        raise ValueError("peak ceiling must be in (0, 1]")
    if any(not math.isfinite(s) for s in samples):
        raise ValueError(f"non-finite sample for {path}")
    rms = math.sqrt(sum(s * s for s in samples) / len(samples))
    if rms == 0:
        raise ValueError(f"{path} would be silence; the generator is broken")

    scale = 10.0 ** (rms_db / 20.0) / rms
    peak = max(abs(s) for s in samples) * scale
    limited = peak > peak_ceiling
    if limited:
        scale *= peak_ceiling / peak

    pcm = [max(-32767, min(32767, round(s * scale * 32767))) for s in samples]
    if not any(pcm):
        raise ValueError(f"rms_db={rms_db} quantizes {path} to silence")
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(int(sample_rate))
        wf.writeframes(b"".join(struct.pack("<h", v) for v in pcm))
    written_rms = math.sqrt(sum((v / 32767) ** 2 for v in pcm) / len(pcm))
    peak = max(abs(v) for v in pcm) / 32767
    return {"path": str(path), "seconds": len(samples) / sample_rate,
            "rms_db": 20 * math.log10(written_rms),
            "peak_db": 20 * math.log10(peak), "limited": limited}
