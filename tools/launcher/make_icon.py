"""Tough Launcher's icon, drawn in code (standard library only).

    python3 tools/launcher/make_icon.py

writes tools/launcher/launcher.icns (16 to 1024 px, PNG inside), which build.sh puts in the .app because
it has the main file's name, tools/launcher/launcher.ico (16 to 256 px, PNG inside) for Windows, which
tools/launcher/launcher.rc gives the exe and its window, tools/launcher/logo.h (128 px, which the launcher
draws in its window) and tools/launcher/launcher.png (256 px) to look at.

The look - a machine, made with care:
    behind      a vortex of light turning into the depth, blue and violet threads, a few sparks
    around      clockwork in brass: a toothed ring with its lightening holes, two gears meshing with it
                tooth for tooth (their spokes and hubs), a dial of 60 marks, a fine scale of 120 inside it,
                two orbits crossing behind
    in the middle   the engine's cube, its three faces each telling one thing the launcher does, drawn
                lying in the face: a gear (the engine, building), >_ (the build's log), play (running)
Every shape is drawn from its distance to the pixel, so the edges are smooth. 1024 px is drawn and the
big sizes are averaged down from it; 32 and 16 px get the glow and the cube alone, as small icons do.
"""
import base64
import math
import os
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
TAU = 2 * math.pi


def hexc(v):
    return ((v >> 16) & 255) / 255.0, ((v >> 8) & 255) / 255.0, (v & 255) / 255.0


def mix(a, b, t):
    return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t)


def clamp(v, lo=0.0, hi=1.0):
    return lo if v < lo else hi if v > hi else v


def add(c, light, k):
    return (min(c[0] + light[0] * k, 1.0), min(c[1] + light[1] * k, 1.0), min(c[2] + light[2] * k, 1.0))


# ---------------------------------------------------------------- shapes, as distances

def sd_round_rect(x, y, cx, cy, hw, hh, r):
    qx, qy = abs(x - cx) - hw + r, abs(y - cy) - hh + r
    return math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - r


def sd_segment(x, y, ax, ay, bx, by, w):
    """A stroke from a to b, w thick each side, round ends."""
    ex, ey = bx - ax, by - ay
    t = clamp(((x - ax) * ex + (y - ay) * ey) / (ex * ex + ey * ey))
    return math.hypot(x - ax - ex * t, y - ay - ey * t) - w


class Convex:
    """A convex polygon, its edges moved in by `inset`, its corners rounded by r."""

    def __init__(self, pts, inset=0.0, r=0.0):
        n = len(pts)
        area = sum(pts[i][0] * pts[(i + 1) % n][1] - pts[(i + 1) % n][0] * pts[i][1] for i in range(n))
        if area < 0:
            pts = pts[::-1]
        lines = []
        for i in range(n):
            (x0, y0), (x1, y1) = pts[i], pts[(i + 1) % n]
            dx, dy = x1 - x0, y1 - y0
            ln = math.hypot(dx, dy)
            nx, ny = dy / ln, -dx / ln                       # outward, for corners in this order
            lines.append((nx, ny, nx * x0 + ny * y0 - inset - r))
        inner = []
        for i in range(n):
            a, b = lines[i - 1], lines[i]
            det = a[0] * b[1] - a[1] * b[0]
            inner.append(((a[2] * b[1] - a[1] * b[2]) / det, (a[0] * b[2] - a[2] * b[0]) / det))
        self.pts, self.lines, self.r = inner, lines, r

    def dist(self, x, y):
        inside = max(nx * x + ny * y - c for nx, ny, c in self.lines)
        if inside <= 0:
            return inside - self.r
        best = 1e9
        n = len(self.pts)
        for i in range(n):
            (ax, ay), (bx, by) = self.pts[i], self.pts[(i + 1) % n]
            ex, ey = bx - ax, by - ay
            t = clamp(((x - ax) * ex + (y - ay) * ey) / (ex * ex + ey * ey))
            best = min(best, math.hypot(x - ax - ex * t, y - ay - ey * t))
        return best - self.r


def sd_teeth(r, th, n, root, tip, phase, fill=0.5):
    """Gear teeth round a circle: n of them from `root` out to `tip`, the first at angle `phase`.
    `fill`: how much of each pitch a tooth takes at its middle; the teeth narrow towards their tips."""
    step = TAU / n
    a = th - phase
    a -= round(a / step) * step                              # the nearest tooth, turned to lie along x
    tx, ty = r * math.cos(a), r * math.sin(a)
    mid = (root + tip) / 2
    half = (tip - root) / 2
    w = step * mid * fill * 0.5 * (1.15 - 0.3 * clamp((tx - root) / (tip - root)))   # a little tapered
    return sd_round_rect(tx, ty, mid, 0.0, half, w, min(w, half) * 0.35)


def sd_gear(lx, ly, n, rp, h, phase, hole, hub, rim, spokes):
    """A whole gear at the origin: n teeth on pitch radius rp, h tall; a hole, a hub, a rim, spokes."""
    r = math.hypot(lx, ly)
    th = math.atan2(ly, lx)
    body = r - (rp - h * 0.5)
    d = min(body, sd_teeth(r, th, n, rp - h * 0.6, rp + h * 0.5, phase))
    d = max(d, hole - r)
    if spokes:
        step = TAU / spokes
        a = th - phase - step / 2
        a -= round(a / step) * step
        spoke = abs(r * math.sin(a)) - 0.0055                # half width of a spoke
        window = max(hub - r, r - rim, -spoke)               # the openings between the spokes
        d = max(d, -window)
    return d


class Face:
    """A face of the cube: a square in 3D, a parallelogram on screen. Its marks are drawn in its own square
    (a, b in 0..1) and their distances brought back to the screen's."""

    def __init__(self, origin, u, v, inset, r, ca, cb):
        self.o, self.u, self.v = origin, u, v
        p = [origin, (origin[0] + u[0], origin[1] + u[1]),
             (origin[0] + u[0] + v[0], origin[1] + u[1] + v[1]), (origin[0] + v[0], origin[1] + v[1])]
        self.shape = Convex(p, inset, r)
        det = u[0] * v[1] - u[1] * v[0]
        self.inv = (v[1] / det, -v[0] / det, -u[1] / det, u[0] / det)
        self.scale = math.sqrt(abs(det))                     # a face unit on screen, on average
        self.ca, self.cb = ca, cb

    def local(self, x, y):
        dx, dy = x - self.o[0], y - self.o[1]
        i = self.inv
        return i[0] * dx + i[1] * dy, i[2] * dx + i[3] * dy


def mark_gear(a, b):                                         # the top: the engine
    x, y = a - 0.5, b - 0.5
    r = math.hypot(x, y)
    d = min(r - 0.235, sd_teeth(r, math.atan2(y, x), 8, 0.22, 0.335, 0.0, 0.55))
    d = max(d, 0.1 - r)
    return d


def mark_prompt(a, b):                                       # the left: >_ the log
    w = 0.058
    d = sd_segment(a, b, 0.24, 0.30, 0.45, 0.50, w)
    d = min(d, sd_segment(a, b, 0.45, 0.50, 0.24, 0.70, w))
    return min(d, sd_segment(a, b, 0.55, 0.70, 0.77, 0.70, w))


PLAY = Convex([(0.33, 0.24), (0.33, 0.76), (0.79, 0.50)], 0.0, 0.05)


def mark_play(a, b):                                         # the right: running
    return PLAY.dist(a, b)


# ---------------------------------------------------------------- colours and the parts' places

BODY = 824 / 1024                                            # macOS's icon grid: the body, its corners
RADIUS = 185.4 / 1024
DEEP, EDGE = hexc(0x0E1F45), hexc(0x05070E)
GLOW, CORE = hexc(0x3F86FF), hexc(0xBFE3FF)
CYAN, VIOLET, AMBER = hexc(0x4CC9FF), hexc(0x7A5CFF), hexc(0xFFB25C)
BRASS_D, BRASS_L, BRASS_HI = hexc(0x6B4E22), hexc(0xC9A257), hexc(0xFFE6A8)
STEEL = hexc(0x9DB6DD)
TOP_A, TOP_B = hexc(0xB4D3FF), hexc(0x8DB9FF)
LEFT_A, LEFT_B = hexc(0x4F90FF), hexc(0x2F6BDC)
RIGHT_A, RIGHT_B = hexc(0x2A5BC4), hexc(0x183C8C)
MARK_ON_LIGHT = hexc(0x1F4AA8)
WHITE = (1.0, 1.0, 1.0)

RING_IN, RING_ROOT, RING_PITCH, RING_TEETH = 0.292, 0.318, 0.327, 60
RING_H = 0.019
SAT_TEETH = 12
SAT_PITCH = RING_PITCH * SAT_TEETH / RING_TEETH              # the same tooth size: they mesh
SAT_DIST = RING_PITCH + SAT_PITCH
SATS = []
for ang in (-math.pi / 4, 3 * math.pi / 4):                  # upper right and lower left: a point symmetry
    cx, cy = 0.5 + SAT_DIST * math.cos(ang), 0.5 + SAT_DIST * math.sin(ang)
    # the ring has a gap where it meets the gear (its teeth sit at multiples of 6 degrees, 45 is between),
    # so the gear has a tooth pointing back at the ring's centre
    SATS.append((cx, cy, ang + math.pi))
ORBITS = [(math.radians(28), 0.425, 0.128), (math.radians(-28), 0.425, 0.128)]


def cube(cx, cy, R, gap, rnd):
    c30 = math.cos(math.radians(30))
    T = (cx, cy - R)
    UR = (cx + R * c30, cy - R / 2)
    UL = (cx - R * c30, cy - R / 2)
    LL = (cx - R * c30, cy + R / 2)
    C = (cx, cy)
    B = (cx, cy + R)
    vec = lambda p, q: (q[0] - p[0], q[1] - p[1])
    faces = [(Face(UL, vec(UL, T), vec(UL, C), gap, rnd, TOP_A, TOP_B), mark_gear, MARK_ON_LIGHT),
             (Face(UL, vec(UL, C), vec(UL, LL), gap, rnd, LEFT_A, LEFT_B), mark_prompt, WHITE),
             (Face(C, vec(C, UR), vec(C, B), gap, rnd, RIGHT_A, RIGHT_B), mark_play, WHITE)]
    return faces, (cy - R, cy + R, cx - R * c30, cx + R * c30)


BIG = cube(0.5, 0.5, 0.215, 0.0036, 0.009)
SMALL = cube(0.5, 0.5, 0.31, 0.012, 0.03)


def brass(th, t):
    """Brass lit from the top left; t across the part, 0..1, a bright band along its middle."""
    light = 0.5 + 0.5 * math.cos(th + 2.356)
    base = mix(BRASS_D, BRASS_L, 0.2 + 0.75 * light)
    return mix(base, BRASS_HI, 0.45 * (1 - abs(2 * t - 1)) ** 2 * light)


def ink(col, d, color, aa, alpha=1.0):
    a = clamp(0.5 - d / aa) * alpha
    return mix(col, color, a) if a > 0 else col


def hash2(i, j):
    h = (i * 374761393 + j * 668265263) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return (h & 0xFFFF) / 65535.0, ((h >> 16) & 0xFFFF) / 65535.0


# ---------------------------------------------------------------- the picture

def machine(col, x, y, r, th, aa):
    """Everything behind the cube: the vortex, the light, the clockwork."""
    lr = math.log(max(r, 1e-3))
    fall = clamp((r - 0.05) / 0.12) * clamp((0.62 - r) / 0.3)
    s1 = 0.5 + 0.5 * math.sin(th * 3 + lr * 7.5)
    s2 = 0.5 + 0.5 * math.sin(th * 5 - lr * 11.0 + 1.7)
    s3 = 0.5 + 0.5 * math.sin(th * 11 + lr * 19.0 + 0.6)
    s4 = 0.5 + 0.5 * math.sin(th * 2 - lr * 4.0 + 2.4)
    col = add(col, CYAN, fall * (0.42 * s1 ** 4 + 0.2 * s3 ** 8) * (0.6 + 0.4 * s4))
    col = add(col, VIOLET, fall * 0.34 * s2 ** 5)
    col = add(col, AMBER, fall * 0.12 * (s4 * s1) ** 10)
    col = add(col, CORE, 0.10 * (0.5 + 0.5 * math.sin(th * 36)) ** 16 * clamp(1 - r / 0.42))   # rays
    col = add(col, GLOW, 0.75 * clamp(1 - r / 0.36) ** 2.2)
    col = add(col, CORE, 0.55 * clamp(1 - r / 0.2) ** 2)
    gx, gy = int(x * 56), int(y * 56)                        # sparks: one at most in each little square
    hx, hy = hash2(gx, gy)
    if hx < 0.4 and r > 0.15:
        px, py = (gx + 0.15 + 0.7 * hy) / 56, (gy + 0.15 + 0.7 * hx) / 56
        dd = math.hypot(x - px, y - py)
        col = add(col, mix(CYAN, WHITE, hy), (0.9 * clamp(1 - dd / 0.0035) + 0.25 * clamp(1 - dd / 0.012) ** 2) * (0.4 + hx))

    for tilt, ea, eb in ORBITS:                              # two orbits crossing behind
        c, s = math.cos(tilt), math.sin(tilt)
        ex, ey = (x - 0.5) * c + (y - 0.5) * s, -(x - 0.5) * s + (y - 0.5) * c
        f = (ex / ea) ** 2 + (ey / eb) ** 2 - 1
        g = math.hypot(2 * ex / (ea * ea), 2 * ey / (eb * eb))
        d = abs(f / g) - 0.0016
        col = ink(col, d, mix(CYAN, WHITE, 0.4), aa, 0.75)
        col = add(col, CYAN, 0.25 * clamp(1 - abs(f / g) / 0.012) ** 2)
        for k in range(3):                                   # bearings riding on them
            t = tilt * 3 + k * TAU / 3
            bx, by = ea * math.cos(t), eb * math.sin(t)
            col = ink(col, math.hypot(ex - bx, ey - by) - 0.0075, STEEL, aa)
            col = ink(col, math.hypot(ex - bx, ey - by) - 0.003, WHITE, aa)

    # the fine scale: 120 marks
    if 0.244 < r < 0.272:
        step = TAU / 120
        a = th - round(th / step) * step
        inner = 0.247 if round(th / step) % 10 == 0 else 0.255   # longer every 10
        d = max(abs(r * math.sin(a)) - 0.0011, inner - r, r - 0.265)
        col = ink(col, d, STEEL, aa, 0.9)
        col = ink(col, abs(r - 0.2665) - 0.0012, STEEL, aa)

    # the toothed ring, with its lightening holes
    if RING_IN - 0.01 < r < RING_PITCH + RING_H:
        d = max(min(r - RING_ROOT, sd_teeth(r, th, RING_TEETH, RING_ROOT - 0.004, RING_PITCH + RING_H * 0.5, 0.0)), RING_IN - r)
        hs = TAU / 12
        ha = th - hs / 2 - round((th - hs / 2) / hs) * hs
        hole = math.hypot(r * math.cos(ha) - 0.305, r * math.sin(ha)) - 0.0078
        d = max(d, -hole)
        a = clamp(0.5 - d / aa)
        if a > 0:
            c = brass(th, clamp((r - RING_IN) / (RING_PITCH + RING_H * 0.5 - RING_IN)))
            c = mix(c, BRASS_HI, 0.5 * clamp(1 + d / 0.0025) * clamp(0.5 + 0.5 * math.cos(th + 2.356)))   # bevel
            col = mix(col, c, a)
        col = ink(col, abs(r - 0.2985) - 0.0009, BRASS_D, aa, 0.6)   # a turned groove

    # the dial: a thin ring and 60 marks, longer every 5
    if 0.335 < r < 0.39:
        step = TAU / 60
        a = th - round(th / step) * step
        major = round(th / step) % 5 == 0
        d = max(abs(r * math.sin(a)) - (0.0024 if major else 0.0013), (0.343 if major else 0.354) - r, r - 0.369)
        col = ink(col, d, brass(th, 0.5), aa)
        col = ink(col, max(abs(r - 0.3765) - 0.0035, 0), brass(th, clamp((r - 0.373) / 0.007)), aa)

    # the two gears meshing with the ring
    for gx_, gy_, phase in SATS:
        lx, ly = x - gx_, y - gy_
        if abs(lx) > 0.09 or abs(ly) > 0.09:
            continue
        d = sd_gear(lx, ly, SAT_TEETH, SAT_PITCH, RING_H, phase, 0.011, 0.024, 0.045, 5)
        a = clamp(0.5 - d / aa)
        if a > 0:
            lt = math.atan2(ly, lx)
            rr = math.hypot(lx, ly)
            c = brass(lt, clamp(rr / (SAT_PITCH + RING_H * 0.5)))
            c = mix(c, BRASS_HI, 0.5 * clamp(1 + d / 0.0022) * clamp(0.5 + 0.5 * math.cos(lt + 2.356)))
            col = mix(col, c, a)
            col = ink(col, abs(rr - 0.017) - 0.0008, BRASS_D, aa, 0.7 * a)   # the hub's ring
    return col


def pixel(x, y, px, detail):
    aa = 1.0 / px
    out_a, out_c = 0.0, (0.0, 0.0, 0.0)
    d = sd_round_rect(x, y - 0.012, 0.5, 0.5, BODY / 2, BODY / 2, RADIUS)   # its shadow, soft, a little below
    if d < 0.04:
        out_a = 0.34 * clamp(1 - (d + 0.01) / 0.05)
    d = sd_round_rect(x, y, 0.5, 0.5, BODY / 2, BODY / 2, RADIUS)
    cover = clamp(0.5 - d / aa)
    if cover <= 0:
        return (0.0, 0.0, 0.0, out_a)
    r = math.hypot(x - 0.5, y - 0.5)
    th = math.atan2(y - 0.5, x - 0.5)
    col = mix(DEEP, EDGE, clamp(r / 0.56) ** 0.8)
    faces, (y0, y1, x0, x1) = BIG if detail else SMALL
    if detail:
        col = machine(col, x, y, r, th, aa)
    else:
        col = add(col, GLOW, 0.8 * clamp(1 - r / 0.42) ** 2)
        col = add(col, CORE, 0.4 * clamp(1 - r / 0.25) ** 2)
    if d > -0.006:                                           # a thin light rim on the body's top edge
        col = mix(col, WHITE, 0.12 * clamp((0.5 - y) / 0.4) * clamp(1 + d / 0.006))
    if x0 - 0.02 < x < x1 + 0.02 and y0 - 0.02 < y < y1 + 0.02:
        for face, mark, mark_color in faces:
            d2 = face.shape.dist(x, y)
            a = clamp(0.5 - d2 / aa)
            if a <= 0:
                continue
            c = mix(face.ca, face.cb, clamp((y - y0) / (y1 - y0)))
            c = mix(c, WHITE, 0.35 * clamp(1 + d2 / 0.004))  # a polished edge
            if detail:
                fa, fb = face.local(x, y)
                if -0.05 < fa < 1.05 and -0.05 < fb < 1.05:
                    m = clamp(0.5 - mark(fa, fb) * face.scale / aa)
                    if m > 0:
                        c = mix(c, mark_color, 0.97 * m)
            col = mix(col, c, a)
    # the body over its shadow (premultiplied)
    k = 1 - cover
    return (col[0] * cover, col[1] * cover, col[2] * cover, cover + out_a * k)


def render(px, detail):
    return [[pixel((i + 0.5) / px, (j + 0.5) / px, px, detail) for i in range(px)] for j in range(px)]


def shrink(img, k):
    """Averaged down k times (premultiplied, so edges stay right)."""
    n = len(img) // k
    q = 1.0 / (k * k)
    out = []
    for j in range(n):
        row = []
        for i in range(n):
            s0 = s1 = s2 = s3 = 0.0
            for jj in range(j * k, j * k + k):
                src = img[jj]
                for ii in range(i * k, i * k + k):
                    p = src[ii]
                    s0 += p[0]; s1 += p[1]; s2 += p[2]; s3 += p[3]
            row.append((s0 * q, s1 * q, s2 * q, s3 * q))
        out.append(row)
    return out


def resample(img, n):
    """Averaged down to n x n, each new pixel the area-weighted mean of the source under it (premultiplied)."""
    m = len(img)
    f = m / n
    spans = []                                               # for each new pixel: the source pixels and their weights
    for i in range(n):
        a, b = i * f, (i + 1) * f
        spans.append([(k, min(b, k + 1) - max(a, k)) for k in range(int(a), min(m, int(b) + 1)) if min(b, k + 1) > max(a, k)])
    q = 1.0 / (f * f)
    out = []
    for j in range(n):
        row = []
        for i in range(n):
            s0 = s1 = s2 = s3 = 0.0
            for jj, wj in spans[j]:
                src = img[jj]
                for ii, wi in spans[i]:
                    p = src[ii]
                    w = wj * wi
                    s0 += p[0] * w; s1 += p[1] * w; s2 += p[2] * w; s3 += p[3] * w
            row.append((s0 * q, s1 * q, s2 * q, s3 * q))
        out.append(row)
    return out


def ico(entries):
    """A Windows .ico of PNG images: [(size, png bytes)]."""
    head = struct.pack("<HHH", 0, 1, len(entries))
    off = 6 + 16 * len(entries)
    dirs, data = b"", b""
    for s, d in entries:
        dirs += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(d), off + len(data))
        data += d
    return head + dirs + data


def png(img):
    raw = bytearray()
    for row in img:
        raw.append(0)
        for r, g, b, a in row:
            if a > 0:                                        # premultiplied back to straight alpha
                r, g, b = r / a, g / a, b / a
            raw += bytes((int(clamp(r) * 255 + 0.5), int(clamp(g) * 255 + 0.5), int(clamp(b) * 255 + 0.5),
                          int(clamp(a) * 255 + 0.5)))
    n = len(img)

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def logo_h(img):
    """The picture as C: premultiplied RGBA bytes in base64, a line of 76 letters each."""
    raw = bytes(int(clamp(v) * 255 + 0.5) for row in img for p in row for v in p)
    text = base64.b64encode(raw).decode()
    lines = "".join('    "%s"\n' % text[i:i + 76] for i in range(0, len(text), 76))
    return ("/* Tough Launcher's icon, %d x %d, premultiplied RGBA in base64. Written by make_icon.py. */\n"
            "#define LOGO_N %d\n"
            "static const char logo_b64[] =\n%s    ;\n" % (len(img), len(img), len(img), lines))


def main():
    big = render(1024, True)
    small = render(256, False)
    sizes = {1024: big, 32: shrink(small, 8), 16: shrink(small, 16)}
    for s in (512, 256, 128, 64):
        sizes[s] = shrink(big, 1024 // s)
    pngs = {s: png(img) for s, img in sizes.items()}
    # the .icns: each entry a PNG; a Retina 16 pt slot (ic11) takes the simple 32, a 32 pt one (ic12) the 64
    entries = [(b"icp4", 16), (b"icp5", 32), (b"icp6", 64), (b"ic07", 128), (b"ic08", 256), (b"ic09", 512),
               (b"ic10", 1024), (b"ic11", 32), (b"ic12", 64), (b"ic13", 256), (b"ic14", 512)]
    body = b"".join(kind + struct.pack(">I", 8 + len(pngs[s])) + pngs[s] for kind, s in entries)
    with open(os.path.join(HERE, "launcher.icns"), "wb") as f:
        f.write(b"icns" + struct.pack(">I", 8 + len(body)) + body)
    # the .ico: 16, 24 and 32 from the simple version, 48 to 256 from the detailed one
    win = {16: pngs[16], 24: png(resample(small, 24)), 32: pngs[32], 48: png(resample(big, 48)), 64: pngs[64],
           128: pngs[128], 256: pngs[256]}
    with open(os.path.join(HERE, "launcher.ico"), "wb") as f:
        f.write(ico(sorted(win.items())))
    with open(os.path.join(HERE, "launcher.png"), "wb") as f:
        f.write(pngs[256])
    with open(os.path.join(HERE, "logo.h"), "w") as f:
        f.write(logo_h(sizes[128]))
    print("launcher.icns, launcher.ico, launcher.png, logo.h")


if __name__ == "__main__":
    main()
