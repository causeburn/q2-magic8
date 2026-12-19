"""Cuts assets/reference.png into the game's layers, at the Q2's 375 x 320.

Writes assets/*.bin (premultiplied 0xAARRGGBB words, little-endian) and assets/assets.h
(their sizes and places, and the pixel font). Needs Pillow and numpy.
"""
import math, os, sys
from collections import deque
import numpy as np
from PIL import Image, ImageFilter, ImageFont, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
A = os.path.join(ROOT, 'assets')
FONT = os.path.join(HERE, 'LiberationSans-Bold.ttf')

ref = np.asarray(Image.open(os.path.join(A, 'reference.png')).convert('RGB')).astype(np.float32)
N = ref.shape[0]
CX, CY = 627, 679   # the ball's centre in the reference
RB = 478            # its outer edge, white line included
LQ = 384            # the liquid's edge
APEX, BASEY, HALF = (625, 410), 845, 320  # the pyramid
SW, SH = 375, 320
S = 320 / N         # the reference square fills the height
OX = 27             # and sits in the middle: (375 - 320) / 2, rounded down

yy, xx = np.mgrid[0:N, 0:N]
RR = np.hypot(xx - CX, yy - CY)
ANG = np.arctan2(yy - CY, xx - CX)


def tri_inside(x, y, shrink=0):
    t = (y - APEX[1]) / (BASEY - APEX[1])
    k = math.hypot(HALF, BASEY - APEX[1]) / (BASEY - APEX[1])
    return (y <= BASEY - shrink) & (t >= 0) & (np.abs(x - APEX[0]) <= HALF * t - shrink * k)


# ---- the background: the sunburst carried on under the ball ----
def no_ball(img):
    out = img.copy()
    m = RR < RB + 8
    r2 = RB + 14 + np.mod(RB - RR[m], 26)
    X = np.clip((CX + np.cos(ANG[m]) * r2).astype(int), 0, N - 1)
    Y = np.clip((CY + np.sin(ANG[m]) * r2).astype(int), 0, N - 1)
    out[m] = img[Y, X]
    return out


def clean_sides(img):
    """the title's far ends, which the wider layer would show: sunburst from nearer the centre"""
    out = img.copy()
    m = (yy < 270) & ((xx < 130) | (xx >= 1120))
    X = (CX + (xx[m] - CX) * .7).astype(int)
    Y = (CY + (yy[m] - CY) * .7).astype(int)
    out[m] = img[Y, X]
    return out


def background():
    nb = no_ball(ref)
    fg = Image.fromarray(nb.astype(np.uint8)).resize((320, 320), Image.LANCZOS)
    s2 = .30
    bw = round(N * s2)
    bg = Image.fromarray(clean_sides(nb).astype(np.uint8)).resize((bw, bw), Image.LANCZOS)
    cx_s, cy_s = OX + .5 + CX * S, CY * S
    canvas = Image.new('RGB', (SW, SH))
    canvas.paste(bg, (round(cx_s - CX * s2), round(cy_s - CY * s2)))
    alpha = np.ones((320, 320), np.float32)
    F = 10
    for i in range(F):
        alpha[:, i] = np.minimum(alpha[:, i], i / F)
        alpha[:, 319 - i] = np.minimum(alpha[:, 319 - i], i / F)
    canvas.paste(fg, (OX, 0), Image.fromarray((alpha * 255).astype(np.uint8)))
    a = np.asarray(canvas).astype(np.float32)
    return np.dstack([a, np.full((SH, SW), 255.)])


# ---- layers: full-reference RGBA (premultiplied), scaled and cropped ----
def shrink(rgba):
    """premultiplied full-size layer to the screen's scale; returns (x, y, w, h, array)"""
    out = np.zeros((320, 320, 4), np.float32)
    for c in range(4):
        out[..., c] = np.asarray(Image.fromarray(rgba[..., c].astype(np.float32), 'F').resize((320, 320), Image.LANCZOS))
    out = np.clip(out, 0, 255)
    live = (out[..., 3] > 1) | (out[..., :3].max(2) > 2)
    ys, xs = np.nonzero(live)
    y0, y1, x0, x1 = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
    return x0 + OX, y0, x1 - x0, y1 - y0, out[y0:y1, x0:x1]


LIQ = np.array([1, 2, 6.])


def ball_layer():
    rgb = ref.copy()
    rgb[RR < LQ] = LIQ
    a = np.clip(RB + 3 - RR, 0, 1) * 255
    return shrink(np.dstack([rgb * a[..., None] / 255, a]))


def title_layer():
    H = 300
    wh = Image.fromarray(((ref[:H].min(2) > 165) * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(9))
    white = np.asarray(wh) > 0
    seen = np.zeros((H, N), bool)
    q = deque()
    for x in range(N):
        for y in (0, H - 1):
            if not white[y, x]: seen[y, x] = True; q.append((y, x))
    for y in range(H):
        for x in (0, N - 1):
            if not white[y, x] and not seen[y, x]: seen[y, x] = True; q.append((y, x))
    while q:
        y, x = q.popleft()
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            Y, X = y + dy, x + dx
            if 0 <= Y < H and 0 <= X < N and not seen[Y, X] and not white[Y, X]:
                seen[Y, X] = True; q.append((Y, X))
    m = Image.fromarray((~seen * 255).astype(np.uint8)).filter(ImageFilter.MinFilter(5)).filter(ImageFilter.MaxFilter(5))
    m = np.asarray(m) > 0
    m &= RR[:H] > RB + 2
    full = np.zeros((N, N, 4), np.float32)
    full[:H][m] = np.dstack([ref[:H], np.full((H, N), 255.)])[m]
    return shrink(full)


def erase_text(img):
    out = img.copy()
    pts = [(430, 140), (480, 147), (560, 179), (640, 200), (700, 200), (760, 182), (820, 178), (850, 200)]
    ys, bs = zip(*pts)
    for y in range(APEX[1] + 30, BASEY - 6):
        B = float(np.interp(y, ys, bs))
        xs = np.arange(APEX[0] - HALF, APEX[0] + HALF)
        inside = xs[tri_inside(xs, np.full_like(xs, y), 24)]
        if len(inside): out[y, inside[0]:inside[-1] + 1] = (0, 16, B)
    def edge(y): return HALF * (y - APEX[1]) / (BASEY - APEX[1])
    for y in range(575, 750):
        src = 790 if y > 660 else 565
        for side in (-1, 1):
            ex, sx = APEX[0] + side * edge(y), APEX[0] + side * edge(src)
            for d in range(-50, 51):
                out[y, int(round(ex + d))] = img[src, int(round(sx + d))]
        B = float(np.interp(y, ys, bs))
        l, r = int(APEX[0] - edge(y) + 51), int(APEX[0] + edge(y) - 51)
        if r > l: out[y, l:r] = (0, 16, B)
    return out


def pyramid_layer(img):
    """opaque inside the triangle, glow outside it adds to whatever is behind"""
    inside = tri_inside(xx, yy, -3) & (RR < LQ)
    glow = (RR < LQ - 14) & tri_inside(xx, yy, -70) & ~inside
    full = np.zeros((N, N, 4), np.float32)
    full[inside] = np.dstack([img, np.full((N, N), 255.)])[inside]
    g = np.clip(img - LIQ, 0, 255)
    full[..., :3][glow] = g[glow]
    return shrink(full)


# ---- the pixel font ----
def font_glyphs(px):
    f = ImageFont.truetype(FONT, px)
    asc, desc = f.getmetrics()
    h = asc + desc
    glyphs = []
    for c in range(32, 127):
        ch = chr(c)
        adv = round(f.getlength(ch))
        l, t, r, b = f.getbbox(ch)
        w = max(adv, r) + 1
        im = Image.new('L', (w, h), 0)
        ImageDraw.Draw(im).text((0, 0), ch, font=f, fill=255)
        bits = (np.asarray(im) > 120).astype(np.uint8)
        glyphs.append((adv, w, bits))
    cap = f.getbbox('H')
    return h, cap[1], cap[3] - cap[1], glyphs


def premul_words(arr):
    a = np.clip(arr + .5, 0, 255).astype(np.uint32)
    return (a[..., 3] << 24) | (a[..., 0] << 16) | (a[..., 1] << 8) | a[..., 2]


def main():
    out_h = ['/* tools/assets.py from assets/reference.png: do not edit */']
    def put(name, x, y, w, h, arr):
        premul_words(arr).astype('<u4').tofile(os.path.join(A, name + '.bin'))
        out_h.append(f'#define {name.upper()}_X {x}\n#define {name.upper()}_Y {y}\n#define {name.upper()}_W {w}\n#define {name.upper()}_H {h}')
    bg = background()
    put('bg', 0, 0, SW, SH, bg)
    put('ball', *ball_layer())
    put('title', *title_layer())
    put('pyr_start', *pyramid_layer(ref))
    put('pyr_clean', *pyramid_layer(erase_text(ref)))
    sx = lambda X: OX + X * S
    out_h.append(f'#define BALL_CX {sx(CX):.2f}f\n#define BALL_CY {CY * S:.2f}f\n#define LIQ_R {LQ * S:.2f}f')
    out_h.append(f'#define PYR_APEX_X {sx(APEX[0]):.2f}f\n#define PYR_APEX_Y {APEX[1] * S:.2f}f\n'
                 f'#define PYR_BASE_Y {BASEY * S:.2f}f\n#define PYR_HALF {HALF * S:.2f}f')
    out_h.append(f'#define LIQ_RGB 0x{int(LIQ[0]):02x}{int(LIQ[1]):02x}{int(LIQ[2]):02x}u')
    for name, px in (('big', 20), ('small', 17)):
        h, top, cap, gl = font_glyphs(px)
        bits, offs, advs, ws = [], [], [], []
        for adv, w, b in gl:
            offs.append(len(bits)); advs.append(adv); ws.append(w)
            bits.extend(int(v) for v in b.flatten())
        out_h.append(f'#define FONT_{name.upper()}_H {h}\n#define FONT_{name.upper()}_TOP {top}\n#define FONT_{name.upper()}_CAP {cap}')
        out_h.append(f'static const unsigned char font_{name}_adv[95] = {{{",".join(map(str, advs))}}};')
        out_h.append(f'static const unsigned char font_{name}_w[95] = {{{",".join(map(str, ws))}}};')
        out_h.append(f'static const unsigned short font_{name}_off[95] = {{{",".join(map(str, offs))}}};')
        # packed one bit a pixel
        packed = [sum(bits[i + j] << j for j in range(8) if i + j < len(bits)) for i in range(0, len(bits), 8)]
        out_h.append(f'static const unsigned char font_{name}_bits[{len(packed)}] = {{{",".join(map(str, packed))}}};')
    with open(os.path.join(A, 'assets.h'), 'w') as f:
        f.write('\n'.join(out_h) + '\n')
    # a look at each layer
    if len(sys.argv) > 1:
        Image.fromarray(np.clip(bg[..., :3], 0, 255).astype(np.uint8)).save(sys.argv[1])


if __name__ == '__main__':
    main()
