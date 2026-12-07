#!/usr/bin/env python3
"""Deflate the embedded binaries: pdfium.dll and the OCR engine's files.

The exe carries them as RCDATA raw deflate (crxk::Inflate, no zlib header -
the same road the embedded pages ride) and inflates each on first use. With
the OCR engine aboard the raw set made the exe 21MB, and half of it was
bytes deflate takes out for free. Writes the two .rc files the build
compiles; a missing input fails the build (the download steps guarantee it).
"""
import zlib
import os

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
os.chdir(root)

items = [
    (501, "pdfium.dll", "src/pdfium_embed.rc"),
    (502, "tesseract50.dll", "src/tess_embed.rc"),
    (503, "leptonica-1.82.0.dll", "src/tess_embed.rc"),
    (504, "eng.traineddata", "src/tess_embed.rc"),
]

lines = {}
for rid, name, rc in items:
    if not os.path.exists(name):
        raise SystemExit(f"{name} missing - the download step failed")
    raw = open(name, "rb").read()
    blob = zlib.compress(raw, 9)[2:-4]          # strip the zlib wrapper: raw deflate
    assert zlib.decompress(blob, -15) == raw, name   # the host's inflate round-trip
    open(name + ".deflate", "wb").write(blob)
    lines.setdefault(rc, []).append(f'{rid} RCDATA "{name}.deflate"')
    print(f"{name}: {len(raw)} -> deflate {len(blob)} bytes ({100 * len(blob) / len(raw):.0f}%)")

for rc, ls in lines.items():
    with open(rc, "w", newline="\n") as f:
        f.write("// Generated at build time by ci/deflate_embeds.py - the embedded\n")
        f.write("// binaries ride as raw deflate; the exe inflates each on first use\n")
        f.write("// (pdf_fpu.inl's FpuEmbedded, ocr_tess.inl's TessResource).\n")
        for l in ls:
            f.write(l + "\n")
print("rc files written:", ", ".join(lines.keys()))
