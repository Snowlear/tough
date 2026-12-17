# Ads and the consent form

A free game can pay for itself with ads. Tough shows Google AdMob's ads on Android and, before the first
one, asks the player what the law where they live wants asked (in Europe: consent, with Google's own form).
The engine does the plumbing; the game says where an ad fits.

- [The rule: a game without ads has none of it](#the-rule-a-game-without-ads-has-none-of-it)
- [Who does what](#who-does-what)
- [A first ad](#a-first-ad)
- [The calls](#the-calls)
- [What happens by itself](#what-happens-by-itself)
- [The three kinds](#the-three-kinds)
- [The privacy button](#the-privacy-button)
- [Options: children, ratings, test phones](#options-children-ratings-test-phones)
- [Trying it on a computer](#trying-it-on-a-computer)
- [Building for Android](#building-for-android)
- [Trying it on a phone](#trying-it-on-a-phone)
- [Before the game goes to Google Play](#before-the-game-goes-to-google-play)
- [When no ad comes](#when-no-ad-comes)
- [Limits, and what is not tried yet](#limits-and-what-is-not-tried-yet)
- [Moving to a newer library](#moving-to-a-newer-library)

## The rule: a game without ads has none of it

Google Play asks every game whether it contains ads, and reads the package to see if the answer is true. So
the ads are not a switch inside the engine: they are code that is **only there when the game asks for it**.

- The ads' C code (`engine/ads*.c`) sits in an archive. The linker takes it only into a game whose own code
  calls `ads_start`.
- The Android build looks at the finished library. Only if `ads_start` is in it does it add Google's ads
  library, the consent form, their permissions (the advertising id among them), their activities and the
  engine's Java class `org.tough.ToughAds`.
- A game that calls no `ads_*` gets a package that is the same as before the engine knew about ads: one
  empty class, no permission, no library.

You can check any build:

```bash
unzip -l build/android/mygame.apk        # a game without ads: one classes.dex of a few hundred bytes
```

```bash
$ANDROID_HOME/build-tools/*/aapt2 dump permissions build/android/mygame.apk    # no ...permission.AD_ID
```

The same holds for the [store](store.md): each of the two comes in only when called, and a game can have
either, both or neither.

## Who does what

| The engine does | The game's developer does |
|---|---|
| Asks Google what applies to this player and shows Google's consent form when one is due | Makes an AdMob account, the app and its ad units |
| Starts the ads library only after the player's answer allows ads | Makes the consent message in AdMob (Privacy & messaging) |
| Keeps one ad of each kind loaded, loads the next when one is shown, tries again later when none comes | Calls `ads_start` with the units' ids, and `ads_show` where an ad fits the game |
| Places the banner in a small window over the game and says how many pixels it covers | Keeps buttons out of the banner's pixels, and offers the privacy button when `ads_privacy()` is 1 |
| Adds the libraries, the manifest entries and the permissions to the package of a game that calls `ads_*` | Passes `--admob-id` to the build |
| Pretend ads on a computer (`--ads-test`) | Fills in Google Play's forms: contains ads, data safety, advertising id, audience |

## A first ad

```c
#include "tough.h"

static const AdsUnit units[] = {
    {ADS_FULL,   "ca-app-pub-3940256099942544/1033173712"},   /* Google's test units: see below */
    {ADS_REWARD, "ca-app-pub-3940256099942544/5224354917"},
};
static int coins;

static void init(void) {
    ads_start(units, 2, 0);                  /* once; everything else happens by itself */
}

static void update(void) {
    if (ads_result() == ADS_REWARDED) coins += 10;       /* asked every step */
    if (ads_showing()) return;                           /* the game waits under an ad */

    if (level_just_ended()) ads_show(ADS_FULL);          /* shows one if one is ready */
    if (player_tapped_double_coins() && !ads_show(ADS_REWARD)) say("No ad right now");
}
```

[examples/ads.c](../examples/ads.c) is a whole program with all three kinds and the privacy button.

## The calls

All of them are in [engine/tough.h](../engine/tough.h) and are called from the game's own thread (`init`,
`update`, `draw`).

| Call | What it does |
|---|---|
| `ads_start(units, count, options)` | Once, at the start. One `AdsUnit {kind, id}` for each kind the game uses; `options` is a text of words or `0` ([below](#options-children-ratings-test-phones)) |
| `ads_state()` | `1` ads may be shown · `0` not yet (the player is being asked, or cannot be reached) · `-1` there are none here (a computer, a phone without the library) |
| `ads_ready(kind)` | `1` when an ad of that kind is loaded and `ads_show` would show it now. For `ADS_BANNER`: it is on the screen |
| `ads_show(kind)` | `ADS_FULL`, `ADS_REWARD`: puts the ad over the game. Returns `0` when none is ready: carry on without |
| `ads_showing()` | `1` from `ads_show` until that ad is gone |
| `ads_result()` | How the last ad ended, said **once**: `ADS_REWARDED` watched to the end, give the reward · `ADS_CLOSED` a full screen ad ended, or a reward ad was closed early · `ADS_FAILED` it could not be shown · `0` nothing new |
| `ads_banner(where)` | `ADS_BOTTOM`, `ADS_TOP`, or `0` to take the strip away |
| `ads_banner_height()` | Framebuffer pixels the strip covers from its edge now; `0` while it is not there |
| `ads_privacy()` | `1` when the player has choices they may change: the game must offer a button for it |
| `ads_privacy_show()` | That button: opens Google's form again |

## What happens by itself

`ads_start` sets this going, and none of it needs the game:

1. **Asking.** Google is asked what applies to this player (their country, their age group). If a form is
   due, Google's form opens over the game, in the player's language. `ads_state()` is `0` meanwhile.
2. **Starting.** Once the answer allows ads at all, the ads library starts. `ads_state()` becomes `1`. A
   player who says no to personal ads still gets ads, just not personal ones: that is Google's side.
3. **Loading.** One full screen ad and one reward ad are fetched and kept. `ads_ready(kind)` says when.
4. **Showing.** `ads_show` puts the ad up. It is Google's own screen over the game: the system holds the
   game (as it does for a phone call) until the player closes the ad, then `ads_result()` says how it ended.
5. **Again.** The next ad of that kind is fetched at once. When none comes (no network, nothing to show)
   the engine asks again after 30 seconds, then a minute, up to 8 minutes. An ad kept unseen for 50 minutes
   is thrown away and replaced, because Google's ads go stale after an hour.

A phone that was offline the first time is asked again each time the game comes back to the front.

## The three kinds

**`ADS_FULL` (an interstitial)** fills the screen at a pause the game chooses. Show it where the player
already stops: between two levels, after a game over. Never in the middle of play, and not at the very
start or as the game is left: Google's rules forbid ads that surprise.

**`ADS_REWARD`** is one the player chooses to watch for something: coins, another life. Offer it with a
button that says what they get, and show that button only while `ads_ready(ADS_REWARD)` is 1. Give the
reward on `ADS_REWARDED` only; `ADS_CLOSED` means they left early.

**`ADS_BANNER`** is a strip along the bottom or the top, as wide as the screen and as tall as Google makes it
for that width (about 50 to 90 dp). It lies **over** the game, so leave its pixels free:

```c
static void draw(void) {
    int strip = ads_banner_height();         /* 0 until an ad is really there; read it every frame */
    draw_buttons_above(gfx_h - strip);
}
```

The strip follows the screen when it turns, and keeps clear of a camera's notch (the height counts that
gap too). Take it away with `ads_banner(0)` where it would be in the way, such as during play.

## The privacy button

In Europe (and a few other places) a player who answered the form must be able to change the answer later.
The engine cannot draw that button, because it is part of the game's own settings screen:

```c
if (ads_privacy() && button("Privacy choices")) ads_privacy_show();
```

Show it only while `ads_privacy()` is 1; elsewhere there is nothing to choose. Google refuses apps in
Europe that leave this out.

## Options: children, ratings, test phones

The third argument of `ads_start` is a text of words with spaces between, or `0`.

| Word | Meaning |
|---|---|
| `children` | Every ad request is marked as made for a child, the ads are held to the rating G, and the consent form treats the player as under the age of consent. For a game children play too (Google Play's Families rules) |
| `rating=G` | The oldest audience an ad may be made for: `G`, `PG`, `T` or `MA` |
| `test-device=ID` | This phone gets test ads even from real units, and may be asked for consent again. The id is in the phone's log the first time the game runs ([below](#trying-it-on-a-phone)). May be given several times |
| `test-europe` | A test device counts as being in Europe: the consent form shows wherever the phone is |

```c
ads_start(units, 3, "children rating=G");
```

## Trying it on a computer

A computer has no ads: `ads_state()` is `-1` and every `ads_show` returns 0, so a game made for phones runs
on a computer with its ads out of the way. To try the game's own flow, start it with `--ads-test`:

```powershell
.\build.ps1 examples\ads.c -Run -RunArgs "--ads-test"
```

```bash
./build.sh examples/ads.c --run -- --ads-test
```

Pretend ads, with nothing drawn: the player has "answered" a second after the start, ads are "loaded" half a
second later, a full screen ad "shows" for 2 seconds and a reward is earned.

| Flag | The pretend ad |
|---|---|
| `--ads-answer=close` | A reward ad ends as closed early: `ADS_CLOSED` |
| `--ads-answer=fail` | It cannot be shown: `ADS_FAILED` |
| `--ads-answer=none` | None is ever ready |

Two differences from a phone: the game keeps running under a pretend ad (so check `ads_showing()`), and the
strip is not drawn; it counts as a fourteenth of the window's height. `ads_privacy()` is 1, so the privacy
button can be seen.

## Building for Android

A game with ads needs one more option, the **app's id in AdMob** (it looks like
`ca-app-pub-1234567890123456~1234567890`, with a `~`; a unit's id has a `/`):

```bash
./build.sh src/main.c --target android --name mygame --id com.you.mygame --admob-id ca-app-pub-1234567890123456~1234567890 --aab --keystore upload.jks --key-alias upload
```

The build stops with a clear message when a game calls `ads_start` and the id is missing, because the ads
library ends the app at its start without one. Given to a game without ads, the id is ignored, with a note.

| Option | For |
|---|---|
| `--admob-id ID` | The app's id in AdMob. Needed by a game with ads, and only by it |
| `--no-ad-id` | Leaves the advertising id permissions out of the manifest: for a game made for children alone, which must not read that id |

What the build adds for a game with ads, and only for it:

- Google Mobile Ads 25.5.0 and the User Messaging Platform 4.0.0, with the libraries they need: 60 files,
  each named with its SHA-256 in [engine/android/ads.lock](../engine/android/ads.lock), downloaded once
  into `~/Android/billing` (on a Mac `~/Library/Android/billing`) and checked on every build. A game with
  the store as well uses `both.lock`.
- The code, shrunk by R8 to what is used: about 2.5 MB more in the APK. `NAME-mapping.txt` beside the APK
  turns the shrunk names in a crash report back; the bundle carries it to Google Play.
- Permissions: `INTERNET`, `ACCESS_NETWORK_STATE`, `WAKE_LOCK`, `FOREGROUND_SERVICE`, the advertising id
  (`com.google.android.gms.permission.AD_ID`, `ACCESS_ADSERVICES_AD_ID`) and Android's two ad services
  permissions (`ACCESS_ADSERVICES_ATTRIBUTION`, `ACCESS_ADSERVICES_TOPICS`).
- The libraries' activities, services and providers, as their own manifests list them
  ([engine/android/ads.xml](../engine/android/ads.xml)), the app's AdMob id, and a line that keeps Google's
  measuring off until the player has been asked.

The oldest Android stays 8.0 (`--min-sdk 26`).

## Other networks through AdMob (mediation)

AdMob can let other ad networks bid for each ad, which usually pays more. The game's code does not change:
the networks are set up in AdMob's console, and the package carries each network's AdMob adapter and SDK.

```bash
./build.sh src/main.c --target android ... --admob-id ca-app-pub-...~... --ad-sources applovin,unity
```

| Name | Network | Google's page |
|---|---|---|
| `applovin` | AppLovin | [applovin](https://developers.google.com/admob/android/mediation/applovin) |
| `unity` | Unity Ads | [unity](https://developers.google.com/admob/android/mediation/unity) |
| `liftoff` (or `vungle`) | Liftoff Monetize | [liftoff-monetize](https://developers.google.com/admob/android/mediation/liftoff-monetize) |
| `mintegral` | Mintegral | [mintegral](https://developers.google.com/admob/android/mediation/mintegral) |
| `pangle` | Pangle | [pangle](https://developers.google.com/admob/android/mediation/pangle) |
| `meta` (or `facebook`) | Meta Audience Network | [meta](https://developers.google.com/admob/android/mediation/meta) |

- Each network's files are pinned like Google's, in `engine/android/ads/NAME.lock` (with `NAME.xml`, its
  part of the manifest, and `NAME.pro`, its rules for R8), holding only what the ads set does not have.
  `python tools/play_libs.py sources` writes them; it works the networks out together against every set
  with ads, so any of them with any set holds one version of each library. A network that needs a newer
  version of a library the set has (Kotlin's, AndroidX's) carries it in its lock, and the build takes it in
  place of the set's, as Gradle would. Mintegral's and Pangle's SDKs come from their own repositories.
- A network's native code goes into the package for the CPUs the game is built for; the tool checks that
  its 64-bit libraries are laid out for 16 KB pages, as Google Play asks. A network with nothing for one
  of the CPUs (the build says so) does not answer on those devices.
- Consent stays with Google's form. In AdMob, add each network to the consent message's **ad partners**
  (Privacy & messaging), or it may bring no ads to players who were asked.
- `--ad-inspector` opens AdMob's ad inspector once the ads are on, to see on a test phone which network
  answered each ad. It is for testing: leave it out of the build for Google Play (with `--aab` the build warns). The log also
  says, at the start, which networks are ready (`ads: com.applovin... ready`).
- Each network adds code (R8 keeps only what is used) and starts with Google's library, after the form,
  on Android's own threads: nothing is added to the game's frame.
- With `--no-ad-id` (a game for children alone), use only networks certified for Google Play's Families
  program; the build reminds you.

## Trying it on a phone

Use **Google's test units** while the game is being made. They always answer, with an ad marked "Test Ad",
and clicking them costs nobody anything. Real units on a developer's own phone can get an AdMob account
closed.

| | Google's test id |
|---|---|
| The app (for `--admob-id`) | `ca-app-pub-3940256099942544~3347511713` |
| `ADS_FULL` | `ca-app-pub-3940256099942544/1033173712` |
| `ADS_REWARD` | `ca-app-pub-3940256099942544/5224354917` |
| `ADS_BANNER` | `ca-app-pub-3940256099942544/9214589741` |

```bash
./build.sh examples/ads.c --target android --admob-id ca-app-pub-3940256099942544~3347511713 --install
```

Watch what the engine and Google's libraries say:

```bash
adb logcat -s tough Ads UserMessagingPlatform
```

- `tough: ads: on` means the library started. Lines beginning `ads: no ... ad:` carry Google's own error.
- Google's library prints this phone's test id once: a line with `setTestDeviceIds(Arrays.asList("..."))`.
  Give that id as `test-device=...` and the phone gets test ads from your real units too.
- To see the consent form outside Europe, add `test-europe` next to `test-device=...`.

What to try: each kind shows and closes and the game comes back; a reward is given once; the strip sits at
the bottom and the top, turns with the screen, and the game's buttons stay clear of it; airplane mode at the
start, then back online (ads come after the game is brought to the front again); the privacy button opens
the form.

## Before the game goes to Google Play

In **AdMob** ([admob.google.com](https://admob.google.com)):

1. Add the app and note its id (`ca-app-pub-...~...`) for `--admob-id`.
2. Make one ad unit for each kind the game uses, and put their ids in the game's `AdsUnit` list in place of
   the test ones.
3. **Privacy & messaging**: make and publish the European regulations message (and the US states one, if
   the game is offered there). Without a published message the form cannot be shown, and players in Europe
   get no ads at all.
4. Put the `app-ads.txt` line AdMob gives you on the website named in the game's store listing.
5. Fill in the payment details, or nothing is paid out.

In **Play Console**, under App content:

1. **Ads**: yes, the app contains ads.
2. **Data safety**: declare what the ads library collects. Google lists it for its own library; search for
   "Google Mobile Ads SDK data disclosure".
3. **Advertising ID**: yes, for advertising (unless the build used `--no-ad-id`).
4. **Target audience**: if children are among it, the Families rules apply: start with the `children`
   option, and for a game made for children alone build with `--no-ad-id`.
5. A privacy policy that says ads are shown and by whom.

## When no ad comes

| What you see | Why, and what to do |
|---|---|
| `ads_state()` is `-1` on a phone | The class or the library is not in the package. The build prints `android ads: Google Mobile Ads ...` when it is; if that line is missing, the game's code does not call `ads_start` |
| `ads_state()` stays `0` | The player's answer is not known: no network at the first start, or no consent message published in AdMob for this app. The log says which (`ads: what to ask the player is not known: ...`) |
| `ads_state()` is `1`, `ads_ready` stays `0` | No ad to be had. The log line `ads: no ... ad: CODE message` is Google's answer: `3` no fill (normal for a new unit: it takes hours to days), `0` or `2` network, `1` a wrong unit id |
| The app closes as it starts | The AdMob app id in the manifest is not a real one. Check `--admob-id` |
| A new unit shows nothing, a test unit works | New units and new apps need time, and a store listing, before Google fills them |
| The build stops: `--admob-id ... is needed` | The game calls `ads_start`; give the id |
| The game's own `ads_...` names clash | `tough.h` owns the names in the table above. A game that had functions of the same names must rename its own |

## Limits, and what is not tried yet

- **Android only.** On Windows, macOS and Linux there are the pretend ads and nothing else.
- **AdMob**, with other networks [through it](#other-networks-through-admob-mediation); no app open ads
  or native ads.
- One unit of each kind; one full screen ad at a time.
- **Not yet run on a real phone.** The package builds, its manifest and classes are checked, and the pretend
  ads are tested on Windows, but the Java half has not shown a real ad yet. [MAC-TODO.md](../MAC-TODO.md)
  lists what to try first. Treat the first phone test as part of the work.

## Moving to a newer library

Google asks for newer versions from time to time. The versions are at the top of
[tools/play_libs.py](../tools/play_libs.py):

```bash
python tools/play_libs.py ads=25.6.0 consent=4.1.0
```

It works out everything the libraries depend on, downloads the files, and rewrites `ads.lock`, `ads.xml`
and `ads.pro` (and the `both.*` set) in `engine/android`. Read the diff, write the new versions into the
tool, build `examples/ads.c` again, try it on a phone, commit.
