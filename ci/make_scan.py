# The OCR self-test's scan: the sample's own lines rastered onto paper at
# ~150 dpi and wrapped into an image PDF - the file a scanner hands over,
# with no text layer for the engine to lean on.
import sys
from PIL import Image, ImageDraw, ImageFont

img = Image.new('L', (1240, 1754), 255)
d = ImageDraw.Draw(img)
f1 = ImageFont.truetype('arial.ttf', 48)
f2 = ImageFont.truetype('arial.ttf', 32)
d.text((100, 150), 'Tiny PDF - page 1', font=f1, fill=0)
d.text((100, 300), 'Native Windows PDF reader.', font=f2, fill=0)
d.text((100, 380), 'Small, fast, no dependencies.', font=f2, fill=0)
d.text((100, 520), 'Scroll with the wheel, select text with the mouse.', font=f2, fill=0)
img.save(sys.argv[1], 'PDF', resolution=150.0)
