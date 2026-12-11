#!/usr/bin/env python3
"""Part 3: rewrite Show() to KillerPDF's exact glyph-bounds math."""
p = '/home/z/my-project/docsy2/src/pdf_text.inl'
s = open(p, encoding='utf-8').read()

old = '''            double size = std::max(st.size, 0.000001);
            // KillerPDF's Show: the box is the advance box (no outline reader
            // here), corners pushed through text x CTM and min/maxed.
            Matrix transform = text.Then(st.ctm);
            double left = 0;
            double right = font.GetWidth(ch.code) / 1000 * st.size * st.scale;
            double bottom = font.descent / 1000 * st.size + st.rise;
            double top = font.ascent / 1000 * st.size + st.rise;'''
new = '''            double size = std::max(st.size, 0.000001);
            // KillerPDF's Show, verbatim: the box is the glyph's INK
            // rectangle (BoundsReader: embedded outline -> AFM table), the
            // advance slot filling in only what is missing, corners pushed
            // through text x CTM and min/maxed.
            Matrix transform = text.Then(st.ctm);
            GlyphBox ink;
            bool hasInk = font.InkBounds(ch.code, ink);
            double left = (hasInk ? ink.l : 0) / 1000 * st.size * st.scale;
            double right = (hasInk ? ink.r : font.GetWidth(ch.code)) / 1000 * st.size * st.scale;
            double bottom = (hasInk ? ink.b : font.descent) / 1000 * st.size + st.rise;
            double top = (hasInk ? ink.t : font.ascent) / 1000 * st.size + st.rise;'''
assert old in s
s = s.replace(old, new, 1)
open(p, 'w', encoding='utf-8').write(s)
print('part 3: Show math rewritten')
