#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure a WAV file (the game's --audio-wav) without anyone listening to it.

Usage: python3 -I tools/wav_stats.py <file.wav> [--from S] [--to S] [--timeline [STEP]]

16-bit PCM only. Prints one summary line:
  seconds, peak and RMS (dBFS), clipped (samples at full scale), silent (share of 10 ms blocks below -60 dBFS),
  jumps (sample-to-sample steps over half of full scale), edge_ratio (mean step across the 256-sample frame
  boundaries over the mean step inside frames: about 1 when consecutive frames join up), centroid (spectral
  centroid in Hz) and the share of energy in bands.
--timeline [STEP] adds one line per STEP seconds (default 1): time, RMS, peak and centroid.
"""
import array
import cmath
import math
import sys
import wave

FRAME = 256  # the console's render driver frame, per channel
FFT = 2048
BANDS = ((0, 200), (200, 1000), (1000, 4000), (4000, 12000), (12000, 24001))


def db(v):
    return 20 * math.log10(v) if v > 0 else -120.0


def fft(x):
    n = len(x)
    out = list(x)
    j = 0
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j |= bit
        if i < j:
            out[i], out[j] = out[j], out[i]
    size = 2
    while size <= n:
        w = cmath.exp(-2j * math.pi / size)
        for start in range(0, n, size):
            t = 1 + 0j
            for k in range(start, start + size // 2):
                a, b = out[k], out[k + size // 2] * t
                out[k], out[k + size // 2] = a + b, a - b
                t *= w
        size *= 2
    return out


WINDOW = [0.5 - 0.5 * math.cos(2 * math.pi * i / FFT) for i in range(FFT)]


def spectrum(mono, rate, max_windows):
    """Power per FFT bin, summed over at most max_windows windows spread over the signal."""
    power = [0.0] * (FFT // 2 + 1)
    count = max(1, len(mono) // FFT)
    step = max(1, count // max_windows) * FFT
    for start in range(0, max(1, len(mono) - FFT + 1), step):
        block = mono[start:start + FFT]
        if not any(block):
            continue
        block = [v * w for v, w in zip(block, WINDOW)] + [0.0] * (FFT - len(block))
        for i, c in enumerate(fft(block)[:FFT // 2 + 1]):
            power[i] += c.real * c.real + c.imag * c.imag
    return power


def centroid_and_bands(power, rate):
    total = sum(power)
    if total <= 0:
        return 0.0, [0.0] * len(BANDS)
    hz = rate / FFT
    centroid = sum(i * hz * p for i, p in enumerate(power)) / total
    bands = [sum(p for i, p in enumerate(power) if lo <= i * hz < hi) / total for lo, hi in BANDS]
    return centroid, bands


def load(path, start, end):
    with wave.open(path, "rb") as w:
        if w.getsampwidth() != 2:
            raise SystemExit("error: only 16-bit PCM")
        channels, rate = w.getnchannels(), w.getframerate()
        first = int(start * rate)
        total = w.getnframes()
        last = total if end is None else min(total, int(end * rate))
        w.setpos(min(first, total))
        data = array.array("h", w.readframes(max(0, last - first)))
    if sys.byteorder == "big":
        data.byteswap()
    return data, channels, rate


def measure(data, channels, rate):
    n = len(data) // channels
    peak = max((abs(v) for v in data), default=0)
    rms = math.sqrt(sum(v * v for v in data) / len(data)) if data else 0.0
    clipped = sum(1 for v in data if v >= 32767 or v <= -32767)
    block = rate // 100 * channels
    blocks = silent = 0
    for i in range(0, len(data), block):
        b = data[i:i + block]
        blocks += 1
        if math.sqrt(sum(v * v for v in b) / len(b)) < 32768 * 0.001:
            silent += 1
    jumps = 0
    edge = inner = edges = inners = 0
    for c in range(channels):
        ch = data[c::channels]
        for i in range(1, len(ch)):
            d = abs(ch[i] - ch[i - 1])
            if d > 16384:
                jumps += 1
            if i % FRAME == 0:
                edge += d
                edges += 1
            else:
                inner += d
                inners += 1
    ratio = (edge / edges) / (inner / inners) if edges and inner else 0.0
    mono = [sum(data[i * channels + c] for c in range(channels)) / (channels * 32768) for i in range(n)]
    return mono, {
        "seconds": n / rate if rate else 0.0,
        "peak_db": db(peak / 32768),
        "rms_db": db(rms / 32768),
        "clipped": clipped,
        "silent": silent / blocks if blocks else 1.0,
        "jumps": jumps,
        "edge_ratio": ratio,
    }


def main(argv):
    if not argv or argv[0].startswith("-"):
        print(__doc__, file=sys.stderr)
        return 2
    path, rest = argv[0], argv[1:]
    start, end, step = 0.0, None, None
    while rest:
        a = rest.pop(0)
        if a == "--from" and rest:
            start = float(rest.pop(0))
        elif a == "--to" and rest:
            end = float(rest.pop(0))
        elif a == "--timeline":
            step = float(rest.pop(0)) if rest and not rest[0].startswith("-") else 1.0
        else:
            print(__doc__, file=sys.stderr)
            return 2
    data, channels, rate = load(path, start, end)
    mono, m = measure(data, channels, rate)
    centroid, bands = centroid_and_bands(spectrum(mono, rate, 200), rate)
    print("seconds=%.3f peak_db=%.1f rms_db=%.1f clipped=%d silent=%.3f jumps=%d edge_ratio=%.2f centroid=%.0f "
          "bands=%s" % (m["seconds"], m["peak_db"], m["rms_db"], m["clipped"], m["silent"], m["jumps"],
                        m["edge_ratio"], centroid, ",".join("%.3f" % b for b in bands)))
    if step:
        width = int(step * rate)
        for i in range(0, len(mono), width):
            part = mono[i:i + width]
            r = math.sqrt(sum(v * v for v in part) / len(part))
            c, _ = centroid_and_bands(spectrum(part, rate, 8), rate)
            print("t=%.2f rms_db=%.1f peak_db=%.1f centroid=%.0f"
                  % (start + i / rate, db(r), db(max(abs(v) for v in part)), c))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
