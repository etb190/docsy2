#!/usr/bin/env python3
"""make_stream_trap_pdfs.py: synthetics shaped like the user's page - a
multi-stream /Contents array where middle streams carry the exact producer
damage KillerPDF's compat recovery reads through:
  A. middle streams with a WRONG /Length (the decoded size - scanner bug #531)
  B. middle streams with a corrupt Flate tail (torn bytes mid-stream)
  C. middle stream with no /Length at all
  D. middle stream whose Flate data has leading whitespace before the header
  E. control: 5 clean streams (must read identically everywhere)
Each page's text: 5 blocks of words, one per stream, so a dropped middle
stream is visible as a missing block in the dump."""
import zlib, os

OUT = "scripts/testdata"
os.makedirs(OUT, exist_ok=True)

def content_block(n, y):
    text = f"Block{n} alpha beta gamma delta epsilon zeta eta theta"
    return f"BT /F1 12 Tf 72 {y} Td ({text}) Tj ET".encode()

def build(name, damage):
    streams = []
    for i in range(5):
        c = content_block(i + 1, 720 - i * 60)
        if i in (1, 3):   # the middle streams: the two dead blocks
            streams.append(("damaged", c, damage))
        else:
            streams.append(("clean", c, None))
    objs = {}
    objs[1] = b"<< /Type /Catalog /Pages 2 0 R >>"
    objs[2] = b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"
    kids = [f"{5 + i} 0 R" for i in range(5)]
    objs[3] = (f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
               f"/Resources << /Font << /F1 4 0 R >> >> /Contents [{kids[0]} {kids[1]} {kids[2]} {kids[3]} {kids[4]}] >>").encode()
    objs[4] = b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"
    next_obj = 5
    contents_refs = []
    for kind, c, dmg in streams:
        co = zlib.compress(c)
        if kind == "clean" or dmg is None:
            objs[next_obj] = (f"<< /Length {len(co)} /Filter /FlateDecode >>", co)
        elif dmg == "wronglen":
            # the scanner bug: decoded size written as /Length
            objs[next_obj] = (f"<< /Length {len(c)} /Filter /FlateDecode >>", co)
        elif dmg == "nolen":
            objs[next_obj] = ("<< /Filter /FlateDecode >>", co)
        elif dmg == "corrupt":
            torn = bytearray(co)
            mid = len(torn) // 2
            for k in range(mid, min(mid + 9, len(torn))):
                torn[k] ^= 0xFF
            objs[next_obj] = (f"<< /Length {len(torn)} /Filter /FlateDecode >>", bytes(torn))
        elif dmg == "leadws":
            ws = b"\r\n  " + co
            objs[next_obj] = (f"<< /Length {len(ws)} /Filter /FlateDecode >>", ws)
        contents_refs.append(next_obj)
        next_obj += 1
    # rewrite the page's Contents refs
    kids = [f"{r} 0 R" for r in contents_refs]
    objs[3] = (f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
               f"/Resources << /Font << /F1 4 0 R >> >> /Contents [{kids[0]} {kids[1]} {kids[2]} {kids[3]} {kids[4]}] >>").encode()
    out = bytearray(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
    offsets = {}
    for num in sorted(objs):
        offsets[num] = len(out)
        v = objs[num]
        if isinstance(v, tuple):
            head, data = v
            out += f"{num} 0 obj\n{head}\nstream\n".encode() + data + b"\nendstream\nendobj\n"
        else:
            out += f"{num} 0 obj\n".encode() + v + b"\nendobj\n"
    xref = len(out)
    mx = max(objs)
    out += f"xref\n0 {mx + 1}\n".encode()
    out += b"0000000000 65535 f \n"
    for n in range(1, mx + 1):
        out += f"{offsets.get(n, 0):010d} 00000 n \n".encode()
    out += f"trailer\n<< /Size {mx + 1} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode()
    path = os.path.join(OUT, name)
    open(path, "wb").write(bytes(out))
    print("wrote", path, len(out), "bytes")

build("stream_trap_wronglen.pdf", "wronglen")
build("stream_trap_corrupt.pdf", "corrupt")
build("stream_trap_nolen.pdf", "nolen")
build("stream_trap_leadws.pdf", "leadws")
build("stream_trap_clean.pdf", None)
