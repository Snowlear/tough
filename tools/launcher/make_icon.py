"""Tough Launcher's icon, drawn in code (standard library only).

    python3 tools/launcher/make_icon.py

writes tools/launcher/launcher.icns (16 to 1024 px, PNG inside), which build.sh puts in the .app because
it has the main file's name, and tools/launcher/launcher.png (256 px) to look at.

The look: macOS's rounded square in the launcher's own dark slate, a soft blue light behind a cube - the
engine's 3D - its three faces in the launcher's blues, and on its front a white play triangle, lying in
that face. Every shape is drawn from its distance to the pixel, so the edges are smooth; the big image is
drawn once and the small ones are averaged down from it.
"""
import math
import os
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SIZE = 1024


def hexc(v):
    return ((v >> 16) & 255) / 255.0, ((v >> 8) & 255) / 255.0, (v & 255) / 255.0


def mix(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(3))


def clamp(v, lo=0.0, hi=1.0):
    return lo if v < lo else hi if v > hi else v


# ---------------------------------------------------------------- shapes, as distances (canvas units 0..1)

def sd_round_rect(x, y, cx, cy, hw, hh, r):
    qx, qy = abs(x - cx) - hw + r, abs(y - cy) - hh + r
    return math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - r


class Convex:
    """A convex polygon with its corners rounded by r: its edges moved in by r, the distance less r."""

    def __init__(self, pts, r=0.0):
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
            lines.append((nx, ny, nx * x0 + ny * y0 - r))   # moved in by r
        inner = []
        for i in range(n):
            a, b = lines[i - 1], lines[i]
            det = a[0] * b[1] - a[1] * b[0]
            inner.append(((a[2] * b[1] - a[1] * b[2]) / det, (a[0] * b[2] - a[2] * b[0]) / det))
        self.pts, self.lines, self.r = inner, lines, r
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        self.box = (min(xs), min(ys), max(xs), max(ys))

    def dist(self, x, y):
        inside = max(nx * x + ny * y - c for nx, ny, c in self.lines)
        if inside <= 0:
            return inside - self.r
        best = 1e9                                           # outside: to the nearest edge of the inner shape
        n = len(self.pts)
        for i in range(n):
            (ax, ay), (bx, by) = self.pts[i], self.pts[(i + 1) % n]
            ex, ey = bx - ax, by - ay
            t = clamp(((x - ax) * ex + (y - ay) * ey) / (ex * ex + ey * ey))
            best = min(best, math.hypot(x - ax - ex * t, y - ay - ey * t))
        return best - self.r


# ---------------------------------------------------------------- the picture

BODY = 824 / 1024                                            # macOS's icon grid: the body, its corners
RADIUS = 185.4 / 1024
SLATE_TOP, SLATE_BOTTOM = hexc(0x2C3444), hexc(0x12151C)
GLOW = hexc(0x4C8DFF)
TOP_A, TOP_B = hexc(0xA9CBFF), hexc(0x7FAEFF)
LEFT_A, LEFT_B = hexc(0x4C8DFF), hexc(0x3270E0)
RIGHT_A, RIGHT_B = hexc(0x2A5BC4), hexc(0x1D4499)

CX, CY, R = 0.5, 0.55, 0.27                                 # the cube: its near corner, its size
C30 = math.cos(math.radians(30))
T_ = (CX, CY - R)
UR = (CX + R * C30, CY - R / 2)
LR = (CX + R * C30, CY + R / 2)
B_ = (CX, CY + R)
LL = (CX - R * C30, CY + R / 2)
UL = (CX - R * C30, CY - R / 2)
C_ = (CX, CY)
GAP, ROUND = 0.0075, 0.016
FACES = [
    (Convex([T_, UR, C_, UL], ROUND + GAP), TOP_A, TOP_B),
    (Convex([UL, C_, B_, LL], ROUND + GAP), LEFT_A, LEFT_B),
    (Convex([C_, UR, LR, B_], ROUND + GAP), RIGHT_A, RIGHT_B),
]
for f in FACES:                                              # the gap: each face a little smaller
    f[0].r = ROUND


def on_right_face(a, b):                                     # face coordinates (0..1 along its edges)
    return (C_[0] + a * (UR[0] - C_[0]) + b * (B_[0] - C_[0]), C_[1] + a * (UR[1] - C_[1]) + b * (B_[1] - C_[1]))


PLAY = Convex([on_right_face(0.28, 0.2), on_right_face(0.28, 0.8), on_right_face(0.8, 0.5)], 0.016)


def over(dst, rgb, a):
    """Paint rgb at alpha a over dst (premultiplied r, g, b, a)."""
    k = 1 - a
    return (rgb[0] * a + dst[0] * k, rgb[1] * a + dst[1] * k, rgb[2] * a + dst[2] * k, a + dst[3] * k)


def pixel(x, y, px):
    aa = 1.0 / px                                            # one pixel, in canvas units
    out = (0.0, 0.0, 0.0, 0.0)
    # the body's shadow, soft and a little below
    d = sd_round_rect(x, y - 0.012, 0.5, 0.5, BODY / 2, BODY / 2, RADIUS)
    if d < 0.04:
        out = over(out, (0, 0, 0), 0.32 * clamp(1 - (d + 0.01) / 0.05))
    d = sd_round_rect(x, y, 0.5, 0.5, BODY / 2, BODY / 2, RADIUS)
    cover = clamp(0.5 - d / aa)
    if cover <= 0:
        return out
    t = clamp((y - (0.5 - BODY / 2)) / BODY)
    bg = mix(SLATE_TOP, SLATE_BOTTOM, t)
    g = math.hypot(x - CX, (y - CY) * 1.1)                   # the light behind the cube
    bg = mix(bg, GLOW, 0.5 * clamp(1 - g / 0.46) ** 2)
    if d > -0.006:                                           # a thin lighter rim along the top edge
        bg = mix(bg, (1, 1, 1), 0.10 * clamp((0.5 - y) / 0.4) * clamp(1 + d / 0.006))
    col = (bg[0], bg[1], bg[2], 1.0)
    x0, y0, x1, y1 = FACES[0][0].box[0], T_[1], UR[0], B_[1]
    if x0 - 0.03 < x < x1 + 0.03 and y0 - 0.03 < y < y1 + 0.03:
        for shape, ca, cb in FACES:
            d = shape.dist(x, y)
            a = clamp(0.5 - d / aa)
            if a > 0:
                tt = clamp((y - y0) / (y1 - y0))
                col = over(col, mix(ca, cb, tt), a)
        d = PLAY.dist(x, y)
        a = clamp(0.5 - d / aa)
        if a > 0:
            col = over(col, (1, 1, 1), 0.96 * a)
    return over(out, col[:3], cover) if col[3] >= 1 else out


def render(px):
    img = []
    for j in range(px):
        y = (j + 0.5) / px
        row = []
        for i in range(px):
            r, g, b, a = pixel((i + 0.5) / px, y, px)
            row.append((r, g, b, a))
        img.append(row)
    return img


def shrink(img, k):
    """Averaged down k times (premultiplied, so edges stay right)."""
    n = len(img) // k
    out = []
    for j in range(n):
        row = []
        for i in range(n):
            s = [0.0, 0.0, 0.0, 0.0]
            for jj in range(j * k, j * k + k):
                src = img[jj]
                for ii in range(i * k, i * k + k):
                    p = src[ii]
                    s[0] += p[0]; s[1] += p[1]; s[2] += p[2]; s[3] += p[3]
            q = 1.0 / (k * k)
            row.append((s[0] * q, s[1] * q, s[2] * q, s[3] * q))
        out.append(row)
    return out


def png(img):
    raw = bytearray()
    for row in img:
        raw.append(0)
        for r, g, b, a in row:
            if a > 0:                                        # premultiplied back to straight alpha
                r, g, b = r / a, g / a, b / a
            raw += bytes((int(clamp(r) * 255 + 0.5), int(clamp(g) * 255 + 0.5), int(clamp(b) * 255 + 0.5), int(clamp(a) * 255 + 0.5)))
    n = len(img)

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def main():
    big = render(SIZE)
    sizes = {1024: big}
    for s in (512, 256, 128, 64, 32, 16):
        sizes[s] = shrink(big, SIZE // s)
    pngs = {s: png(img) for s, img in sizes.items()}
    # the .icns: each entry a PNG; the @2x kinds share the bigger images
    entries = [(b"icp4", 16), (b"icp5", 32), (b"icp6", 64), (b"ic07", 128), (b"ic08", 256), (b"ic09", 512),
               (b"ic10", 1024), (b"ic11", 32), (b"ic12", 64), (b"ic13", 256), (b"ic14", 512)]
    body = b"".join(kind + struct.pack(">I", 8 + len(pngs[s])) + pngs[s] for kind, s in entries)
    with open(os.path.join(HERE, "launcher.icns"), "wb") as f:
        f.write(b"icns" + struct.pack(">I", 8 + len(body)) + body)
    with open(os.path.join(HERE, "launcher.png"), "wb") as f:
        f.write(pngs[256])
    print("launcher.icns, launcher.png")


if __name__ == "__main__":
    main()
