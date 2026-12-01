"""Draw the four placeholder pickup icons (white on transparent). Run with system Python + Pillow.

Stand-ins so the pickup projection works before final art exists; replace the PNGs and rerun
CreatePickupProjectionAssets.py, or point Project Settings > Game > Pickup Projection at other textures.
"""
import math
from pathlib import Path
from PIL import Image, ImageDraw

OUT = Path(__file__).parent / 'Art'
SIZE, SS = 256, 4  # final edge, supersampling
N = SIZE * SS
STROKE = 20 * SS


def canvas():
    image = Image.new('L', (N, N), 0)
    return image, ImageDraw.Draw(image)


def pt(x, y):
    """Design space is -1..1 with y up."""
    return ((x * .5 + .5) * N, (.5 - y * .5) * N)


def stroke(draw, points, closed=False, width=STROKE):
    pts = [pt(*p) for p in points]
    if closed:
        pts.append(pts[0])
    draw.line(pts, fill=255, width=width, joint='curve')
    for x, y in pts:
        draw.ellipse((x - width / 2, y - width / 2, x + width / 2, y + width / 2), fill=255)


def fill(draw, points, value=255):
    draw.polygon([pt(*p) for p in points], fill=value)


def finish(image, name):
    alpha = image.resize((SIZE, SIZE), Image.LANCZOS)
    white = Image.new('L', (SIZE, SIZE), 255)
    Image.merge('RGBA', (white, white, white, alpha)).save(OUT / name)


def heal():
    image, draw = canvas()
    # Solid medical cross: the most legible "health" shape at 80 px.
    a, b = .26, .78
    fill(draw, [(-a, b), (a, b), (a, a), (b, a), (b, -a), (a, -a), (a, -b), (-a, -b), (-a, -a), (-b, -a), (-b, a), (-a, a)])
    finish(image, 'T_PickupProjection_Heal.png')


def energy():
    image, draw = canvas()
    bolt = [(.2, .88), (-.46, .0), (-.04, .0), (-.22, -.88), (.48, .16), (.06, .16)]
    fill(draw, bolt)
    stroke(draw, bolt, closed=True, width=int(STROKE * .4))
    finish(image, 'T_PickupProjection_Energy.png')


def guard():
    image, draw = canvas()
    side = [(.66, .62), (.66, .05), (.5, -.38), (.26, -.66), (0, -.84)]
    shield = [(0, .8)] + side + [(-x, y) for x, y in reversed(side[:-1])]
    # Solid, with a notch cut down the middle: line art this small vanishes from the match camera.
    fill(draw, shield)
    stroke(draw, shield, closed=True, width=int(STROKE * .5))
    draw.line([pt(0, .5), pt(0, -.46)], fill=0, width=int(STROKE * .7))
    finish(image, 'T_PickupProjection_Guard.png')


def boost():
    image, draw = canvas()
    # Two stacked chevrons pointing up.
    for base in (.1, -.58):
        stroke(draw, [(-.6, base), (0, base + .58), (.6, base)], width=int(STROKE * 1.5))
    finish(image, 'T_PickupProjection_Boost.png')


OUT.mkdir(exist_ok=True)
heal()
energy()
guard()
boost()
print('wrote', sorted(p.name for p in OUT.glob('T_PickupProjection_*.png')))
