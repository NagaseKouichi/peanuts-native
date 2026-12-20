package dev.peanuts.online;

import java.io.IOException;
import java.io.UnsupportedEncodingException;
import java.net.URLEncoder;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.function.Consumer;

/**
 * The account's rules on Nextendo, plain Java (NextendoAccountJvmTest runs every one against a fake server). Nextendo.java is the Android side around it.
 * <ul>
 * <li>Tokens: the access token lives in memory only, for its hour; the refresh token is kept and replaced at each use (Nextendo rotates it). One refresh at a
 *     time a user, across the app's processes too (Records.refreshLock), so two callers never spend the same refresh token: the second waits and takes the
 *     first one's access token, or the refresh token it left. A refusal of a refresh token that was replaced meanwhile asks again with the new one instead of
 *     signing out. A sign-out during a refresh wins: the refresh's new token is not kept.</li>
 * <li>A route that answers 401 gets one fresh access token and one more try; a second 401 means the sign-in no longer allows it: the feature's scope is
 *     dropped (the player signs in again to allow it), for the game token the sign-in. Nextendo's 401 never says why, so nothing loops.</li>
 * <li>A 429 holds every call on the device for its Retry-After (NextendoApi). A 5xx or a lost connection changes nothing kept.</li>
 * <li>The game token (nx2) and, with it alone, the account's state (/api/online-status): its refusal is kept with its time, so the frontend says why before a
 *     game fails, and asked again before a start while one is kept.</li>
 * </ul>
 */
final class NextendoAccount {
    /** Where the users' records live (NextendoStore on the phone, a map in the test) */
    interface Records {
        /** The user's record, empty when there is none (or it does not read) */
        Map<String, Object> read(String uid);
        /** Writes the record whole; an empty one removes it */
        void write(String uid, Map<String, Object> rec) throws IOException;
        /** The users that have a record */
        List<String> users();
        /** Waits until no other process of the app refreshes this user's sign-in, and holds that until released (a file lock on the phone) */
        Held refreshLock(String uid) throws IOException;
        /** A lock that is held */
        interface Held { void release(); }
    }

    /** What a call on a user's behalf came to */
    enum Outcome {
        OK,
        SIGNED_OUT,      // no sign-in here (never signed in, signed out, or signed out meanwhile)
        SIGN_IN_AGAIN,   // Nextendo refused the sign-in (the refresh token ran out or was removed there), or a route stayed 401 with a fresh token
        NOT_GRANTED,     // the sign-in does not allow it (its scope was not granted): no call made
        APP_SUSPENDED,   // Nextendo turned this application away (app_suspended), or the player blocked it (app_blocked)
        WAITING,         // Nextendo's Retry-After runs: no call made
        UNAVAILABLE,     // Nextendo answered 5xx: nothing changed
        NETWORK,         // no connection or no answer in time: nothing changed
        REFUSED,         // another answer (its status and body are in the reply)
    }

    /** An outcome, the answer it came from (null when no call was made), and an access token (token() only) */
    static final class Answer {
        final Outcome outcome;
        final NextendoApi.Reply reply;
        final String token;
        Answer(Outcome o, NextendoApi.Reply r, String token) { outcome = o; reply = r; this.token = token; }
        boolean ok() { return outcome == Outcome.OK; }
        int code() { return reply == null ? 0 : reply.code; }
        @Override public String toString() { return outcome + (reply != null ? " (HTTP " + reply.code + (reply.reason().isEmpty() ? "" : " " + reply.reason()) + ")" : ""); }
    }
    private static Answer of(Outcome o) { return new Answer(o, null, null); }

    // ---- The record's keys ----
    static final String REFRESH = "refresh", SCOPE = "scope", NAME = "name", PID = "pid", FRIEND_CODE = "friendCode", GAME = "game", NX2 = "nx2", UNTIL = "until",
            REFUSED = "refused", REFUSED_AT = "refusedAt", COUNTRY = "country";
    /** The scopes: the game token, and the account's name */
    static final String MATCHMAKING = "game.matchmaking", IDENTITY = "identity";
    /** The scopes asked before the token answers said which were granted (records of the first build) */
    static final String FIRST_SCOPES = "game.matchmaking identity";
    /** A refusal kept this long is asked again before a start (the player may have fixed it on nextendo.network meanwhile) */
    static final long RECHECK_MS = 60_000;
    /** Nextendo counts a device that is playing as online elsewhere this long after its last word (its play sessions' window) */
    static final long ELSEWHERE_MS = 5 * 60_000;

    final NextendoApi api;
    private final Records records;
    private final Object write = new Object();                                   // every record write, short (no call under it)
    private final Map<String, Object> refreshing = new ConcurrentHashMap<>();    // a user's lock across a refresh's call
    private final Map<String, Long> generation = new ConcurrentHashMap<>();      // bumped by a sign-out: a refresh that began before it keeps nothing
    private final Map<String, Access> access = new ConcurrentHashMap<>();

    private static final class Access {
        final String token; final long until, gen;
        Access(String token, long until, long gen) { this.token = token; this.until = until; this.gen = gen; }
    }

    NextendoAccount(NextendoApi api, Records records) { this.api = api; this.records = records; }

    // ---- Records ----

    Map<String, Object> read(String uid) { Map<String, Object> r = records.read(uid); return r == null ? new LinkedHashMap<>() : new LinkedHashMap<>(r); }

    /** Changes a user's record under the write lock; nothing for a user without a record unless create */
    boolean update(String uid, boolean create, Consumer<Map<String, Object>> change) throws IOException {
        synchronized (write) {
            Map<String, Object> r = read(uid);
            if (r.isEmpty() && !create) return false;
            change.accept(r);
            records.write(uid, r);
            return true;
        }
    }

    private long gen(String uid) { Long g = generation.get(uid); return g == null ? 0 : g; }

    /** Taken when a sign-in opens the browser: a sign-out (Disconnect, Remove user) after it makes its exchange keep nothing */
    long signInGen(String uid) { return gen(uid); }

    /** Revokes a grant this device will not keep, unless another user here is signed in (Nextendo's revoke ends every sign-in of the account with this application) */
    private void revokeUnkept(String uid, String refresh) {
        for (String other : records.users()) if (!other.equals(uid) && refreshToken(read(other)) != null) return;
        revoke(refresh);
    }

    static String refreshToken(Map<String, Object> r) { String t = NextendoJson.str(r, REFRESH, 4096); return t == null || t.isEmpty() ? null : t; }

    /** Whether the user's sign-in allows a scope (the token answer's scopes; a record of the first build had game.matchmaking and identity) */
    boolean granted(String uid, String scope) { return granted(read(uid), scope); }
    static boolean granted(Map<String, Object> r, String scope) {
        if (refreshToken(r) == null) return false;
        String s = NextendoJson.str(r, SCOPE, 1024);
        return Arrays.asList((s == null ? FIRST_SCOPES : s).split("[ ,+]+")).contains(scope);
    }

    // ---- Tokens ----

    /**
     * An access token: the one in memory while a minute of it is left (unless it is the one a route just refused), else a fresh one from the refresh token.
     * rejected: the token a route answered 401 to, or null
     */
    Answer token(String uid, String rejected) {
        Object lock = refreshing.computeIfAbsent(uid, k -> new Object());
        synchronized (lock) {
            long g = gen(uid);
            Access a = access.get(uid);
            if (a != null && a.gen == g && a.until - api.now() > 60_000 && !a.token.equals(rejected)) return new Answer(Outcome.OK, null, a.token);
            Records.Held held;
            try { held = records.refreshLock(uid); }   // the app's other processes refresh one at a time with this one
            catch (IOException | RuntimeException e) { api.log.line(true, "refresh: the sign-in's lock is not free (" + e.getClass().getSimpleName() + ")"); return of(Outcome.NETWORK); }
            try { return refresh(uid, g, false); } finally { held.release(); }
        }
    }

    /** Work that holds a user's refresh lock file (NextendoStore.dropLock) */
    interface Locked { void run() throws IOException; }

    /**
     * Runs work under the user's lock in this process, the one token() holds across a refresh, so a refresh under way here ends first instead of
     * meeting the lock file held (FileChannel.lock throws OverlappingFileLockException within one process). Same order as token(): this lock, then the file
     */
    void notRefreshing(String uid, Locked work) throws IOException {
        synchronized (refreshing.computeIfAbsent(uid, k -> new Object())) { work.run(); }
    }

    /** One refresh under the user's lock: the refresh token as kept now (another process may have replaced it), spent, the new one kept only in its place */
    private Answer refresh(String uid, long g, boolean again) {
        String rt = refreshToken(read(uid));
        if (rt == null) return of(Outcome.SIGNED_OUT);
        NextendoApi.Reply t;
        try { t = api.call("POST", "/api/oauth/token", null, form("grant_type", "refresh_token", "refresh_token", rt, "client_id", api.clientId), null); }
        catch (NextendoApi.Waiting e) { return of(Outcome.WAITING); }
        catch (IOException e) { api.log.line(true, "refresh: no answer (" + e.getClass().getSimpleName() + ")"); return of(Outcome.NETWORK); }
        if (t.code == 400 && "invalid_grant".equals(t.error())) {
            String kept = refreshToken(read(uid));
            if (!again && kept != null && !kept.equals(rt)) {   // replaced while this one was out: the new one is asked, nobody is signed out
                api.log.line(false, "the refresh token was replaced meanwhile: asking again with the new one");
                return refresh(uid, g, true);
            }
            api.log.line(false, "a sign-in ran out (Nextendo refused the refresh token): signed out here, the account's name kept");
            forgetSignIn(uid, g, rt);
            return new Answer(Outcome.SIGN_IN_AGAIN, t, null);
        }
        Outcome o = failure(t);
        if (o != null) { if (o == Outcome.APP_SUSPENDED) refuse(uid, OnlineStatus.refusal(t.reason())); return new Answer(o, t, null); }
        String at = NextendoJson.str(t.json, "access_token", 4096), nrt = NextendoJson.str(t.json, "refresh_token", 4096);
        if (!t.ok() || at == null || at.isEmpty()) { api.log.line(true, "refresh: HTTP " + t.code + " " + t.error()); return new Answer(Outcome.REFUSED, t, null); }
        long ttl = Math.max(60, Math.min(3600, NextendoJson.num(t.json, "expires_in", 3600)));
        String scope = scopes(t.json);
        boolean kept = false, signedOut = false;
        synchronized (write) {
            Map<String, Object> rec = read(uid);
            if (gen(uid) != g || !rt.equals(refreshToken(rec))) {
                api.log.line(false, "signed out or in again during a refresh: its new token is not kept");
                signedOut = refreshToken(rec) == null;
            } else {
                kept = true;
                if (nrt != null && !nrt.isEmpty()) rec.put(REFRESH, nrt);
                if (scope != null) rec.put(SCOPE, scope);
                if (appRefused(rec)) { rec.remove(REFUSED); rec.remove(REFUSED_AT); }   // Nextendo answered the application: not suspended or blocked now
                IOException failed = null;
                for (int i = 0; i < 2; i++) {   // the spent token is gone at Nextendo: the new one is the only way back in
                    try { records.write(uid, rec); failed = null; break; } catch (IOException e) { failed = e; }
                }
                if (failed != null) api.log.line(true, "the new refresh token is not kept: " + failed.getMessage());
            }
        }
        if (!kept) {   // signed out: the rotated grant is revoked too; signed in again: that sign-in is the user's now
            if (signedOut && nrt != null && !nrt.isEmpty()) revokeUnkept(uid, nrt);
            return of(Outcome.SIGNED_OUT);
        }
        access.put(uid, new Access(at, api.now() + ttl * 1000, g));
        return new Answer(Outcome.OK, t, at);
    }

    /** A token answer's scopes as kept (space separated), or null when it names none */
    static String scopes(Map<String, Object> json) {
        Object s = json == null ? null : json.get("scope");
        List<String> out = new ArrayList<>();
        if (s instanceof String) for (String w : ((String) s).split("[ ,+]+")) { if (w.matches("[a-z._:]{1,40}")) out.add(w); }
        else if (s instanceof List) for (Object w : (List<?>) s) { if (w instanceof String && ((String) w).matches("[a-z._:]{1,40}")) out.add((String) w); }
        return out.isEmpty() || out.size() > 32 ? null : String.join(" ", out);
    }

    /** What an answer is when it is not a usable 200 for anything: null when it is (then the caller reads it) */
    private static Outcome failure(NextendoApi.Reply r) {
        if (r.code == 429) return Outcome.WAITING;
        if (r.code >= 500) return Outcome.UNAVAILABLE;
        if (r.code == 403 && OnlineStatus.refusal(r.reason()) != null && OnlineStatus.refusal(r.reason()).app()) return Outcome.APP_SUSPENDED;
        return null;
    }

    /**
     * A call on the user's behalf with an access token, for a scope the sign-in allows. A 401 gets one fresh token and one more try; a second 401 drops the
     * scope (for game.matchmaking the sign-in): the player signs in again. Every other answer is the caller's (REFUSED with the reply for a 4xx)
     */
    Answer authed(String uid, String scope, String method, String path, String form, String json) {
        Map<String, Object> rec = read(uid);
        if (refreshToken(rec) == null) return of(Outcome.SIGNED_OUT);
        if (!granted(rec, scope)) return of(Outcome.NOT_GRANTED);
        Answer t = token(uid, null);
        if (!t.ok()) return t;
        Answer r = once(method, path, t.token, form, json);
        if (r.code() != 401) return r;
        Answer t2 = token(uid, t.token);
        if (!t2.ok()) return t2;
        r = once(method, path, t2.token, form, json);
        if (r.code() != 401) return r;
        api.log.line(true, NextendoApi.route(path) + ": 401 with a fresh token: the sign-in no longer allows " + scope);
        if (MATCHMAKING.equals(scope)) forgetSignIn(uid, gen(uid), null);
        else try { update(uid, false, r2 -> r2.put(SCOPE, without(NextendoJson.str(r2, SCOPE, 1024), scope))); } catch (IOException e) { api.log.line(true, "scope not dropped: " + e.getMessage()); }
        access.remove(uid);
        return new Answer(Outcome.SIGN_IN_AGAIN, r.reply, null);
    }

    private static String without(String scopes, String scope) {
        List<String> out = new ArrayList<>();
        for (String w : (scopes == null ? FIRST_SCOPES : scopes).split("[ ,+]+")) if (!w.isEmpty() && !w.equals(scope)) out.add(w);
        return String.join(" ", out);
    }

    /** One call with a token: WAITING, NETWORK, UNAVAILABLE, APP_SUSPENDED, OK for a 2xx, else REFUSED with the reply (401 included: authed reads it) */
    Answer once(String method, String path, String bearer, String form, String json) {
        NextendoApi.Reply r;
        try { r = api.call(method, path, bearer, form, json); }
        catch (NextendoApi.Waiting e) { return of(Outcome.WAITING); }
        catch (IOException e) { api.log.line(true, NextendoApi.route(path) + ": no answer (" + e.getClass().getSimpleName() + ")"); return of(Outcome.NETWORK); }
        Outcome o = failure(r);
        if (o != null) return new Answer(o, r, null);
        return new Answer(r.code >= 200 && r.code < 300 ? Outcome.OK : Outcome.REFUSED, r, null);
    }

    // ---- Sign in and out ----

    /**
     * The sign-in's code for tokens (the browser came back to the loopback with it): keeps the refresh token and the scopes Nextendo granted, then takes the
     * game token. OK when signed in (even when the game token or the account's state did not come: the frontend shows that)
     */
    Answer exchange(String uid, String code, String redirect, String verifier, String asked) { return exchange(uid, gen(uid), code, redirect, verifier, asked); }

    /**
     * As above for a sign-in that opened the browser at started ({@link #signInGen}): a sign-out since then (Disconnect, Remove user) makes it keep
     * nothing, and a grant that came meanwhile is revoked
     */
    Answer exchange(String uid, long started, String code, String redirect, String verifier, String asked) {
        if (gen(uid) != started) { api.log.line(false, "signed out while the sign-in was open: nothing kept"); return of(Outcome.SIGNED_OUT); }
        NextendoApi.Reply t;
        try { t = api.call("POST", "/api/oauth/token", null, form("grant_type", "authorization_code", "code", code, "client_id", api.clientId,
                "redirect_uri", redirect, "code_verifier", verifier), null); }
        catch (NextendoApi.Waiting e) { return of(Outcome.WAITING); }
        catch (IOException e) { api.log.line(true, "the code exchange: no answer (" + e.getClass().getSimpleName() + ")"); return of(Outcome.NETWORK); }
        Outcome o = failure(t);
        if (o != null) return new Answer(o, t, null);
        String at = NextendoJson.str(t.json, "access_token", 4096), rt = NextendoJson.str(t.json, "refresh_token", 4096);
        if (!t.ok() || at == null || at.isEmpty() || rt == null || rt.isEmpty()) {
            api.log.line(true, "the code exchange was refused (HTTP " + t.code + " " + t.error() + ")");
            return new Answer(Outcome.REFUSED, t, null);
        }
        String scope = scopes(t.json);
        long g = started;
        boolean gone, unkept = false;
        synchronized (write) {
            gone = gen(uid) != started;
            if (!gone) {
                Map<String, Object> rec = read(uid);
                rec.put(REFRESH, rt);
                rec.put(SCOPE, scope != null ? scope : asked);
                rec.remove(REFUSED);
                rec.remove(REFUSED_AT);
                rec.remove(GAME);
                rec.remove(NAME);          // the account may be another one: its name, PID and friend code come with the game token
                rec.remove(PID);
                rec.remove(FRIEND_CODE);
                try { records.write(uid, rec); } catch (IOException e) { api.log.line(true, "the sign-in is not kept: " + e.getMessage()); unkept = true; }
            }
        }
        if (unkept) { revokeUnkept(uid, rt); return of(Outcome.REFUSED); }
        if (gone) {
            api.log.line(false, "signed out while the sign-in finished: nothing kept");
            revokeUnkept(uid, rt);
            return of(Outcome.SIGNED_OUT);
        }
        long ttl = Math.max(60, Math.min(3600, NextendoJson.num(t.json, "expires_in", 3600)));
        access.put(uid, new Access(at, api.now() + ttl * 1000, g));
        return new Answer(Outcome.OK, t, null);
    }

    /**
     * Forgets the user's sign-in here at once (a refresh running meanwhile keeps nothing). Returns the refresh token to revoke at Nextendo, or null: none, or
     * another user here is signed in to the same Nextendo account (Nextendo's revoke ends every sign-in of the account with this application)
     */
    String signOut(String uid) throws IOException {
        synchronized (write) {
            generation.merge(uid, 1L, Long::sum);
            access.remove(uid);
            Map<String, Object> rec = read(uid);
            String rt = refreshToken(rec);
            long pid = NextendoJson.num(rec, PID, 0);
            records.write(uid, new LinkedHashMap<>());
            if (rt == null) return null;
            for (String other : records.users()) {
                if (other.equals(uid)) continue;
                Map<String, Object> o = read(other);
                if (pid > 0 && NextendoJson.num(o, PID, 0) == pid && refreshToken(o) != null) {
                    api.log.line(false, "signed out here; another user on this device keeps the same Nextendo account, so its sign-in is not revoked");
                    return null;
                }
            }
            return rt;
        }
    }

    /** Ends a sign-in at Nextendo (always 200 there); a failure only leaves the token unused until it runs out in 30 days */
    void revoke(String refresh) {
        if (refresh == null) return;
        try { api.call("POST", "/api/oauth/revoke", null, form("token", refresh, "token_type_hint", "refresh_token", "client_id", api.clientId), null); }
        catch (IOException e) { api.log.line(true, "revoke: " + e.getClass().getSimpleName()); }
    }

    /**
     * Drops the refresh token and the game token, keeps the name: "sign in again". Only when no sign-out or new sign-in came since g, and, with spent, only
     * while that is still the kept refresh token
     */
    private void forgetSignIn(String uid, long g, String spent) {
        access.remove(uid);
        synchronized (write) {
            if (gen(uid) != g) return;
            try {
                Map<String, Object> rec = read(uid);
                if (rec.isEmpty() || (spent != null && !spent.equals(refreshToken(rec)))) return;
                rec.remove(REFRESH);
                rec.remove(GAME);
                records.write(uid, rec);
            } catch (IOException e) { api.log.line(true, "the ended sign-in is not written: " + e.getMessage()); }
        }
    }

    // ---- The game token and the account's state ----

    /** The game token kept for the user: {nx2, pid, until}, or null */
    static Map<String, Object> game(Map<String, Object> rec) {
        Map<String, Object> g = NextendoJson.obj(rec, GAME);
        String nx2 = NextendoJson.str(g, NX2, 8192);
        return nx2 == null || nx2.isEmpty() || NextendoJson.num(g, PID, 0) <= 0 ? null : g;
    }

    /** A new game token (nx2) for the user, then the account's state with it. OK when the token is kept */
    Answer gameToken(String uid) {
        long started = gen(uid);
        Answer a = authed(uid, MATCHMAKING, "GET", "/api/nex-token", null, null);
        if (!a.ok()) {
            if (a.code() == 403 && a.outcome == Outcome.REFUSED) {
                api.log.line(true, "no game token (HTTP 403): game.matchmaking not granted, or not enabled on the application");
                try { update(uid, false, rec -> rec.put(SCOPE, without(NextendoJson.str(rec, SCOPE, 1024), MATCHMAKING))); } catch (IOException e) { /* asked again next time */ }
                return new Answer(Outcome.NOT_GRANTED, a.reply, null);
            }
            api.log.line(true, "no game token: " + a);
            return a;
        }
        Map<String, Object> j = a.reply.json;
        String nx2 = NextendoJson.str(j, "nex_token", 8192);
        long pid = NextendoJson.num(j, "pid", 0);
        if (nx2 == null || !nx2.startsWith("nx2.") || pid <= 0) { api.log.line(true, "the game token's answer does not read"); return new Answer(Outcome.REFUSED, a.reply, null); }
        long ttl = Math.max(60, Math.min(86400, NextendoJson.num(j, "expires_in", 86400)));
        String name = NextendoJson.str(j, "username", 32), fc = NextendoJson.str(j, "friend_code", 32);
        long until = api.now() + ttl * 1000;
        try {
            boolean kept;
            synchronized (write) {   // a sign-out (or a new sign-in after one) since the ask: this token is not the user's
                kept = gen(uid) == started && update(uid, false, rec -> {
                Map<String, Object> g = new LinkedHashMap<>();
                g.put(NX2, nx2);
                g.put(PID, pid);
                g.put(UNTIL, until);
                rec.put(GAME, g);
                rec.put(PID, pid);
                if (name != null && name.matches("[A-Za-z0-9_\\-]{1,32}")) rec.put(NAME, name);
                if (fc != null && fc.matches("[A-Z0-9\\-]{1,32}")) rec.put(FRIEND_CODE, fc);
                });
            }
            if (!kept) return of(Outcome.SIGNED_OUT);
        } catch (IOException e) { api.log.line(true, "the game token is not kept: " + e.getMessage()); return of(Outcome.REFUSED); }
        api.log.line(false, "game token kept for " + ttl / 3600 + " h");
        checkOnline(uid);
        return new Answer(Outcome.OK, a.reply, null);
    }

    /** Asks Nextendo whether the account may play online now, with the game token alone; keeps the refusal with its time, or clears it */
    Answer checkOnline(String uid) {
        Map<String, Object> g = game(read(uid));
        if (g == null) return of(Outcome.SIGNED_OUT);
        Answer a = once("GET", "/api/online-status", NextendoJson.str(g, NX2, 8192), null, null);
        if (a.code() == 401) { dropGame(uid); return a; }
        if (!a.ok() || a.reply.json == null) return a;
        boolean allow = NextendoJson.bool(a.reply.json, "allow", false);
        String word = NextendoJson.str(a.reply.json, "reason", 32);
        if (allow) {   // the account may play: its own refusal goes; the application's (suspended, blocked) waits for a refresh Nextendo answers
            try { update(uid, false, rec -> { if (!appRefused(rec)) { rec.remove(REFUSED); rec.remove(REFUSED_AT); } }); }
            catch (IOException e) { api.log.line(true, "the refusal is not cleared: " + e.getMessage()); }
        } else {
            OnlineStatus.Reason r = OnlineStatus.refusal(word);
            api.log.line(false, "Nextendo holds the account back: " + (word == null ? "(no reason)" : word.replaceAll("[^a-z_]", "")));
            refuse(uid, r != null ? r : OnlineStatus.Reason.ACCOUNT_REFUSED);
        }
        return a;
    }

    /** Nextendo refused the kept game token (401 with it): dropped, so the next start takes a new one */
    void dropGame(String uid) {
        api.log.line(false, "the game token was refused: a new one is due");
        try { update(uid, false, rec -> rec.remove(GAME)); } catch (IOException e) { /* the start checks again */ }
    }

    /** Keeps Nextendo's refusal with its time (null clears it) */
    private void refuse(String uid, OnlineStatus.Reason r) {
        try {
            update(uid, false, rec -> {
                if (r == null) { rec.remove(REFUSED); rec.remove(REFUSED_AT); }
                else { rec.put(REFUSED, r.name()); rec.put(REFUSED_AT, api.now()); }
            });
        } catch (IOException e) { api.log.line(true, "the refusal is not kept: " + e.getMessage()); }
    }

    /** The kept refusal that still holds now (one for being online elsewhere only within Nextendo's window), or null */
    static OnlineStatus.Reason refusal(Map<String, Object> rec, long now) {
        String w = NextendoJson.str(rec, REFUSED, 40);
        if (w == null) return null;
        OnlineStatus.Reason r;
        try { r = OnlineStatus.Reason.valueOf(w); } catch (IllegalArgumentException e) { return null; }
        if (r == OnlineStatus.Reason.ONLINE_ELSEWHERE && now - NextendoJson.num(rec, REFUSED_AT, 0) > ELSEWHERE_MS) return null;
        return r;
    }

    /** Whether the kept refusal is the application's (suspended or blocked), not the account's */
    static boolean appRefused(Map<String, Object> rec) {
        String w = NextendoJson.str(rec, REFUSED, 40);
        try { return w != null && OnlineStatus.Reason.valueOf(w).app(); } catch (IllegalArgumentException e) { return false; }
    }

    /** Whether a kept refusal should be asked again (kept longer than RECHECK_MS) */
    static boolean recheck(Map<String, Object> rec, long now) {
        return NextendoJson.str(rec, REFUSED, 40) != null && now - NextendoJson.num(rec, REFUSED_AT, 0) > RECHECK_MS;
    }

    // ---- Helpers ----

    /** An x-www-form-urlencoded body from name, value pairs */
    static String form(String... kv) {
        StringBuilder b = new StringBuilder();
        try {
            for (int i = 0; i + 1 < kv.length; i += 2) {
                if (b.length() > 0) b.append('&');
                b.append(URLEncoder.encode(kv[i], "UTF-8")).append('=').append(URLEncoder.encode(kv[i + 1] == null ? "" : kv[i + 1], "UTF-8"));
            }
        } catch (UnsupportedEncodingException e) { throw new IllegalStateException(e); }
        return b.toString();
    }
}
