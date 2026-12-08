/* Tough example: a shop - three things to buy, with the store (store_* in tough.h).
 *   click or 1 / 2 / 3 - buy          the coins bought are handed out and kept in shop-coins.txt
 * On Android it sells through Google Play: the three products must first be made in Play Console with these
 * ids (no_ads and coins_100 as one-time products, gold_pass as a subscription), and the build must be one
 * Google Play knows (a test track). On a computer there is no shop, unless it is started with --store-test:
 *   .\build.ps1 examples\shop.c -Run -RunArgs "--store-test"          (--store-answer=cancel|wait|fail) */
#include "tough.h"

static const StoreItem items[] = {
    {"no_ads", STORE_ONCE},
    {"coins_100", STORE_USES},
    {"gold_pass", STORE_SUB},
};
static const char *names[] = {"NO MORE ADS", "100 COINS", "GOLD PASS"};
static i64 coins;
static const char *news = "";
static i64 news_until;

static void save(void) {
    const char *s = str_int(coins);
    plat_write_file(plat_beside_exe("shop-coins.txt"), s, str_len(s));
}

static void init(void) {
    usize size;
    char *f = plat_read_file(plat_beside_exe("shop-coins.txt"), &size);
    if (f) {
        coins = str_to_int(f);
        plat_free(f, size + 1);
    }
    store_start(items, 3);
}

static int row_y(int i) { return 120 + i * 120; }

static void say(const char *s) {
    news = s;
    news_until = tough_ticks + 180;
}

static void update(void) {
    int n = store_take("coins_100");                 /* bought and not handed out yet: give them, save at once */
    if (n) {
        coins += 100 * n;
        save();
    }
    switch (store_result()) {
    case STORE_BOUGHT: say("THANK YOU!"); break;
    case STORE_CANCELLED: say("NOT BOUGHT"); break;
    case STORE_WAITING: say("IT COMES ONCE PAID"); break;
    case STORE_FAILED: say("THE SHOP COULD NOT SELL IT"); break;
    }
    int pick = -1;
    for (int i = 0; i < 3; i++)
        if (key_hit(KEY_1 + i)) pick = i;
    if (mouse_hit())
        for (int i = 0; i < 3; i++)
            if (mouse_y() >= row_y(i) && mouse_y() < row_y(i) + 100 && mouse_x() >= 20 && mouse_x() < gfx_w - 20) pick = i;
    if (pick >= 0 && !store_buy(items[pick].id)) say(store_ready() < 0 ? "NO SHOP HERE" : "NOT NOW");
}

static void draw(void) {
    gfx_clear(0x14181F);
    gfx_text_shadow(20, 20, "SHOP", 4, 0xFFFFFF);
    int r = store_ready();
    gfx_text(20, 60, r > 0 ? "THE SHOP IS OPEN" : r < 0 ? "NO SHOP HERE (--store-test ON A COMPUTER)" : "ASKING THE SHOP...", 2,
             r > 0 ? 0x7CD992 : 0xC0C8D8);
    gfx_text(20, 84, "COINS", 2, 0xC0C8D8);
    gfx_text(100, 84, str_int(coins), 2, 0xFFD34D);
    for (int i = 0; i < 3; i++) {
        int y = row_y(i), owned = store_owned(items[i].id);
        gfx_rect(20, y, gfx_w - 40, 100, owned ? 0x1F3A2A : 0x232A36);
        gfx_text(40, y + 20, names[i], 3, 0xFFFFFF);
        const char *p = store_price(items[i].id);
        gfx_text(40, y + 60, owned ? "OWNED" : p ? p : "...", 2, owned ? 0x7CD992 : 0xFFD34D);
        gfx_text(gfx_w - 70, y + 38, str_int(i + 1), 3, 0x6F7B91);
    }
    if (!store_owned("no_ads")) {                    /* what the first product takes away */
        gfx_rect(0, gfx_h - 60, gfx_w, 60, 0x3A2A1F);
        gfx_text(20, gfx_h - 42, "AN AD WOULD BE HERE", 2, 0xE8B27A);
    }
    if (tough_ticks < news_until) gfx_text_shadow(20, gfx_h - 100, news, 2, 0xFFFFFF);
}

int tough_main(void) { return tough_run("Tough - Shop", 480, 640, init, update, draw); }
