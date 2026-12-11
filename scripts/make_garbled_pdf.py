#!/usr/bin/env python3
"""garbled_tokens.pdf v2: malformed tokens that kill a REGION, not the tail.
Shapes real damaged files carry, each followed by more live text:
  - line 6: a stray ')' between operators (KillerPDF: throw + resync)
  - line 11: a malformed number '12..5' in the Td
  - line 13: a hex string with a stray non-hex byte (recovery skips it)
  - line 7: a non-name dict key in a BDC properties dict (garbage ']' inside)
Every line after each malformed token must still read."""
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

LINES = [
    "inscription by Solomon proclaiming: 'my father did not have a palace/",
    "temple, but I built a palace/temple', conveying pride emphasized by",
    "contrast with a previous lack. On this basis the theological explanation",
    "might have developed according to which David had been punished for",
    "his faults (for having organized the 'census' or rather the military con-",
    "SCRIPTION LINE BEFORE STRAY PAREN, for having shed blood) by",   # 6: live text before
    "being deemed unworthy to build the temple of Yahweh.",           # 7: must survive the ')'
    "This theological condemnation, incidentally, is used by 'biblical",
    "archaeology' to justify the fact that (in Jerusalem and elsewhere)",
    "there are no remains of large building works that can be attributed",
    "to him. But this reasoning makes even less sense of the invisibility",  # 11: malformed number follows
    "of the building activity ascribed to Solomon who, according to the",
    "Bible, was a great builder.",                                     # 13: hex with stray byte
    "Solomon's building activity, of which the construction of the temple",
    "of Yahweh is the most famous, includes the construction of fortifications",
]

content = ["BT /F1 11 Tf"]
y = 720
for i, text in enumerate(LINES):
    if i == 5:
        content.append("1 0 0 1 72 %d Tm (%s) Tj" % (y, esc(text)))
        content.append(")")                       # stray closer: no matching open
    elif i == 10:
        # a malformed number as a STRAY OPERAND: readers that take operands
        # from the end (docsy) or resync past bad tokens (KillerPDF) both
        # keep the operator that follows
        content.append("12..5 1 0 0 1 72 %d Tm (%s) Tj" % (y, esc(text)))
    elif i == 12:
        hexpart = text.encode("latin-1").hex().upper()
        badhex = "<" + hexpart[:10] + "Z" + hexpart[10:] + ">"
        content.append("1 0 0 1 72 %d Tm %s Tj" % (y, badhex))
    else:
        content.append("1 0 0 1 72 %d Tm (%s) Tj" % (y, esc(text)))
    y -= 14
content.append("ET")
content_bytes = "\n".join(content).encode("latin-1")

objs = {
    1: b"<< /Type /Catalog /Pages 2 0 R >>",
    2: b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    3: (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
        b"/Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>"),
    4: b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>",
    5: stream("/Filter /FlateDecode", zlib.compress(content_bytes)),
}
with open(os.path.join(OUT, "garbled_tokens.pdf"), "wb") as f:
    f.write(assemble(objs))
print("wrote garbled_tokens.pdf (v2: stray ), malformed number, bad hex)")
