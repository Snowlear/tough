/* Tough GPU back end for platforms that do not have one yet: everything is drawn by the CPU renderer. */
#include "tough.h"

int tough_gpu, tough_gpu_ready;
const char *tough_gpu_name = "CPU";
int tough_msaa = 4;
int tough_shadow_size = 2048, tough_wireframe, gpu_draw_calls;
int gpu_msaa_max(void) { return 1; }
int tough_gpu_profile;
f32 tough_gpu_ms[GPU_MARKS];
void gpu_mark(int id) { (void)id; }

int  gpu_init(void *window) { (void)window; return 0; }
void gpu_frame(int w, int h, const GpuParams *p) { (void)w; (void)h; (void)p; }
void gpu_quads(const GpuQuadVertex *v, int n) { (void)v; (void)n; }
void gpu_clear_depth(void) {}
void gpu_instances(const GpuInstance *inst, int n) { (void)inst; (void)n; }
void gpu_mesh_draw(Mesh *m, int first, int n) { (void)m; (void)first; (void)n; }
void gpu_mesh_draw_part(Mesh *m, u32 index0, u32 count, int inst) { (void)m; (void)index0; (void)count; (void)inst; }
void gpu_mesh_free(void *gpu) { (void)gpu; }
void gpu_mesh_prepare(Mesh *m) { (void)m; }
int gpu_uploads_deferred(void) { return 0; }
int gpu_light_grid(const GpuLightGrid *g) { (void)g; return 0; }
void gpu_scene_end(void) {}
int tough_upload_us = 6000;
void gpu_texture_free(void *tex) { (void)tex; }
int gpu_shadows_ready(void) { return 0; }
void gpu_shadow_begin(int cascade) { (void)cascade; }
void gpu_shadow_end(void) {}
int gpu_water_begin(void) { return 0; }
int gpu_water_shade(void) { return 0; }
void gpu_water_end(void) {}
int gpu_backdrop(void) { return 0; }
void gpu_glass_begin(void) {}
void gpu_glass_end(void) {}
void gpu_screen_image(const u32 *pixels, int w, int h) { (void)pixels; (void)w; (void)h; }
int  gpu_image(Image *img, f32 *u0, f32 *v0, f32 *u1, f32 *v1) { (void)img; (void)u0; (void)v0; (void)u1; (void)v1; return 0; }
void gpu_present(const u32 *cpu_pixels, int w, int h, int cw, int ch) { (void)cpu_pixels; (void)w; (void)h; (void)cw; (void)ch; }
int  gpu_readback(u32 *dst, int w, int h) { (void)dst; (void)w; (void)h; return 0; }
