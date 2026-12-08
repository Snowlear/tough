/* Tough example: ads - a full screen ad, a rewarded one and a strip, with ads_* (tough.h).
 *   1 or the first row  - show a full screen ad          2 or the second - watch one for 10 coins
 *   3 or the third row  - the strip: bottom, top, away    4 or the fourth - the privacy choices (when there are any)
 * On Android the ads are Google AdMob's. The units below are Google's own test units, which always answer with
 * a test ad; the build needs the app's id in AdMob, here Google's sample app:
 *   ./build.sh examples/ads.c --target android --admob-id ca-app-pub-3940256099942544~3347511713 --install
 * On a computer there are no ads, unless it is started with --ads-test (pretend ones; nothing is drawn):
 *   .\build.ps1 examples\ads.c -Run -RunArgs "--ads-test"             (--ads-answer=close|fail|none) */
#include "tough.h"

static const AdsUnit units[] = {
    {ADS_FULL, "ca-app-pub-3940256099942544/1033173712"},
    {ADS_REWARD, "ca-app-pub-3940256099942544/5224354917"},
    {ADS_BANNER, "ca-app-pub-3940256099942544/9214589741"},
};
static const char *names[] = {"FULL SCREEN AD", "WATCH FOR 10 COINS", "THE STRIP", "PRIVACY CHOICES"};
static int coins, strip;
static const char *news = "";
static i64 news_until;

static void init(void) {
    ads_start(units, 3, 0);
}

static int row_y(int i) { return 110 + i * 100; }

static void say(const char *s) {
    news = s;
    news_until = tough_ticks + 180;
}

static void press(int i) {
    if (i == 0 && !ads_show(ADS_FULL)) say("NONE READY YET");
    if (i == 1 && !ads_show(ADS_REWARD)) say("NONE READY YET");
    if (i == 2) {
        strip = (strip + 1) % 3;
        ads_banner(strip == 1 ? ADS_BOTTOM : strip == 2 ? ADS_TOP : 0);
    }
    if (i == 3) {
        if (ads_privacy()) ads_privacy_show();
        else say("NOTHING TO CHOOSE HERE");
    }
}

static void update(void) {
    switch (ads_result()) {                          /* how the ad that was up ended: asked every step */
    case ADS_REWARDED: coins += 10; say("10 COINS"); break;
    case ADS_CLOSED: say("CLOSED"); break;
    case ADS_FAILED: say("IT COULD NOT BE SHOWN"); break;
    }
    if (ads_showing()) return;                       /* the game waits under the ad */
    int top = strip == 2 ? ads_banner_height() : 0, pick = -1;
    for (int i = 0; i < 4; i++)
        if (key_hit(KEY_1 + i)) pick = i;
    if (mouse_hit())
        for (int i = 0; i < 4; i++)
            if (mouse_y() >= row_y(i) + top && mouse_y() < row_y(i) + top + 80 && mouse_x() >= 20 && mouse_x() < gfx_w - 20) pick = i;
    if (pick >= 0) press(pick);
}

static void draw(void) {
    gfx_clear(0x14181F);
    int top = strip == 2 ? ads_banner_height() : 0;  /* everything keeps clear of a strip at the top */
    int state = ads_state();
    gfx_text_shadow(20, 20 + top, "ADS", 4, 0xFFFFFF);
    gfx_text(20, 60 + top, state > 0 ? "ADS ARE ON" : state < 0 ? "NO ADS HERE (--ads-test ON A COMPUTER)" : "ASKING THE PLAYER...", 2,
             state > 0 ? 0x7CD992 : 0xC0C8D8);
    gfx_text(20, 84 + top, "COINS", 2, 0xC0C8D8);
    gfx_text(100, 84 + top, str_int(coins), 2, 0xFFD34D);
    for (int i = 0; i < 4; i++) {
        int y = row_y(i) + top;
        int on = i == 0 ? ads_ready(ADS_FULL) : i == 1 ? ads_ready(ADS_REWARD) : i == 2 ? state > 0 : ads_privacy();
        gfx_rect(20, y, gfx_w - 40, 80, on ? 0x1F3A2A : 0x232A36);
        gfx_text(40, y + 20, names[i], 3, on ? 0xFFFFFF : 0x6F7B91);
        gfx_text(40, y + 52, i == 2 ? (strip == 1 ? "BOTTOM" : strip == 2 ? "TOP" : "AWAY") : on ? "READY" : "...", 2, on ? 0x7CD992 : 0x6F7B91);
        gfx_text(gfx_w - 70, y + 28, str_int(i + 1), 3, 0x6F7B91);
    }
    if (ads_showing()) gfx_text_shadow(20, row_y(4) + top, "AN AD IS UP", 2, 0xE8B27A);
    else if (tough_ticks < news_until) gfx_text_shadow(20, row_y(4) + top, news, 2, 0xFFFFFF);
}

int tough_main(void) { return tough_run("Tough - Ads", 480, 640, init, update, draw); }
