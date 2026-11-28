# Builds the fight cage's printed canvas and its chain-link, like a real MMA octagon:
#   models/cage_canvas.png  1024 x 1024: the octagon (corners at 0, 45, 90... degrees, touching the square's edges), transparent outside.
#                           Light canvas, a dark octagon stripe in from the fence, a big centre logo, sponsor prints, red / blue corners.
#                           Image x = world +x, image down = world +z (the plane's texture coordinates), seen from above.
#   models/chainlink.png    64 x 64 tile of black vinyl-coated diamond mesh, transparent between the wires (repeats, mipmapped)
#   python native/tools/make_cage.py
import math, os
from PIL import Image, ImageDraw, ImageFont

S = 2; N = 1024 * S; C = N / 2
here = os.path.dirname(os.path.abspath(__file__)); M = os.path.join(here, '..', '..', 'models')
FONT = 'C:/Windows/Fonts/segoeuib.ttf'; FONTB = 'C:/Windows/Fonts/bahnschrift.ttf'

def octa(r, rot=0.0): return [(C + math.cos(k * math.pi / 4 + rot) * r, C + math.sin(k * math.pi / 4 + rot) * r) for k in range(8)]

im = Image.new('RGBA', (N, N), (226, 227, 231, 0)); d = ImageDraw.Draw(im)
d.polygon(octa(C), fill=(226, 227, 231, 255))
# a faint woven grain
for y in range(0, N, 6 * S): d.line([(0, y), (N, y)], fill=(219, 220, 225, 255), width=1)
mask = Image.new('L', (N, N), 0); ImageDraw.Draw(mask).polygon(octa(C), fill=255)
# the dark stripe round the inside of the fence
d.polygon(octa(C * 0.86), fill=(30, 34, 52, 255)); d.polygon(octa(C * 0.815), fill=(226, 227, 231, 255))
for y in range(0, N, 6 * S): pass
# red and blue corners (the fighters' corners: red toward -x -z, blue toward +x +z)
for ang, col in ((math.pi * 1.25, (201, 42, 42, 255)), (math.pi * 0.25, (28, 126, 214, 255))):
    tip = (C + math.cos(ang) * C, C + math.sin(ang) * C)   # the corner fills along both fence sides, out to the stripe
    nb = [(C + math.cos(ang + s * math.pi / 4) * C, C + math.sin(ang + s * math.pi / 4) * C) for s in (-1, 1)]
    q = [(tip[0] + (p[0] - tip[0]) * 0.3, tip[1] + (p[1] - tip[1]) * 0.3) for p in nb]
    d.polygon([tip, q[0], (C + math.cos(ang) * C * 0.84, C + math.sin(ang) * C * 0.84), q[1]], fill=col)
# the centre logo
r0 = C * 0.3
d.ellipse([C - r0, C - r0, C + r0, C + r0], fill=(22, 26, 46, 255), outline=(255, 212, 59, 255), width=10 * S)
d.ellipse([C - r0 * 0.86, C - r0 * 0.86, C + r0 * 0.86, C + r0 * 0.86], outline=(255, 255, 255, 90), width=3 * S)
f1 = ImageFont.truetype(FONT, int(r0 * 0.36)); f2 = ImageFont.truetype(FONTB, int(r0 * 0.19))
d.text((C, C - r0 * 0.2), 'COUCH', font=f1, fill=(255, 255, 255, 255), anchor='mm')
d.text((C, C + r0 * 0.2), 'CHAOS', font=f1, fill=(255, 255, 255, 255), anchor='mm')
d.text((C, C + r0 * 0.58), 'FIGHT NIGHT', font=f2, fill=(255, 212, 59, 255), anchor='mm')
# sponsor prints between the logo and the stripe, each reading outward from the centre
fs = ImageFont.truetype(FONT, int(C * 0.06))
for k, (txt, col) in enumerate([('STRIKE BOWLING', (214, 51, 108)), ('SMASH TENNIS', (28, 126, 214)), ('AIR HOCKEY', (240, 140, 0)), ('SNOW TYCOON', (32, 160, 140))]):
    ang = k * math.pi / 2 + math.pi / 8
    lay = Image.new('RGBA', (int(C * 0.6), int(C * 0.13)), (0, 0, 0, 0)); ld = ImageDraw.Draw(lay)
    ld.rounded_rectangle([0, 0, lay.width - 1, lay.height - 1], 14 * S, fill=col + (235,))
    ld.text((lay.width / 2, lay.height / 2), txt, font=fs, fill=(255, 255, 255, 255), anchor='mm')
    lay = lay.rotate(-math.degrees(ang) - 90, expand=True, resample=Image.BICUBIC)
    cx, cy = C + math.cos(ang) * C * 0.6, C + math.sin(ang) * C * 0.6
    im.alpha_composite(lay, (int(cx - lay.width / 2), int(cy - lay.height / 2)))
d = ImageDraw.Draw(im)
im.putalpha(Image.composite(im.getchannel('A'), Image.new('L', (N, N), 0), mask))
im = im.resize((1024, 1024), Image.LANCZOS)
im.save(os.path.join(M, 'cage_canvas.png'), optimize=True)

# chain-link: two diagonal wires per tile, dark grey vinyl with a lighter edge, transparent between
T = 64 * 4; ch = Image.new('RGBA', (T, T), (40, 42, 48, 0)); cd = ImageDraw.Draw(ch)
for off in (-T, 0, T):
    cd.line([(off, 0), (off + T, T)], fill=(32, 34, 40, 255), width=9); cd.line([(off, T), (off + T, 0)], fill=(32, 34, 40, 255), width=9)
    cd.line([(off, 0), (off + T, T)], fill=(84, 88, 98, 255), width=3); cd.line([(off, T), (off + T, 0)], fill=(84, 88, 98, 255), width=3)
ch = ch.resize((64, 64), Image.LANCZOS)
ch.save(os.path.join(M, 'chainlink.png'))
print('wrote cage_canvas.png and chainlink.png')
