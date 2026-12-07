package org.tough;

import android.app.Activity;
import android.app.Application;
import android.app.NativeActivity;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import com.android.billingclient.api.AcknowledgePurchaseParams;
import com.android.billingclient.api.BillingClient;
import com.android.billingclient.api.BillingClient.BillingResponseCode;
import com.android.billingclient.api.BillingClient.ProductType;
import com.android.billingclient.api.BillingClientStateListener;
import com.android.billingclient.api.BillingFlowParams;
import com.android.billingclient.api.BillingResult;
import com.android.billingclient.api.ConsumeParams;
import com.android.billingclient.api.PendingPurchasesParams;
import com.android.billingclient.api.ProductDetails;
import com.android.billingclient.api.Purchase;
import com.android.billingclient.api.PurchasesUpdatedListener;
import com.android.billingclient.api.QueryProductDetailsParams;
import com.android.billingclient.api.QueryPurchasesParams;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * The store's Java half: Google Play Billing, for the engine's store_play.c. Only a game whose code calls
 * store_* has this class: build_android.sh compiles it, with the library, into that game alone.
 * The C half calls the static methods from the game's thread; the work is done on the main thread, and the
 * C half is told through the native methods, from that thread.
 */
final class ToughStore implements PurchasesUpdatedListener, BillingClientStateListener,
        Application.ActivityLifecycleCallbacks {
    static native void ready(int state);                                  // 1 open, -1 there is no shop here
    static native void price(String id, String price);
    static native void list(int phase);                                   // 0 the full list begins, 1 it ended, -1 none
    static native void purchase(String id, String token, int state, int quantity);   // state 1 paid, 2 to be paid
    static native void result(int code);
    static native void consumed(String token);

    private static final int ONCE = 1, USES = 2, SUB = 3;                 // as tough.h numbers them
    private static final int BOUGHT = 1, CANCELLED = 2, WAITING = 3, FAILED = 4;
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static ToughStore store;

    private final BillingClient client;
    private final Map<String, Integer> kinds = new HashMap<>();
    private final Map<String, ProductDetails> details = new HashMap<>();
    private boolean connecting, subs;

    // ---------------------------------------------------------------- from the C half (the game's thread)
    static void start(final Activity activity, final String products) {
        main.post(() -> { if (store == null) store = new ToughStore(activity, products); });
    }

    static void buy(final Activity activity, final String id) {
        main.post(() -> { if (store != null) store.launch(activity, id); else result(FAILED); });
    }

    static void consume(final String token) {
        main.post(() -> { if (store != null) store.use(token); });
    }

    // ---------------------------------------------------------------- the shop
    private ToughStore(Activity activity, String products) {
        for (String line : products.split("\n")) {                       // "id kind"
            String[] p = line.trim().split(" ");
            if (p.length != 2) continue;
            int kind = Integer.parseInt(p[1]);
            kinds.put(p[0], kind);
            if (kind == SUB) subs = true;
        }
        client = BillingClient.newBuilder(activity.getApplicationContext())
                .setListener(this)
                .enablePendingPurchases(PendingPurchasesParams.newBuilder().enableOneTimeProducts().build())
                .enableAutoServiceReconnection()
                .build();
        activity.getApplication().registerActivityLifecycleCallbacks(this);
        connect();
    }

    private void connect() {
        connecting = true;
        client.startConnection(this);
    }

    @Override
    public void onBillingSetupFinished(BillingResult r) {
        main.post(() -> {
            connecting = false;
            if (r.getResponseCode() != BillingResponseCode.OK) {
                ready(-1);
                return;
            }
            ready(1);
            ask(ProductType.INAPP);
            if (subs) ask(ProductType.SUBS);
            refresh();
        });
    }

    @Override
    public void onBillingServiceDisconnected() {}                         // it connects again by itself

    /** The products' details: their prices, and what a purchase sheet needs. */
    private void ask(String type) {
        List<QueryProductDetailsParams.Product> list = new ArrayList<>();
        for (Map.Entry<String, Integer> e : kinds.entrySet())
            if ((e.getValue() == SUB) == type.equals(ProductType.SUBS))
                list.add(QueryProductDetailsParams.Product.newBuilder().setProductId(e.getKey()).setProductType(type).build());
        if (list.isEmpty()) return;
        client.queryProductDetailsAsync(QueryProductDetailsParams.newBuilder().setProductList(list).build(), (r, got) -> main.post(() -> {
            if (r.getResponseCode() != BillingResponseCode.OK || got == null) return;
            for (ProductDetails d : got.getProductDetailsList()) {
                details.put(d.getProductId(), d);
                String p = priceOf(d);
                if (p != null) price(d.getProductId(), p);
            }
        }));
    }

    /** A subscription's offer: its base plan (no offer id), else the first. */
    private static ProductDetails.SubscriptionOfferDetails plan(ProductDetails d) {
        List<ProductDetails.SubscriptionOfferDetails> offers = d.getSubscriptionOfferDetails();
        if (offers == null || offers.isEmpty()) return null;
        for (ProductDetails.SubscriptionOfferDetails o : offers)
            if (o.getOfferId() == null) return o;
        return offers.get(0);
    }

    private static String priceOf(ProductDetails d) {
        if (ProductType.SUBS.equals(d.getProductType())) {
            ProductDetails.SubscriptionOfferDetails o = plan(d);
            if (o == null) return null;
            List<ProductDetails.PricingPhase> phases = o.getPricingPhases().getPricingPhaseList();
            return phases.isEmpty() ? null : phases.get(phases.size() - 1).getFormattedPrice();   // the price it renews at
        }
        ProductDetails.OneTimePurchaseOfferDetails o = d.getOneTimePurchaseOfferDetails();
        return o == null ? null : o.getFormattedPrice();
    }

    private void launch(Activity activity, String id) {
        ProductDetails d = details.get(id);
        if (d == null || !client.isReady()) {
            result(FAILED);
            return;
        }
        BillingFlowParams.ProductDetailsParams.Builder p = BillingFlowParams.ProductDetailsParams.newBuilder().setProductDetails(d);
        String offer = null;
        if (ProductType.SUBS.equals(d.getProductType())) {
            ProductDetails.SubscriptionOfferDetails o = plan(d);
            offer = o == null ? null : o.getOfferToken();
        } else if (d.getOneTimePurchaseOfferDetails() != null) {
            offer = d.getOneTimePurchaseOfferDetails().getOfferToken();
        }
        if (offer != null) p.setOfferToken(offer);
        List<BillingFlowParams.ProductDetailsParams> one = new ArrayList<>();
        one.add(p.build());
        BillingResult r = client.launchBillingFlow(activity, BillingFlowParams.newBuilder().setProductDetailsParamsList(one).build());
        if (r.getResponseCode() != BillingResponseCode.OK) ended(r, null);
    }

    @Override
    public void onPurchasesUpdated(BillingResult r, List<Purchase> purchases) {
        main.post(() -> ended(r, purchases));
    }

    private void ended(BillingResult r, List<Purchase> purchases) {
        int code = r.getResponseCode();
        if (code == BillingResponseCode.OK && purchases != null) {
            int end = FAILED;
            for (Purchase p : purchases) {
                took(p);
                if (p.getPurchaseState() == Purchase.PurchaseState.PURCHASED) end = BOUGHT;
                else if (p.getPurchaseState() == Purchase.PurchaseState.PENDING && end != BOUGHT) end = WAITING;
            }
            result(end);
        } else if (code == BillingResponseCode.USER_CANCELED) {
            result(CANCELLED);
        } else if (code == BillingResponseCode.ITEM_ALREADY_OWNED) {   // bought before, not yet known here
            refresh();
            result(BOUGHT);
        } else {
            result(FAILED);
        }
    }

    /** A purchase, to the C half. One kept for good is acknowledged here (else Google Play gives the money
     *  back after three days); a used-up one is consumed once the game has handed it out. */
    private void took(Purchase p) {
        int s = p.getPurchaseState();
        int state = s == Purchase.PurchaseState.PURCHASED ? 1 : s == Purchase.PurchaseState.PENDING ? 2 : 0;
        if (state == 0) return;
        for (String id : p.getProducts()) {
            Integer kind = kinds.get(id);
            if (kind == null) continue;
            if (state == 1 && kind != USES && !p.isAcknowledged())
                client.acknowledgePurchase(AcknowledgePurchaseParams.newBuilder().setPurchaseToken(p.getPurchaseToken()).build(), r -> {});
            purchase(id, p.getPurchaseToken(), state, p.getQuantity());
        }
    }

    /** Everything the player has, from Google Play: at the start and each time the game comes back. */
    private void refresh() {
        final List<Purchase> all = new ArrayList<>();
        client.queryPurchasesAsync(QueryPurchasesParams.newBuilder().setProductType(ProductType.INAPP).build(), (r, got) -> {
            if (r.getResponseCode() != BillingResponseCode.OK) {
                main.post(() -> list(-1));
                return;
            }
            all.addAll(got);
            if (!subs) {
                main.post(() -> told(all));
                return;
            }
            client.queryPurchasesAsync(QueryPurchasesParams.newBuilder().setProductType(ProductType.SUBS).build(), (r2, got2) -> {
                if (r2.getResponseCode() != BillingResponseCode.OK) {
                    main.post(() -> list(-1));
                    return;
                }
                all.addAll(got2);
                main.post(() -> told(all));
            });
        });
    }

    private void told(List<Purchase> all) {
        list(0);
        for (Purchase p : all) took(p);
        list(1);
    }

    private void use(String token) {
        client.consumeAsync(ConsumeParams.newBuilder().setPurchaseToken(token).build(), (r, t) -> {
            int code = r.getResponseCode();
            if (code == BillingResponseCode.OK || code == BillingResponseCode.ITEM_NOT_OWNED) main.post(() -> consumed(token));
        });
    }

    // ---------------------------------------------------------------- the game comes back (home, a call, the sheet)
    @Override
    public void onActivityResumed(Activity a) {
        if (!(a instanceof NativeActivity)) return;
        if (client.isReady()) refresh();
        else if (!connecting) connect();
    }

    @Override public void onActivityCreated(Activity a, Bundle b) {}
    @Override public void onActivityStarted(Activity a) {}
    @Override public void onActivityPaused(Activity a) {}
    @Override public void onActivityStopped(Activity a) {}
    @Override public void onActivitySaveInstanceState(Activity a, Bundle b) {}
    @Override public void onActivityDestroyed(Activity a) {}
}
