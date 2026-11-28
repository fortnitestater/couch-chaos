# Builds models/masking.png: the masking units, the decorated panels that hang across all the lanes over the pin decks and hide the
# pinsetters, like in a real bowling centre. One continuous cosmic-bowling mural (neon swooshes, pins, balls, stars) with the lane
# numbers on a dark band along the bottom. 11 lanes, numbered 1..11 from left to right as seen from the approach.
# The band is 20.35 m x 1.5 m in the game (aspect ~13.6); the texture is 4096 x 512 (mipmaps), so it is drawn wide and squeezed.
#   python native/tools/make_masking.py
import math, os, random
from PIL import Image, ImageDraw, ImageFont, ImageFilter

LANES, W0, H = 11, 6966, 512
W = 4096
here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, '..', '..', 'models', 'masking.png')
FONT = 'C:/Windows/Fonts/segoeuib.ttf'
random.seed(7)
lw = W0 / LANES
band = int(H * 0.2)

im = Image.new('RGB', (W0, H))
d = ImageDraw.Draw(im)
for y in range(H):   # deep night gradient
    t = y / H
    d.line([(0, y), (W0, y)], fill=(int(18 + 40 * t), int(10 + 6 * t), int(53 + 40 * t)))
for _ in range(900):  # stars
    x, y, r = random.uniform(0, W0), random.uniform(0, H - band), random.choice([1, 1, 1, 2, 2, 3])
    c = random.choice([(255, 255, 255), (200, 220, 255), (255, 220, 250)])
    d.ellipse([x - r, y - r, x + r, y + r], fill=c)

# neon ribbons that run the whole width, drawn with a soft glow under a bright core
glow = Image.new('RGB', (W0, H)); g = ImageDraw.Draw(glow)
core = Image.new('RGBA', (W0, H), (0, 0, 0, 0)); c = ImageDraw.Draw(core)
ribbons = [((34, 211, 238), 0.33, 0.9, 0.0, 26), ((255, 62, 165), 0.52, 1.3, 1.7, 30), ((255, 212, 59), 0.7, 0.7, 3.1, 18)]
for col, yc, freq, ph, th in ribbons:
    pts = [(x, (H - band) * (yc + 0.16 * math.sin(x / W0 * math.pi * 2 * freq * 3 + ph))) for x in range(0, W0 + 20, 20)]
    g.line(pts, fill=col, width=th * 3)
    c.line(pts, fill=col + (255,), width=th)
    c.line(pts, fill=(255, 255, 255, 200), width=max(2, th // 4))
glow = glow.filter(ImageFilter.GaussianBlur(22))
im = Image.blend(im, glow, 0.0)
im = Image.fromarray(__import__('numpy').clip(__import__('numpy').asarray(im, dtype='int16') + __import__('numpy').asarray(glow, dtype='int16') * 0.8, 0, 255).astype('uint8'))
im.paste(core, (0, 0), core)
d = ImageDraw.Draw(im)

def pin(cx, base, h, tilt=0.0):
    """a ten-pin, flat cartoon style, white with two red neck stripes"""
    prof = [(0, 0), (0.07, 0), (0.105, 0.05), (0.15, 0.24), (0.157, 0.34), (0.135, 0.5), (0.085, 0.65), (0.062, 0.73), (0.075, 0.84), (0.082, 0.92), (0.06, 0.98), (0, 1.0)]
    layer = Image.new('RGBA', (int(h * 0.6), int(h * 1.1)), (0, 0, 0, 0)); l = ImageDraw.Draw(layer)
    cxl, by = layer.width / 2, h * 1.05
    poly = [(cxl + x * h, by - y * h) for x, y in prof] + [(cxl - x * h, by - y * h) for x, y in reversed(prof)]
    l.polygon(poly, fill=(250, 248, 240, 255), outline=(30, 20, 60, 255), width=4)
    for y0, y1 in ((0.66, 0.69), (0.715, 0.745)):
        def wx(y):
            for (xa, ya), (xb, yb) in zip(prof, prof[1:]):
                if ya <= y <= yb: return xa + (xb - xa) * (y - ya) / max(1e-6, yb - ya)
            return 0
        l.polygon([(cxl - wx(y0) * h, by - y0 * h), (cxl + wx(y0) * h, by - y0 * h), (cxl + wx(y1) * h, by - y1 * h), (cxl - wx(y1) * h, by - y1 * h)], fill=(214, 40, 57, 255))
    l.ellipse([cxl - 0.05 * h, by - 0.95 * h, cxl - 0.01 * h, by - 0.88 * h], fill=(255, 255, 255, 255))
    layer = layer.rotate(tilt, resample=Image.BICUBIC, expand=True)
    im.paste(layer, (int(cx - layer.width / 2), int(base - layer.height + h * 0.08)), layer)

def ball(cx, cy, r, col):
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=col, outline=(20, 10, 40), width=5)
    d.ellipse([cx - r * 0.55, cy - r * 0.65, cx - r * 0.1, cy - r * 0.25], fill=tuple(min(255, v + 90) for v in col))   # shine
    for dx, dy in ((0.25, -0.15), (0.45, 0.05), (0.2, 0.15)): d.ellipse([cx + dx * r - r * 0.09, cy + dy * r - r * 0.09, cx + dx * r + r * 0.09, cy + dy * r + r * 0.09], fill=(20, 10, 40))
    for k in range(4):  # speed lines
        y = cy - r * 0.6 + k * r * 0.4; d.line([(cx - r * 1.2 - k * 25, y), (cx - r * 2.6 - k * 25, y)], fill=(255, 255, 255), width=6)

BALLS = [(255, 62, 165), (34, 211, 238), (124, 58, 237), (255, 146, 43), (64, 192, 87)]
for i in range(LANES):
    x0 = i * lw; cxm = x0 + lw / 2; base = H - band - 18
    if i % 2 == 0:   # a little pin family, one knocked over
        pin(cxm - 120, base, 260, 0); pin(cxm - 10, base, 290, -8); pin(cxm + 110, base, 240, 24)
        ball(cxm + 230, base - 80, 70, BALLS[i % len(BALLS)])
    else:            # a big ball with a burst of stars
        ball(cxm + 30, base - 150, 120, BALLS[i % len(BALLS)])
        for k in range(8):
            a = k * math.pi / 4; r0, r1 = 160, 230
            d.line([(cxm + 30 + math.cos(a) * r0, base - 150 + math.sin(a) * r0), (cxm + 30 + math.cos(a) * r1, base - 150 + math.sin(a) * r1)], fill=(255, 212, 59), width=10)
    d.line([(x0, 0), (x0, H)], fill=(8, 6, 22), width=8)   # the seams between the masking panels

# the bottom band with the lane numbers
d.rectangle([0, H - band, W0, H], fill=(11, 8, 32))
d.line([(0, H - band), (W0, H - band)], fill=(255, 212, 59), width=6)
f = ImageFont.truetype(FONT, int(band * 0.78))
fs = ImageFont.truetype(FONT, int(band * 0.3))
for i in range(LANES):
    cxm = i * lw + lw / 2
    d.text((cxm, H - band / 2), str(i + 1), font=f, fill=(255, 255, 255), anchor='mm')
    for sx in (-1, 1): d.ellipse([cxm + sx * lw * 0.3 - 9, H - band / 2 - 9, cxm + sx * lw * 0.3 + 9, H - band / 2 + 9], fill=(255, 212, 59))   # small studs either side

im = im.resize((W, H), Image.LANCZOS)
im.save(out, optimize=True)
print('wrote', os.path.normpath(out), os.path.getsize(out), 'bytes')
