/* Tough example: a 3D bouncing beach ball on a checkered floor.
 *   arrows - orbit the camera    space - kick the ball    F - toggle 60 FPS limit
 *   R - reset                    Esc - quit */
#include "tough.h"

#define W 640
#define H 360
#define RADIUS FX            /* 1.0 unit */
#define ROOM (5 * FX)        /* half width of the floor */
#define GRAVITY 380          /* FX per step^2 */

static Mesh *floor_mesh, *ball_mesh;
static u32 *bg;
static i64 px, py, pz, vx, vy, vz, spin_x, spin_y, squash, yaw = 140, pitch = -80;
static int rest, manual;
/* state at the previous update, for drawing between updates */
static i64 ppx, ppy, ppz, pspin_x, pspin_y, psquash, pyaw, ppitch;

static void snapshot(void) {
    ppx = px; ppy = py; ppz = pz;
    pspin_x = spin_x; pspin_y = spin_y; psquash = squash;
    pyaw = yaw; ppitch = pitch;
}

static void reset(void) {
    px = -2 * FX; py = 4 * FX; pz = -FX;
    vx = 2600; vy = 0; vz = 1700;
    squash = 0;
    snapshot();
}

static void kick(void) {
    vy = rand_range(9000, 12500);
    vx = rand_range(-3200, 3200);
    vz = rand_range(-3200, 3200);
}

static void init(void) {
    rand_seed(0x33443344);
    g3d_init();
    floor_mesh = mesh_floor(10, FX, 0xE7E2F0, 0x5B4E8C);
    ball_mesh = mesh_sphere(14, 20, 0xF2F2F2, 0xE94F37);
    gfx_vgradient(0, H, 0x10142C, 0x7A8CC8);
    bg = plat_alloc(W * H * 4);
    mem_copy(bg, gfx_fb, W * H * 4);
    reset();
}

static void update(void) {
    snapshot();
    if (key_hit(KEY_R)) reset();
    if (key_hit(KEY_F)) tough_set_fps_limit(tough_fps_limit ? 0 : 60);
    if (key_hit(KEY_SPACE)) kick();
    manual++;
    if (key_down(KEY_LEFT)) { yaw -= 6; manual = 0; }
    if (key_down(KEY_RIGHT)) { yaw += 6; manual = 0; }
    if (key_down(KEY_UP)) { pitch = max64(pitch - 3, -230); manual = 0; }
    if (key_down(KEY_DOWN)) { pitch = min64(pitch + 3, -20); manual = 0; }
    if (manual > 120) yaw += 1;                          /* slow automatic orbit */

    vy -= GRAVITY;
    px += vx; py += vy; pz += vz;
    if (py < RADIUS) {                                   /* floor */
        py = RADIUS;
        if (vy < -1500) squash = min64(-vy * 3, FX * 2 / 5);
        vy = -vy * 80 / 100;
        if (vy < 2 * GRAVITY) vy = 0;
        vx = vx * 96 / 100;
        vz = vz * 96 / 100;
    }
    if (px < RADIUS - ROOM) { px = RADIUS - ROOM; vx = -vx; }
    if (px > ROOM - RADIUS) { px = ROOM - RADIUS; vx = -vx; }
    if (pz < RADIUS - ROOM) { pz = RADIUS - ROOM; vz = -vz; }
    if (pz > ROOM - RADIUS) { pz = ROOM - RADIUS; vz = -vz; }
    squash = squash * 82 / 100;
    spin_x += vz * 163 / (RADIUS >> 8);                  /* roll: angle = distance / radius */
    spin_y -= vx * 163 / (RADIUS >> 8);
    rest = vy == 0 && py == RADIUS ? rest + 1 : 0;
    if (rest > 50) kick();                               /* keep bouncing on its own */
}

static void draw(void) {
    i64 x3 = TOUGH_LERP(ppx, px), y3 = TOUGH_LERP(ppy, py), z3 = TOUGH_LERP(ppz, pz);
    i64 sq = TOUGH_LERP(psquash, squash), pt = TOUGH_LERP(ppitch, pitch);
    mem_copy(gfx_fb, bg, W * H * 4);
    g3d_begin();
    g3d_camera(0, FX / 2, 0, TOUGH_LERP(pyaw, yaw), pt, 11 * FX);
    g3d_draw(floor_mesh, 0, 0, 0, FX, FX, FX, 0, 0);

    i64 h = y3 - RADIUS;                                 /* shadow: smaller and lighter higher up */
    if (g3d_project(x3, 0, z3)) {
        i64 rw = max64(RADIUS - h / 7, RADIUS / 3);
        i64 rpx = rw * g3d_focal / g3d_vz;
        i64 rpy = rpx * abs64(fsin(pt)) / FX + 1;
        gfx_shadow((int)g3d_px, (int)g3d_py, (int)rpx, (int)rpy, (int)max64(150 - h / 700, 40));
    }
    i64 stretch = RADIUS + fmul(RADIUS, sq / 2), flat = RADIUS - fmul(RADIUS, sq);
    g3d_draw(ball_mesh, x3, y3 - fmul(RADIUS, sq), z3, stretch, flat, stretch,
             TOUGH_LERP(pspin_x, spin_x) >> 8, TOUGH_LERP(pspin_y, spin_y) >> 8);

    gfx_text_shadow(14, 12, "TOUGH ENGINE 3D", 3, 0xFFFFFF);
    gfx_text_shadow(14, 34, "Z-BUFFER  /  GOURAUD  /  16.16 FIXED POINT  /  NO LIBC", 1, 0xB9C3F0);
    int x = gfx_text_shadow(W - 150, 12, "FPS ", 2, 0xF6AE2D);
    gfx_text_shadow(x, 12, str_int(tough_fps), 2, 0xFFFFFF);
    x = gfx_text_shadow(W - 150, 28, "TRIS ", 2, 0xF6AE2D);
    gfx_text_shadow(x, 28, str_int(g3d_tris), 2, 0xFFFFFF);
    gfx_text_shadow(W - 150, 44, tough_fps_limit ? "LIMIT 60" : "UNLIMITED", 2, 0x8AC926);
    const char *hint = "ARROWS: CAMERA  SPACE: KICK  F: FPS LIMIT  R: RESET  ESC: QUIT";
    gfx_text_shadow((W - gfx_text_width(hint, 2)) / 2, H - 22, hint, 2, 0xD8D0F0);
}

int tough_main(void) { return tough_run("Tough - 3D Bouncing Ball", W, H, init, update, draw); }
