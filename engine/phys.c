/* Tough physics in the ground plane: rigid bodies seen from above - oriented boxes with a mass and a
 * moment of inertia - that collide. Where two boxes overlap: the contact, the axis they overlap least
 * along and the point they touch at. Then the impulses that part them: along the contact normal with
 * restitution, across it with friction (Coulomb), both through the contact point, so a hit off the
 * centre turns them; and a push apart, so they do not stay inside each other. A body of mass 0 does
 * not move (a wall, a pillar).
 * Plain floats: metres, kilograms, seconds, radians. Headings as everywhere in Tough: 0 along +z,
 * growing towards +x; a point r from the centre of a body turning at w moves at w * (r.z, -r.x). */
#include "tough.h"

static f32 pabs(f32 v) { return v < 0 ? -v : v; }
static f32 pmax(f32 a, f32 b) { return a > b ? a : b; }

/* its forward (sin yaw, cos yaw); its right is (cos yaw, -sin yaw) = (fz, -fx) */
static void body_axes(const Body2 *b, f32 *fx, f32 *fz) {
    i64 a = (i64)(b->yaw * 41721.51f);
    *fx = (f32)fsin_fine(a) / FX;
    *fz = (f32)fcos_fine(a) / FX;
}

f32 body2_inertia(f32 mass, f32 hl, f32 hw) { return mass * (hl * hl + hw * hw) / 3; }

void body2_point_velocity(const Body2 *b, f32 px, f32 pz, f32 *vx, f32 *vz) {
    *vx = b->vx + b->w * (pz - b->z);
    *vz = b->vz - b->w * (px - b->x);
}

/* The four corners of a box, round it */
static void corners(const Body2 *b, f32 c[4][2]) {
    f32 fx, fz;
    body_axes(b, &fx, &fz);
    static const f32 sl[4] = {1, 1, -1, -1}, sw[4] = {1, -1, -1, 1};
    for (int k = 0; k < 4; k++) {
        c[k][0] = b->x + fx * b->hl * sl[k] + fz * b->hw * sw[k];
        c[k][1] = b->z + fz * b->hl * sl[k] - fx * b->hw * sw[k];
    }
}

/* Separating axes: the two sides of each box. The axis of least overlap is the normal (turned from a to
 * b); the contact point is where the corners of the other box that reach deepest past it are (the
 * middle of two when a side meets a side, so a square hit does not turn). */
int body2_contact(const Body2 *a, const Body2 *b, Contact2 *out) {
    f32 dx = b->x - a->x, dz = b->z - a->z, reach = a->hl + a->hw + b->hl + b->hw;
    if (pabs(dx) > reach || pabs(dz) > reach) return 0;
    f32 afx, afz, bfx, bfz;
    body_axes(a, &afx, &afz);
    body_axes(b, &bfx, &bfz);
    f32 ax[4][2] = {{afx, afz}, {afz, -afx}, {bfx, bfz}, {bfz, -bfx}};
    f32 best = 1e30f;
    int bk = -1;
    for (int k = 0; k < 4; k++) {
        f32 ux = ax[k][0], uz = ax[k][1];
        f32 ra = a->hl * pabs(afx * ux + afz * uz) + a->hw * pabs(afz * ux - afx * uz);
        f32 rb = b->hl * pabs(bfx * ux + bfz * uz) + b->hw * pabs(bfz * ux - bfx * uz);
        f32 over = ra + rb - pabs(dx * ux + dz * uz);
        if (over <= 0) return 0;                                                  /* apart along this axis */
        if (over < best) { best = over; bk = k; }
    }
    f32 nx = ax[bk][0], nz = ax[bk][1];
    if (dx * nx + dz * nz < 0) { nx = -nx; nz = -nz; }                            /* from a towards b */
    /* the incident box: the other one than the axis came from; its corners deepest along the normal */
    const Body2 *inc = bk < 2 ? b : a;
    f32 sgn = bk < 2 ? -1.0f : 1.0f, c[4][2], deep = -1e30f, px = 0, pz = 0, n = 0;
    corners(inc, c);
    for (int k = 0; k < 4; k++) deep = pmax(deep, sgn * (c[k][0] * nx + c[k][1] * nz));
    for (int k = 0; k < 4; k++)
        if (sgn * (c[k][0] * nx + c[k][1] * nz) > deep - 0.02f - best * 0.25f) { px += c[k][0]; pz += c[k][1]; n += 1; }
    out->nx = nx;
    out->nz = nz;
    out->px = px / n;
    out->pz = pz / n;
    out->depth = best;
    return 1;
}

/* The impulses of a contact, and the push apart. restitution: 0 they stay together, 1 they bounce off
 * as hard as they met; friction: the most the sideways impulse can be, against the normal one. Returns
 * the normal impulse (newton seconds): how hard the hit was. */
f32 body2_collide(Body2 *a, Body2 *b, const Contact2 *c, f32 restitution, f32 friction) {
    f32 ima = a->mass > 0 ? 1 / a->mass : 0, imb = b->mass > 0 ? 1 / b->mass : 0;
    f32 iia = a->inertia > 0 && ima > 0 ? 1 / a->inertia : 0, iib = b->inertia > 0 && imb > 0 ? 1 / b->inertia : 0;
    if (ima + imb <= 0) return 0;
    f32 rax = c->px - a->x, raz = c->pz - a->z, rbx = c->px - b->x, rbz = c->pz - b->z;
    f32 pax = raz, paz = -rax, pbx = rbz, pbz = -rbx;                            /* how each point moves per unit turn */
    f32 vax, vaz, vbx, vbz;
    body2_point_velocity(a, c->px, c->pz, &vax, &vaz);
    body2_point_velocity(b, c->px, c->pz, &vbx, &vbz);
    f32 rvx = vbx - vax, rvz = vbz - vaz, vn = rvx * c->nx + rvz * c->nz, jn = 0;
    if (vn < 0) {                                                                 /* closing: the hit */
        f32 an = pax * c->nx + paz * c->nz, bn = pbx * c->nx + pbz * c->nz;
        f32 k = ima + imb + an * an * iia + bn * bn * iib;
        jn = -(1 + restitution) * vn / k;
        a->vx -= jn * c->nx * ima; a->vz -= jn * c->nz * ima; a->w -= jn * an * iia;
        b->vx += jn * c->nx * imb; b->vz += jn * c->nz * imb; b->w += jn * bn * iib;
        /* the rub across the contact, no more than friction times the hit */
        body2_point_velocity(a, c->px, c->pz, &vax, &vaz);
        body2_point_velocity(b, c->px, c->pz, &vbx, &vbz);
        rvx = vbx - vax; rvz = vbz - vaz;
        f32 tx = -c->nz, tz = c->nx, vt = rvx * tx + rvz * tz;
        f32 at = pax * tx + paz * tz, bt = pbx * tx + pbz * tz;
        f32 kt = ima + imb + at * at * iia + bt * bt * iib, jt = -vt / kt, lim = friction * jn;
        jt = jt < -lim ? -lim : jt > lim ? lim : jt;
        a->vx -= jt * tx * ima; a->vz -= jt * tz * ima; a->w -= jt * at * iia;
        b->vx += jt * tx * imb; b->vz += jt * tz * imb; b->w += jt * bt * iib;
    }
    /* apart: most of the overlap, shared by their masses */
    f32 push = pmax(c->depth - 0.005f, 0) * 0.8f / (ima + imb);
    a->x -= c->nx * push * ima; a->z -= c->nz * push * ima;
    b->x += c->nx * push * imb; b->z += c->nz * push * imb;
    return jn;
}
