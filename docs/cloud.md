# Play Games: saves in the cloud, achievements, Sidekick

A game can keep the player's progress on their Google account, so it comes back on a new phone or after the
game was deleted: Google Play Games' Saved Games, kept on the player's own Google Drive. It can have
achievements, which Play Games shows, and Play Games Sidekick shows over the game. The calls are `cloud_*` and
`achievement_*` in [engine/tough.h](../engine/tough.h); [examples/cloud.c](../examples/cloud.c) is a whole
program.

- [A game without Play Games has none of it](#a-game-without-play-games-has-none-of-it)
- [A first save](#a-first-save)
- [The calls](#the-calls)
- [Achievements](#achievements)
- [Sidekick](#sidekick)
- [Trying it on a computer](#trying-it-on-a-computer)
- [Building for Android](#building-for-android)
- [Setting it up in Play Console](#setting-it-up-in-play-console)

## A game without Play Games has none of it

Play Games is reached only through Google's library, Play Games Services. The engine lets it in only into a
game whose code calls `cloud_*` or `achievement_*`:

- The C code is an archive the linker takes only when called.
- Only then does the Android build add Play Games Services, the engine's Java class `org.tough.ToughCloud` and
  the game's project id (`--games-id`), all shrunk by R8.

The same is true of [the store](store.md) and [ads](ads.md); a game can have any of the three.

## A first save

```c
#include "tough.h"

static u8 progress[256];                     /* the game's own file, as it keeps it anyway */
static int asked;                            /* 1 the cloud's save asked for, 2 it came back */

static void init(void) {
    cloud_start();                           /* Play Games signs the player in by itself, if it can */
}

static void update(void) {
    if (cloud_ready() == 1 && !asked && cloud_read("progress")) asked = 1;

    u8 got[256];
    int r = cloud_result(got, sizeof got);
    if (r > 0) { merge(progress, got, r); asked = 2; }      /* the further of the two, item by item */
    if (r == CLOUD_EMPTY) asked = 2;                         /* nothing there yet: this phone's is the save */

    if (level_won() && asked == 2) cloud_write("progress", progress, sizeof progress);
}
```

Write the save to the game's own file first, as before: the cloud is a copy, for another phone. Read it once
the player is signed in, merge what it has with the game's own (the further of the two), and only then write.

## The calls

| Call | |
|---|---|
| `void cloud_start(void)` | At the start, once. Play Games signs the player in by itself when it can (and tries again by itself) |
| `int cloud_ready(void)` | 1 signed in: saves can be read and written. 0 still asking. -1 none here: a computer, no Play Games, or the player is not signed in |
| `void cloud_sign_in(void)` | For a button, for a player who is not signed in: Play Games' own sign-in |
| `int cloud_read(name)` | Starts reading the save called `name`. 0 when it cannot now: not signed in, another read or write going on, a name that is not 1 to 100 of `a-z A-Z 0-9 - . _ ~` |
| `int cloud_write(name, data, len)` | Starts replacing it (at most 1 MB; the bytes are taken at once). 0 when it cannot now |
| `int cloud_result(data, cap)` | How the last read or write ended, said once. 0: still going, or nothing new. Above 0: a read, its size; its bytes are copied into `data`, no more than `cap` of them. `CLOUD_EMPTY`: no such save yet (or it is empty). `CLOUD_WRITTEN`. `CLOUD_FAILED`: no network, not signed in, ... (the phone's log says what: `adb logcat -s tough`) |

One read or write at a time. Two phones that wrote the same save while apart are a conflict: it is settled by
keeping the save written last. A game that would rather lose nothing merges, as above: it reads before it
writes.

## Achievements

Made in Play Console (Play Games Services, Achievements), each with an id (`CgkI...`).

| Call | |
|---|---|
| `void achievement_unlock(id)` | Unlocked. Play Games keeps it, also when it is sent offline, and shows its own note |
| `void achievement_add(id, steps)` | An incremental one: `steps` more |
| `void achievement_list(void)` | Play Games' own screen of the game's achievements |

They need the player signed in, so `cloud_start` first; for a player who is not, they are dropped.

## Sidekick

Play Games Sidekick is Google Play's own button and panel over a game: the player's achievements, streaks,
Play Points coupons and tips. Google draws it; the game has no code of its own for it. It is turned on in
Play Console (Test and release, Advanced settings, Play Games Sidekick, or for a release: "Sidekick is on by
default"), for a game installed from Google Play on a phone with Android 13 or later. Its achievements are the
game's achievements above.

The build says only where its button starts and for how long the player may put it away:

```bash
./build.sh src/main.c --target android ... --sidekick "landscape=MIDDLE_LEFT portrait=TOP_RIGHT snooze=300"
```

| Word | |
|---|---|
| `landscape=WHERE`, `portrait=WHERE` | `TOP_LEFT`, `TOP_RIGHT`, `MIDDLE_LEFT`, `MIDDLE_RIGHT`, `BOTTOM_LEFT`, `BOTTOM_RIGHT`; or `LEFT:N` / `RIGHT:N`, that edge, N% of the way down |
| `snooze=SECONDS` | How long the player may put the button away: up to 1800 |

Without `--sidekick` the button sits where Google puts it. While Sidekick's panel is open the game is put
aside, as for any window on top: `tough_interrupted` says so for a step.

## Trying it on a computer

On a computer there is no Play Games: `cloud_ready()` is -1 and the game keeps its own file only. Started with
`--cloud-test` it is a pretend cloud, for trying the game's own screens:

```powershell
.\build.ps1 examples\cloud.c -Run -RunArgs "--cloud-test"
```

- The player is signed in a second after `cloud_start`; each read or write is answered half a second later.
- The saves are kept in `cloud-test.dat` next to the program; `--cloud-reset` forgets them.
- `--cloud-answer=out`: not signed in until `cloud_sign_in`, which signs in a second later.
- `--cloud-answer=fail`: every read and write fails.
- Achievements are taken and dropped.

## Building for Android

```bash
./build.sh examples/cloud.c --target android --games-id 1234567890 --install
```

`--games-id` is the game's project id in Play Games Services (Play Console, Play Games Services,
Configuration): a number. The build stops without it in a game that calls `cloud_*` or `achievement_*`. Play
Games Services and what it needs are pinned in `engine/android/games.lock` (and `billing-games`, `ads-games`,
`both-games` for a game with the store or ads too), written by `tools/play_libs.py`. Until those four are
committed, the build says so and stops; one run writes them (it downloads from Google's Maven, dl.google.com):

```bash
python tools/play_libs.py games billing-games ads-games both-games
```

## Setting it up in Play Console

1. Play Games Services, Setup and management, Configuration: make the game's project (or use one made
   before). Its project id is `--games-id`.
2. Add credentials: an Android one, with the app's id and the SHA-1 of the key that signs it. Google Play signs
   the bundles it hands out with its own key (Setup, App signing): that SHA-1. A debug build installed by hand is
   signed with the debug key: add its SHA-1 too, for trying it (`keytool -list -v -keystore
   ~/.android/debug.keystore -storepass android`).
3. Saved Games: on (Configuration, Properties).
4. Achievements, if the game has them: made there, their ids into the game.
5. Testers: until the project is published, only its testers can sign in.
