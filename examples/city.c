/* Tough example: fly over a procedural city of 4096 buildings.
 *   W A S D - fly    arrows - look    Q E - down / up    Shift - fast    P - autopilot
 *   F - toggle 60 FPS limit    +/- - resolution    F11 - full screen */
#include "tough.h"

#define GRID 64                      /* 64 x 64 city blocks */
#define BLOCK (14 * FX)              /* block pitch in metres (1 unit = 1 m) */
#define VARIANTS 10
#define TURN (1024 << 8)             /* one full turn in fine angle units */

typedef struct { i64 x, z, w, d, h; u8 kind; } Building;

static Building city[GRID * GRID];
static int nbuild;
static Mesh *boxes[VARIANTS], *ground, *lot;
static i64 cam[3], pcam[3], yaw, pyaw, pitch, ppitch, path;
static int autopilot = 1;

static const u32 sides[VARIANTS] = {0x9AA3B5, 0x7D8AA6, 0xC9B79C, 0xA9765E, 0x6F8FAF,
                                    0xB0B7C3, 0x8C7F99, 0xD7CDB8, 0x5F7A8C, 0xA3A08A};

static void init(void) {
    rand_seed(0xC17C17);
    g3d_init();
    g3d_light(-40, 75, -30);
    g3d_fog(0x8FA3C8, 90 * FX, 420 * FX);
    for (int i = 0; i < VARIANTS; i++) {
        u32 c = sides[i];
        u32 roof = ((c & 0xFEFEFE) >> 1) + 0x101010;
        boxes[i] = mesh_box(c, roof);
    }
    ground = mesh_floor(24, GRID * BLOCK * 4 / 24, 0x2B2F3A, 0x2B2F3A);   /* reaches past the fog */
    lot = mesh_floor(1, 11 * FX, 0x50566A, 0x50566A);
    i64 half = GRID * BLOCK / 2, maxd = half;
    for (int gz = 0; gz < GRID; gz++)
        for (int gx = 0; gx < GRID; gx++) {
            Building *b = &city[nbuild];
            b->x = gx * BLOCK - half + BLOCK / 2;
            b->z = gz * BLOCK - half + BLOCK / 2;
            if (rand_range(0, 99) < 7) { b->h = 0; nbuild++; continue; }          /* a park */
            i64 d = isqrt((b->x >> 8) * (b->x >> 8) + (b->z >> 8) * (b->z >> 8)) << 8;
            i64 t = FX - min64(d * FX / maxd, FX);                               /* 1 at the centre */
            i64 tall = fmul(fmul(t, t), t) * 150;                                /* downtown towers */
            b->h = tall + rand_range(6, 22) * FX + rand_range(0, (int)(fmul(t, t) * 40 / FX)) * FX;
            b->w = rand_range(6, 10) * FX;
            b->d = rand_range(6, 10) * FX;
            b->kind = (u8)rand_range(0, VARIANTS - 1);
            nbuild++;
        }
    cam[0] = 0; cam[1] = 70 * FX; cam[2] = -320 * FX;
    for (int i = 0; i < 3; i++) pcam[i] = cam[i];
}

static void update(void) {
    for (int i = 0; i < 3; i++) pcam[i] = cam[i];
    pyaw = yaw;
    ppitch = pitch;
    if (key_hit(KEY_F)) tough_set_fps_limit(tough_fps_limit ? 0 : 60);
    if (key_hit(KEY_P)) autopilot = !autopilot;
    int keys[] = {KEY_W, KEY_A, KEY_S, KEY_D, KEY_Q, KEY_E, KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN};
    for (int i = 0; i < 10; i++)
        if (key_down(keys[i])) autopilot = 0;

    if (autopilot) {                                     /* circle the city, swaying up and down */
        path += 70;
        i64 a = path, r = 300 * FX;
        cam[0] = fmul(fcos_fine(a), r);
        cam[2] = fmul(fsin_fine(a), r);
        cam[1] = 75 * FX + fmul(fsin_fine(a * 3), 25 * FX);
        yaw = -a - (60 << 8);                            /* along the circle, turned a bit inwards */
        pitch = -(26 << 8) + fmul(fsin_fine(a * 2), 8 << 8);
        if (pyaw - yaw > TURN / 2 || yaw - pyaw > TURN / 2) pyaw = yaw;
        return;
    }
    i64 speed = key_down(KEY_SHIFT) ? 2 * FX : FX / 3;   /* metres per step */
    i64 fx = fsin_fine(yaw), fz = fcos_fine(yaw);       /* forward on the ground */
    if (key_down(KEY_W)) { cam[0] += fmul(fx, speed); cam[2] += fmul(fz, speed); }
    if (key_down(KEY_S)) { cam[0] -= fmul(fx, speed); cam[2] -= fmul(fz, speed); }
    if (key_down(KEY_D)) { cam[0] += fmul(fz, speed); cam[2] -= fmul(fx, speed); }
    if (key_down(KEY_A)) { cam[0] -= fmul(fz, speed); cam[2] += fmul(fx, speed); }
    if (key_down(KEY_E)) cam[1] += speed;
    if (key_down(KEY_Q)) cam[1] -= speed;
    if (cam[1] < 2 * FX) cam[1] = 2 * FX;
    if (key_down(KEY_LEFT)) yaw -= 3 << 8;
    if (key_down(KEY_RIGHT)) yaw += 3 << 8;
    if (key_down(KEY_UP)) pitch = min64(pitch + (2 << 8), 200 << 8);
    if (key_down(KEY_DOWN)) pitch = max64(pitch - (2 << 8), -(200 << 8));
}

static void draw(void) {
    g3d_begin();
    i64 pt = TOUGH_LERP(ppitch, pitch);
    /* sky: fades into the fog colour exactly at the horizon, fog colour below it */
    int horizon = (int)clamp64(gfx_h / 2 + g3d_focal * fsin_fine(pt) / max64(fcos_fine(pt), 1), 1, gfx_h);
    gfx_vgradient(0, horizon, 0x2E4A7A, 0x8FA3C8);
    gfx_rect(0, horizon, gfx_w, gfx_h - horizon, 0x8FA3C8);
    g3d_camera_free(TOUGH_LERP(pcam[0], cam[0]), TOUGH_LERP(pcam[1], cam[1]), TOUGH_LERP(pcam[2], cam[2]),
                    TOUGH_LERP(pyaw, yaw), pt);
    g3d_draw(ground, 0, 0, 0, FX, FX, FX, 0, 0);
    for (int i = 0; i < nbuild; i++) {
        const Building *b = &city[i];
        g3d_draw(lot, b->x, FX / 20, b->z, FX, FX, FX, 0, 0);
        if (b->h) g3d_draw(boxes[b->kind], b->x, 0, b->z, b->w, b->h, b->d, 0, 0);
    }

    int ts = (int)max64(gfx_h / 240, 2);
    gfx_text_shadow(14, 12, "TOUGH CITY", ts + 1, 0xFFFFFF);
    gfx_text_shadow(14, 14 + 6 * (ts + 1), "4096 BUILDINGS  /  FRUSTUM CULLING  /  INSTANCING  /  FOG  /  GPU OR ALL CORES", ts - 1, 0xDDE6FF);
    int y = tough_draw_stats(gfx_w - 92 * ts, 12, ts);
    int x = gfx_text_shadow(gfx_w - 92 * ts, y, "OBJECTS ", ts, 0xF6AE2D);
    gfx_text_shadow(x, y, str_int(g3d_objects), ts, 0xFFFFFF);
    y += 7 * ts;
    x = gfx_text_shadow(gfx_w - 92 * ts, y, "SKIPPED ", ts, 0xF6AE2D);
    gfx_text_shadow(x, y, str_int(g3d_culled), ts, 0xFFFFFF);
    y += 7 * ts;
    x = gfx_text_shadow(gfx_w - 92 * ts, y, "TRIS ", ts, 0xF6AE2D);
    gfx_text_shadow(x, y, str_int(g3d_tris), ts, 0xFFFFFF);
    const char *hint = autopilot ? "AUTOPILOT  -  WASD: FLY  ARROWS: LOOK  Q/E: DOWN/UP  SHIFT: FAST  G: GPU/CPU"
                                 : "WASD: FLY  ARROWS: LOOK  Q/E: DOWN/UP  SHIFT: FAST  P: AUTOPILOT  G: GPU/CPU";
    gfx_text_shadow((gfx_w - gfx_text_width(hint, ts)) / 2, gfx_h - 8 * ts, hint, ts, 0xFFFFFF);
}

int tough_main(void) { return tough_run("Tough - City", 640, 360, init, update, draw); }
