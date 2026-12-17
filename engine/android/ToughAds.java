package org.tough;

import android.app.Activity;
import android.app.Application;
import android.app.NativeActivity;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.PopupWindow;
import com.google.android.gms.ads.AdError;
import com.google.android.gms.ads.AdListener;
import com.google.android.gms.ads.AdRequest;
import com.google.android.gms.ads.AdSize;
import com.google.android.gms.ads.AdView;
import com.google.android.gms.ads.FullScreenContentCallback;
import com.google.android.gms.ads.LoadAdError;
import com.google.android.gms.ads.MobileAds;
import com.google.android.gms.ads.RequestConfiguration;
import com.google.android.gms.ads.initialization.AdapterStatus;
import com.google.android.gms.ads.interstitial.InterstitialAd;
import com.google.android.gms.ads.interstitial.InterstitialAdLoadCallback;
import com.google.android.gms.ads.rewarded.RewardedAd;
import com.google.android.gms.ads.rewarded.RewardedAdLoadCallback;
import com.google.android.ump.ConsentDebugSettings;
import com.google.android.ump.ConsentInformation;
import com.google.android.ump.ConsentRequestParameters;
import com.google.android.ump.UserMessagingPlatform;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/**
 * The ads' Java half: Google's AdMob and, before it, the form that asks the player what the law where they live
 * wants asked (the User Messaging Platform), for the engine's ads_admob.c. Only a game whose code calls ads_*
 * has this class: build_android.sh compiles it, with the libraries, into that game alone.
 * The C half calls the static methods from the game's thread; the work is done on the main thread, and the
 * C half is told through the native methods, from that thread.
 *
 * The order is Google's: ask (the form shows itself when one is due), and only once the answer allows ads
 * start the ads library and load. One full screen ad of each kind is kept loaded; the next is loaded as one is
 * shown. The strip is a view, and the game's window has none (the game draws its surface itself), so the strip
 * lives in a small window of its own on top (a PopupWindow), as Google's own C++ library does it.
 * What goes wrong is said in the phone's log (adb logcat -s tough), with Google's own words for it.
 */
final class ToughAds implements Application.ActivityLifecycleCallbacks, View.OnLayoutChangeListener {
    static native void state(int state);                                  // 1 ads may be asked for, -1 there are none
    static native void ready(int kind, int ready);
    static native void result(int code);                                  // the ad on the screen is gone
    static native void banner(int height);                                // window pixels the strip covers; 0: not there
    static native void privacy(int needed);                               // 1: the player has choices to change

    private static final int FULL = 1, REWARD = 2, BANNER = 3;            // as tough.h numbers them
    private static final int CLOSED = 1, REWARDED = 2, FAILED = 3;
    private static final int TOP = 2;
    private static final long FRESH = 50 * 60 * 1000;                     // a loaded ad is good for an hour
    private static final String TAG = "tough";
    private static final String[] NAME = {"", "full screen", "reward", "banner"};
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static ToughAds ads;

    private final Application app;
    private final ConsentInformation consent;
    private final String[] unit = new String[4];
    private final Object[] ad = new Object[4];
    private final boolean[] loading = new boolean[4];
    private final int[] misses = new int[4];
    private final List<String> testDevices = new ArrayList<>();
    private boolean children, europe, asking, running, open, showing, earned;
    private String rating;
    private long asked;
    private Activity activity;                                            // the game's, while it lives
    private int where;                                                    // the strip the game wants: 0 none, 1 bottom, 2 top
    private PopupWindow popup;
    private AdView view;
    private Activity popupOn;
    private int popupWhere, popupWidth;

    // ---------------------------------------------------------------- from the C half (the game's thread)
    static void start(final Activity activity, final String setup) {
        main.post(() -> {
            if (ads != null) return;
            try {
                ads = new ToughAds(activity, setup);
            } catch (RuntimeException e) {
                Log.w(TAG, "ads: could not start: " + e);
                state(-1);
            }
        });
    }

    static void show(final Activity activity, final int kind) {
        main.post(() -> { if (ads != null) ads.present(activity, kind); else result(FAILED); });
    }

    static void place(final int where) {
        main.post(() -> { if (ads != null) { ads.where = where; ads.strip(); } });
    }

    static void choices(final Activity activity) {
        main.post(() -> { if (ads != null) ads.again(activity); });
    }

    // ---------------------------------------------------------------- asking first
    private ToughAds(Activity a, String setup) {
        app = a.getApplication();
        activity = a;
        for (String line : setup.split("\n")) {                          // "unit KIND ID", then the game's options
            line = line.trim();
            if (line.startsWith("unit ")) {
                String[] p = line.split(" ");
                int kind = p.length == 3 && p[1].length() == 1 ? p[1].charAt(0) - '0' : 0;
                if (kind >= FULL && kind <= BANNER) unit[kind] = p[2];
            } else if (line.equals("children")) {
                children = true;
            } else if (line.equals("rating=G") || line.equals("rating=PG") || line.equals("rating=T") || line.equals("rating=MA")) {
                rating = line.substring(7);
            } else if (line.startsWith("test-device=")) {
                testDevices.add(line.substring(12));
            } else if (line.equals("test-europe")) {
                europe = true;
            }
        }
        consent = UserMessagingPlatform.getConsentInformation(app);
        app.registerActivityLifecycleCallbacks(this);
        ask(a);
    }

    /** What applies to this player, from Google; its form shows itself if one is due. */
    private void ask(final Activity a) {
        if (running || asking) return;
        asking = true;
        asked = SystemClock.elapsedRealtime();
        ConsentRequestParameters.Builder p = new ConsentRequestParameters.Builder().setTagForUnderAgeOfConsent(children);
        if (!testDevices.isEmpty()) {
            ConsentDebugSettings.Builder d = new ConsentDebugSettings.Builder(app);
            for (String id : testDevices) d.addTestDeviceHashedId(id);
            if (europe) d.setDebugGeography(ConsentDebugSettings.DebugGeography.DEBUG_GEOGRAPHY_EEA);
            p.setConsentDebugSettings(d.build());
        }
        consent.requestConsentInfoUpdate(a, p.build(),
                () -> UserMessagingPlatform.loadAndShowConsentFormIfRequired(activity != null ? activity : a, error -> main.post(() -> {
                    if (error != null) Log.w(TAG, "ads: the consent form: " + error.getErrorCode() + " " + error.getMessage());
                    asking = false;
                    run();
                })),
                error -> main.post(() -> {                               // not reached: asked again when the game comes back
                    Log.w(TAG, "ads: what to ask the player is not known: " + error.getErrorCode() + " " + error.getMessage());
                    asking = false;
                    run();
                }));
        run();                                                           // what the player said last time still stands
    }

    /** The ads library, once the player's answer allows ads at all. */
    private void run() {
        privacy(consent.getPrivacyOptionsRequirementStatus() == ConsentInformation.PrivacyOptionsRequirementStatus.REQUIRED ? 1 : 0);
        if (running) return;
        if (!consent.canRequestAds()) {
            if (!asking) Log.w(TAG, "ads: none yet: the player's answer is not known (asked again when the game comes back)");
            return;
        }
        running = true;
        RequestConfiguration.Builder c = MobileAds.getRequestConfiguration().toBuilder();
        if (children) {
            c.setTagForChildDirectedTreatment(RequestConfiguration.TAG_FOR_CHILD_DIRECTED_TREATMENT_TRUE);
            c.setMaxAdContentRating(RequestConfiguration.MAX_AD_CONTENT_RATING_G);
        }
        if (rating != null) c.setMaxAdContentRating(rating);
        if (!testDevices.isEmpty()) c.setTestDeviceIds(testDevices);
        MobileAds.setRequestConfiguration(c.build());
        new Thread(() -> MobileAds.initialize(app, status -> main.post(() -> {      // off the main thread, as Google asks
            open = true;
            Log.i(TAG, "ads: on" + (children ? ", as for children" : "") + (testDevices.isEmpty() ? "" : ", test devices " + testDevices));
            for (Map.Entry<String, AdapterStatus> e : status.getAdapterStatusMap().entrySet()) {   // AdMob's own and each network's (--ad-sources)
                AdapterStatus a = e.getValue();
                Log.i(TAG, "ads: " + e.getKey() + (a.getInitializationState() == AdapterStatus.State.READY ? " ready" : " not ready: " + a.getDescription()));
            }
            if (inspector() && activity != null)                         // --ad-inspector: which network answered each ad
                MobileAds.openAdInspector(activity, error -> { if (error != null) Log.w(TAG, "ads: the ad inspector: " + error.getMessage()); });
            state(1);
            load(FULL);
            load(REWARD);
            strip();
        }))).start();
    }

    /** Whether the build asked for AdMob's ad inspector (build_android.sh --ad-inspector). */
    private boolean inspector() {
        try {
            Bundle m = app.getPackageManager().getApplicationInfo(app.getPackageName(), PackageManager.GET_META_DATA).metaData;
            return m != null && m.getBoolean("org.tough.AD_INSPECTOR");
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        }
    }

    private void again(Activity a) {
        UserMessagingPlatform.showPrivacyOptionsForm(a, error -> main.post(this::run));
    }

    // ---------------------------------------------------------------- the full screen ads
    private void load(final int kind) {
        if (!open || unit[kind] == null || loading[kind] || ad[kind] != null) return;
        loading[kind] = true;
        AdRequest request = new AdRequest.Builder().build();
        if (kind == FULL) {
            InterstitialAd.load(app, unit[kind], request, new InterstitialAdLoadCallback() {
                @Override public void onAdLoaded(InterstitialAd a) { got(kind, a); }
                @Override public void onAdFailedToLoad(LoadAdError e) { missed(kind, e); }
            });
        } else {
            RewardedAd.load(app, unit[kind], request, new RewardedAdLoadCallback() {
                @Override public void onAdLoaded(RewardedAd a) { got(kind, a); }
                @Override public void onAdFailedToLoad(LoadAdError e) { missed(kind, e); }
            });
        }
    }

    private void got(final int kind, final Object a) {
        loading[kind] = false;
        misses[kind] = 0;
        ad[kind] = a;
        ready(kind, 1);
        main.postDelayed(() -> {                                          // grown old unseen: another
            if (ad[kind] != a) return;
            ad[kind] = null;
            ready(kind, 0);
            load(kind);
        }, FRESH);
    }

    /** None to be had now: asked again later, each time after a longer wait (30 s ... 8 min). */
    private void missed(final int kind, LoadAdError e) {
        Log.w(TAG, "ads: no " + NAME[kind] + " ad: " + e.getCode() + " " + e.getMessage());
        loading[kind] = false;
        main.postDelayed(() -> load(kind), 30000L << Math.min(misses[kind]++, 4));
    }

    private void present(Activity a, final int kind) {
        final Object got = kind == FULL || kind == REWARD ? ad[kind] : null;
        if (got == null || showing) {
            result(FAILED);
            return;
        }
        ad[kind] = null;
        ready(kind, 0);
        showing = true;
        earned = false;
        FullScreenContentCallback end = new FullScreenContentCallback() {
            @Override public void onAdDismissedFullScreenContent() { ended(kind, earned ? REWARDED : CLOSED); }
            @Override public void onAdFailedToShowFullScreenContent(AdError e) {
                Log.w(TAG, "ads: the " + NAME[kind] + " ad could not be shown: " + e.getCode() + " " + e.getMessage());
                ended(kind, FAILED);
            }
        };
        if (kind == FULL) {
            InterstitialAd i = (InterstitialAd) got;
            i.setFullScreenContentCallback(end);
            i.setImmersiveMode(true);
            i.show(a);
        } else {
            RewardedAd r = (RewardedAd) got;
            r.setFullScreenContentCallback(end);
            r.setImmersiveMode(true);
            r.show(a, item -> earned = true);
        }
    }

    private void ended(int kind, int code) {
        if (!showing) return;
        showing = false;
        result(code);
        load(kind);
    }

    // ---------------------------------------------------------------- the strip
    private void strip() {
        final Activity a = activity;
        if (where == 0 || !open || unit[BANNER] == null || a == null) {
            drop();
            return;
        }
        final View root = a.getWindow().getDecorView();
        final int width = root.getWidth();
        if (root.getWindowToken() == null || width <= 0) {               // the game's window is not up yet
            main.postDelayed(this::strip, 200);
            return;
        }
        if (popup != null && popupOn == a && popupWhere == where && popupWidth == width) return;
        drop();
        // as wide as the window, as tall as Google makes it for that width; clear of a camera's notch
        final AdSize size = AdSize.getCurrentOrientationAnchoredAdaptiveBannerAdSize(a,
                Math.max(1, (int) (width / a.getResources().getDisplayMetrics().density)));
        int notch = 0;
        WindowInsets in = root.getRootWindowInsets();
        DisplayCutout cut = in == null || Build.VERSION.SDK_INT < 28 ? null : in.getDisplayCutout();
        if (cut != null) notch = where == TOP ? cut.getSafeInsetTop() : cut.getSafeInsetBottom();
        final int height = size.getHeightInPixels(a), edge = notch;
        final AdView v = new AdView(a);
        v.setAdUnitId(unit[BANNER]);
        v.setAdSize(size);
        final PopupWindow p = new PopupWindow(v, size.getWidthInPixels(a), height);
        p.setFocusable(false);                                           // keys stay the game's
        p.setTouchable(false);                                           // and touches, until there is an ad to touch
        p.setClippingEnabled(false);
        p.setBackgroundDrawable(null);
        v.setAdListener(new AdListener() {
            @Override public void onAdLoaded() {
                if (view != v) return;
                misses[BANNER] = 0;
                p.setTouchable(true);
                p.update();
                ready(BANNER, 1);
                banner(edge + height);
            }
            @Override public void onAdFailedToLoad(LoadAdError e) {
                if (view != v) return;
                Log.w(TAG, "ads: no banner ad: " + e.getCode() + " " + e.getMessage());
                main.postDelayed(() -> { if (view == v) v.loadAd(new AdRequest.Builder().build()); },
                        30000L << Math.min(misses[BANNER]++, 4));
            }
        });
        popup = p;
        view = v;
        popupOn = a;
        popupWhere = where;
        popupWidth = width;
        root.addOnLayoutChangeListener(this);
        try {
            p.showAtLocation(root, (where == TOP ? Gravity.TOP : Gravity.BOTTOM) | Gravity.CENTER_HORIZONTAL, 0, edge);
        } catch (RuntimeException e) {                                   // the window went away meanwhile
            drop();
            return;
        }
        v.loadAd(new AdRequest.Builder().build());
    }

    private void drop() {
        if (popup == null) return;
        popupOn.getWindow().getDecorView().removeOnLayoutChangeListener(this);
        try {
            popup.dismiss();
        } catch (RuntimeException e) {
            // its window is gone already
        }
        view.destroy();
        popup = null;
        view = null;
        popupOn = null;
        ready(BANNER, 0);
        banner(0);
    }

    @Override
    public void onLayoutChange(View v, int l, int t, int r, int b, int l0, int t0, int r0, int b0) {
        if (popup != null && r - l != popupWidth) main.post(this::strip);   // the screen turned: a strip of the new width
    }

    // ---------------------------------------------------------------- the game goes and comes back
    @Override
    public void onActivityResumed(Activity a) {
        if (!(a instanceof NativeActivity)) return;
        activity = a;
        if (view != null) view.resume();
        if (!running && !asking && SystemClock.elapsedRealtime() - asked > 30000) ask(a);   // could not be asked before
        strip();
    }

    @Override
    public void onActivityPaused(Activity a) {
        if (a == popupOn && view != null) view.pause();
    }

    @Override
    public void onActivityDestroyed(Activity a) {
        if (a == popupOn) drop();
        if (a == activity) activity = null;
    }

    @Override public void onActivityCreated(Activity a, Bundle b) {}
    @Override public void onActivityStarted(Activity a) {}
    @Override public void onActivityStopped(Activity a) {}
    @Override public void onActivitySaveInstanceState(Activity a, Bundle b) {}
}
