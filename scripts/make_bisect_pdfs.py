#!/usr/bin/env python3
"""Minimal bisect PDFs for the pagehole zero-letters case."""
import os, zlib

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "testdata")

def stream(d, data):
    return ("<< %s /Length %d >>" % (d, len(data))).encode("latin-1") + b"\nstream\n" + data + b"\nendstream"

def build(name, content, extra_objs=None, use_f2=False):
    objs = {}
    content_num = 5 if use_f2 else 4
    objs[1] = b"<< /Type /Catalog /Pages 2 0 R >>"
    objs[2] = b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>"
    res = b"/Font << /F1 4 0 R" + (b" /F2 5 0 R" if use_f2 else b"") + b" >>"
    objs[3] = (b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << "
               + res + b" >> /Contents %d 0 R >>" % content_num)
    objs[4] = b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>"
    if use_f2:
        objs[5] = b"<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman /Encoding /WinAnsiEncoding >>"
    objs[content_num] = stream("", content if isinstance(content, bytes) else content.encode("latin-1"))
    if extra_objs:
        objs.update(extra_objs)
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
    p = os.path.join(OUT, name)
    with open(p, "wb") as f:
        f.write(bytes(body))
    print("wrote", p)

# a: single line, plain Tj, no ToUnicode
build("bisect_a.pdf", "BT /F1 12 Tf 72 720 Td (Hello World) Tj ET")
# b: three lines, plain Tj
build("bisect_b.pdf", "BT /F1 11 Tf 72 720 Td (line one here) Tj 0 -14 Td (line two here) Tj 0 -14 Td (line three) Tj ET")
# c: TJ array with a kern adjustment
build("bisect_c.pdf", "BT /F1 11 Tf 72 720 Td [(Hello )-37(World)] TJ ET")
# d: like pagehole's real content: two fonts, TJ, multi-line
content = """BT
/F1 11 Tf 72 720 Td
[(inscription by Solomon proclaiming: 'my )-37(father)] TJ
0 -14 Td
/F2 11 Tf
[(scription, for having shed innocent )-37(blood)] TJ
0 -14 Td
/F1 11 Tf
(plain Tj line) Tj
ET"""
build("bisect_d.pdf", content, use_f2=True)
# e: like d but WITHOUT the F2 font switch (single font, multi-line content)
content_e = """BT
/F1 11 Tf 72 720 Td
[(inscription by Solomon )-37(proclaiming)] TJ
0 -14 Td
(plain second line) Tj
ET"""
build("bisect_e.pdf", content_e)
# f: like d but ToUnicode on F1 (the FULL cmap) - pagehole's real shape
FULL = open(os.path.join(OUT, "pagehole.pdf"), "rb").read()
