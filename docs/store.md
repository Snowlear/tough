# The store: selling things in a game

A game can sell things through Google Play: something kept for good (no more ads, a set of levels),
something used up and bought again (a bag of coins), or a subscription. The calls are `store_*` in
[engine/tough.h](../engine/tough.h); [examples/shop.c](../examples/shop.c) is a whole program.

- [A game that sells nothing has none of it](#a-game-that-sells-nothing-has-none-of-it)
- [A first shop](#a-first-shop)
- [The calls](#the-calls)
- [The three kinds of product](#the-three-kinds-of-product)
- [Trying it on a computer](#trying-it-on-a-computer)
- [Building for Android](#building-for-android)
- [Trying it on a phone](#trying-it-on-a-phone)
- [Moving to a newer library](#moving-to-a-newer-library)

## A game that sells nothing has none of it

Google Play takes payments only through its own library, Play Billing. That is the one way in, so the
engine lets that library in, and only into a game whose code calls `store_start`:

- The store's C code is an archive the linker takes only when called.
- Only then does the Android build add Play Billing, its permission (`com.android.vending.BILLING`) and the
  engine's Java class `org.tough.ToughStore`, shrunk by R8.

A game that calls no `store_*` gets none of it. The same is true of [ads](ads.md); a game can have either,
both or neither.

## A first shop

```c
#include "tough.h"

static const StoreItem items[] = {
    {"no_ads",    STORE_ONCE},               /* the ids are the products' ids in Play Console */
    {"coins_100", STORE_USES},
    {"gold_pass", STORE_SUB},
};
static i64 coins;

static void init(void) {
    store_start(items, 3);                   /* once */
}

static void update(void) {
    int n = store_take("coins_100");         /* bought and not handed out yet */
    if (n) { coins += 100 * n; save_game(); }            /* give them, save at once */

    if (store_result() == STORE_BOUGHT) say("Thank you!");
    if (tapped_buy_coins() && !store_buy("coins_100")) say("Not now");
}

static void draw(void) {
    const char *price = store_price("coins_100");        /* "49,99 TL", as the shop writes it; 0 until known */
    draw_button(price ? price : "...");
    if (!store_owned("no_ads")) draw_ad_space();
}
```

## The calls

Call them from the game's own thread (`init`, `update`, `draw`).

| Call | What it does |
|---|---|
| `store_start(items, count)` | Once, at the start: the products and their kinds. At most 64, ids under 64 letters |
| `store_ready()` | `1` the shop is open · `0` still asking · `-1` there is none here |
| `store_price(id)` | The price in the player's money, as the shop writes it (UTF-8); `0` until the shop has said |
| `store_buy(id)` | Shows the shop's sheet. Returns `0` when it cannot now: not open, price not known yet, another purchase going on, already owned |
| `store_result()` | How the last purchase ended, said **once**: `STORE_BOUGHT` · `STORE_CANCELLED` · `STORE_WAITING` to be paid later, it comes in by itself once paid · `STORE_FAILED` · `0` nothing new |
| `store_owned(id)` | `STORE_ONCE`, `STORE_SUB`: `1` while the player has it. Remembered for a phone with no connection |
| `store_take(id)` | `STORE_USES`: how many were bought and not handed out yet. From this call on they count as handed out |

## The three kinds of product

| Kind | In Play Console | In the game |
|---|---|---|
| `STORE_ONCE` | A one-time product | Ask `store_owned(id)` whenever it matters. The engine acknowledges the purchase, so Google Play does not give the money back after three days |
| `STORE_USES` | A one-time product | Ask `store_take(id)` now and then, not only after `store_buy`: a purchase can come in at any time (a later payment, one made while the game was away). Give what it returns and **save at once** |
| `STORE_SUB` | A subscription with a base plan | `store_owned(id)` while it runs. The price shown is the one it renews at |

A used-up product is never handed out twice: the engine writes down what it has given before it tells
Google Play, and what the player owns is kept in `store.dat` in the app's own folder for a phone that
cannot reach the shop.

## Trying it on a computer

A computer has no shop: `store_ready()` is `-1`, so a game made for phones runs with its purchases out of
the way. Started with `--store-test` there is a pretend shop for trying the game's screens: every product
costs $0.99 and a purchase is answered half a second later.

```powershell
.\build.ps1 examples\shop.c -Run -RunArgs "--store-test"
```

| Flag | The pretend shop |
|---|---|
| `--store-answer=cancel` | The player backs out: `STORE_CANCELLED` |
| `--store-answer=fail` | `STORE_FAILED` |
| `--store-answer=wait` | "To be paid later": `STORE_WAITING`, then paid 5 seconds after |
| `--store-reset` | Forgets what it sold (it keeps that in `store-test.txt` next to the program) |

## Building for Android

Nothing to add: a game that calls `store_start` gets the store.

```bash
./build.sh examples/shop.c --target android --id org.tough.shop --aab
```

The first such build downloads Play Billing 9.1.0 and what it needs: 46 files, about 8 MB, each named with
its SHA-256 in [engine/android/billing.lock](../engine/android/billing.lock), into `~/Android/billing` (on a
Mac `~/Library/Android/billing`; `$TOUGH_BILLING_CACHE` names another folder). Every build checks the
files against the lock. The build prints `android a store: Google Play Billing 9.1.0`, and leaves
`NAME-mapping.txt` beside the APK (R8's shrunk names, for reading a crash report; the bundle carries it).
The store adds about 0.5 MB to the APK.

## Trying it on a phone

Purchases only work in a build Google Play knows:

1. In Play Console, create the products with the ids the game passes to `store_start`, and add the tester
   accounts under License testing.
2. Upload a signed bundle to the internal test track and install it from the testers' link.
3. Try: a purchase with the test card; the "slow" test card (`STORE_WAITING`, then paid on its own); a
   used-up product bought twice; cancel; airplane mode at the start (owned things stay); uninstall and
   install again (owned things come back from Google Play).

The purchase sheet is Google's own screen over the game: when it closes, the game comes back
(`tough_interrupted`).

## Moving to a newer library

Google Play asks for a newer Play Billing every year or so:

```bash
python tools/play_libs.py billing=9.2.0
```

It rewrites `billing.lock`, `billing.xml` and `billing.pro` (and the `both.*` set, for a game with ads too)
in `engine/android`. Read the diff, write the new version into the tool, build `examples/shop.c` again, try a
purchase, commit.
