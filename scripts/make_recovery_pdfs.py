#!/usr/bin/env python3
"""Regression PDFs for the mid-page dead-lines bugs:
  flate_cut.pdf     one page, content split across TWO Flate streams; the
                    second stream's deflate data is CORRUPTED mid-way (a
                    flipped byte), so a strict inflater fails it whole while
                    KillerPDF's salvage keeps the prefix. The lines before the
                    corruption must survive in docsy too.
  font_broken.pdf   a mid-page /Tf names a font resource that resolves to a
                    STREAM, not a dict; the lines after it must survive as
                    U+FFFD letters (placeholder font), not vanish.
Both mimic the user's Solomon page: full-width body lines at 14pt pitch."""
import os, zlib

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "testdata")

def stream(d, data):
    return ("<< %s /Length %d >>" % (d, len(data))).encode("latin-1") + b"\nstream\n" + data + b"\nendstream"

def assemble(objs, root=1):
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
    body += b"trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (maxn + 1, root, xref)
    return bytes(body)

def page_objs(content_streams, font_obj=7):
    """Objects: 1 catalog, 2 pages, 3 page (Contents array), 4 font F1,
    5/6 content streams, 7 free-ish placeholder (unused), font_obj = the
    number used for the font. Returns dict."""
    objs = {
        1: b"<< /Type /Catalog /Pages 2 0 R >>",
        2: b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        3: (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
            b"/Resources << /Font << /F1 4 0 R /F2 8 0 R >> >> "
            b"/Contents [%s] >>" % b" ".join(b"%d 0 R" % (5 + i) for i in range(len(content_streams)))),
        4: b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>",
        8: b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>",
    }
    for i, cs in enumerate(content_streams):
        objs[5 + i] = stream("/Filter /FlateDecode", zlib.compress(cs))
    return objs

def lines_block(y0, lines):
    # Tm per line: absolute positioning the way real book pages emit it
    # (a bare Td after Tj COMPOUNDS from the current line's start, which
    # is legal but not what any producer writes for full paragraphs)
    out = ["BT /F1 11 Tf"]
    for i, t in enumerate(lines):
        out.append("1 0 0 1 72 %d Tm (%s) Tj" % (y0 - i * 14, t.replace("\\", r"\\").replace("(", r"\(").replace(")", r"\)")))
    out.append("ET")
    return "\n".join(out).encode("latin-1")

# ---- flate_cut.pdf: two streams, the second corrupted mid-way ----
top = lines_block(720, [
    "inscription by Solomon proclaiming: 'my father did not have",
    "a palace/temple, but I built a palace/temple', conveying",
])
bottom_lines = [
    "the pride emphasized by contrast with a previous lack.",
    "On this basis the theological explanation might have",
    "developed according to which David had been punished.",
]
bottom = lines_block(664, bottom_lines)
# TRUNCATED TAIL: keep the first 3/4 of the deflate payload and drop the
# rest - the classic damaged-stream shape (a download cut short, a broken
# incremental save). The strict inflater fails the stream whole; the salvage
# keeps the clean inflated prefix, so the lines before the cut survive.
corrupt = zlib.compress(bottom)[: max(6, (len(zlib.compress(bottom)) * 3) // 4)]
objs = {
    1: b"<< /Type /Catalog /Pages 2 0 R >>",
    2: b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    3: (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
        b"/Resources << /Font << /F1 4 0 R >> >> /Contents [5 0 R 6 0 R] >>"),
    4: b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>",
    5: stream("/Filter /FlateDecode", zlib.compress(top)),
    6: stream("/Filter /FlateDecode", bytes(corrupt)),
}
with open(os.path.join(OUT, "flate_cut.pdf"), "wb") as f:
    f.write(assemble(objs))
print("wrote flate_cut.pdf")

# ---- font_broken.pdf: mid-page Tf to a resource that is a stream ----
content = b"""BT
/F1 11 Tf 1 0 0 1 72 720 Tm
(inscription by Solomon proclaiming:) Tj
/F2 11 Tf 1 0 0 1 72 706 Tm
(the lines after the broken font must) Tj
1 0 0 1 72 692 Tm
(survive as selectable letters) Tj
/F1 11 Tf 1 0 0 1 72 678 Tm
(and switch back cleanly) Tj
ET"""
objs = {
    1: b"<< /Type /Catalog /Pages 2 0 R >>",
    2: b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    3: (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
        b"/Resources << /Font << /F1 4 0 R /F2 5 0 R >> >> /Contents 6 0 R >>"),
    4: b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>",
    5: stream("", b"this is a stream, not a font dictionary"),
    6: stream("/Filter /FlateDecode", zlib.compress(content)),
}
with open(os.path.join(OUT, "font_broken.pdf"), "wb") as f:
    f.write(assemble(objs))
print("wrote font_broken.pdf")

# ---- pagehole.pdf rebuilt with correct numbering (the original intent) ----
def full_cmap():
    return b"""/CIDInit /ProcSet findresource begin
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
def partial_cmap():
    return b"""/CIDInit /ProcSet findresource begin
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
def esc(t):
    return t.replace("\\", r"\\").replace("(", r"\(").replace(")", r"\)")
content = ["BT"]
y = 720
for which, text in LINES:
    content.append("%s 11 Tf 1 0 0 1 72 %d Tm (%s) Tj" % ("/F1" if which == "F" else "/F2", y, esc(text)))
    y -= 14
content.append("ET")
objs = {
    1: b"<< /Type /Catalog /Pages 2 0 R >>",
    2: b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
    3: (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] "
        b"/Resources << /Font << /F1 4 0 R /F2 5 0 R >> >> /Contents 6 0 R >>"),
    4: b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding /ToUnicode 7 0 R >>",
    5: b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding /ToUnicode 8 0 R >>",
    6: stream("/Filter /FlateDecode", zlib.compress("\n".join(content).encode("latin-1"))),
    7: stream("/Filter /FlateDecode", zlib.compress(full_cmap())),
    8: stream("/Filter /FlateDecode", zlib.compress(partial_cmap())),
}
with open(os.path.join(OUT, "pagehole.pdf"), "wb") as f:
    f.write(assemble(objs))
print("wrote pagehole.pdf (fixed numbering)")
