"""Makes a lyric file for the Karaoke mod from a level's song.

    python make_chart.py --level 57436521 --song "...\\GeometryDash\\477402.mp3"
        --model "...\\large-v3-turbo" --fmod "...\\Geometry Dash\\fmod.dll"

Needs faster-whisper. The song is decoded with the game's own fmod.dll, so the
times match what the game reports while the level is playing.

If words come out wrong, put the right lyrics in a text file (one line of lyrics
per row) and add --lyrics file.txt. The words are then taken from that file, and
only the times come from the song.
"""

import argparse
import ctypes
import difflib
import json
import re
from ctypes import byref, c_float, c_int, c_uint, c_void_p
from pathlib import Path

import numpy as np


def decode(song, fmod_dll):
    """The song as 16 kHz mono, decoded the way the game does it."""
    fmod = ctypes.CDLL(str(fmod_dll))

    def check(result, what):
        if result:
            raise SystemExit(f"FMOD could not {what} (error {result})")

    system, sound = c_void_p(), c_void_p()
    check(fmod.FMOD_System_Create(byref(system), c_uint(0x00020223)), "start")
    check(fmod.FMOD_System_SetOutput(system, c_int(2)), "turn off sound output")
    check(fmod.FMOD_System_Init(system, 32, 0, None), "start")
    mode = 0x80 | 0x200 | 0x4000  # stream, open only, accurate time
    check(fmod.FMOD_System_CreateSound(system, str(song).encode("mbcs"), c_uint(mode), None, byref(sound)), "open the song")
    channels, bits, rate = c_int(), c_int(), c_float()
    fmod.FMOD_Sound_GetFormat(sound, None, None, byref(channels), byref(bits))
    fmod.FMOD_Sound_GetDefaults(sound, byref(rate), None)
    # Opening a stream already reads the first 0.4 seconds, so go back to the start.
    check(fmod.FMOD_Sound_SeekData(sound, c_uint(0)), "go to the start of the song")
    data, chunk = bytearray(), ctypes.create_string_buffer(1 << 16)
    while True:
        read = c_uint()
        result = fmod.FMOD_Sound_ReadData(sound, chunk, c_uint(len(chunk)), byref(read))
        data += chunk.raw[: read.value]
        if result or not read.value:
            break
    if bits.value == 16:
        audio = np.frombuffer(bytes(data), dtype=np.int16).astype(np.float32) / 32768
    else:
        audio = np.frombuffer(bytes(data), dtype=np.float32)
    mono = audio[: len(audio) // channels.value * channels.value].reshape(-1, channels.value).mean(axis=1)
    fmod.FMOD_Sound_Release(sound)
    fmod.FMOD_System_Release(system)

    count = round(len(mono) * 16000 / rate.value)
    spectrum = np.fft.rfft(mono)
    wanted = np.zeros(count // 2 + 1, dtype=complex)
    keep = min(len(spectrum), len(wanted))
    wanted[:keep] = spectrum[:keep]
    return (np.fft.irfft(wanted, count) * count / len(mono)).astype(np.float32)


def transcribe(audio, model_path):
    from faster_whisper import WhisperModel

    model = WhisperModel(str(model_path), device="cpu", compute_type="int8")
    segments, _ = model.transcribe(
        audio, language="en", word_timestamps=True, beam_size=5,
        condition_on_previous_text=False, vad_filter=False,
    )
    return [[(w.word.strip(), w.start, w.end, w.probability) for w in s.words if w.word.strip()] for s in segments]


def split_lines(segments, max_words=9, max_gap=0.6):
    """Short lines that fit on the screen, split at pauses and punctuation."""
    lines = []
    for words in segments:
        line = []
        for word in words:
            if line and (word[1] - line[-1][2] > max_gap or len(line) >= max_words
                         or (len(line) >= 4 and re.search(r"[,.!?;]$", line[-1][0]))):
                lines.append(line)
                line = []
            line.append(word)
        if line:
            lines.append(line)
    return lines


def key(word):
    return re.sub(r"[^a-z0-9]", "", word.lower())


def use_lyrics(heard_lines, text):
    """The words from the text file with the times from the song."""
    heard = [w for line in heard_lines for w in line]
    rows = [row.split() for row in text.splitlines() if row.strip()]
    wanted = [(r, w) for r, row in enumerate(rows) for w in row]
    times = [None] * len(wanted)
    matcher = difflib.SequenceMatcher(None, [key(w) for _, w in wanted], [key(w[0]) for w in heard], autojunk=False)
    for tag, a0, a1, b0, b1 in matcher.get_opcodes():
        if tag == "equal" or (tag == "replace" and a1 - a0 == b1 - b0):
            for a, b in zip(range(a0, a1), range(b0, b1)):
                times[a] = (heard[b][1], heard[b][2])
        elif tag == "replace":  # different number of words: share the time
            start, end = heard[b0][1], heard[b1 - 1][2]
            step = (end - start) / (a1 - a0)
            for i, a in enumerate(range(a0, a1)):
                times[a] = (start + i * step, start + (i + 1) * step)
    missing = [w for (_, w), t in zip(wanted, times) if t is None]
    if missing:
        print(f"{len(missing)} words were not found in the song and are placed by guess: {' '.join(missing)}")
    for i in range(len(times)):  # fill the gaps between known words
        if times[i] is None:
            j = i
            while j < len(times) and times[j] is None:
                j += 1
            start = times[i - 1][1] if i else max(0.0, (times[j][0] if j < len(times) else 1.0) - 0.3 * (j - i))
            end = times[j][0] if j < len(times) else start + 0.3 * (j - i)
            step = max(0.05, (end - start) / (j - i))
            for n, k in enumerate(range(i, j)):
                times[k] = (start + n * step, start + (n + 1) * step)
    lines = [[] for _ in rows]
    for (r, word), (start, end) in zip(wanted, times):
        lines[r].append((word, start, end, 1.0))
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--level", type=int, required=True)
    parser.add_argument("--song", type=Path, required=True)
    parser.add_argument("--title", default="")
    parser.add_argument("--lyrics", type=Path)
    parser.add_argument("--start", type=float, default=0, help="where the level starts in the song, in seconds")
    parser.add_argument("--model", type=Path, required=True, help="folder of the faster-whisper model")
    parser.add_argument("--fmod", type=Path, required=True, help="fmod.dll in the game's folder")
    parser.add_argument("--out", type=Path, default=Path(__file__).parent.parent / "charts")
    args = parser.parse_args()

    audio = decode(args.song, args.fmod)
    # A few seconds more, so the first line is heard in one piece. The times stay
    # positions in the song, which is also what the game reports.
    begin = max(0.0, args.start - 4)
    segments = transcribe(audio[int(begin * 16000):], args.model)
    segments = [[(w, s + begin, e + begin, p) for w, s, e, p in words] for words in segments]
    lines = [line for line in split_lines(segments) if line[0][1] >= args.start]
    if args.lyrics:
        lines = use_lyrics(lines, args.lyrics.read_text(encoding="utf-8"))
    if not lines:
        raise SystemExit("No lyrics were found in the song")

    rows = ",\n".join("\t\t" + json.dumps([[w, round(s, 2), round(e, 2)] for w, s, e, _ in line], ensure_ascii=False) for line in lines)
    head = {"level": args.level, "song": int(args.song.stem) if args.song.stem.isdigit() else 0, "title": args.title, "offset": 0}
    body = ",\n".join(f"\t{json.dumps(k)}: {json.dumps(v, ensure_ascii=False)}" for k, v in head.items())
    args.out.mkdir(parents=True, exist_ok=True)
    target = args.out / f"{args.level}.json"
    target.write_text(f"{{\n{body},\n\t\"lines\": [\n{rows}\n\t]\n}}\n", encoding="utf-8")
    json.loads(target.read_text(encoding="utf-8"))

    words = [w for line in lines for w in line]
    unsure = [w for w in words if w[3] < 0.5]
    print(f"{target}: {len(lines)} lines, {len(words)} words, from {words[0][1]:.1f}s to {words[-1][2]:.1f}s of {len(audio) / 16000:.1f}s")
    print(f"{len(unsure)} words it was unsure about: " + ", ".join(f"{w[0]} at {w[1]:.1f}s" for w in unsure))


if __name__ == "__main__":
    main()
