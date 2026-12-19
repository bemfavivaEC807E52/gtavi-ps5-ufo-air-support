#!/usr/bin/env python3
"""Render ufo-airsupport's iFruit home-screen icon: icon.png, 256 x 256 RGBA (Pillow + NumPy, no other assets).

    python scripts/make_icon.py              # -> <ufo-airsupport>/icon.png
    python scripts/make_icon.py out.png      # somewhere else

The picture: a midnight navy / deep teal sky with a radar scope (range rings, bezel ticks, a fading sweep), a luminous
cyan-emerald saucer with a glass dome and rim lights, its beam cone falling to the ground, and a red lock-on reticle
where the beam lands. Drawn 4x larger and scaled down (anti-aliased edges), deterministic (same bytes every run).

layout.py hands the file to FruitBasket, which makes two copies from it: the home-grid icon, cut to a circle
(App(icon_corner=0.5), 256 x 256), and the store's build/icon.bc7 (128 x 128, rounded corners 0.22). Everything that
matters sits inside the circle (radius 0.5 of the size), and the shapes are big and bright enough to read at 128 px."""
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

SIZE = 256                     # the icon FruitBasket expects (home icons are 256 x 256)
SS = 4                         # supersampling: drawn at 1024, scaled down with Lanczos
S = SIZE * SS
HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_OUT = os.path.normpath(os.path.join(HERE, '..', 'icon.png'))


def rgb(h):
    return np.array([int(h[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255.0


# palette (sRGB): the sky, the saucer's cyan-emerald, the lock-on red
SKY_TOP, SKY_BOTTOM, SKY_GLOW = rgb('#030b1c'), rgb('#042c37'), rgb('#0a5560')
RADAR = rgb('#5fe6d8')
HULL_HI, HULL_MID, HULL_LOW, HULL_SHADE = rgb('#d6fff4'), rgb('#41e3c0'), rgb('#0f8f84'), rgb('#08524f')
DOME_LOW, DOME_HI = rgb('#1fa9c9'), rgb('#aef4ff')
GLOW, BEAM, LAMP = rgb('#3dffd2'), rgb('#62ffd9'), rgb('#f2fffb')
LOCK = rgb('#ff3348')

# pixel centres in unit coordinates (0..1 across the icon; y grows downward)
_Y, _X = np.mgrid[0:S, 0:S].astype(np.float32)
U, V = (_X + 0.5) / S, (_Y + 0.5) / S


def px(f):
    """Unit length -> supersampled pixels."""
    return f * S


def box(cx, cy, rx, ry):
    return [px(cx - rx), px(cy - ry), px(cx + rx), px(cy + ry)]


def shape(draw_fn):
    """A coverage mask (0..1) from PIL drawing calls (fill / outline 255)."""
    im = Image.new('L', (S, S), 0)
    draw_fn(ImageDraw.Draw(im))
    return np.asarray(im, np.float32) / 255.0


def blur(mask, radius):
    """A soft copy of a mask (radius in unit lengths), for glows."""
    im = Image.fromarray(np.clip(mask * 255.0 + 0.5, 0, 255).astype(np.uint8))
    return np.asarray(im.filter(ImageFilter.GaussianBlur(px(radius))), np.float32) / 255.0


def over(canvas, color, alpha):
    """Paint color (a 3-vector or an HxWx3 field) over the canvas with coverage alpha."""
    a = np.clip(alpha, 0.0, 1.0)[..., None]
    canvas *= 1.0 - a
    canvas += np.broadcast_to(color, canvas.shape) * a


def light(canvas, color, alpha):
    """Add light (screen blend): glows and the beam brighten without washing out to flat white."""
    a = np.clip(alpha, 0.0, 1.0)[..., None]
    c = np.broadcast_to(color, canvas.shape) * a
    canvas[:] = 1.0 - (1.0 - canvas) * (1.0 - c)


def lerp(a, b, t):
    return a + (b - a) * np.clip(t, 0.0, 1.0)[..., None]


def smooth(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def sky(canvas):
    """Vertical navy -> teal, a teal bloom behind the saucer, darker corners."""
    canvas[:] = lerp(SKY_TOP, SKY_BOTTOM, V ** 1.1)
    bloom = np.clip(1.0 - np.hypot(U - 0.5, (V - 0.43) * 1.15) / 0.56, 0.0, 1.0) ** 2
    light(canvas, SKY_GLOW, bloom * 0.75)
    corner = np.clip((np.hypot(U - 0.5, V - 0.5) - 0.36) / 0.36, 0.0, 1.0) ** 1.6
    canvas *= (1.0 - 0.5 * corner)[..., None]
    # a few faint stars, kept off the saucer and the beam
    rng = np.random.default_rng(1976)
    stars = np.zeros((S, S), np.float32)
    placed = 0
    while placed < 22:
        x, y = rng.uniform(0.08, 0.92), rng.uniform(0.06, 0.70)
        if abs(x - 0.5) < 0.40 and 0.20 < y < 0.58: continue      # the saucer and its glow
        if abs(x - 0.5) < 0.26 and y > 0.44: continue              # the beam
        if math.hypot(x - 0.5, y - 0.5) > 0.47: continue           # outside the home grid's circle
        r = rng.uniform(0.0022, 0.0042)
        a = rng.uniform(0.35, 0.8)
        stars = np.maximum(stars, a * shape(lambda d: d.ellipse(box(x, y, r, r), fill=255)))
        placed += 1
    light(canvas, rgb('#cffcff'), stars)


def radar(canvas):
    """Range rings, bezel ticks and a faint crosshair round the centre, and a sweep fading behind its leading edge."""
    cx = cy = 0.5
    w = px(0.0058)
    rings = shape(lambda d: [d.ellipse(box(cx, cy, r, r), outline=255, width=int(round(w))) for r in (0.165, 0.30, 0.435)])
    over(canvas, RADAR, rings * 0.20)

    def ticks(d):
        for k in range(24):
            a = math.radians(k * 15)
            r0 = 0.435 - (0.034 if k % 6 == 0 else 0.018)
            d.line([(px(cx + r0 * math.cos(a)), px(cy + r0 * math.sin(a))),
                    (px(cx + 0.435 * math.cos(a)), px(cy + 0.435 * math.sin(a)))], fill=255, width=int(round(w)))
    over(canvas, RADAR, shape(ticks) * 0.30)
    cross = shape(lambda d: [d.line([(px(cx), px(cy - 0.435)), (px(cx), px(cy + 0.435))], fill=255, width=int(round(w * 0.8))),
                             d.line([(px(cx - 0.435), px(cy)), (px(cx + 0.435), px(cy))], fill=255, width=int(round(w * 0.8)))])
    over(canvas, RADAR, cross * 0.08)
    # the sweep: upper right, leading edge at -32 deg (y down), 80 deg of fading trail
    ang = np.degrees(np.arctan2(V - cy, U - cx))
    lead, span = -32.0, 80.0
    t = (ang - (lead - span)) / span
    r = np.hypot(U - cx, V - cy)
    inside = (t >= 0.0) & (t <= 1.0) & (r < 0.435)
    sweep = np.where(inside, np.clip(t, 0, 1) ** 2.2, 0.0) * (0.35 + 0.65 * np.clip(r / 0.435, 0, 1))
    light(canvas, RADAR, sweep * 0.20)
    a = math.radians(lead)
    edge = shape(lambda d: d.line([(px(cx), px(cy)), (px(cx + 0.435 * math.cos(a)), px(cy + 0.435 * math.sin(a)))],
                                  fill=255, width=int(round(w))))
    light(canvas, RADAR, edge * 0.40)
    # a contact blip on the sweep's leading edge
    bx, by = cx + 0.30 * math.cos(a), cy + 0.30 * math.sin(a)
    blip = shape(lambda d: d.ellipse(box(bx, by, 0.010, 0.010), fill=255))
    light(canvas, RADAR, blur(blip, 0.012) * 0.8)
    light(canvas, rgb('#e6fffb'), blip * 0.9)


# the saucer (unit coordinates)
CX, CY = 0.5, 0.385                # hull centre
HULL = (0.335, 0.083)              # hull half-width / half-height
DOME = (0.5, 0.318, 0.135, 0.115)  # dome centre and radii (its lower half hides behind the hull)
SKIRT = (0.5, 0.452, 0.165, 0.038) # the underside ring the beam leaves from
BEAM_TOP, BEAM_BOTTOM = 0.462, 0.800
BEAM_W0, BEAM_W1 = 0.080, 0.205    # beam half-widths at the top and at the ground
TARGET = (0.5, 0.792)              # where the beam lands: the lock-on reticle


def beam(canvas):
    t = (V - BEAM_TOP) / (BEAM_BOTTOM - BEAM_TOP)
    hw = BEAM_W0 + (BEAM_W1 - BEAM_W0) * np.clip(t, 0, 1)
    side = np.clip((hw - np.abs(U - 0.5)) / 0.016, 0.0, 1.0)
    # the bottom follows the ground ellipse (rx = BEAM_W1, ry = 0.042)
    ground = BEAM_BOTTOM + 0.042 * np.sqrt(np.clip(1.0 - ((U - 0.5) / BEAM_W1) ** 2, 0.0, 1.0))
    bottom = np.clip((ground - V) / 0.012, 0.0, 1.0)
    top = np.clip((V - BEAM_TOP) / 0.01, 0.0, 1.0)
    fade = 0.60 * (1.0 - np.clip(t, 0, 1)) ** 1.15 + 0.12
    scan = 0.86 + 0.14 * np.cos(2.0 * math.pi * (V - BEAM_TOP) / 0.034)
    a = side * bottom * top * fade * scan
    core = np.exp(-((U - 0.5) / (hw * 0.42)) ** 2) * 0.38 * (1.0 - np.clip(t, 0, 1)) * bottom * top
    light(canvas, BEAM, a + core)
    # the lit ground: a soft pool and its rim
    gx, gy = 0.5, BEAM_BOTTOM
    pool = shape(lambda d: d.ellipse(box(gx, gy, BEAM_W1, 0.042), fill=255))
    light(canvas, BEAM, blur(pool, 0.02) * 0.45)
    rim = shape(lambda d: d.ellipse(box(gx, gy, BEAM_W1, 0.042), outline=255, width=int(round(px(0.006)))))
    light(canvas, BEAM, rim * 0.55)


def saucer(canvas):
    hull = shape(lambda d: d.ellipse(box(CX, CY, *HULL), fill=255))
    dome = shape(lambda d: d.ellipse(box(*DOME), fill=255))
    skirt = shape(lambda d: d.ellipse(box(*SKIRT), fill=255))
    body = np.maximum(np.maximum(hull, dome), skirt)
    # bloom behind the whole craft
    light(canvas, GLOW, blur(body, 0.05) * 0.70)
    light(canvas, GLOW, blur(body, 0.018) * 0.45)
    # the skirt (under the hull): dark, with a bright emitter ring at its foot
    over(canvas, lerp(HULL_LOW, HULL_SHADE, (V - (SKIRT[1] - SKIRT[3])) / (2 * SKIRT[3])), skirt)
    emit = shape(lambda d: d.ellipse(box(SKIRT[0], SKIRT[1] + 0.012, 0.09, 0.018), fill=255))
    light(canvas, LAMP, blur(emit, 0.012) * 0.9)
    light(canvas, BEAM, emit)
    # the dome: deep cyan glass, lighter at the top, a specular highlight at the upper left
    dcx, dcy, drx, dry = DOME
    over(canvas, lerp(DOME_HI, DOME_LOW, (V - (dcy - dry)) / (1.3 * dry)), dome * 0.96)
    spec = shape(lambda d: d.ellipse(box(dcx - 0.045, dcy - 0.055, 0.04, 0.022), fill=255))
    light(canvas, rgb('#ffffff'), blur(spec, 0.006) * 0.75)
    dome_rim = shape(lambda d: d.arc(box(*DOME), 200, 340, fill=255, width=int(round(px(0.005)))))
    light(canvas, rgb('#e8ffff'), dome_rim * 0.55)
    # the hull: a lens, bright on top, cyan-emerald in the middle, shaded below its equator
    top = CY - HULL[1]
    tt = (V - top) / (2 * HULL[1])
    col = np.where((tt < 0.42)[..., None], lerp(HULL_HI, HULL_MID, tt / 0.42), lerp(HULL_MID, HULL_LOW, (tt - 0.42) / 0.58))
    over(canvas, col, hull)
    # a darker band just under the equator, its lights in a row along the front
    band = hull * smooth(0.50, 0.58, tt) * (1.0 - smooth(0.80, 0.92, tt))
    over(canvas, HULL_SHADE, band * 0.55)
    lamps = np.zeros((S, S), np.float32)
    for k in range(7):
        th = math.radians(28 + k * (124 / 6))
        x, y = CX + 0.285 * math.cos(th), CY + 0.010 + 0.045 * math.sin(th)
        lamps = np.maximum(lamps, shape(lambda d: d.ellipse(box(x, y, 0.0125, 0.0105), fill=255)))
    light(canvas, GLOW, blur(lamps, 0.012) * 0.9)
    over(canvas, LAMP, lamps)
    # a rim light along the hull's top edge
    rim = shape(lambda d: d.arc(box(CX, CY, *HULL), 190, 350, fill=255, width=int(round(px(0.0055)))))
    light(canvas, rgb('#f0fffa'), rim * 0.75)


def reticle(canvas):
    """The red lock-on: four arcs on the diagonals, four ticks on the axes, a centre pip."""
    cx, cy = TARGET
    r, w = 0.082, int(round(px(0.0115)))

    def draw(d):
        for c in (45, 135, 225, 315):
            d.arc(box(cx, cy, r, r), c - 24, c + 24, fill=255, width=w)
        for k in range(4):
            a = math.radians(k * 90)
            d.line([(px(cx + 0.050 * math.cos(a)), px(cy + 0.050 * math.sin(a))),
                    (px(cx + 0.122 * math.cos(a)), px(cy + 0.122 * math.sin(a)))], fill=255, width=w)
        d.ellipse(box(cx, cy, 0.0125, 0.0125), fill=255)
    m = shape(draw)
    over(canvas, rgb('#1a0006'), blur(m, 0.008) * 0.55)    # a dark halo: the red stays crisp on the bright beam
    light(canvas, LOCK, blur(m, 0.016) * 0.55)
    over(canvas, LOCK, m)


def render():
    canvas = np.zeros((S, S, 3), np.float32)
    sky(canvas)
    radar(canvas)
    beam(canvas)
    saucer(canvas)
    reticle(canvas)
    rgb8 = np.clip(canvas * 255.0 + 0.5, 0, 255).astype(np.uint8)
    big = Image.fromarray(rgb8, 'RGB').convert('RGBA')
    return big.resize((SIZE, SIZE), Image.LANCZOS)


def main(argv):
    out = os.path.abspath(argv[1]) if len(argv) > 1 else DEFAULT_OUT
    im = render()
    assert im.size == (SIZE, SIZE) and im.mode == 'RGBA'
    im.save(out, optimize=True)
    print('wrote %s (%dx%d %s)' % (out, im.width, im.height, im.mode))


if __name__ == '__main__':
    main(sys.argv)
