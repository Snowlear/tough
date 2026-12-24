/* The wall clock against a time given on the command line (--utc=SECONDS, from the shell that starts it). Returns 0 when
 * they are less than a minute apart and it moves on over a sleep of two seconds. No rendering, no files. */
#include "tough.h"
int tough_main(void) {
    const char *s = plat_arg("--utc=");
    if (!s) return 77;
    i64 off = plat_utc_seconds() - str_to_int(s);
    if (off < -60 || off > 60) return 1;
    i64 a = plat_utc_seconds();
    plat_sleep_ms(2100);
    i64 went = plat_utc_seconds() - a;
    return went < 2 || went > 5 ? 2 : 0;
}
