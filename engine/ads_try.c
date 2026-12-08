/*
 * Tough ads, on a computer: none (ads_state() is -1), so a game made for phones runs here with its ads out of
 * the way. Started with --ads-test there are pretend ones instead, for trying the game's own flow. Nothing is
 * drawn: the player has "answered the form" a second after the start, an ad of each kind the game named is
 * "loaded" half a second later, a full screen one "shows" for 2 seconds (the game goes on running under it,
 * which it does not on a phone) and a reward is earned. --ads-answer=close ends a reward ad as closed early,
 * =fail as one that could not be shown, =none never has an ad ready. The strip counts as a fourteenth of the
 * window's height, and the player counts as one with choices to change (ads_privacy() is 1).
 * Everything happens on the game's thread: ads.c gives it a moment (adnet_poll) in each ads_* call.
 */
#include "tough.h"
#include "ads.h"

static int on, open_now, has[ADS_BANNER + 1], shown, strip_want, strip_now;
static i64 open_at, ready_at[ADS_BANNER + 1], end_at;

static int word(const char *a, const char *w) {     /* plat_arg gives the rest of the command line */
    while (*w && *a == *w) a++, w++;
    return !*w && (!*a || *a == ' ' || *a == '"');
}
static int answer(const char *w) {
    const char *a = plat_arg("--ads-answer=");
    return a && word(a, w);
}

void adnet_open(const char *setup) {
    on = plat_has_arg("--ads-test");
    if (!on) { ads_got_state(-1); return; }
    for (const char *p = setup; *p;) {               /* "unit KIND ID" */
        if (p[0] == 'u' && p[1] == 'n' && p[2] == 'i' && p[3] == 't' && p[4] == ' ' && p[5] >= '1' && p[5] <= '3') has[p[5] - '0'] = 1;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    open_at = plat_now_us() + 1000000;
}

void adnet_poll(void) {
    if (!on) return;
    i64 now = plat_now_us();
    if (open_at && now >= open_at) {
        open_at = 0;
        open_now = 1;
        ads_got_state(1);
        ads_got_choices(1);
        for (int k = ADS_FULL; k <= ADS_REWARD; k++)
            if (has[k]) ready_at[k] = now + 500000;
    }
    for (int k = ADS_FULL; k <= ADS_REWARD; k++)
        if (ready_at[k] && now >= ready_at[k]) {
            ready_at[k] = 0;
            if (!answer("none")) ads_got_ready(k, 1);
        }
    if (end_at && now >= end_at) {
        end_at = 0;
        ads_got_result(answer("fail") ? ADS_FAILED : shown == ADS_REWARD && !answer("close") ? ADS_REWARDED : ADS_CLOSED);
        ready_at[shown] = now + 500000;              /* the next one */
    }
    if (open_now && strip_now != strip_want) {
        strip_now = strip_want;
        int there = strip_now && has[ADS_BANNER] && !answer("none");
        ads_got_ready(ADS_BANNER, there);
        ads_got_strip(there ? gfx_h * (tough_pixel_scale > 0 ? tough_pixel_scale : 1) / 14 : 0);
    }
}

void adnet_show(int kind) {
    shown = kind;
    end_at = plat_now_us() + (answer("fail") ? 200000 : 2000000);
}

void adnet_strip(int where) { strip_want = where; }

void adnet_choices(void) {}
