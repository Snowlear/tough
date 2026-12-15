package org.tough;

import android.app.Activity;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import com.google.android.gms.common.api.ApiException;
import com.google.android.gms.games.GamesClientStatusCodes;
import com.google.android.gms.games.PlayGames;
import com.google.android.gms.games.PlayGamesSdk;
import com.google.android.gms.games.SnapshotsClient;
import com.google.android.gms.games.snapshot.Snapshot;
import com.google.android.gms.games.snapshot.SnapshotMetadataChange;
import java.io.IOException;

/**
 * Play Games' Java half: Play Games Services v2 - its sign-in, Saved Games and achievements - for the engine's
 * cloud_play.c. Only a game whose code calls cloud_* or achievement_* has this class: build_android.sh compiles
 * it, with the library, into that game alone.
 * The C half calls the static methods from the game's thread; the work is done on the main thread, and the C
 * half is told through the native methods, from that thread.
 *
 * Play Games signs the player in by itself as the game starts (and tries again by itself); start only asks
 * whether it has. A save is a Snapshot: opened (a conflict between two phones settled by the one written last),
 * read or written whole, closed. What goes wrong is said in the phone's log (adb logcat -s tough), with Google's
 * own words for it.
 */
final class ToughCloud {
    static native void ready(int state);                                  // 1 signed in, -1 not
    static native void result(int code, byte[] data);                     // READ with its bytes, or EMPTY, WRITTEN, FAILED

    private static final int READ = 1, EMPTY = -1, WRITTEN = -2, FAILED = -3;   // cloud.h and tough.h's CLOUD_*
    private static final int POLICY = SnapshotsClient.RESOLUTION_POLICY_MOST_RECENTLY_MODIFIED;
    private static final int TRIES = 3;                                   // conflicts settled again at most
    private static final int SHOW = 9101;                                 // the request code of the achievements' screen
    private static final String TAG = "tough";
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static boolean started, asking;

    private interface Then { void with(Snapshot s); }                     // null: it could not be had

    // ---------------------------------------------------------------- from the C half (the game's thread)
    static void start(final Activity activity) {
        main.post(() -> {
            if (started) return;
            started = true;
            try {
                PlayGamesSdk.initialize(activity.getApplication());
            } catch (RuntimeException e) {
                Log.w(TAG, "cloud: Play Games could not start: " + e);
                ready(-1);
                return;
            }
            asking = true;
            PlayGames.getGamesSignInClient(activity).isAuthenticated().addOnCompleteListener(t -> {
                asking = false;
                if (!t.isSuccessful()) Log.w(TAG, "cloud: signed in? " + t.getException());
                ready(t.isSuccessful() && t.getResult().isAuthenticated() ? 1 : -1);
            });
        });
    }

    static void signIn(final Activity activity) {
        main.post(() -> {
            if (!started || asking) return;                               // the answer on its way says it
            asking = true;
            PlayGames.getGamesSignInClient(activity).signIn().addOnCompleteListener(t -> {
                asking = false;
                if (!t.isSuccessful()) Log.w(TAG, "cloud: sign-in: " + t.getException());
                ready(t.isSuccessful() && t.getResult().isAuthenticated() ? 1 : -1);
            });
        });
    }

    static void read(final Activity activity, final String name) {
        main.post(() -> {
            final SnapshotsClient client = PlayGames.getSnapshotsClient(activity);
            client.open(name, false, POLICY).addOnCompleteListener(t -> {
                if (!t.isSuccessful()) {
                    Exception e = t.getException();
                    if (e instanceof ApiException && ((ApiException) e).getStatusCode() == GamesClientStatusCodes.SNAPSHOT_NOT_FOUND) {
                        result(EMPTY, null);
                    } else {
                        Log.w(TAG, "cloud: reading " + name + ": " + e);
                        result(FAILED, null);
                    }
                    return;
                }
                settle(activity, t.getResult(), 0, s -> {
                    if (s == null) { result(FAILED, null); return; }
                    byte[] data = null;
                    try {
                        data = s.getSnapshotContents().readFully();
                    } catch (IOException e) {
                        Log.w(TAG, "cloud: reading " + name + ": " + e);
                    }
                    client.discardAndClose(s);
                    if (data == null) result(FAILED, null);
                    else if (data.length == 0) result(EMPTY, null);
                    else result(READ, data);
                });
            });
        });
    }

    static void write(final Activity activity, final String name, final byte[] data) {
        main.post(() -> {
            final SnapshotsClient client = PlayGames.getSnapshotsClient(activity);
            client.open(name, true, POLICY).addOnCompleteListener(t -> {
                if (!t.isSuccessful()) {
                    Log.w(TAG, "cloud: writing " + name + ": " + t.getException());
                    result(FAILED, null);
                    return;
                }
                settle(activity, t.getResult(), 0, s -> {
                    if (s == null) { result(FAILED, null); return; }
                    if (!s.getSnapshotContents().writeBytes(data)) {
                        Log.w(TAG, "cloud: writing " + name + ": its contents could not be written");
                        client.discardAndClose(s);
                        result(FAILED, null);
                        return;
                    }
                    SnapshotMetadataChange change = new SnapshotMetadataChange.Builder().setDescription(name).build();
                    client.commitAndClose(s, change).addOnCompleteListener(c -> {
                        if (!c.isSuccessful()) Log.w(TAG, "cloud: writing " + name + ": " + c.getException());
                        result(c.isSuccessful() ? WRITTEN : FAILED, null);
                    });
                });
            });
        });
    }

    static void unlock(final Activity activity, final String id) {
        main.post(() -> {
            try {
                PlayGames.getAchievementsClient(activity).unlock(id);
            } catch (RuntimeException e) {
                Log.w(TAG, "cloud: achievement " + id + ": " + e);
            }
        });
    }

    static void increment(final Activity activity, final String id, final int steps) {
        main.post(() -> {
            try {
                PlayGames.getAchievementsClient(activity).increment(id, steps);
            } catch (RuntimeException e) {
                Log.w(TAG, "cloud: achievement " + id + ": " + e);
            }
        });
    }

    static void achievements(final Activity activity) {
        main.post(() -> PlayGames.getAchievementsClient(activity).getAchievementsIntent()
                .addOnSuccessListener(intent -> activity.startActivityForResult(intent, SHOW))
                .addOnFailureListener(e -> Log.w(TAG, "cloud: the achievements' screen: " + e)));
    }

    // ---------------------------------------------------------------- a save opened: settled to one
    /** The policy settles a conflict as the save is opened; one that still comes back (two phones at once) is
     *  settled here the same way, by the save written last, and the result opened again. */
    private static void settle(final Activity activity, final SnapshotsClient.DataOrConflict<Snapshot> r, final int tries, final Then then) {
        if (!r.isConflict()) {
            then.with(r.getData());
            return;
        }
        if (tries >= TRIES) {
            Log.w(TAG, "cloud: a conflict that does not settle");
            then.with(null);
            return;
        }
        SnapshotsClient.SnapshotConflict k = r.getConflict();
        Snapshot one = k.getSnapshot(), two = k.getConflictingSnapshot();
        Snapshot last = one.getMetadata().getLastModifiedTimestamp() >= two.getMetadata().getLastModifiedTimestamp() ? one : two;
        PlayGames.getSnapshotsClient(activity).resolveConflict(k.getConflictId(), last).addOnCompleteListener(t -> {
            if (t.isSuccessful()) {
                settle(activity, t.getResult(), tries + 1, then);
            } else {
                Log.w(TAG, "cloud: a conflict: " + t.getException());
                then.with(null);
            }
        });
    }
}
