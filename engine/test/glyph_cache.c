/* Build as a standalone game. Exercise thousands of visible glyphs while the
 * cache still has free space. A skipped glyph leaves an empty alpha mask. */
#include "tough.h"
int tough_main(void) {
    const char *path = plat_arg("--font=");
#ifdef _WIN32
    if (!path) path = "C:/Windows/Fonts/arial.ttf";
#endif
    Font *font = path ? font_open(path) : 0;
    if (!font) return 1;
    for (int pass = 0; pass < 2; pass++) {
        for (int size = 40; size < 164; size++) {
            for (int ch = 33; ch <= 126; ch++) {
                char s[] = { (char)ch, 0 };
                int base;
                Image *im = text_image(font, size * .25f, s, 0, &base);
                if (!im) return 2;
                int visible = 0;
                for (int i = 0; i < im->w * im->h; i++) if (im->px[i] >> 24) { visible = 1; break; }
                image_free(im);
                if (!visible) return pass ? 4 : 3;
            }
        }
    }
    return 0;
}
