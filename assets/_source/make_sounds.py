"""Makes the sounds in assets/sounds/ and the music in assets/music/: oscillators and noise. Standard library only.

    python assets/_source/make_sounds.py

One channel, 48 kHz, 16 bits, so that the mixer can place them. Each peaks a little below the limit: how loud it is
in the game is `gain` in assets/config/sounds.json. `near listen` shows what is heard in a match.
"""

import math
import random
import struct
import wave
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ASSETS = Path(__file__).resolve().parents[1]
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


BEAT = 0.6  # seconds: 100 per minute
BARS = 8
CHORDS = ((110.0, 220.0, 261.63, 329.63), (87.31, 174.61, 220.0, 261.63),  # A minor, F
          (130.81, 196.0, 261.63, 329.63), (98.0, 196.0, 246.94, 293.66))  # C, G


def around(play):
    """What still sounds at the end goes on over the beginning, so the music repeats without a seam."""
    length = round(BARS * 4 * BEAT * RATE)
    out = [0.0] * (length + 3 * RATE)
    for bar in range(BARS):
        play(out, bar * 4 * BEAT, CHORDS[bar % 4], bar)
    for i in range(length, len(out)):
        out[i - length] += out[i]
    return out[:length]


def pad(out, start, chord, volume):
    for pitch in chord[1:]:
        for detune in (0.997, 1.003):
            tone(out, start, 4 * BEAT + 0.8, pitch * detune, volume, 0.5, 2.5, ((1, 1.0), (2, 0.25)))


def waiting():
    def play(out, start, chord, bar):
        pad(out, start, chord, 0.16)
        tone(out, start, 2.4, chord[0], 0.4, 0.02, 1.2, ((1, 1.0), (2, 0.2)))
        for i, step in enumerate((1, 2, 3, 2)):
            tone(out, start + i * BEAT, 1.6, chord[step] * 2, 0.22, 0.005, 0.4, BELL)
    return around(play)


def match():
    def play(out, start, chord, bar):
        pad(out, start, chord, 0.09)
        for i in range(8):
            half = start + i * BEAT / 2
            tone(out, half, 0.28, chord[0] * (2 if i in (3, 6) else 1), 0.55, 0.004, 0.14, HORN)
            tone(out, half, 0.5, chord[(1, 2, 3, 2, 1, 3, 2, 3)[i]] * 2, 0.2, 0.004, 0.12, BELL)
            hiss(out, half + BEAT / 4, 0.05, 6000, 14000, 0.35, bar * 8 + i, 0.001, 0.015)
        for beat in range(4):
            tone(out, start + beat * BEAT, 0.25, glide(140, 45), 1.0, 0.002, 0.07)
            if beat % 2 == 1:
                hiss(out, start + beat * BEAT, 0.16, 900, 6000, 0.7, bar * 4 + beat, 0.001, 0.045)
    return around(play)


def write(folder, make):
    samples = make()
    scale = PEAK * 32767 / max(abs(s) for s in samples)
    with wave.open(str(ASSETS / folder / f"{make.__name__}.wav"), "wb") as file:
        file.setnchannels(1)
        file.setsampwidth(2)
        file.setframerate(RATE)
        file.writeframes(struct.pack(f"<{len(samples)}h", *(round(s * scale) for s in samples)))


def main():
    made = {"music": (match, waiting), "sounds": (jump, push, fall, crown_taken, crown_dropped, point, button, door,
                                                   countdown, start, finish)}
    with ProcessPoolExecutor(4) as pool:
        for folder, makers in made.items():
            (ASSETS / folder).mkdir(exist_ok=True)
            for done in [pool.submit(write, folder, make) for make in makers]:
                done.result()


if __name__ == "__main__":
    main()
