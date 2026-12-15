/*
 * Play Games' two halves (inside the engine; a game uses cloud_* and achievement_* from tough.h). cloud.c keeps
 * what the game asks about: whether the player is signed in, the one read or write going on, how it ended. Play
 * Games itself is cloud_play.c (Android: Play Games Services, through ToughCloud.java) or cloud_try.c (a computer:
 * nothing, or a pretend cloud). Both are built into an archive, so a game that never calls them links neither.
 */
#ifndef TOUGH_CLOUD_H
#define TOUGH_CLOUD_H

#define CLOUD_MAX (1 << 20)                          /* the biggest save */
#define CLOUD_READ 1                                 /* cloud_got_result: a read, its bytes with it */

/* cloud.c asks Play Games (from the game's thread) */
void games_open(void);                              /* start; signs in by itself if it can; answers cloud_got_ready */
void games_sign_in(void);                           /* answers cloud_got_ready */
void games_read(const char *name);                  /* answers cloud_got_result */
void games_write(const char *name, const void *data, int len);   /* the bytes are taken before it returns */
void games_unlock(const char *id);
void games_add(const char *id, int steps);
void games_list(void);
void games_poll(void);                              /* a moment of the game's thread, for one with no thread of its own */

/* Play Games tells cloud.c (from any thread) */
void cloud_got_ready(int state);                    /* 1 signed in, -1 not (or there is none) */
void cloud_got_result(int code, const void *data, int len);   /* CLOUD_READ with the bytes, CLOUD_EMPTY,
                                                                 CLOUD_WRITTEN, CLOUD_FAILED */

#endif
