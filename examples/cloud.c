/* Tough example: progress kept in the cloud, and an achievement - Play Games (cloud_* and achievement_* in tough.h).
 *   click or Space - a coin            each coin is saved to the cloud (save "progress"), read back at the start
 *   S - sign in (Play Games' own)      A - Play Games' achievements      the tenth coin unlocks one
 * On Android it is Play Games Services: the game must be set up in Play Console (Play Games Services, with Saved
 * Games on, and an achievement made whose id is put below), and built with its project id:
 *   ./build.sh examples/cloud.c --target android --games-id 1234567890 --install
 * On a computer there is no cloud, unless it is started with --cloud-test (a pretend one in cloud-test.dat):
 *   .\build.ps1 examples\cloud.c -Run -RunArgs "--cloud-test"          (--cloud-answer=out|fail, --cloud-reset) */
#include "tough.h"

#define TEN_COINS "CgkIexample_ten_coins"           /* the achievement's id in Play Console */

static i64 coins;
static int asked, writing, dirty;                    /* asked: 1 the first read went out, 2 it came back */
static i64 wait_until;                               /* after a failure: a while before trying again */
static const char *news = "";
static i64 news_until;

static void say(const char *s) {
    news = s;
    news_until = tough_ticks + 180;
}

static void init(void) { cloud_start(); }

static void update(void) {
    int may = tough_ticks >= wait_until;
    if (cloud_ready() == 1 && !asked && may && cloud_read("progress")) asked = 1;   /* once signed in: what the cloud has */
    if (key_hit(KEY_SPACE) || mouse_hit()) {
        coins++;
        dirty = 1;
        if (coins == 10) achievement_unlock(TEN_COINS);
    }
    if (key_hit(KEY_S)) cloud_sign_in();
    if (key_hit(KEY_A)) achievement_list();
    if (dirty && !writing && asked == 2 && may) {    /* one write at a time; the next coins wait for it */
        const char *s = str_int(coins);
        if (cloud_write("progress", s, (int)str_len(s))) writing = 1, dirty = 0;
    }
    char got[32];
    int r = cloud_result(got, sizeof got - 1);
    if (r > 0) {                                     /* the cloud's coins: the higher count wins */
        got[r < (int)sizeof got - 1 ? r : (int)sizeof got - 1] = 0;
        i64 c = str_to_int(got);
        if (c > coins) coins = c;
        asked = 2;
        say("READ FROM THE CLOUD");
    } else if (r == CLOUD_EMPTY) {
        asked = 2;
        say("NO SAVE IN THE CLOUD YET");
    } else if (r == CLOUD_WRITTEN) {
        writing = 0;
        say("SAVED");
    } else if (r == CLOUD_FAILED) {
        if (asked == 1) asked = 0;                   /* the read again, later */
        if (writing) dirty = 1;                      /* and the write */
        writing = 0;
        wait_until = tough_ticks + 300;
        say("THE CLOUD COULD NOT BE REACHED");
    }
}

static void draw(void) {
    gfx_clear(0x14181F);
    gfx_text_shadow(20, 20, "CLOUD", 4, 0xFFFFFF);
    int r = cloud_ready();
    gfx_text(20, 60, r > 0 ? "SIGNED IN TO PLAY GAMES" : r < 0 ? "NOT SIGNED IN (S) - OR NO CLOUD HERE" : "ASKING PLAY GAMES...", 2,
             r > 0 ? 0x7CD992 : 0xC0C8D8);
    gfx_text(20, 120, "COINS", 3, 0xC0C8D8);
    gfx_text(20, 160, str_int(coins), 6, 0xFFD34D);
    gfx_text(20, 260, "CLICK: A COIN   S: SIGN IN   A: ACHIEVEMENTS", 2, 0x6F7B91);
    if (tough_ticks < news_until) gfx_text_shadow(20, gfx_h - 60, news, 2, 0xFFFFFF);
}

int tough_main(void) { return tough_run("Tough - Cloud", 640, 360, init, update, draw); }
