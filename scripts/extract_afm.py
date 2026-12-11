#!/usr/bin/env python3
"""Extract KillerPDF's PdfStandardGlyphBounds AFM data blob into a C++
include for docsy's port. The data is Adobe's AFM metrics for the 14 standard
fonts: 'Font;glyph=l,b,r,t,advance ...' lines. Output: src/afm_glyphs.inc
with a function that fills a static map once."""
import re

SRC = "/home/z/my-project/KillerPDF/engine/KillerPdf.Engine/Fonts/PdfStandardGlyphBounds.cs"
OUT = "/home/z/my-project/docsy2/src/afm_glyphs.inc"

cs = open(SRC, encoding="utf-8").read()
m = re.search(r'private const string Data = """\n(.*?)\n\s*"""', cs, re.S)
assert m, "Data blob not found"
data = m.group(1)

# sanity: how many fonts, how many glyphs total
fonts = [ln for ln in data.split("\n") if ln.strip()]
total = sum(len(ln.split(";")[1].split()) for ln in fonts)
print(f"{len(fonts)} fonts, {total} glyph entries")

lines = []
lines.append("// Generated from KillerPDF's PdfStandardGlyphBounds.cs (Adobe AFM data,")
lines.append("// the 14 standard PDF fonts). Regenerate with scripts/extract_afm.py.")
lines.append("// Format per font line: 'Name;glyph=l,b,r,t,advance ...'")
lines.append("static const char* kAfmGlyphData =")
for ln in fonts:
    name = ln.split(";")[0]
    lines.append(f'    "{name}\\n"')
lines[-1] = lines[-1] + ";"
# store the glyph bodies separately to keep line lengths sane: append raw data
# as one escaped string per font after the names - simpler: embed whole lines.
# Instead, regenerate: one C string per font line.
lines = ["// Generated from KillerPDF's PdfStandardGlyphBounds.cs (Adobe AFM data,",
         "// the 14 standard PDF fonts). Regenerate with scripts/extract_afm.py.",
         "static const char* kAfmGlyphData ="]
for ln in fonts:
    esc = ln.replace("\\", "\\\\").replace('"', '\\"')
    lines.append(f'    "{esc}\\n"')
lines[-1] += ";"
open(OUT, "w", encoding="utf-8").write("\n".join(lines) + "\n")
print(f"wrote {OUT}")
