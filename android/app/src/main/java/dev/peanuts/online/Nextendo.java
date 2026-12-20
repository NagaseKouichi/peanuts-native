package dev.peanuts.online;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.Application;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.io.IOException;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Consumer;

/**
 * Online play on Nextendo Network, the account side (peanuts-docs/multiplayer/PLAY-TOGETHER.md, contract 2): what the frontend asks ({@link #status}, {@link #signIn},
 * {@link #signOut}, {@link #CONSENT}) and what a start takes ({@link #prepare} in the launcher, {@link #envLines} for PlayMode). No UI here. Written from
 * Nextendo's public integration guide (wiki.nextendo.network/integration and /developers). The rules are plain Java and tested against a fake server
 * (NextendoAccount, NextendoApi, NextendoSignIn, NextendoCatalog); this class is their Android side: the records, the browser, the threads.
 * <ul>
 * <li>One account per Peanuts user, kept encrypted by NextendoStore. Sign-in is OAuth 2.0 with PKCE in a browser tab on nextendo.network (the password is
 *     only ever typed there), back to a loopback port this app opens for it; Nextendo accepts any port of the registered http://127.0.0.1/callback. Scopes:
 *     game.matchmaking (the game token), identity (the account's name), presence (friends see the game while it plays online, NextendoSession) and friends
 *     (the friend list, FriendsPage), history (the play history, HistoryPage) and profil (a new flag on Nextendo's profile too, AccountPage). Every
 *     call sends the build's client ID.</li>
 * <li>Tokens: the access token lasts an hour and lives in memory only; the refresh token lasts 30 days and is replaced at each use; the game token (nx2)
 *     lasts 24 hours and is opaque. A start gets it only with 4 hours left. Every refresh runs in the launcher's process, one at a time a user; the game's
 *     process only reads. After each game token the account's state is asked (/api/online-status), so the frontend can say why before a game fails, and a
 *     kept refusal is asked again before a start. A 429 is honoured: nothing is asked before its Retry-After. Sign-out revokes at Nextendo (unless another
 *     user here keeps the same Nextendo account).</li>
 * <li>Versions come from Nextendo's signed game catalog (NextendoCatalog); whether Peanuts plays a game online at all from its profile (online_play row).</li>
 * </ul>
 */
public final class Nextendo {
    private Nextendo() {}

    static final String TAG = "peanuts-online";
    static final String BASE = "https://nextendo.network", SCOPES = NextendoAccount.MATCHMAKING + " " + NextendoAccount.IDENTITY + " " + NextendoSession.PRESENCE + " " + NextendoFriends.SCOPE + " " + NextendoHistory.SCOPE + " " + NextendoProfile.SCOPE;
    private static final String CLIENT_ID = dev.nxnative.android.BuildConfig.NEXTENDO_CLIENT_ID;
    private static final int BROWSER_MS = 5 * 60_000;
    private static final long RENEW_BELOW_MS = 12 * 3600_000L;
    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static final AtomicBoolean busy = new AtomicBoolean();
    static final NextendoApi.Log LOG = (warn, text) -> { if (warn) Log.w(TAG, text); else Log.i(TAG, text); };
    private static volatile NextendoAccount core;

    /** What the frontend shows before the first sign-in on a device (its words: NextendoText.NOTICE) */
    public static final String CONSENT = String.join(" ", NextendoText.NOTICE);

    // ---- signIn's answers (done gets null when signed in) ----
    public static final String CANCELLED = "cancelled", NO_APPLICATION = "no_application", BUSY = "busy", TIMEOUT = "timeout", DENIED = "denied",
            MISMATCH = "mismatch", NO_TOKENS = "no_tokens", NO_GAME_TOKEN = "no_game_token", NETWORK = "network", WAIT = "wait";   // CANCELLED to MISMATCH: NextendoSignIn's own words

    /** The account's rules with this phone's records, one for the process */
    static NextendoAccount core(Context c) {
        NextendoAccount a = core;
        if (a != null) return a;
        synchronized (Nextendo.class) {
            if (core == null) core = new NextendoAccount(new NextendoApi(BASE, CLIENT_ID, LOG, NextendoStore.waits(c), System::currentTimeMillis), NextendoStore.records(c));
            return core;
        }
    }

    // ---- What the frontend asks ----

    /** Whether online play can reach Nextendo now: a network (ConnectivityManager), and an answer to this process's last Nextendo request */
    public static NextendoText.Reach reach(Context c) {
        boolean network = true;
        android.net.ConnectivityManager cm = c.getSystemService(android.net.ConnectivityManager.class);
        try { network = cm == null || cm.getActiveNetwork() != null; }
        catch (SecurityException e) { Log.w("peanuts-online", "network state: " + e.getClass().getSimpleName()); }
        return NextendoText.reach(network, NextendoApi.unansweredAt, System.currentTimeMillis());
    }

    /**
     * Nextendo, one provider of Peanuts Online, is on in this build (-PnxNextendo=true; android/app/build.gradle, nxNextendo). Off while its servers are gone:
     * no Nextendo account row or question, sign-in, consent, presence, friends, history, token renewal, catalog or status fetch, and no Nextendo online start;
     * the stored sign-ins stay as they are. Peanuts Online's surfaces follow OnlineArea.anyProvider
     */
    public static boolean on() { return dev.nxnative.android.BuildConfig.NEXTENDO; }

    /** The build carries a Nextendo application (the release reads it from NX_NEXTENDO_CLIENT_ID; a test build gives its own with -PnxNextendoClientId; any other build has none) */
    public static boolean configured() { return !CLIENT_ID.isEmpty(); }

    /** Whether uid is a Peanuts user's ID (Settings › Users: 32 hex digits): the only names an account is kept under */
    public static boolean user(String uid) { return uid != null && uid.matches("[0-9a-f]{32}"); }

    /** The user has a Nextendo account here (a refresh token is kept) */
    public static boolean signedIn(Context c, String uid) { return NextendoAccount.refreshToken(NextendoStore.read(c, uid)) != null; }

    /** The user's sign-in ran out (Nextendo refused the refresh token: unused 30 days, or the access removed there); the account's name is still known */
    public static boolean expired(Context c, String uid) {
        Map<String, Object> r = NextendoStore.read(c, uid);
        return NextendoAccount.refreshToken(r) == null && name(r) != null;
    }

    /** The account's Nextendo name, kept from the game tokens: its stable label (games show the Settings › Users name). "" not known yet, null signed out */
    public static String username(Context c, String uid) {
        Map<String, Object> r = NextendoStore.read(c, uid);
        String n = name(r);
        if (NextendoAccount.refreshToken(r) == null && n == null) return null;
        return n == null ? "" : n;
    }
    private static String name(Map<String, Object> r) { String n = NextendoJson.str(r, NextendoAccount.NAME, 32); return n == null || n.isEmpty() ? null : n; }

    /** The account's PID (from its game token), 0 while not known */
    public static long pid(Context c, String uid) { return NextendoJson.num(NextendoStore.read(c, uid), NextendoAccount.PID, 0); }

    /** The account's friend code (from its game token), null while not known */
    public static String friendCode(Context c, String uid) {
        String f = NextendoJson.str(NextendoStore.read(c, uid), NextendoAccount.FRIEND_CODE, 32);
        return f == null || f.isEmpty() ? null : f;
    }

    /** Whether another user here is signed in to the same Nextendo account: a sign-out then is not ended at Nextendo (NextendoAccount.signOut) */
    public static boolean sharedAccount(Context c, String uid) {
        long pid = NextendoJson.num(NextendoStore.read(c, uid), NextendoAccount.PID, 0);
        if (pid <= 0) return false;
        for (String o : NextendoStore.users(c)) {
            if (o.equals(uid)) continue;
            Map<String, Object> r = NextendoStore.read(c, o);
            if (NextendoJson.num(r, NextendoAccount.PID, 0) == pid && NextendoAccount.refreshToken(r) != null) return true;
        }
        return false;
    }

    /** Nextendo's last word on the account or this application that still holds (OnlineStatus.Reason.refusal()), null when none */
    public static OnlineStatus.Reason refused(Context c, String uid) { return NextendoAccount.refusal(NextendoStore.read(c, uid), System.currentTimeMillis()); }

    /** The flag games show beside the user's name (PN_NEXTENDO_COUNTRY): the one the user chose, else the phone's; null when neither is known */
    public static String country(Context c, String uid) {
        String cc = NextendoJson.str(NextendoStore.read(c, uid), NextendoAccount.COUNTRY, 2);
        return cc != null && cc.matches("[A-Z]{2}") ? cc : phoneCountry(c);
    }
    /** Chooses the user's flag; null goes back to the phone's. Kept with the account (a user without one keeps nothing) */
    public static void country(Context c, String uid, String cc) {
        if (!user(uid)) return;
        try { core(c).update(uid, false, r -> { if (cc != null && cc.matches("[A-Z]{2}")) r.put(NextendoAccount.COUNTRY, cc); else r.remove(NextendoAccount.COUNTRY); }); }
        catch (IOException e) { Log.w(TAG, "flag not kept: " + e.getClass().getSimpleName()); }
    }
    /**
     * The user's switch Show friends what I play (presence while a game plays online, NextendoSession): off until the player turns it on. Kept apart from the
     * account's record, so a Sign in again keeps it; Disconnect and Remove user forget it (signOut), so a new connection asks the player again
     */
    public static boolean showPlaying(Context c, String uid) { return user(uid) && choices(c).getBoolean(SHOW_PLAYING + uid, false); }
    /** false when it was not kept (the switch goes back) */
    public static boolean showPlaying(Context c, String uid, boolean on) {
        if (!user(uid) || !choices(c).edit().putBoolean(SHOW_PLAYING + uid, on).commit()) return false;
        if (!on) {   // friends stop seeing the game at once, not when Nextendo's 90 seconds run out
            NextendoAccount a = core(c);
            new Thread(() -> NextendoSession.end(a, uid), "nextendo-offline").start();
        }
        return true;
    }
    private static final String SHOW_PLAYING = "showPlaying.";
    private static SharedPreferences choices(Context c) { return c.getSharedPreferences("peanuts_online_choices", Context.MODE_PRIVATE); }
    /** The phone's country: its SIM's, else the mobile network's, else the region setting's (roaming keeps the home flag) */
    public static String phoneCountry(Context c) {
        String sim = null, net = null;
        try {
            android.telephony.TelephonyManager t = c.getSystemService(android.telephony.TelephonyManager.class);
            if (t != null) { sim = t.getSimCountryIso(); net = t.getNetworkCountryIso(); }
        } catch (RuntimeException e) { Log.w(TAG, "the phone's country: " + e.getClass().getSimpleName()); }
        return OnlineStatus.country(sim, net, java.util.Locale.getDefault().getCountry());
    }

    /** Remembers the installed version of a game (a read of its pack and profile, off the UI thread): status compares it with the catalog */
    public static void installed(Context c, String titleId, String version) { NextendoStore.installed(c, titleId, version); }

    /** Whether a start of the title goes online as the user, and why not. Reads only what is kept (no network): fine on the UI thread */
    public static OnlineStatus status(Context c, String uid, String titleId) {
        long now = System.currentTimeMillis();
        Map<String, Object> r = NextendoStore.read(c, uid), game = NextendoAccount.game(r);
        NextendoCatalog.Catalog cat = catalog(c);
        long left = game == null ? 0 : Math.max(0, NextendoJson.num(game, NextendoAccount.UNTIL, 0) - now);
        return OnlineStatus.decide(configured(), NextendoAccount.refreshToken(r) != null, onlinePlay(titleId), cat != null, NextendoCatalog.game(cat, titleId),
                NextendoStore.installed(c, titleId), left, NextendoAccount.refusal(r, now));
    }

    private static NextendoCatalog.Catalog catalog(Context c) { return NextendoCatalog.read(NextendoStore.plain(c, NextendoCatalog.FILE), System.currentTimeMillis()); }

    /** Whether Peanuts plays the game online at all: its profile has an online_play row (the game page's area, the quick menu's card) */
    public static boolean offered(String titleId) { if (!on()) return false; String v = onlinePlay(titleId).trim(); return !v.isEmpty() && !v.equals("0"); }
    /** Whether its online_play row says tested (the Tested chip; else Not tested yet) */
    public static boolean tested(String titleId) { return onlinePlay(titleId).trim().toLowerCase(java.util.Locale.ROOT).startsWith("tested"); }

    /** The game's profile row online_play (Profile.onlinePlay, upstream's class: read as dev.peanuts.local.LdnGames reads local_play); "" without one */
    static String onlinePlay(String titleId) {
        if (titleId == null) return "";
        try {
            java.lang.reflect.Method m = Class.forName("dev.nxnative.android.Profile").getDeclaredMethod("of", String.class);
            m.setAccessible(true);
            Object p = m.invoke(null, titleId.toUpperCase(java.util.Locale.ROOT));
            if (p == null) return "";
            java.lang.reflect.Field f = p.getClass().getDeclaredField("onlinePlay");
            f.setAccessible(true);
            Object v = f.get(p);
            return v == null ? "" : v.toString();
        } catch (Throwable t) { return ""; }
    }

    // ---- For other parts of Peanuts that call Nextendo themselves (the Mod browser adds its scopes in its own commits) ----

    /** Whether the user's sign-in allows a scope */
    public static boolean granted(Context c, String uid, String scope) { return NextendoAccount.granted(NextendoStore.read(c, uid), scope); }

    /**
     * An access token for the user when the sign-in allows the scope, refreshed when needed, one refresh at a time with the account's own (the launcher's
     * process makes it; from another process through NextendoProvider). rejected: the token Nextendo just answered 401 to (a fresh one comes back once; a
     * second 401 means the sign-in no longer allows it), or null. Blocking: null on the UI thread. null when there is none (signed out, the scope not
     * granted, no network, Nextendo's rate limit). Never log it, never put it in an address
     */
    public static String accessToken(Context c, String uid, String scope, String rejected) {
        if (!user(uid) || scope == null) return null;
        if (Looper.myLooper() == Looper.getMainLooper()) { Log.w(TAG, "an access token was asked on the UI thread: none"); return null; }
        if (launcherProcess(c)) return accessTokenHere(c, uid, scope, rejected);
        Bundle e = new Bundle();
        e.putString(NextendoProvider.UID, uid);
        e.putString(NextendoProvider.REJECTED, rejected);
        try { Bundle b = c.getContentResolver().call(NextendoProvider.uri(c), NextendoProvider.TOKEN, scope, e); return b == null ? null : b.getString(NextendoProvider.TOKEN); }
        catch (RuntimeException x) { Log.w(TAG, "an access token: " + x.getClass().getSimpleName()); return null; }
    }

    /** accessToken in the launcher's process */
    static String accessTokenHere(Context c, String uid, String scope, String rejected) {
        NextendoAccount a = core(c);
        if (scope == null || !a.granted(uid, scope)) return null;
        NextendoAccount.Answer t = a.token(uid, rejected);
        return t.ok() ? t.token : null;
    }

    // ---- A start ----

    /**
     * The launcher, before a start and whenever it comes to the front: the catalog when it is due, the user's game token when less than 12 hours of it are
     * left (with the account's state after it), and Nextendo's kept refusal asked again. done gets the title's status on the UI thread. Outside the launcher's
     * process nothing is asked
     */
    public static void prepare(Context c, String uid, String titleId, Consumer<OnlineStatus> done) {
        Context app = c.getApplicationContext();
        long now = System.currentTimeMillis();
        NextendoCatalog.Catalog cat = catalog(app);
        Map<String, Object> r = NextendoStore.read(app, uid), game = NextendoAccount.game(r);
        boolean signed = NextendoAccount.refreshToken(r) != null;
        boolean catalogDue = configured() && (cat == null || cat.due(now));
        boolean tokenDue = signed && (game == null || NextendoJson.num(game, NextendoAccount.UNTIL, 0) - now < RENEW_BELOW_MS);
        boolean recheck = signed && !tokenDue && NextendoAccount.recheck(r, now);
        NextendoAccount a = core(app);
        if (!on() || !launcherProcess(app) || (!catalogDue && !tokenDue && !recheck) || a.api.waiting() || !busy.compareAndSet(false, true)) {   // off: no request at all
            OnlineStatus s = status(app, uid, titleId);
            UI.post(() -> done.accept(s));
            return;
        }
        new Thread(() -> {
            try {
                if (catalogDue) fetchCatalog(app);
                if (tokenDue) a.gameToken(uid);
                else if (recheck) a.checkOnline(uid);
            } catch (RuntimeException e) {
                Log.w(TAG, "renewing: " + e.getClass().getSimpleName());
            } finally {
                busy.set(false);
            }
            OnlineStatus s = status(app, uid, titleId);
            UI.post(() -> done.accept(s));
        }, "nextendo-renew").start();
    }

    /**
     * A start's lines (contract 1: PlayMode writes them, dm/peanuts/net reads them): PN_ONLINE=1 and the user's account, only when {@link #status} is
     * available. Otherwise none: the start is offline. Reads only what is kept (the game's process calls it)
     */
    public static List<String> envLines(Context c, String uid, String titleId) {
        List<String> out = new ArrayList<>();
        OnlineStatus s = status(c, uid, titleId);
        if (!s.available()) return out;
        Map<String, Object> game = NextendoAccount.game(NextendoStore.read(c, uid));
        if (game == null) return out;
        out.add(OnlineEnv.ONLINE + "=1");
        out.add(OnlineEnv.PID + "=" + NextendoJson.num(game, NextendoAccount.PID, 0));
        String nx2 = NextendoJson.str(game, NextendoAccount.NX2, 8192);
        out.add(OnlineEnv.TOKEN + "=" + nx2);
        OnlineBeat.given = nx2;   // the start's token: the beats hand over a newer one
        String cc = country(c, uid);
        if (cc != null) out.add(OnlineEnv.COUNTRY + "=" + cc);
        return out;
    }

    // ---- Sign in and out ----

    private static volatile NextendoSignIn signing;   // the sign-in that waits for the browser

    /**
     * The sign-in for a user: Nextendo's page in a browser tab, the answer on a loopback port, then the tokens. done gets null (signed in) or one of the
     * answers above (NO_GAME_TOKEN with ":" and the reason when Nextendo gave one), on the UI thread
     */
    public static void signIn(Activity a, String uid, Consumer<String> done) {
        if (!configured()) { done.accept(NO_APPLICATION); return; }
        if (!user(uid) || !launcherProcess(a)) { done.accept(MISMATCH); return; }
        if (!busy.compareAndSet(false, true)) { done.accept(BUSY); return; }
        Context app = a.getApplicationContext();
        new Thread(() -> {
            String why;
            try { why = runSignIn(a, app, uid); }
            catch (IOException | RuntimeException e) { why = NETWORK; Log.w(TAG, "sign-in: " + e.getClass().getSimpleName()); }
            finally { busy.set(false); signing = null; }
            String answer = why;
            UI.post(() -> done.accept(answer));
        }, "nextendo-signin").start();
    }

    /** Whether a sign-in still waits for the browser's answer */
    public static boolean waitingForBrowser() { return signing != null; }

    /** Ends a sign-in that still waits for the browser at once (the player's own Cancel): its done gets CANCELLED. Nothing once the answer came. Nothing else ends it but the answer or its 5 minutes */
    public static void cancelSignIn() { NextendoSignIn s = signing; if (s != null) s.cancel(); }

    /**
     * Forgets the user's account here and revokes its sign-in at Nextendo (Nextendo always answers 200), all off the UI thread (the record's file, the Keystore):
     * the record, its refresh lock file, Show friends what I play (a new connection starts with it off) and the game page's friends. done (null: none) runs on
     * the UI thread once the account is forgotten here; the revoke goes on after it. Called on the UI thread (Disconnect, Remove user)
     */
    public static void signOut(Context c, String uid, Runnable done) {
        if (!user(uid)) { if (done != null) done.run(); return; }
        OnlineArea.forget(uid);
        Context app = c.getApplicationContext();
        new Thread(() -> {
            NextendoAccount a = core(app);
            String refresh = null;
            boolean cleared = false;
            try { refresh = a.signOut(uid); cleared = true; } catch (IOException e) { Log.w(TAG, "sign-out: " + e.getMessage()); }
            if (cleared) forgetShowPlaying(app, uid);   // the record stays when its clear failed: so does the player's switch
            if (done != null) UI.post(done);
            // under the user's lock in this process first (the order token() takes them): a refresh under way here ends before, instead of the file lock throwing
            try { a.notRefreshing(uid, () -> NextendoStore.dropLock(app, uid)); }
            catch (IOException | RuntimeException e) { Log.w(TAG, "a refresh lock: " + e.getClass().getSimpleName()); }
            if (refresh != null) a.revoke(refresh);
        }, "nextendo-signout").start();
    }

    /** Show friends what I play goes back to off for the next connection; a commit that fails is tried once more */
    private static void forgetShowPlaying(Context app, String uid) {
        for (int i = 0; i < 2; i++) if (choices(app).edit().remove(SHOW_PLAYING + uid).commit()) return;
        Log.w(TAG, "Show friends what I play: its reset is not kept");
    }

    private static String runSignIn(Activity a, Context app, String uid) throws IOException {
        NextendoAccount acct = core(app);
        if (acct.api.waiting()) return WAIT;
        long started = acct.signInGen(uid);   // a Disconnect or Remove user while the browser is open: the answer keeps nothing
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {
            signing = si;
            Uri page = Uri.parse(si.page(BASE, CLIENT_ID, SCOPES));
            UI.post(() -> { try { a.startActivity(browser(page)); } catch (RuntimeException e) { Log.w(TAG, "no browser: " + e.getClass().getSimpleName()); si.cancel(); } });
            NextendoSignIn.Result answer = si.await(BROWSER_MS, ok -> page(ok, app.getPackageName()));
            signing = null;
            String ended = answer.why;
            if (answer.code == null) { Log.i(TAG, "sign-in ended without a code: " + ended); return ended; }
            toFront(a);   // Android 15 and later cut the network of an app behind the browser: Peanuts comes back before the code is spent
            NextendoAccount.Answer t = exchangeInFront(acct, uid, started, answer.code, si.redirect, si.verifier);
            if (t.outcome == NextendoAccount.Outcome.SIGNED_OUT) return NextendoSignIn.CANCELLED;
            if (!t.ok()) return t.outcome == NextendoAccount.Outcome.WAITING ? WAIT
                    : t.outcome == NextendoAccount.Outcome.NETWORK || t.outcome == NextendoAccount.Outcome.UNAVAILABLE ? NETWORK : NO_TOKENS;
        }
        NextendoAccount.Answer g = acct.gameToken(uid);
        NextendoCatalog.Catalog cat = catalog(app);
        if (cat == null || cat.due(System.currentTimeMillis())) fetchCatalog(app);   // the first sign-in on a device: the versions for the games' pages
        OnlineStatus.Reason r = refused(app, uid);
        if (r != null) return NO_GAME_TOKEN + ":" + r.name();
        return g.ok() ? null : NO_GAME_TOKEN + ":" + g.outcome.name();
    }

    /** How long the code waits for Peanuts to be in front (the player may come back by hand), then how long a connection that could not go out is tried again */
    static final long FRONT_MS = 60_000, NETWORK_RETRY_MS = 10_000;

    /** Peanuts to the front over the sign-in's tab (a Custom Tab sits in Peanuts' own task, so this may start it from behind the browser) */
    private static void toFront(Activity a) {
        UI.post(() -> {
            try { a.startActivity(new Intent(a, a.getClass()).addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT)); }
            catch (RuntimeException e) { Log.w(TAG, "back to the app: " + e.getClass().getSimpleName()); }
        });
    }

    /** Whether this process is in front: only then may it reach the network on Android 15 and later */
    private static boolean inFront() {
        ActivityManager.RunningAppProcessInfo i = new ActivityManager.RunningAppProcessInfo();
        ActivityManager.getMyMemoryState(i);
        return i.importance <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND;
    }

    /**
     * The code exchange once Peanuts is in front (waiting up to FRONT_MS for it), asked again on NETWORK for up to NETWORK_RETRY_MS while the network
     * comes back: a blocked connect sends nothing, so the code is still unused
     */
    private static NextendoAccount.Answer exchangeInFront(NextendoAccount acct, String uid, long started, String code, String redirect, String verifier) {
        long front = System.currentTimeMillis() + FRONT_MS;
        while (!inFront() && System.currentTimeMillis() < front) pause(250);
        long retry = System.currentTimeMillis() + NETWORK_RETRY_MS;
        while (true) {
            NextendoAccount.Answer t = acct.exchange(uid, started, code, redirect, verifier, SCOPES);
            if (t.outcome != NextendoAccount.Outcome.NETWORK || System.currentTimeMillis() > retry) return t;
            Log.i(TAG, "the code exchange: no network yet, asked again");
            pause(500);
        }
    }

    private static void pause(long ms) { try { Thread.sleep(ms); } catch (InterruptedException e) { Thread.currentThread().interrupt(); } }

    /**
     * The browser's page at the end: what happened, in Peanuts' look, and Back to Peanuts (for the player's tap: SignInBack, the one activity a browser may
     * open, by the app's own scheme; it only brings Peanuts up)
     */
    static String page(boolean ok, String pkg) {
        String back = "intent://back#Intent;scheme=" + pkg + ";package=" + pkg + ";end";
        return "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                + "<title>Peanuts</title><style>html,body{height:100%;margin:0}body{display:flex;align-items:center;justify-content:center;"
                + "background:#14110d;color:#f4eedf;font:16px/1.5 system-ui,sans-serif}div{max-width:26em;padding:2em;text-align:center}"
                + "h1{font-size:1.5em;margin:0 0 .4em}p{color:#c9bfa6;margin:0 0 1.6em}a{display:inline-block;padding:.8em 1.8em;border-radius:2em;"
                + "background:#ffd43b;color:#3b2611;font-weight:700;text-decoration:none}</style></head><body><div>"
                + (ok ? "<h1>Signed in to Nextendo</h1><p>Peanuts finishes the sign-in now. You can go back.</p>"
                      : "<h1>The sign-in didn't finish</h1><p>Nothing changed. Go back to Peanuts to try again.</p>")
                + "<a href=\"" + back + "\">Back to Peanuts</a></div></body></html>";
    }

    /** Nextendo's page in a Custom Tab where the browser has one (the protocol's own extras: no library), else the browser as it is */
    static Intent browser(Uri page) {
        Intent i = new Intent(Intent.ACTION_VIEW, page);
        Bundle b = new Bundle();
        b.putBinder("android.support.customtabs.extra.SESSION", null);
        i.putExtras(b);
        i.putExtra("androidx.browser.customtabs.extra.SHARE_STATE", 2);   // no share button on a sign-in page
        return i;
    }

    private static void fetchCatalog(Context app) {
        NextendoAccount.Answer r = core(app).once("GET", NextendoCatalog.PATH, null, null, null);
        if (!r.ok() || r.reply.json == null) { Log.w(TAG, "game catalog: " + r); return; }
        NextendoCatalog.Catalog kept = NextendoCatalog.read(NextendoStore.plain(app, NextendoCatalog.FILE), 0);   // its revision, even out of date
        NextendoCatalog.Catalog cat = NextendoCatalog.check(r.reply.json, NextendoCatalog.PUBLIC_KEY, System.currentTimeMillis(), kept == null ? 0 : kept.revision, LOG);
        if (cat == null) return;
        try { NextendoCatalog.write(NextendoStore.plain(app, NextendoCatalog.FILE), cat); } catch (IOException e) { Log.w(TAG, "game catalog not kept: " + e.getMessage()); }
    }

    /** The launcher's own process (#1195: refreshes run there alone) */
    static boolean launcherProcess(Context c) { return c.getPackageName().equals(Application.getProcessName()); }
}
