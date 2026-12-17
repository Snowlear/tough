/* The world's scripts, shaped: a line in each, from the machine's own fonts (a Latin font first, the others its
 * chain). A check of shape.c: run with --shot and compare with how the system itself writes the same lines. */
#include "tough.h"

static Font *f;
static const char *const lines[] = {
    "English · Türkçe · Deutsch: Straße",
    "Русский: Кто станет королём?",
    "Ελληνικά: Ποιος θα γίνει βασιλιάς;",
    "العربية: من سيكون الملك؟ 12 سؤالًا",
    "فارسی: پادشاه کیست؟ ۱۲",
    "اردو: بادشاہ کون بنے گا؟",
    "עברית: מי יהיה המלך? 12",
    "हिन्दी: राजा कौन बनेगा? क्षत्रिय र्म द्वि",
    "मराठी: प्रश्न क्रमांक",
    "বাংলা: রাজা কে হবে? কোথায়",
    "ਪੰਜਾਬੀ: ਰਾਜਾ ਕੌਣ ਬਣੇਗਾ?",
    "ગુજરાતી: રાજા કોણ બનશે?",
    "ଓଡ଼ିଆ: ରାଜା କିଏ ହେବ?",
    "தமிழ்: ராஜா யார்? கொடு",
    "తెలుగు: రాజు ఎవరు? క్ష్మ",
    "ಕನ್ನಡ: ರಾಜ ಯಾರು? ಕ್ರೀಡೆ",
    "മലയാളം: രാജാവ് ആര്? പ്ര",
    "සිංහල: රජු කවුද? ශ්‍රී",
    "ไทย: ใครจะเป็นราชา? น้ำ",
    "ລາວ: ໃຜຈະເປັນກະສັດ?",
    "ខ្មែរ: អ្នកណាជាស្តេច? ស្រី",
    "မြန်မာ: ဘုရင် ဘယ်သူလဲ",
    "ქართული: ვინ იქნება მეფე?",
    "Հայերեն: Ով կլինի թագավոր",
    "አማርኛ: ንጉሥ ማን ይሆናል?",
    "日本語: 王様は誰？ 中文：谁是国王？ 한국어: 왕은 누구?",
    0};

static void init(void) {
    static const char *const fonts[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf", "C:\\Windows\\Fonts\\Nirmala.ttc", "C:\\Windows\\Fonts\\LeelawUI.ttf",
        "C:\\Windows\\Fonts\\mmrtext.ttf", "C:\\Windows\\Fonts\\ebrima.ttf", "C:\\Windows\\Fonts\\sylfaen.ttf",
        "C:\\Windows\\Fonts\\YuGothM.ttc", "C:\\Windows\\Fonts\\msyh.ttc", "C:\\Windows\\Fonts\\malgun.ttf", "C:\\Windows\\Fonts\\KhmerUI.ttf",
        "C:\\Windows\\Fonts\\LaoUI.ttf", 0};
    f = font_open(fonts[0]);
    for (int i = 1; fonts[i]; i++) { Font *k = font_open(fonts[i]); if (k) font_fallback(f, k); }
}
static void update(void) {}
static void draw(void) {
    gfx_clear(0xF4F1EA);
    f32 px = gfx_h / 36.0f;
    for (int i = 0; lines[i]; i++) text_draw(f, px, (int)px, (int)(px * 0.6f + i * px * 1.38f), lines[i], 0xFF101010, 0, 0, 0);
}
int tough_main(void) { return tough_run("scripts", 900, 1300, init, update, draw); }
