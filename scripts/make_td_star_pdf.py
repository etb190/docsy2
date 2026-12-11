#!/usr/bin/env python3
"""make_td_star_pdf.py: a page whose lines advance exactly the way the user's
book does - `0 -1.257 TD` sets the leading and steps one line, later `T*`
moves by that leading. Before the TD-operand fix, docsy read the leading
from the wrong operand (tx instead of ty), every T* became a no-move, and
all T*-advanced lines stacked on one y - the selection banding interleaved
them into the dead blocks the user saw. The text: three paragraphs, the
first advanced with explicit Td, the second and third with TD + T* so the
two advance paths interleave in the same paragraph flow."""
import zlib, os

OUT = "scripts/testdata"

def line_ops(x, y, text, scale=10.5):
    return (f"0.001 Tc {scale} 0 0 {scale} {x} {y} Tm\n"
            f"({text}) Tj\n").encode()

def build():
    # 8 lines. Lines 1-3: explicit per-line Td. Lines 4-6: TD once, then T*
    # twice (the shape that broke). Line 7: back to Td, line 8: TD + T*.
    parts = [b"q BT\n/F1 10.5 Tf\n"]
    parts.append(line_ops(62, 700, "Alpha line one explicit Tm"))
    parts.append(b"0 -1.257 Td\n(Beta line two explicit Td) Tj\n")
    parts.append(b"0 -1.257 Td\n(Gamma line three explicit Td) Tj\n")
    parts.append(b"0 -1.257 TD\n(Delta line four after TD) Tj\n")
    parts.append(b"T*\n(Epsilon line five after Tstar) Tj\n")
    parts.append(b"T*\n(Zeta line six after Tstar) Tj\n")
    parts.append(b"0 -1.257 Td\n(Eta line seven explicit Td) Tj\n")
    parts.append(b"0 -1.257 TD\n(Theta line eight after TD) Tj\n")
    parts.append(b"T*\n(Iota line nine after Tstar) Tj\n")
    parts.append(b"ET Q\n")
    content = zlib.compress(b"".join(parts))

    objs = {}
    objs[1] = b"<< /Type /Catalog /Pages 2 0 R >>"
    objs[2] = b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"
    objs[3] = (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
               b"/Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>")
    objs[4] = b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"
    objs[5] = (f"<< /Length {len(content)} /Filter /FlateDecode >>", content)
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
    out += f"xref\n0 {mx + 1}\n".encode() + b"0000000000 65535 f \n"
    for n in range(1, mx + 1):
        out += f"{offsets[n]:010d} 00000 n \n".encode()
    out += f"trailer\n<< /Size {mx + 1} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode()
    path = os.path.join(OUT, "td_star_lines.pdf")
    open(path, "wb").write(bytes(out))
    print("wrote", path)

build()
