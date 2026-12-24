#!/usr/bin/env python3
"""Genera tests/fixtures/rg_tone.{flac,mp3,m4a} (requiere ffmpeg en el PATH).

FFmpeg no escribe los atomos "----" que usan los etiquetadores en M4A, asi que
se inyectan a mano en moov/udta/meta/ilst.
"""
import pathlib
import struct
import subprocess

OUT = pathlib.Path(__file__).resolve().parent.parent / "tests" / "fixtures"
TAGS = {
    "replaygain_track_gain": "-6.00 dB",
    "replaygain_track_peak": "0.500000",
    "replaygain_album_gain": "-3.00 dB",
    "replaygain_album_peak": "0.800000",
}


def atom(kind, payload):
    return struct.pack(">I", len(payload) + 8) + kind + payload


def freeform(name, value):
    return atom(b"----", atom(b"mean", bytes(4) + b"com.apple.iTunes")
                + atom(b"name", bytes(4) + name.encode())
                + atom(b"data", struct.pack(">II", 1, 0) + value.encode()))


def inject_m4a(path):
    data = bytearray(path.read_bytes())
    parents, start, end = [], 0, len(data)
    for kind in (b"moov", b"udta", b"meta", b"ilst"):
        pos = start
        while data[pos + 4:pos + 8] != kind:
            pos += struct.unpack_from(">I", data, pos)[0]
            assert pos < end, f"falta el atomo {kind}"
        parents.append(pos)
        start = pos + (12 if kind == b"meta" else 8)
        end = pos + struct.unpack_from(">I", data, pos)[0]
    # moov va al final en la salida de ffmpeg: crecer no desplaza el audio.
    assert data.find(b"mdat") < parents[0]
    extra = b"".join(freeform(k, v) for k, v in TAGS.items())
    data[end:end] = extra
    for pos in parents:
        struct.pack_into(">I", data, pos, struct.unpack_from(">I", data, pos)[0] + len(extra))
    path.write_bytes(data)


for ext in ("flac", "mp3", "m4a"):
    path = OUT / f"rg_tone.{ext}"
    tags = {"title": "rg"} if ext == "m4a" else TAGS
    meta = [a for k, v in tags.items() for a in ("-metadata", f"{k}={v}")]
    subprocess.run(["ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i", "sine=f=1000:d=0.2",
                    *meta, str(path)], check=True)
    if ext == "m4a":
        inject_m4a(path)
