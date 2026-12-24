# Generates src/docsy.ico and logo.png (run locally: python ci/make_icon.py)
#
# The mark is the app itself: the caption bar's charcoal grain tile, one white
# page with a dog-ear, and a single green bolt cutting the page corner to
# corner - the toolbar's own #1ea54c, the tiny-and-fast promise said in one
# glyph, with two speed sparks trailing the strike. Pure Pillow, fixed seed,
# so the bake is byte-identical every run.
from PIL import Image, ImageDraw, ImageFilter, ImageChops
import random

S = 1024

# --- tile: charcoal vertical gradient with the app's film grain -----------
tile = Image.new("RGB", (S, S))
td = ImageDraw.Draw(tile)
TOP, BOT = (0x23, 0x24, 0x25), (0x16, 0x17, 0x18)
for y in range(S):
    t = y / (S - 1)
    td.line([(0, y), (S, y)], fill=tuple(int(TOP[i] + (BOT[i] - TOP[i]) * t) for i in range(3)))
rng = random.Random(20261224)
noise = Image.new("L", (S, S))
noise.putdata(bytes(max(0, min(255, int(128 + rng.gauss(0, 5)))) for _ in range(S * S)))
tile = ImageChops.add(tile, noise.convert("RGB"), 1, -128)   # mean-preserving grain

img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
tm = Image.new("L", (S, S), 0)
ImageDraw.Draw(tm).rounded_rectangle([40, 40, S - 40, S - 40], radius=230, fill=255)
img.paste(tile, (0, 0), tm)

# --- page: white, rounded, dog-ear top-right, soft shadow -----------------
PX0, PY0, PX1, PY1 = 287, 215, 737, 737
PRAD = 54

sh = Image.new("RGBA", (S, S), (0, 0, 0, 0))
ImageDraw.Draw(sh).rounded_rectangle([PX0 + 6, PY0 + 8, PX1 + 6, PY1 + 8],
                                     radius=PRAD, fill=(20, 10, 40, 95))
sh = sh.filter(ImageFilter.GaussianBlur(14))
img = Image.alpha_composite(img, sh)

pm = Image.new("L", (S, S), 0)
pd = ImageDraw.Draw(pm)
pd.rounded_rectangle([PX0, PY0, PX1, PY1], radius=PRAD, fill=255)
pd.polygon([(585, PY0), (PX1, PY0), (PX1, 330)], fill=0)    # clip the corner
img.paste((255, 255, 255, 255), (0, 0), pm)

# the fold: the cut corner flipped back onto the sheet, white paper on white
# paper said by one thin dark outline - and the head's wedge passes over its
# right corner, exactly as the concept layered them
FLAP = [(585, 215), (737, 330), (620, 365)]
d = ImageDraw.Draw(img)
d.polygon(FLAP, fill=(255, 255, 255, 255))
d.line(FLAP + [FLAP[0]], fill=(40, 40, 40, 255), width=5, joint="curve")

# --- bolt: traced from the chosen concept, vertex by vertex ----------------
# A sharp tip opening into a short wedge, the deep first notch cut where the
# wedge hands the stroke its diagonal, one broad stroke down the page, the
# second notch handing off to the needle, and the needle running past the
# page's bottom-left corner onto the dark.
BOLT = [
    (809, 286),   # the tip, on the tile right of the page
    (776, 398),   # wedge bottom, SE side
    (668, 401),   # the step under the wedge into the stroke
    (601, 445),   # the upper stroke's SE edge, riding the diagonal
    (561, 512),   # the upper stroke's SE bottom
    (630, 545),   # the zigzag: the jog spikes out SE before the lower stroke
    (550, 601),   # the lower stroke's SE edge
    (490, 645),
    (467, 668),   # the stroke hands off to the needle
    (423, 690),   # the needle's SE edge
    (378, 734),
    (334, 757),
    (267, 801),
    (234, 824),   # the tail tip, past the page's corner
    (245, 801),   # the needle's NW edge back up
    (267, 779),
    (289, 757),
    (312, 734),
    (334, 712),
    (356, 690),
    (378, 668),
    (412, 634),
    (423, 601),   # needle top: the second notch's lip
    (420, 560),   # the lower stroke's NW top corner
    (334, 579),   # the jog's NW cut, down to the upper stroke's corner
    (334, 534),   # the upper stroke's NW edge up
    (356, 501),
    (378, 468),   # the upper stroke's NW top corner
    (698, 350),   # the first notch cut, deep up-right to the wedge
    (731, 326),   # the wedge's NW edge, back to the tip
    (764, 287),
]
bm = Image.new("L", (S, S), 0)
ImageDraw.Draw(bm).polygon(BOLT, fill=255)

# diagonal ramp: bright green at the strike -> deep green at the needle tail
C0, C1 = (51, 198, 97), (21, 138, 58)
TIP, TAIL = BOLT[0], BOLT[13]
d0, d1 = (S - TIP[0]) + TIP[1], (S - TAIL[0]) + TAIL[1]
g = 256
grad = Image.new("RGB", (g, g))
gd = ImageDraw.Draw(grad)
for yy in range(g):
    for xx in range(g):
        t = min(1.0, max(0.0, ((S - xx * S // g) + yy * S // g - d0) / (d1 - d0)))
        gd.point((xx, yy), fill=tuple(int(C0[i] + (C1[i] - C0[i]) * t) for i in range(3)))
img.paste(grad.resize((S, S), Image.BILINEAR), (0, 0), bm)

# the facet: a darker green bevel hugging the bolt's lower-right edge, the
# crease the concept drew along its strike - it breaks the stroke into
# planes, so the zigzag reads even where the eye wants a swoosh
SE = BOLT[:14]                                   # tip .. tail tip, CW edge
inner = []
for i in range(len(SE)):
    a, b, c = SE[max(0, i - 1)], SE[i], SE[min(len(SE) - 1, i + 1)]
    dx, dy = c[0] - a[0], c[1] - a[1]
    L = (dx * dx + dy * dy) ** 0.5 or 1
    nx, ny = -dy / L, dx / L
    if (480 - b[0]) * nx + (540 - b[1]) * ny < 0:
        nx, ny = -nx, -ny                          # point into the bolt
    inner.append((b[0] + nx * 20, b[1] + ny * 20))
ov = Image.new("RGBA", (S, S), (0, 0, 0, 0))
ImageDraw.Draw(ov).polygon(SE + inner[::-1], fill=(6, 52, 20, 78))
img = Image.alpha_composite(img, ov)

img.resize((512, 512), Image.LANCZOS).save("logo.png")
img.save("src/docsy.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48),
                                 (64, 64), (128, 128), (256, 256)])
print("ok")
