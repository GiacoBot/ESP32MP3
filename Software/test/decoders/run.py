#!/usr/bin/env python3
"""Compares the decoders and the tag reader of the firmware with ffmpeg, on a PC.

Builds src/audio with the address sanitizer, creates test files in every
format and checks samples and tags. Needs ffmpeg and clang or gcc:

    python test/decoders/run.py
"""
import array
import math
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "..", "src")
HELIX = os.path.join(HERE, "..", "..", "lib", "arduino-libhelix", "src")
CC = os.environ.get("CC", "clang")

FLAC16 = ["-sample_fmt", "s16"]
FLAC24 = ["-sample_fmt", "s32", "-bits_per_raw_sample", "24"]
AAC = ["-c:a", "aac", "-aac_pns", "0", "-aac_is", "0"]  # tools with random or optional parts
# name, sample rate, channels, ffmpeg options, minimum SNR in dB (0 = identical samples)
FILES = [
    ("cbr.mp3", 44100, 2, ["-b:a", "320k"], 80),
    ("vbr.mp3", 48000, 2, ["-q:a", "3"], 80),
    ("mono.mp3", 32000, 1, ["-b:a", "64k"], 80),
    ("mpeg2.mp3", 22050, 2, ["-q:a", "4"], 80),
    ("stereo.m4a", 44100, 2, AAC, 75),
    ("mono.m4a", 48000, 1, AAC, 75),
    ("stream.aac", 48000, 2, AAC, 75),
    ("pcm8.wav", 11025, 1, ["-c:a", "pcm_u8"], 0),
    ("pcm16.wav", 44100, 2, ["-c:a", "pcm_s16le"], 0),
    ("pcm24.wav", 48000, 2, ["-c:a", "pcm_s24le"], 75),
    ("float.wav", 48000, 2, ["-c:a", "pcm_f32le"], 75),
    ("mono.flac", 48000, 1, FLAC16, 0),
    ("hires.flac", 96000, 2, FLAC24, 75),
] + [(f"block{n}.flac", 44100, 2, [*FLAC16, "-frame_size", str(n), "-compression_level", str(level)], 0)
     for n, level in ((16, 5), (192, 12), (1024, 0), (1152, 8), (4096, 5), (4608, 12), (16384, 8))]
# name, ffmpeg options, artist, album artist (None = no tag), album artist expected
TAGS = [
    ("v23.mp3", ["-id3v2_version", "3"], "Io & Tu", "Vari", "Vari"),
    ("v24.mp3", ["-id3v2_version", "4"], "Name feat. Someone", None, "Name"),
    ("tags.flac", [], "Name (ft. Someone, Else)", None, "Name"),
    ("tags.m4a", ["-c:a", "aac"], "Daft Punk", "Città", "Città"),
    ("tags.wav", [], "Featherweight", None, "Featherweight"),
]
# Small sizes make the buffer run out in the middle of a frame much more often
BUFFERS = (8192, 3000, 2048)


def run(*args):
    return subprocess.run(args, capture_output=True, text=True)


def must(*args):
    result = run(*args)
    if result.returncode:
        sys.exit(f"{' '.join(args)}\n{result.stderr}")


def build(folder):
    common = ["-O1", "-g", "-fsanitize=address", f"-I{SRC}", f"-I{HELIX}"]
    jobs = []
    for codec in ("libhelix-mp3", "libhelix-aac"):
        for name in sorted(os.listdir(os.path.join(HELIX, codec))):
            if name.endswith(".c"):
                jobs.append([CC, "-w", "-DESP32", "-DUSE_DEFAULT_STDLIB", "-DHELIX_FEATURE_AUDIO_CODEC_AAC_SBR",
                             f"-I{HELIX}/utils", *common, "-c", os.path.join(HELIX, codec, name)])
    for name in sorted(os.listdir(os.path.join(SRC, "audio"))):
        if name.endswith(".cpp"):
            jobs.append([CC, "-std=gnu++11", "-Wall", "-Wextra", *common, "-c", os.path.join(SRC, "audio", name)])
    for name in ("decode", "tags"):
        jobs.append([CC, "-std=gnu++11", *common, "-c", os.path.join(HERE, name + ".cpp")])
    for i, job in enumerate(jobs):
        job += ["-o", os.path.join(folder, f"{i}.o")]
    with ThreadPoolExecutor() as pool:
        list(pool.map(lambda job: must(*job), jobs))
    library = [job[-1] for job in jobs[:-2]]
    programs = [os.path.join(folder, name) for name in ("decode", "tags")]
    for program, job in zip(programs, jobs[-2:]):
        must(CC, "-fsanitize=address", job[-1], *library, "-lstdc++", "-lm", "-o", program)
    return programs


def samples(path):
    data = array.array("h")
    with open(path, "rb") as f:
        data.frombytes(f.read())
    return data


def check(program, folder, item):
    name, rate, channels, options, min_snr = item
    path = os.path.join(folder, name)
    tones = [f"0.3*sin(2*PI*{f}*t)+0.2*sin(2*PI*{f * 7}*t)+0.02*(random({i})-0.5)"
             for i, f in enumerate((440, 620)[:channels])]
    must("ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", f"aevalsrc={'|'.join(tones)}:s={rate}:d=3", *options, path)
    must("ffmpeg", "-v", "error", "-y", "-i", path, "-f", "s16le", path + ".ref")
    wanted = samples(path + ".ref")
    for size in BUFFERS:
        output = f"{path}.{size}.raw"
        result = run(program, path, output, str(size))
        got = samples(output)
        if result.returncode:
            return name, f"FAILED with a buffer of {size}: {result.stderr[:300] or 'not decoded'}"
        if len(got) != len(wanted):
            return name, f"FAILED with a buffer of {size}: {len(got)} samples instead of {len(wanted)}"
        noise = sum((a - b) ** 2 for a, b in zip(got, wanted))
        snr = 10 * math.log10(sum(b * b for b in wanted) / noise) if noise else math.inf
        if (min_snr == 0 and noise) or snr < min_snr:
            return name, f"FAILED with a buffer of {size}: SNR {snr:.1f} dB"
    return name, "identical" if snr == math.inf else f"ok, SNR {snr:.0f} dB"


def check_tags(program, folder, item):
    name, options, artist, album_artist, expected = item
    path = os.path.join(folder, name)
    tags = {"title": "Perché no", "artist": artist, "album": "Best of", "track": "7/12"}
    has_disc = not name.endswith(".wav")
    if has_disc:
        tags["disc"] = "2/3"
    if album_artist:
        tags["album_artist"] = album_artist
    metadata = [arg for key, value in tags.items() for arg in ("-metadata", f"{key}={value}")]
    must("ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "sine=d=2", *options, *metadata, path)
    result = run(program, path)
    got = result.stdout.split("|")
    wanted = ["Perché no", artist, "Best of", expected, "2" if has_disc else "0", "7"]
    if result.returncode or got[:6] != wanted or abs(int(got[6]) - 2000) > 60:
        return name, f"FAILED: {result.stdout or result.stderr[:300]}"
    return name, "tags ok"


def main():
    with tempfile.TemporaryDirectory() as folder:
        decode, tags = build(folder)
        with ThreadPoolExecutor() as pool:
            results = list(pool.map(lambda item: check(decode, folder, item), FILES))
            results += pool.map(lambda item: check_tags(tags, folder, item), TAGS)
    for name, text in results:
        print(f"{name:16} {text}")
    failed = sum("FAILED" in text for _, text in results)
    print(f"{len(results) - failed} of {len(results)} passed")
    return failed > 0


if __name__ == "__main__":
    sys.exit(main())
