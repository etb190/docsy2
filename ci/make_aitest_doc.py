# The heapwatch session driver's document. Twelve pages of real text whose
# text layer MISSES two lines per page - the ink for those lines rides in as
# PIL-rendered image strips (ink but no layer, exactly the publisher's
# hidden scan-OCR shape whose holes the user's screenshots caught). Every
# page therefore books an ink audit, most pages turn out sparse, flights
# render and OCR them, landings install and adopt - the full churn of the
# user's real session, under the heap-validating build.
import os
import sys
from PIL import Image, ImageDraw, ImageFont
from reportlab.lib.pagesizes import A4, letter
from reportlab.pdfgen import canvas


def _font(sz):
    for name in ('arial.ttf', 'DejaVuSans.ttf',
                 '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf'):
        try:
            return ImageFont.truetype(name, sz)
        except OSError:
            pass
    raise SystemExit('no truetype font for the hole strips')


fh = _font(46)   # ~300dpi strip text: crisp enough for the engine to read

WORDS = ("Windows reader selection engine audit sparse layer flight landing "
         "cache install adopt park rebuild battery handle order direction "
         "letter glyph metric canvas buffer queue raster signal channel").split()

out = sys.argv[1]
base = os.path.dirname(os.path.abspath(out))
c = canvas.Canvas(out)
PAGES = 12
for pg in range(PAGES):
    ps = letter if pg % 3 else A4
    W, H = ps
    c.setPageSize(ps)
    if pg == 0:
        c.setFont('Helvetica-Bold', 22)
        c.drawString(72, H - 96, 'Heapwatch driver document')
    c.setFont('Helvetica', 11)
    y = H - 140
    holes = []
    for li in range(14):
        text = ' '.join(WORDS[(pg * 7 + li * 3) % len(WORDS):][:8])
        if li in (3, 9) or (pg % 4 == 0 and li == 6):
            holes.append((text, 72, y - 4))     # ink only, no layer
        else:
            c.drawString(72, y, text)           # real text layer
        y -= 34
    if holes:
        # the strips: one image per page, each hole line's text on white
        strip = Image.new('L', (1400, 60 * len(holes)), 255)
        d = ImageDraw.Draw(strip)
        for k, (text, _, _) in enumerate(holes):
            d.text((8, k * 60 + 6), text, font=fh, fill=0)
        spng = os.path.join(base, f'hw-p{pg}.png')
        strip.save(spng)
        for k, (_, x, yy) in enumerate(holes):
            c.drawImage(spng, x, yy - 6, width=480, height=16)
        os.remove(spng)
    c.showPage()
c.save()
print(f'aitest doc: {PAGES} pages, {PAGES * 2}+ hole lines -> {out}')
