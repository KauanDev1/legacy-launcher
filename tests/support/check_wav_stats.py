# SPDX-License-Identifier: MIT
# ctest "wav_stats on a synthetic WAV": one second of silence, then one of a 1510 Hz sine (not a whole number of periods per 256 samples) at half scale, stereo at
# 48 kHz; runs tools/wav_stats.py on it and checks the numbers. Usage: python3 -I check_wav_stats.py <wav_stats.py>
# <scratch dir>
import math
import os
import struct
import subprocess
import sys
import wave

tool, scratch = sys.argv[1], sys.argv[2]
os.makedirs(scratch, exist_ok=True)
path = os.path.join(scratch, "tone.wav")
RATE = 48000
with wave.open(path, "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(RATE)
    frames = bytearray(RATE * 4)
    for i in range(RATE):
        v = round(16384 * math.sin(2 * math.pi * 1510 * i / RATE))
        frames += struct.pack("<hh", v, v)
    w.writeframes(bytes(frames))

out = subprocess.run([sys.executable, "-I", tool, path, "--timeline"], check=True, capture_output=True,
                     text=True).stdout.split("\n")
summary = dict(p.split("=") for p in out[0].split())
assert summary["seconds"] == "2.000", summary
assert summary["clipped"] == "0" and summary["jumps"] == "0", summary
assert abs(float(summary["peak_db"]) + 6.0) < 0.1, summary
assert abs(float(summary["rms_db"]) + 12.0) < 0.1, summary
assert abs(float(summary["silent"]) - 0.5) < 0.01, summary
assert 0.8 < float(summary["edge_ratio"]) < 1.2, summary
assert abs(float(summary["centroid"]) - 1510) < 50, summary
assert float(summary["bands"].split(",")[2]) > 0.9, summary
assert out[1].startswith("t=0.00 rms_db=-120.0"), out[1]
assert out[2].startswith("t=1.00 rms_db=-9.0"), out[2]
