/* Tough example: text from the fonts the machine already has - both kinds of outline (TrueType's quadratic
 * curves and CFF's cubic ones: Android's Noto Sans CJK, a Mac's Hiragino), a collection's faces by number,
 * a variable font's weights, kerning, an outline and a shadow.
 *   --font=path   the font file for the lower half (a relative path is looked for next to the program first)
 *   --face=N      take this face of it for every line (default: Noto Sans CJK's order, see below)
 *   F - toggle 60 FPS limit    +/- - resolution    F11 - full screen */
#include "tough.h"

static const char ZH[] = "你好，世界！中文的字形", JA[] = "こんにちは、世界！日本語の文字", KO[] = "안녕하세요, 세계! 한국어 글꼴";

static Font *ui, *ui_light, *ui_bold, *ui_slant;
static Font *tt[3], *cff[3];                               /* Chinese, Japanese, Korean: a TrueType face, a face of --font */
static const char *cff_path;
static int cff_faces;

/* --font=path: plat_arg gives what follows on the command line, so the path ends at a space, or, if it
 * begins with a quote, at the quote that closes it */
static const char *arg_path(const char *prefix) {
    static char path[512];
    const char *a = plat_arg(prefix);
    if (!a) return 0;
    char end = ' ';
    if (*a == '"') { end = '"'; a++; }
    int n = 0;
    for (; a[n] && a[n] != end && n < (int)sizeof path - 1; n++) path[n] = a[n];
    path[n] = 0;
    return path;
}

static Font *first(const char *const *paths) {
    for (; *paths; paths++) {
        Font *f = font_open(*paths);
        if (f) return f;
    }
    return 0;
}

static void init(void) {
    static const char *const UI[] = {"C:\\Windows\\Fonts\\SegUIVar.ttf", "C:\\Windows\\Fonts\\segoeui.ttf", "/system/fonts/Roboto-Regular.ttf",
                                     "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 0};
    static const char *const TT_ZH[] = {"C:\\Windows\\Fonts\\msyh.ttc", "C:\\Windows\\Fonts\\simsun.ttc", "/System/Library/Fonts/PingFang.ttc", 0};
    static const char *const TT_JA[] = {"C:\\Windows\\Fonts\\YuGothM.ttc", "C:\\Windows\\Fonts\\meiryo.ttc", "C:\\Windows\\Fonts\\msgothic.ttc", 0};
    static const char *const TT_KO[] = {"C:\\Windows\\Fonts\\malgun.ttf", "/System/Library/Fonts/AppleSDGothicNeo.ttc", 0};
    /* fonts with CFF outlines: Noto Sans CJK next to the program, where Android and Linux keep it, a Mac's Hiragino */
    static const char *const CFF[] = {"NotoSansCJK-Regular.ttc", "/system/fonts/NotoSansCJK-Regular.ttc",
                                      "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "/System/Library/Fonts/Hiragino Sans GB.ttc", 0};
    ui = first(UI);
    ui_light = font_style(ui, 300, 0, 0);
    ui_bold = font_style(ui, 700, 0, 0);
    ui_slant = font_style(ui, 0, 0, 0.2f);
    tt[0] = first(TT_ZH);
    tt[1] = first(TT_JA);
    tt[2] = first(TT_KO);
    cff_path = arg_path("--font=");
    for (int i = 0; !cff_path && CFF[i]; i++)
        if (font_faces(CFF[i])) cff_path = CFF[i];
    if (!cff_path) return;
    cff_faces = font_faces(cff_path);
    /* Noto Sans CJK's faces: 0 Japanese, 1 Korean, 2 Simplified Chinese, 3 Traditional Chinese. They share
     * their outlines; each maps a letter to the shape its own country writes. */
    static const int NOTO[3] = {2, 0, 1};
    const char *fa = plat_arg("--face=");
    for (int i = 0; i < 3; i++) cff[i] = font_open_face(cff_path, fa ? (int)str_to_int(fa) : cff_faces >= 4 ? NOTO[i] : 0);
}

static void update(void) {
    if (key_hit(KEY_F)) tough_set_fps_limit(tough_fps_limit ? 0 : 60);
}

static f32 k;                                              /* the layout is for 1000 x 640: everything times this */
static int sc(int v) { return (int)(v * k + 0.5f); }

static int line(Font *f, int px, int x, int y, const char *s, u32 color, int fx) {
    return text_draw(f, px * k, x, y, s, color, fx, fx == TEXT_OUTLINE ? 0xFF3A2A10 : 0x90000000, fx == TEXT_OUTLINE ? k : 0);
}
static int label(int x, int y, const char *s) { return line(ui, 15, x, y, s, 0x8FA3C8, 0); }

static void draw(void) {
    gfx_vgradient(0, gfx_h, 0x141A2E, 0x232C4A);
    k = gfx_w * 640 < gfx_h * 1000 ? gfx_w / 1000.0f : gfx_h / 640.0f;
    int x = sc(28), y = sc(22), gap = sc(22);
    line(ui_bold, 34, x, y, "Text from the machine's own fonts", 0xFFFFFF, TEXT_SHADOW);
    y += sc(52);
    label(x, y, "TrueType outlines: a variable font's weights, a slant, kerning, an outline");
    y += sc(26);
    int px = line(ui_light, 24, x, y, "Light 300", 0xE8EEFF, 0) + gap;
    px = line(ui, 24, px, y, "Regular 400", 0xE8EEFF, 0) + gap;
    px = line(ui_bold, 24, px, y, "Bold 700", 0xE8EEFF, 0) + gap;
    px = line(ui_slant, 24, px, y, "Slanted", 0xE8EEFF, 0) + gap;
    line(ui_bold, 24, px, y, "Outlined", 0xFFD166, TEXT_OUTLINE);
    y += sc(36);
    line(ui, 24, x, y, "AVATAR To Wave, Yo.  Türkçe: ığüşöç İĞÜŞÖÇ", 0xE8EEFF, 0);
    y += sc(44);
    static const char *const TEXT[3] = {ZH, JA, KO};
    for (int i = 0; i < 3; i++, y += sc(38)) line(tt[i], 26, x, y, TEXT[i], 0xE8EEFF, 0);
    y += sc(6);
    if (cff_path) {
        int lx = label(x, y, "CFF outlines (cubic curves), a collection of ");
        lx = label(lx, y, str_int(cff_faces));
        lx = label(lx, y, cff_faces == 1 ? " face: " : " faces: ");
        const char *name = cff_path;                      /* the file's name, without its folders */
        for (const char *p = cff_path; *p; p++)
            if (*p == '/' || *p == '\\') name = p + 1;
        label(lx, y, name);
    } else label(x, y, "CFF outlines: no such font here; --font=path names one (NotoSansCJK-Regular.ttc)");
    y += sc(28);
    for (int i = 0; i < 3; i++, y += sc(38)) line(cff[i], 26, x, y, TEXT[i], 0xFFE9B8, 0);
    /* large, so the curves can be looked at: TrueType on the left, CFF on the right */
    static const char *const BIG[3] = {"永", "あ", "한"};
    y += sc(22);
    for (int i = 0; i < 3; i++) {
        line(tt[i], 120, x + sc(i * 140), y, BIG[i], 0xE8EEFF, TEXT_SHADOW);
        line(cff[i], 120, gfx_w / 2 + sc(20 + i * 140), y, BIG[i], 0xFFE9B8, TEXT_SHADOW);
    }
}

int tough_main(void) { return tough_run("Tough: text", 1000, 640, init, update, draw); }
