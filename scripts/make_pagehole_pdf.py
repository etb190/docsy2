#!/usr/bin/env python3
"""Build pagehole.pdf: a book page whose text layer has per-line ToUnicode
holes, mimicking the user's Solomon page. 15 body lines at 14pt pitch; lines
6-7 and 11-15 ride a font whose ToUnicode maps only SOME codes (the rest
decode as U+FFFD but stay real letters with real geometry), while the other
lines ride a fully mapped font. Content uses TJ arrays with kern adjustments,
the way justified book text is really emitted."""
import os, zlib

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "testdata")

def stream(d, data):
    return ("<< %s /Length %d >>" % (d, len(data))).encode("latin-1") + b"\nstream\n" + data + b"\nendstream"

def hexstr(b):
    return "<" + b.hex().upper() + ">"

# codes 0x20-0x7E map via a full bfrange; ligature fi = 0xFB01-style single
# byte codes chosen at 0x80 (fi), 0x81 (fl) for the PARTIAL font: mapped codes
# cover letters, holes hit the ligatures only, like the real book's layer.
FULL_CMAP = """ /CIDInit /ProcSet findresource begin
12 dict begin
begincmap
1 begincodespacerange
<00> <FF> endcodespacerange
1 beginbfrange
<20> <7E> <0020> endbfrange
2 beginbfchar
<80> <FB01>
<81> <FB02>
endbfchar
endcmap
end
"""

# partial: only spaces and a few letters; everything else = no mapping = FFFD
PARTIAL_CMAP = """ /CIDInit /ProcSet findresource begin
12 dict begin
begincmap
1 begincodespacerange
<00> <FF> endcodespacerange
1 beginbfrange
<20> <20> <0020> endbfrange
1 beginbfchar
<53> <0053>
endbfchar
endcmap
end
"""

LINES = [
    ("F", "inscription by Solomon proclaiming: 'my father did not have a palace/"),
    ("F", "temple, but I built a palace/temple', conveying pride emphasized by"),
    ("F", "contrast with a previous lack. On this basis the theological explanation"),
    ("F", "might have developed according to which David had been punished for"),
    ("F", "his faults (for having organized the 'census' or rather the military con-"),
    ("P", "scription, for having shed innocent blood) by being deemed unworthy to"),
    ("P", "build the temple of Yahweh. This theological condemnation, incidentally,"),
    ("F", "is used by 'biblical archaeology' to justify the fact that (in Jerusalem"),
    ("F", "elsewhere) there are no remains of large building works that can be attrib-"),
    ("F", "uted to him. But this reasoning makes even less sense of the invisibility"),
    ("P", "of the building activity ascribed to Solomon who, according to the Bible,"),
    ("P", "was a great builder."),
    ("F", "Solomon's building activity, of which the construction of the temple of"),
    ("F", "Yahweh is the most famous, includes also the construction of fortifications"),
    ("F", "and stables in some cities (1 Kgs 9.15-19), both in the immediate vicinity"),
]

def esc(s):
    out = bytearray()
    for ch in s:
        if ch == "f" and False: pass
        out.append(ord(ch) if ord(ch) < 128 else 0x3F)
    return bytes(out)

def tj_line(text):
    # split into 3 chunks with kern adjustments between: the justified shape
    parts = []
    n = len(text)
    cuts = [n // 3, 2 * n // 3]
    prev = 0
    items = []
    for c in list(cuts) + [n]:
        chunk = text[prev:c]
        if chunk:
            items.append("(" + chunk.replace("\\", r"\\").replace("(", r"\(").replace(")", r"\)") + ")")
        if c != n:
            items.append("-37")
        prev = c
    return "[" + " ".join(items) + "]TJ"

content = ["BT"]
y = 720
for which, text in LINES:
    font = "/F1" if which == "F" else "/F2"
    content.append("%s 11 Tf 72 %d Td" % (font, y))
    content.append(tj_line(text))
    y -= 14
content.append("ET")
content_bytes = "\n".join(content).encode("latin-1")

objs = {}
objs[1] = b"<< /Type /Catalog /Pages 2 0 R >>"
objs[2] = b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"
objs[3] = (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
           b"/Resources << /Font << /F1 4 0 R /F2 5 0 R >> >> /Contents 6 0 R >>")
objs[4] = b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding /ToUnicode 7 0 R >>"
objs[5] = b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding /ToUnicode 8 0 R >>"
objs[6] = stream("", zlib.compress(content_bytes))
objs[7] = stream("", zlib.compress(FULL_CMAP.encode("latin-1")))
objs[8] = stream("", zlib.compress(PARTIAL_CMAP.encode("latin-1")))

# assemble
head = b"%PDF-1.4\n"
body = bytearray(head)
offsets = {}
for num in sorted(objs):
    offsets[num] = len(body)
    body += (b"%d 0 obj\n" % num) + objs[num] + b"\nendobj\n"
xref_pos = len(body)
maxn = max(objs)
body += b"xref\n0 %d\n" % (maxn + 1)
body += b"0000000000 65535 f \n"
for num in range(1, maxn + 1):
    body += b"%010d 00000 n \n" % offsets[num]
body += b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (maxn + 1, xref_pos)

os.makedirs(OUT, exist_ok=True)
with open(os.path.join(OUT, "pagehole.pdf"), "wb") as f:
    f.write(bytes(body))
print("wrote", os.path.join(OUT, "pagehole.pdf"), len(body), "bytes")
