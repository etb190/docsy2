# The OCR self-test's scans. scan.pdf: the sample's own lines rastered onto
# paper at ~150 dpi and wrapped into an image PDF - the file a scanner hands
# over, with no text layer for the engine to lean on. scan_partial.pdf: the
# SAME raster wrapped with an INVISIBLE text layer (render mode 3) that maps
# only some lines - the shape of a publisher's hidden scan-OCR that missed
# lines, whose holes the ink audit must catch: the lines the layer hides are
# exactly the ones the engine reads whole.
import os
import sys
from PIL import Image, ImageDraw, ImageFont

img = Image.new('L', (1240, 1754), 255)
d = ImageDraw.Draw(img)
def _font(sz):
    for name in ('arial.ttf', 'DejaVuSans.ttf',      # the Windows runner ships
                 '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf'):   # arial; Linux
        try:                                         # verification falls back
            return ImageFont.truetype(name, sz)
        except OSError:
            pass
    raise SystemExit('no truetype font for the scan raster')
f1 = _font(48)
f2 = _font(32)
LINES = [
    ('Tiny PDF - page 1', 100, 150, f1),
    ('Native Windows PDF reader.', 100, 300, f2),
    ('Small, fast, no dependencies.', 100, 380, f2),
    ('Scroll with the wheel, select text with the mouse.', 100, 520, f2),
]
for s, x, y, f in LINES:
    d.text((x, y), s, font=f, fill=0)
img.save(sys.argv[1], 'PDF', resolution=150.0)

# the partial layer: Helvetica's metrics sit close enough to arial's for the
# audit's line bands; the first two lines map, the last two stay unmapped -
# the holes the user saw (mid-page lines dead while their neighbors select)
from reportlab.lib.pagesizes import A4
from reportlab.pdfgen import canvas

W, H = A4
sc = W / 1240.0
png = sys.argv[1] + '.scan.png'
img.save(png)
part = os.path.join(os.path.dirname(os.path.abspath(sys.argv[1])), 'scan_partial.pdf')
c = canvas.Canvas(part, pagesize=A4)
c.drawImage(png, 0, 0, width=W, height=H)   # the scan fills the page: the ink
                                            # is the image's, only mapping rides
MAPPED = 2
for i, (s, x, y, f) in enumerate(LINES):
    if i >= MAPPED:
        continue
    t = c.beginText()
    t.setTextRenderMode(3)                  # invisible text: the layer maps the
    t.setFont('Helvetica', f.size * sc)     # line without painting it
    t.setTextOrigin(x * sc, H - (y + f.size * 0.78) * sc)
    t.textLine(s)
    c.drawText(t)
c.showPage()
c.save()
os.remove(png)
print('scan.pdf + scan_partial.pdf written (the hidden layer maps %d of %d lines)' % (MAPPED, len(LINES)))
