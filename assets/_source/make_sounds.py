"""Makes the sounds in assets/sounds/, which are code: oscillators and noise. Standard library only.

    python assets/_source/make_sounds.py

One channel, 48 kHz, 16 bits, so that the mixer can place them. Each peaks a little below the limit: how loud it is
in the game is `gain` in assets/config/sounds.json. `near listen` shows what is heard in a match.
"""

import math
import random
import struct
import wave
from pathlib import Path

SOUNDS = Path(__file__).resolve().parents[1] / "sounds"
RATE = 48000
PEAK = 0.8


def silence(seconds):
    return [0.0] * int(seconds * RATE)


def envelope(t, seconds, attack, decay):
    """Up in `attack` seconds, then down to a third every `decay`; ends at zero."""
    end = min(1.0, (seconds - t) / 0.01)
    return min(1.0, t / attack) * math.exp(-max(0.0, t - attack) / decay) * max(0.0, end)


def tone(out, start, seconds, pitch, volume, attack=0.004, decay=0.15, partials=((1, 1.0),)):
    """`pitch` is in hertz, or a function of the time from 0 to 1. Partials are (times the pitch, volume)."""
    phase = 0.0
    first = int(start * RATE)
    for i in range(min(int(seconds * RATE), len(out) - first)):
        t = i / RATE
        phase += (pitch(t / seconds) if callable(pitch) else pitch) / RATE
        value = sum(v * math.sin(2 * math.pi * phase * times) for times, v in partials)
        out[first + i] += volume * value * envelope(t, seconds, attack, decay)


def hiss(out, start, seconds, low, high, volume, seed, attack=0.004, decay=0.1):
    """Noise between two pitches, each a number or a function of the time from 0 to 1."""
    noise = random.Random(seed)
    slow = fast = 0.0
    first = int(start * RATE)
    for i in range(min(int(seconds * RATE), len(out) - first)):
        t = i / RATE
        low_now, high_now = (p(t / seconds) if callable(p) else p for p in (low, high))
        value = noise.uniform(-1, 1)
        fast += (value - fast) * (1 - math.exp(-2 * math.pi * high_now / RATE))
        slow += (fast - slow) * (1 - math.exp(-2 * math.pi * low_now / RATE))
        out[first + i] += volume * (fast - slow) * envelope(t, seconds, attack, decay)


def glide(a, b):
    return lambda t: a * (b / a) ** t


BELL = ((1, 1.0), (2.01, 0.35), (3.02, 0.18), (5.4, 0.08))
HORN = ((1, 1.0), (2, 0.5), (3, 0.33), (4, 0.2), (5, 0.1))
METAL = ((1, 1.0), (1.48, 0.7), (2.29, 0.6), (3.17, 0.4), (4.61, 0.3))


def jump():
    out = silence(0.22)
    tone(out, 0, 0.2, glide(220, 520), 0.7, 0.006, 0.09, ((1, 1.0), (2, 0.2)))
    hiss(out, 0, 0.16, 500, 2500, 0.5, 1, 0.01, 0.05)
    return out


def push():
    out = silence(0.35)
    tone(out, 0, 0.3, glide(170, 55), 1.0, 0.002, 0.08)
    hiss(out, 0, 0.12, 200, 3000, 1.2, 2, 0.001, 0.03)
    return out


def fall():
    out = silence(1.0)
    vibrato = lambda t: glide(900, 180)(t) * (1 + 0.02 * math.sin(2 * math.pi * 9 * t))
    tone(out, 0, 0.95, vibrato, 0.7, 0.02, 0.6, ((1, 1.0), (2, 0.15)))
    return out


def crown_taken():
    out = silence(0.9)
    for i, pitch in enumerate((784, 988, 1175, 1568)):
        tone(out, i * 0.07, 0.65, pitch, 0.5, 0.003, 0.18, BELL)
    return out


def crown_dropped():
    out = silence(0.8)
    for start, volume in ((0, 1.0), (0.16, 0.5), (0.27, 0.28), (0.34, 0.15)):  # it bounces
        tone(out, start, 0.4, 1310, 0.35 * volume, 0.001, 0.07, METAL)
        hiss(out, start, 0.03, 2000, 9000, 0.6 * volume, 3, 0.001, 0.008)
    return out


def point():
    out = silence(0.16)
    tone(out, 0, 0.15, 1319, 0.7, 0.003, 0.04, ((1, 1.0), (2, 0.2)))
    return out


def button():
    out = silence(0.2)
    hiss(out, 0, 0.02, 800, 6000, 1.0, 4, 0.001, 0.006)
    tone(out, 0.0, 0.12, glide(240, 150), 0.8, 0.001, 0.035)
    hiss(out, 0.07, 0.02, 800, 4000, 0.5, 5, 0.001, 0.006)
    return out


def door():
    """As long as the door takes: 45 ticks."""
    out = silence(0.95)
    hiss(out, 0, 0.78, 60, 420, 2.2, 6, 0.06, 2.0)
    tone(out, 0, 0.78, lambda t: 46 + 5 * math.sin(2 * math.pi * 6 * t), 0.45, 0.06, 2.0, ((1, 1.0), (2, 0.4)))
    tone(out, 0.75, 0.2, glide(110, 50), 1.1, 0.002, 0.06)  # stops
    return out


def countdown():
    out = silence(0.2)
    tone(out, 0, 0.18, 660, 0.7, 0.003, 0.07, ((1, 1.0), (3, 0.12)))
    return out


def start():
    out = silence(0.8)
    for pitch in (660, 880, 1320):
        tone(out, 0, 0.75, pitch, 0.4, 0.01, 0.25, HORN)
    return out


def finish():
    out = silence(2.2)
    for begin, seconds, chord in ((0.0, 0.22, (523, 659, 784)), (0.2, 0.22, (523, 659, 784)),
                                  (0.4, 0.3, (587, 740, 880)), (0.7, 1.45, (659, 831, 988, 1319))):
        for pitch in chord:
            tone(out, begin, seconds, pitch, 0.3, 0.012, 0.5, HORN)
    return out


def main():
    SOUNDS.mkdir(exist_ok=True)
    for make in (jump, push, fall, crown_taken, crown_dropped, point, button, door, countdown, start, finish):
        samples = make()
        scale = PEAK * 32767 / max(abs(s) for s in samples)
        with wave.open(str(SOUNDS / f"{make.__name__}.wav"), "wb") as file:
            file.setnchannels(1)
            file.setsampwidth(2)
            file.setframerate(RATE)
            file.writeframes(struct.pack(f"<{len(samples)}h", *(round(s * scale) for s in samples)))


if __name__ == "__main__":
    main()
