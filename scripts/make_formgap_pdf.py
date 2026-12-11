#!/usr/bin/env python3
"""form_gap.pdf: the two-dead-zones shape. Page text rides the page's own
content stream in THREE runs of lines, with TWO Form XObjects between them
whose Flate streams are UNDECODABLE (truncated tails). KillerPDF's recovery
decodes them as empty -> silent gaps, live text on both sides. Docsy used to
throw at the first form's StreamData and lose the rest of the page."""
import os, zlib

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "testdata")

def stream(d, data):
    return ("<< %s /Length %d >>" % (d, len(data))).encode("latin-1") + b"\nstream\n" + data + b"\nendstream"

def assemble(objs):
    body = bytearray(b"%PDF-1.4\n")
    offsets = {}
    for num in sorted(objs):
        offsets[num] = len(body)
        body += (b"%d 0 obj\n" % num) + objs[num] + b"\nendobj\n"
    xref = len(body)
    maxn = max(objs)
    body += b"xref\n0 %d\n" % (maxn + 1) + b"0000000000 65535 f \n"
    for num in range(1, maxn + 1):
        body += b"%010d 00000 n \n" % offsets[num]
    body += b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (maxn + 1, xref)
    return bytes(body)

def esc(t):
    return t.replace("\\", r"\\").replace("(", r"\(").replace(")", r"\)")

# three runs of lines; forms sit between them
run1 = [
    "inscription by Solomon proclaiming: 'my father did not have a palace/",
    "temple, but I built a palace/temple', conveying pride emphasized by",
    "contrast with a previous lack. On this basis the theological explanation",
    "might have developed according to which David had been punished for",
]
run2 = [
    "scription, for having shed innocent blood) by being deemed unworthy to",
    "build the temple of Yahweh. This theological condemnation, incidentally,",
]
run3 = [
    "tures (1 Kgs 9.26-28, 10.11, 22) involving the king of Tyre, who is",
    "said to have contributed his own experienced sailors, exhibit the",
    "literary form of a fairy-tale and are quite implausible for a kingdom",
    "centred in the highlands. The first settlement in Tell el-Kheleifeh",
]

def lines_block(lines, y0):
    out = []
    for i, t in enumerate(lines):
        out.append("1 0 0 1 72 %d Tm (%s) Tj" % (y0 - i * 14, esc(t)))
    return out

# the dead forms: real text, compressed, then TRUNCATED to a damage tail -
# salvage keeps a prefix, but make it truly undecodable: random bytes after
# a fake zlib header
import random
random.seed(7)
def broken_form_data(text):
    good = zlib.compress(("BT /F1 11 Tf 1 0 0 1 72 700 Tm (%s) Tj ET" % esc(text)).encode())
    bad = bytearray(good)
    for i in range(4, len(bad)):          # keep the 2-byte zlib header, trash the rest
        bad[i] = random.randrange(256)
    return bytes(bad)

content = ["BT /F1 11 Tf"]
content += lines_block(run1, 720)
content.append("/Fx1 Do")                 # dead form 1
content += lines_block(run2, 650)
content.append("/Fx2 Do")                 # dead form 2
content += lines_block(run3, 608)
content.append("ET")
content_bytes = "\n".join(content).encode("latin-1")

objs = {
    1: b"<< /Type /Catalog /Pages 2 0 R >>",
    2: b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    3: (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
        b"/Resources << /Font << /F1 4 0 R >> /XObject << /Fx1 5 0 R /Fx2 6 0 R >> >> "
        b"/Contents 7 0 R >>"),
    4: b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>",
    5: stream("/Type /XObject /Subtype /Form /BBox [0 0 612 792]", broken_form_data("dead zone one")),
    6: stream("/Type /XObject /Subtype /Form /BBox [0 0 612 792]", broken_form_data("dead zone two")),
    7: stream("/Filter /FlateDecode", zlib.compress(content_bytes)),
}
with open(os.path.join(OUT, "form_gap.pdf"), "wb") as f:
    f.write(assemble(objs))
print("wrote form_gap.pdf: 3 live runs, 2 dead forms between them")
