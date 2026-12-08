/*
 * The ads' two halves (inside the engine; a game uses ads_* from tough.h). ads.c keeps what the game asks
 * about: whether ads may be shown, which are loaded, how the last one ended. A network brings the real thing:
 * ads_admob.c Google's AdMob (Android), ads_try.c nothing or pretend ads (a computer).
 * Both are built into an archive, so a game that never calls ads_* links neither.
 */
#ifndef TOUGH_ADS_H
#define TOUGH_ADS_H

/* ads.c asks the network (from the game's thread) */
void adnet_open(const char *setup);                 /* a line each: "unit KIND ID", then the options as the game
                                                     * gave them ("children", "rating=G") */
void adnet_show(int kind);                          /* ADS_FULL, ADS_REWARD; it answers with ads_got_result */
void adnet_strip(int where);                        /* the banner: 0 away, ADS_BOTTOM, ADS_TOP */
void adnet_choices(void);                           /* the form where the player changes what they agreed to */
void adnet_poll(void);                              /* a moment of the game's thread, for a network with no thread of its own */

/* the network tells ads.c (from any thread) */
void ads_got_state(int state);                      /* 1 ads may be asked for, -1 there are none here */
void ads_got_ready(int kind, int ready);
void ads_got_result(int result);                    /* the ad on the screen is gone: ADS_CLOSED ... */
void ads_got_strip(int height);                     /* window pixels the banner covers from its edge; 0: not there */
void ads_got_choices(int needed);                   /* 1: the player has choices to change */

#endif
