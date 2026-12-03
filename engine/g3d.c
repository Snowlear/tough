/*
 * Tough 3D: 16.16 fixed-point math, orbit camera, z-buffered triangle rasterizer with
 * Gouraud lighting, procedural meshes. All on the CPU; no graphics API.
 */
#include "tough.h"

#define MAXV 16384

static i32 sintab[1024];
static i32 *zbuf;                    /* inverse depth per pixel: bigger = closer, 0 = empty */
static struct { i64 x, y, z, light; int ok; } *xf;
static i64 light_x, light_y, light_z, ambient = 72;
static i64 cam_x, cam_y, cam_z, cam_sy, cam_cy, cam_sp, cam_cp;

i64 g3d_focal;
int g3d_tris;
i64 g3d_vx, g3d_vy, g3d_vz, g3d_px, g3d_py, g3d_pz;

/* sine table from a Taylor series in Q30 fixed point; no math library */
static void build_sintab(void) {
    const i64 PI_Q30 = 3373259426LL;
    for (int i = 0; i <= 256; i++) {
        i64 x = PI_Q30 * i / 512, term = x, sum = x;
        for (int k = 1; k <= 7; k++) {
            term = ((term * x) >> 30) * x >> 30;
            term = -term / ((2 * k) * (2 * k + 1));
            sum += term;
        }
        i32 v = (i32)((sum + (1 << 13)) >> 14);
        sintab[i] = v;
        sintab[512 - i] = v;
        sintab[(512 + i) & 1023] = -v;
        sintab[(1024 - i) & 1023] = -v;
    }
}

i64 fsin(i64 a) { return sintab[a & 1023]; }
i64 fcos(i64 a) { return sintab[(a + 256) & 1023]; }

void g3d_light(i64 x, i64 y, i64 z) {
    i64 len = isqrt(x * x + y * y + z * z);
    light_x = x * FX / len;
    light_y = y * FX / len;
    light_z = z * FX / len;
}

void g3d_init(void) {
    build_sintab();
    zbuf = (i32 *)plat_alloc((usize)gfx_w * gfx_h * 4);
    xf = plat_alloc(sizeof *xf * MAXV);
    g3d_focal = gfx_h * 9 / 10;                      /* ~58 degree vertical field of view */
    g3d_light(-35, 80, -45);
}

void g3d_begin(void) {
    mem_fill32((u32 *)zbuf, 0, (usize)gfx_w * gfx_h);
    g3d_tris = 0;
}

void g3d_camera(i64 tx, i64 ty, i64 tz, i64 yaw, i64 pitch, i64 dist) {
    cam_sy = fsin(yaw);
    cam_cy = fcos(yaw);
    cam_sp = fsin(pitch);
    cam_cp = fcos(pitch);
    i64 h = fmul(dist, cam_cp);
    cam_x = tx - fmul(h, cam_sy);
    cam_y = ty - fmul(dist, cam_sp);
    cam_z = tz - fmul(h, cam_cy);
}

int g3d_project(i64 x, i64 y, i64 z) {
    i64 dx = x - cam_x, dy = y - cam_y, dz = z - cam_z;
    i64 z1 = (dx * cam_sy + dz * cam_cy) >> 16;
    g3d_vx = (dx * cam_cy - dz * cam_sy) >> 16;
    g3d_vy = (dy * cam_cp - z1 * cam_sp) >> 16;
    g3d_vz = (dy * cam_sp + z1 * cam_cp) >> 16;
    if (g3d_vz < FX / 10) return 0;                  /* behind the near plane */
    g3d_px = gfx_w / 2 + g3d_vx * g3d_focal / g3d_vz;
    g3d_py = gfx_h / 2 - g3d_vy * g3d_focal / g3d_vz;
    g3d_pz = ((i64)1 << 40) / g3d_vz;
    return 1;
}

/* Screen-space triangle; counter-clockwise on screen is the front. z = inverse depth, l = light 0..256. */
static void raster(i64 x0, i64 y0, i64 z0, i64 l0, i64 x1, i64 y1, i64 z1, i64 l1,
                   i64 x2, i64 y2, i64 z2, i64 l2, u32 color) {
    i64 area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (area <= 0) return;
    i64 minx = max64(min64(min64(x0, x1), x2), 0), maxx = min64(max64(max64(x0, x1), x2), gfx_w - 1);
    i64 miny = max64(min64(min64(y0, y1), y2), 0), maxy = min64(max64(max64(y0, y1), y2), gfx_h - 1);
    if (minx > maxx || miny > maxy) return;
    g3d_tris++;
    i64 dx1 = x1 - x0, dy1 = y1 - y0, dx2 = x2 - x0, dy2 = y2 - y0;
    i64 zdx = (((z1 - z0) * dy2 - (z2 - z0) * dy1) << 12) / area;   /* attribute planes, 12 fraction bits */
    i64 zdy = (((z2 - z0) * dx1 - (z1 - z0) * dx2) << 12) / area;
    i64 ldx = (((l1 - l0) * dy2 - (l2 - l0) * dy1) << 12) / area;
    i64 ldy = (((l2 - l0) * dx1 - (l1 - l0) * dx2) << 12) / area;
    i64 w0r = (x2 - x1) * (miny - y1) - (y2 - y1) * (minx - x1);    /* edge functions */
    i64 w1r = (x0 - x2) * (miny - y2) - (y0 - y2) * (minx - x2);
    i64 w2r = (x1 - x0) * (miny - y0) - (y1 - y0) * (minx - x0);
    i64 zr = (z0 << 12) + zdx * (minx - x0) + zdy * (miny - y0);
    i64 lr = (l0 << 12) + ldx * (minx - x0) + ldy * (miny - y0);
    u32 rb = color & 0xFF00FF, gc = color & 0xFF00;
    for (i64 y = miny; y <= maxy; y++) {
        i64 w0 = w0r, w1 = w1r, w2 = w2r, z = zr, l = lr;
        u32 *p = gfx_fb + y * gfx_w + minx;
        i32 *zp = zbuf + y * gfx_w + minx;
        int inside = 0;
        for (i64 x = minx; x <= maxx; x++, p++, zp++) {
            if ((w0 | w1 | w2) >= 0) {
                inside = 1;
                i32 zz = (i32)(z >> 12);
                if (zz > *zp) {
                    *zp = zz;
                    u32 k = (u32)clamp64(l >> 12, 0, 256);
                    *p = (rb * k >> 8 & 0xFF00FF) | (gc * k >> 8 & 0xFF00);
                }
            } else if (inside) {
                break;                               /* left the span on this row */
            }
            w0 += y1 - y2;
            w1 += y2 - y0;
            w2 += y0 - y1;
            z += zdx;
            l += ldx;
        }
        w0r += x2 - x1;
        w1r += x0 - x2;
        w2r += x1 - x0;
        zr += zdy;
        lr += ldy;
    }
}

void g3d_draw(const Mesh *m, i64 px, i64 py, i64 pz, i64 sx, i64 sy, i64 sz, i64 rx, i64 ry) {
    i64 cx = fcos(rx), snx = fsin(rx), cy = fcos(ry), sny = fsin(ry), diffuse = 256 - ambient;
    for (int k = 0; k < m->nverts && k < MAXV; k++) {
        const Vertex *v = &m->verts[k];
        i64 y1 = (v->y * cx - v->z * snx) >> 16, z1 = (v->y * snx + v->z * cx) >> 16;
        i64 x2 = (v->x * cy + z1 * sny) >> 16, z2 = (z1 * cy - v->x * sny) >> 16;
        i64 ny = (v->ny * cx - v->nz * snx) >> 16, nz1 = (v->ny * snx + v->nz * cx) >> 16;
        i64 nx = (v->nx * cy + nz1 * sny) >> 16, nz = (nz1 * cy - v->nx * sny) >> 16;
        i64 d = (nx * light_x + ny * light_y + nz * light_z) >> 16;
        xf[k].light = ambient + (max64(d, 0) * diffuse >> 16);
        xf[k].ok = g3d_project(px + fmul(x2, sx), py + fmul(y1, sy), pz + fmul(z2, sz));
        xf[k].x = g3d_px;
        xf[k].y = g3d_py;
        xf[k].z = g3d_pz;
    }
    for (int t = 0; t < m->ntris; t++) {
        const Tri *tr = &m->tris[t];
        if (tr->a >= MAXV || tr->b >= MAXV || tr->c >= MAXV) continue;
        if (!xf[tr->a].ok || !xf[tr->b].ok || !xf[tr->c].ok) continue;
        raster(xf[tr->a].x, xf[tr->a].y, xf[tr->a].z, xf[tr->a].light,
               xf[tr->b].x, xf[tr->b].y, xf[tr->b].z, xf[tr->b].light,
               xf[tr->c].x, xf[tr->c].y, xf[tr->c].z, xf[tr->c].light, tr->color);
    }
}

Mesh *mesh_new(int maxv, int maxt) {
    Mesh *m = plat_alloc(sizeof *m);
    m->verts = plat_alloc(sizeof(Vertex) * (usize)maxv);
    m->tris = plat_alloc(sizeof(Tri) * (usize)maxt);
    return m;
}

int mesh_vertex(Mesh *m, i64 x, i64 y, i64 z, i64 nx, i64 ny, i64 nz) {
    Vertex *v = &m->verts[m->nverts];
    v->x = x; v->y = y; v->z = z;
    v->nx = nx; v->ny = ny; v->nz = nz;
    return m->nverts++;
}

void mesh_tri(Mesh *m, int a, int b, int c, u32 color) {
    Tri *t = &m->tris[m->ntris++];
    t->a = a; t->b = b; t->c = c;
    t->color = color;
}

Mesh *mesh_sphere(int stacks, int slices, u32 c1, u32 c2) {
    if (!sintab[256]) build_sintab();
    Mesh *m = mesh_new((stacks + 1) * (slices + 1), stacks * slices * 2);
    for (int i = 0; i <= stacks; i++) {
        i64 phi = i * 512 / stacks, y = fcos(phi), r = fsin(phi);
        for (int j = 0; j <= slices; j++) {
            i64 th = j * 1024 / slices, x = fmul(r, fcos(th)), z = fmul(r, fsin(th));
            mesh_vertex(m, x, y, z, x, y, z);
        }
    }
    for (int i = 0; i < stacks; i++)
        for (int j = 0; j < slices; j++) {
            int a = i * (slices + 1) + j, b = a + slices + 1;
            u32 c = (j / 2) & 1 ? c2 : c1;
            mesh_tri(m, a, a + 1, b, c);
            mesh_tri(m, a + 1, b + 1, b, c);
        }
    return m;
}

Mesh *mesh_floor(int n, i64 size, u32 c1, u32 c2) {
    Mesh *m = mesh_new((n + 1) * (n + 1), n * n * 2);
    i64 half = n * size / 2;
    for (int i = 0; i <= n; i++)
        for (int j = 0; j <= n; j++) mesh_vertex(m, j * size - half, 0, i * size - half, 0, FX, 0);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            int a = i * (n + 1) + j, b = a + n + 1;
            u32 c = (i + j) & 1 ? c2 : c1;
            mesh_tri(m, a, b, a + 1, c);
            mesh_tri(m, a + 1, b, b + 1, c);
        }
    return m;
}
