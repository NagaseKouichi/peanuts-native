package dev.peanuts.online;

import com.sun.net.httpserver.HttpExchange;
import com.sun.net.httpserver.HttpServer;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.security.Signature;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Base64;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.function.Function;

/**
 * The account's rules (NextendoAccount, NextendoApi, NextendoSignIn, NextendoCatalog, NextendoJson) against a fake Nextendo on 127.0.0.1: every kind of 401,
 * refresh rotation with two callers at once, 429 with Retry-After, 503, no network, each online-status reason, the signed catalog (a bad signature, an
 * expired catalog, a wrong version), the loopback (cancelled, timed out, another state, refused), two users with two accounts or one. Every token the fake
 * hands out holds SECRET: no log line may. Run by peanuts/tests/test_nextendo_account.py; prints "ok".
 */
public final class NextendoAccountJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    // ---- A fake Nextendo ----

    /** One answer: status, body, extra headers */
    static final class Out {
        final int code; final String body; final Map<String, String> headers = new HashMap<>();
        Out(int code, String body) { this.code = code; this.body = body; }
        Out header(String k, String v) { headers.put(k, v); return this; }
    }

    /** What a request brought: method, path, query, Authorization's token, the form or JSON body */
    static final class In {
        final String method, path, query, bearer, body, clientId;
        final Map<String, String> form;
        In(String method, String path, String query, String bearer, String body, String clientId) {
            this.method = method; this.path = path; this.query = query; this.bearer = bearer; this.body = body; this.clientId = clientId;
            Map<String, String> f = new HashMap<>();
            if (body != null) for (String kv : body.split("&")) {
                int eq = kv.indexOf('=');
                if (eq > 0) try { f.put(URLDecoder.decode(kv.substring(0, eq), "UTF-8"), URLDecoder.decode(kv.substring(eq + 1), "UTF-8")); } catch (IOException e) { throw new AssertionError(e); }
            }
            form = f;
        }
    }

    static final class Fake {
        final HttpServer server;
        final List<In> calls = Collections.synchronizedList(new ArrayList<>());
        final Map<String, Function<In, Out>> routes = new ConcurrentHashMap<>();
        Fake() throws IOException {
            server = HttpServer.create(new InetSocketAddress(InetAddress.getByName("127.0.0.1"), 0), 16);
            server.createContext("/", this::handle);
            server.setExecutor(java.util.concurrent.Executors.newCachedThreadPool());
            server.start();
        }
        String base() { return "http://127.0.0.1:" + server.getAddress().getPort(); }
        private boolean stopped;
        synchronized void stop() { if (!stopped) server.stop(0); stopped = true; }
        int count(String path) { synchronized (calls) { int n = 0; for (In i : calls) if (i.path.equals(path)) n++; return n; } }
        private void handle(HttpExchange x) throws IOException {
            String auth = x.getRequestHeaders().getFirst("Authorization");
            String body;
            try (InputStream i = x.getRequestBody()) { ByteArrayOutputStream b = new ByteArrayOutputStream(); byte[] buf = new byte[4096]; for (int n; (n = i.read(buf)) > 0; ) b.write(buf, 0, n); body = b.toString("UTF-8"); }
            In in = new In(x.getRequestMethod(), x.getRequestURI().getPath(), x.getRequestURI().getRawQuery(), auth != null && auth.startsWith("Bearer ") ? auth.substring(7) : null,
                    body.isEmpty() ? null : body, x.getRequestHeaders().getFirst("X-Nextendo-Client-Id"));
            calls.add(in);
            Function<In, Out> r = routes.get(in.path);
            Out out = r == null ? new Out(404, "{\"error\":\"not_found\"}") : r.apply(in);
            byte[] b = out.body.getBytes(StandardCharsets.UTF_8);
            for (Map.Entry<String, String> h : out.headers.entrySet()) x.getResponseHeaders().add(h.getKey(), h.getValue());
            x.getResponseHeaders().add("Content-Type", "application/json");
            x.sendResponseHeaders(out.code, b.length == 0 ? -1 : b.length);
            try (OutputStream o = x.getResponseBody()) { o.write(b); }
        }
    }

    /** The fake's accounts: each refresh token is good once (rotation), each access token opens the routes of its scopes */
    static final class Accounts {
        final AtomicInteger next = new AtomicInteger();
        final Map<String, Long> refresh = new ConcurrentHashMap<>();   // live refresh token -> pid
        final Map<String, Long> access = new ConcurrentHashMap<>();    // live access token -> pid
        final Map<String, String> nx2 = new ConcurrentHashMap<>();     // nx2 -> account
        volatile String scope = "game.matchmaking identity";
        volatile long refreshDelayMs;
        final AtomicInteger refusedRefresh = new AtomicInteger();   // refresh tokens Nextendo did not know (spent or never given)
        String newRefresh(long pid) { String t = "rt-" + next.incrementAndGet() + "-SECRET"; refresh.put(t, pid); return t; }
        String newAccess(long pid) { String t = "at-" + next.incrementAndGet() + "-SECRET"; access.put(t, pid); return t; }
        Out tokens(long pid) {
            return new Out(200, "{\"access_token\":\"" + newAccess(pid) + "\",\"refresh_token\":\"" + newRefresh(pid) + "\",\"token_type\":\"Bearer\",\"expires_in\":3600,\"scope\":\"" + scope + "\"}");
        }
        Out token(In in) {
            if ("refresh_token".equals(in.form.get("grant_type"))) {
                if (refreshDelayMs > 0) try { Thread.sleep(refreshDelayMs); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
                Long pid = refresh.remove(in.form.get("refresh_token"));
                if (pid == null) refusedRefresh.incrementAndGet();
                return pid == null ? new Out(400, "{\"error\":\"invalid_grant\"}") : tokens(pid);
            }
            if ("authorization_code".equals(in.form.get("grant_type"))) {
                if (!"code-SECRET".equals(in.form.get("code")) || in.form.get("code_verifier") == null || !in.form.get("redirect_uri").startsWith("http://127.0.0.1:"))
                    return new Out(400, "{\"error\":\"invalid_grant\"}");
                return tokens(Long.parseLong(in.form.getOrDefault("pid_for_test", "1001")));
            }
            return new Out(400, "{\"error\":\"unsupported_grant_type\"}");
        }
        Out nexToken(In in) {
            Long pid = in.bearer == null ? null : access.get(in.bearer);
            if (pid == null) return new Out(401, "{\"error\":\"Session invalide\"}");
            String t = "nx2.SECRET" + next.incrementAndGet();
            nx2.put(t, "p" + pid);
            return new Out(200, "{\"nex_token\":\"" + t + "\",\"pid\":" + pid + ",\"friend_code\":\"SW-1234-5678-9012\",\"username\":\"Player_" + pid + "\",\"expires_in\":86400}");
        }
    }

    static final class Mem implements NextendoAccount.Records {
        final Map<String, Map<String, Object>> recs = new ConcurrentHashMap<>();
        @Override public Map<String, Object> read(String uid) { Map<String, Object> r = recs.get(uid); return r == null ? new LinkedHashMap<>() : NextendoJson.object(NextendoJson.write(r)); }
        @Override public void write(String uid, Map<String, Object> rec) { if (rec.isEmpty()) recs.remove(uid); else recs.put(uid, NextendoJson.object(NextendoJson.write(rec))); }
        @Override public List<String> users() { return new ArrayList<>(recs.keySet()); }
        @Override public Held refreshLock(String uid) { return () -> { }; }
    }

    /** The records as files in a folder, with the phone's kind of lock (a FileChannel lock a user), for several processes at once */
    static final class Files2 implements NextendoAccount.Records {
        final File dir;
        Files2(File dir) { this.dir = dir; }
        @Override public Map<String, Object> read(String uid) {
            File f = new File(dir, uid + ".json");
            try { Map<String, Object> r = f.isFile() ? NextendoJson.object(new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8)) : null; return r == null ? new LinkedHashMap<>() : r; }
            catch (IOException e) { return new LinkedHashMap<>(); }
        }
        @Override public void write(String uid, Map<String, Object> rec) throws IOException {
            File f = new File(dir, uid + ".json"), tmp = new File(dir, uid + ".json." + ProcessHandle.current().pid());
            if (rec.isEmpty()) { Files.deleteIfExists(f.toPath()); return; }
            Files.write(tmp.toPath(), NextendoJson.write(rec).getBytes(StandardCharsets.UTF_8));
            Files.move(tmp.toPath(), f.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING, java.nio.file.StandardCopyOption.ATOMIC_MOVE);
        }
        @Override public List<String> users() {
            List<String> out = new ArrayList<>();
            File[] all = dir.listFiles();
            if (all != null) for (File f : all) if (f.getName().endsWith(".json")) out.add(f.getName().substring(0, f.getName().length() - 5));
            return out;
        }
        @Override public Held refreshLock(String uid) throws IOException {
            java.io.RandomAccessFile raf = new java.io.RandomAccessFile(new File(dir, uid + ".lock"), "rw");
            java.nio.channels.FileLock l = raf.getChannel().lock();
            return () -> { try { l.release(); raf.close(); } catch (IOException e) { throw new java.io.UncheckedIOException(e); } };
        }
    }

    /** Another process of the app: one cold refresh of the user's sign-in (args: folder, fake's address, user); prints its outcome and its log lines */
    public static final class Child {
        public static void main(String[] args) {
            NextendoAccount a = new NextendoAccount(api(args[1]), new Files2(new File(args[0])));
            NextendoAccount.Answer t = a.token(args[2], null);
            System.out.println("OUTCOME " + t.outcome);
            synchronized (LOG) { for (String l : LOG) System.out.println("LOG " + l); }
        }
    }

    static final List<String> LOG = Collections.synchronizedList(new ArrayList<>());
    static final AtomicLong NOW = new AtomicLong(1_800_000_000_000L);
    static final AtomicLong WAIT = new AtomicLong();
    static final String A = "0123456789abcdef0123456789abcdef", B = "fedcba9876543210fedcba9876543210";

    static NextendoApi api(String base) {
        return new NextendoApi(base, "nxc_test", (warn, text) -> LOG.add(text), new NextendoApi.Wait() {
            @Override public long until() { return WAIT.get(); }
            @Override public void until(long ms) { WAIT.set(ms); }
        }, NOW::get);
    }

    /** A fake with the token routes and a user signed in through the code exchange */
    static Fake fake(Accounts acc) throws IOException {
        Fake f = new Fake();
        f.routes.put("/api/oauth/token", acc::token);
        f.routes.put("/api/nex-token", acc::nexToken);
        f.routes.put("/api/oauth/revoke", in -> new Out(200, "{\"ok\":true}"));
        f.routes.put("/api/online-status", in -> acc.nx2.containsKey(in.bearer) ? new Out(200, "{\"allow\":true,\"reason\":\"\"}") : new Out(401, "{}"));
        return f;
    }

    static NextendoAccount signedIn(Fake f, Mem m, String uid) {
        NextendoAccount a = new NextendoAccount(api(f.base()), m);
        NextendoAccount.Answer x = a.exchange(uid, "code-SECRET", "http://127.0.0.1:5555/callback", "verifier", "game.matchmaking identity");
        check(x.ok(), "the code exchange: " + x);
        return a;
    }

    public static void main(String[] args) throws Exception {
        json();
        api();
        signInAndGameToken();
        every401();
        rotation();
        rateLimitAnd503AndNoNetwork();
        refusals();
        catalog();
        loopback();
        twoUsers();
        signOutDuringRefresh();
        replacedMeanwhile();
        otherProcesses();
        reviewFixes();
        synchronized (LOG) { for (String l : LOG) check(!l.contains("SECRET") && !l.contains("verifier") , "a token in the log: " + l); }
        System.out.println("ok");
    }

    // ---- Untrusted answers ----

    static void json() {
        StringBuilder deep = new StringBuilder();
        for (int i = 0; i < 100; i++) deep.append("{\"a\":");
        deep.append("1");
        for (int i = 0; i < 100; i++) deep.append('}');
        check(NextendoJson.object(deep.toString()) == null, "100 levels deep is no answer");
        char[] big = new char[NextendoJson.MAX_CHARS + 1];
        Arrays.fill(big, ' ');
        check(NextendoJson.object(new String(big)) == null, "past a MiB is no answer");
        Map<String, Object> m = NextendoJson.object("{\"s\":5,\"n\":\"5\",\"b\":\"true\",\"big\":123456789012345678901234,\"f\":1.5,\"l\":[1,2],\"long\":\"" + "x".repeat(100) + "\"}");
        check(m != null, "a plain object reads");
        check(NextendoJson.str(m, "s", 10) == null && NextendoJson.num(m, "n", -1) == -1 && !NextendoJson.bool(m, "b", false), "another type reads as missing");
        check(NextendoJson.num(m, "big", -1) == -1 && NextendoJson.num(m, "f", -1) == -1, "past a long, or a fraction, is no number");
        check(NextendoJson.str(m, "long", 32) == null && NextendoJson.str(m, "long", 100) != null, "a string past its limit reads as missing");
        check(NextendoJson.object("[1,2]") == null && NextendoJson.object("{\"a\":1} x") == null && NextendoJson.object("{\"a\":\"\\u12\"}") == null, "not an object, text after it, a short escape");
        check(NextendoJson.object("{\"a\":01}") == null && NextendoJson.object("{\"a\":\"\\q\"}") == null, "a leading zero, an unknown escape");
        Map<String, Object> w = new LinkedHashMap<>();
        w.put("t", "quote \" back \\ line\n\u2028");
        w.put("n", 5L);
        check("quote \" back \\ line\n\u2028".equals(NextendoJson.str(NextendoJson.object(NextendoJson.write(w)), "t", 100)), "written and read back");
    }

    static void api() {
        boolean refused = false;
        try { api("http://nextendo.network"); } catch (IllegalArgumentException e) { refused = true; }
        check(refused, "plain http to Nextendo is refused");
        refused = false;
        try { api("http://127.0.0.2:80"); } catch (IllegalArgumentException e) { refused = true; }
        check(refused, "only the test's own 127.0.0.1 over http");
        long now = NOW.get();
        check(NextendoApi.retryAfter("120", now) == 120 && NextendoApi.retryAfter(null, now) == 60 && NextendoApi.retryAfter("soon", now) == 60, "seconds; a minute without one");
        check(NextendoApi.retryAfter("999999", now) == 3600 && NextendoApi.retryAfter("0", now) == 1 && NextendoApi.retryAfter("-5", now) == 1, "an hour at most, a second at least");
        String date = java.time.format.DateTimeFormatter.RFC_1123_DATE_TIME.format(java.time.Instant.ofEpochMilli(now + 300_000).atZone(java.time.ZoneOffset.UTC));
        check(Math.abs(NextendoApi.retryAfter(date, now) - 300) <= 1, "an HTTP date");
        check("/api/friends/history".equals(NextendoApi.route("/api/friends/history?pid=1234")), "no query in the log");
    }

    // ---- Sign-in, game token ----

    static void signInAndGameToken() throws IOException {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        try {
            Mem m = new Mem();
            NextendoAccount a = signedIn(f, m, A);
            In ex = f.calls.get(0);
            check("nxc_test".equals(ex.clientId) && "nxc_test".equals(ex.form.get("client_id")) && "verifier".equals(ex.form.get("code_verifier")), "the client ID and the verifier");
            check(NextendoAccount.refreshToken(m.read(A)) != null && "game.matchmaking identity".equals(NextendoJson.str(m.read(A), NextendoAccount.SCOPE, 100)), "kept: the refresh token, the scopes");
            NextendoAccount.Answer g = a.gameToken(A);
            check(g.ok(), "the game token: " + g);
            Map<String, Object> rec = m.read(A), game = NextendoAccount.game(rec);
            check(game != null && NextendoJson.num(game, NextendoAccount.PID, 0) == 1001 && NextendoJson.str(game, NextendoAccount.NX2, 100).startsWith("nx2."), "nx2 and pid kept");
            check("Player_1001".equals(NextendoJson.str(rec, NextendoAccount.NAME, 32)) && "SW-1234-5678-9012".equals(NextendoJson.str(rec, NextendoAccount.FRIEND_CODE, 32)), "name, friend code");
            check(NextendoJson.num(game, NextendoAccount.UNTIL, 0) == NOW.get() + 86_400_000L, "24 hours");
            check(f.count("/api/oauth/token") == 1, "the access token from the exchange is used, no refresh yet");
            In status = f.calls.get(f.calls.size() - 1);
            check("/api/online-status".equals(status.path) && status.bearer.startsWith("nx2."), "the account's state with the game token alone");
            check(NextendoAccount.refusal(rec, NOW.get()) == null, "allowed: no refusal");
            // An answer that does not read: a game token that is no nx2, a pid of 0, a name with markup
            f.routes.put("/api/nex-token", in -> new Out(200, "{\"nex_token\":\"eyJhbGciOi\",\"pid\":0,\"username\":\"<b>x</b>\"}"));
            check(a.gameToken(A).outcome == NextendoAccount.Outcome.REFUSED, "a game token that is no nx2 is not kept");
            check(NextendoJson.str(NextendoAccount.game(m.read(A)), NextendoAccount.NX2, 100).equals(NextendoJson.str(game, NextendoAccount.NX2, 100)), "the good one stays");
            f.routes.put("/api/nex-token", in -> new Out(403, "{\"error\":\"insufficient_scope\"}"));
            check(a.gameToken(A).outcome == NextendoAccount.Outcome.NOT_GRANTED, "403: game.matchmaking not granted");
            int before = f.calls.size();
            check(a.gameToken(A).outcome == NextendoAccount.Outcome.NOT_GRANTED && f.calls.size() == before, "then not asked again: the player signs in again with it");
        } finally { f.stop(); }
    }

    // ---- 401 ----

    static void every401() throws IOException {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        try {
            Mem m = new Mem();
            NextendoAccount a = signedIn(f, m, A);
            // Expired access token: the first nex-token call is refused, a refresh, the second call works
            AtomicInteger first = new AtomicInteger();
            f.routes.put("/api/nex-token", in -> first.getAndIncrement() == 0 ? new Out(401, "{}") : acc.nexToken(in));
            check(a.gameToken(A).ok(), "401, one refresh, the second try");
            check(f.count("/api/oauth/token") == 2 && f.count("/api/nex-token") == 2, "exactly one refresh and one more try");
            // Every 401 kind looks the same (revoked, app gone, scope missing, account closed): a route that stays 401
            int tokenCalls = f.count("/api/oauth/token");
            f.routes.put("/api/oauth/userinfo", in -> new Out(401, "{\"error\":\"unauthorized\"}"));
            NextendoAccount.Answer u = a.authed(A, NextendoAccount.IDENTITY, "GET", "/api/oauth/userinfo", null, null);
            check(u.outcome == NextendoAccount.Outcome.SIGN_IN_AGAIN, "stays 401: sign in again, " + u);
            check(f.count("/api/oauth/userinfo") == 2 && f.count("/api/oauth/token") == tokenCalls + 1, "two tries, one refresh, no loop");
            check(!a.granted(A, NextendoAccount.IDENTITY) && a.granted(A, NextendoAccount.MATCHMAKING), "only that scope is dropped: online play goes on");
            int calls = f.calls.size();
            check(a.authed(A, NextendoAccount.IDENTITY, "GET", "/api/oauth/userinfo", null, null).outcome == NextendoAccount.Outcome.NOT_GRANTED && f.calls.size() == calls, "then no call at all");
            // For the game token itself a second 401 ends the sign-in, the name stays
            f.routes.put("/api/nex-token", in -> new Out(401, "{}"));
            NextendoAccount.Answer g = a.gameToken(A);
            check(g.outcome == NextendoAccount.Outcome.SIGN_IN_AGAIN, "nex-token stays 401: " + g);
            Map<String, Object> rec = m.read(A);
            check(NextendoAccount.refreshToken(rec) == null && NextendoAccount.game(rec) == null && "Player_1001".equals(NextendoJson.str(rec, NextendoAccount.NAME, 32)), "signed out, the name kept");
            calls = f.calls.size();
            check(a.gameToken(A).outcome == NextendoAccount.Outcome.SIGNED_OUT && f.calls.size() == calls, "nothing more is asked");
            // The refresh token ran out (30 days) or was removed on nextendo.network: invalid_grant
            NextendoAccount b = signedIn(f, m, B);
            acc.refresh.clear();
            acc.access.clear();
            f.routes.put("/api/nex-token", acc::nexToken);
            NextendoAccount.Answer e = b.gameToken(B);
            check(e.outcome == NextendoAccount.Outcome.SIGN_IN_AGAIN, "invalid_grant: " + e);
            check(NextendoAccount.refreshToken(m.read(B)) == null, "the dead refresh token is gone");
        } finally { f.stop(); }
    }

    // ---- Rotation ----

    static void rotation() throws Exception {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        try {
            Mem m = new Mem();
            signedIn(f, m, A);
            String first = NextendoAccount.refreshToken(m.read(A));
            NextendoAccount cold = new NextendoAccount(api(f.base()), m);   // a new process: no access token in memory
            acc.refreshDelayMs = 300;
            CountDownLatch go = new CountDownLatch(1);
            String[] got = new String[2];
            Thread[] t = new Thread[2];
            for (int i = 0; i < 2; i++) {
                int k = i;
                t[i] = new Thread(() -> { try { go.await(); } catch (InterruptedException e) { return; } got[k] = cold.token(A, null).token; });
                t[i].start();
            }
            go.countDown();
            for (Thread x : t) x.join();
            check(f.count("/api/oauth/token") == 2, "two callers at once: one refresh (plus the exchange)");
            check(got[0] != null && got[0].equals(got[1]), "both take the same access token");
            String now = NextendoAccount.refreshToken(m.read(A));
            check(!first.equals(now) && acc.refresh.containsKey(now) && acc.refresh.size() == 1, "the newest refresh token is kept, the spent one is gone");
            acc.refreshDelayMs = 0;
            String again = cold.token(A, got[0]).token;   // a route refused that token: a forced refresh
            check(again != null && !again.equals(got[0]) && acc.refresh.containsKey(NextendoAccount.refreshToken(m.read(A))), "a refused token: a new pair, the newest kept");
        } finally { f.stop(); }
    }

    // ---- 429, 503, no network ----

    static void rateLimitAnd503AndNoNetwork() throws IOException {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        try {
            Mem m = new Mem();
            NextendoAccount a = signedIn(f, m, A);
            check(a.gameToken(A).ok(), "a game token first");
            Map<String, Object> before = m.read(A);
            f.routes.put("/api/nex-token", in -> new Out(429, "{\"error\":\"rate_limited\"}").header("Retry-After", "120"));
            check(a.gameToken(A).outcome == NextendoAccount.Outcome.WAITING, "429: waiting");
            check(WAIT.get() == NOW.get() + 120_000, "for its Retry-After");
            int calls = f.calls.size();
            check(a.gameToken(A).outcome == NextendoAccount.Outcome.WAITING && a.checkOnline(A).outcome == NextendoAccount.Outcome.WAITING && f.calls.size() == calls, "no call meanwhile, on any route");
            check(NextendoJson.write(m.read(A)).equals(NextendoJson.write(before)), "nothing kept changed");
            NOW.addAndGet(121_000);
            f.routes.put("/api/nex-token", in -> new Out(503, "{\"error\":\"unavailable\"}"));
            check(a.gameToken(A).outcome == NextendoAccount.Outcome.UNAVAILABLE && f.calls.size() > calls, "after it: asked again; 503 is unavailable");
            check(NextendoJson.write(m.read(A)).equals(NextendoJson.write(before)), "503 changes nothing");
            f.stop();
            NextendoAccount.Answer n = new NextendoAccount(api(f.base()), m).gameToken(A);   // a new process: it has to refresh, and the server is gone
            check(n.outcome == NextendoAccount.Outcome.NETWORK, "no network: " + n);
            check(NextendoJson.write(m.read(A)).equals(NextendoJson.write(before)), "no network changes nothing");
        } finally { f.stop(); }
    }

    // ---- Nextendo's refusals ----

    static void refusals() throws IOException {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        try {
            Mem m = new Mem();
            NextendoAccount a = signedIn(f, m, A);
            String[][] words = {{"unverified", "EMAIL_NOT_VERIFIED"}, {"discord_unlinked", "DISCORD_NOT_LINKED"}, {"suspended", "ACCOUNT_SUSPENDED"},
                    {"disabled", "ACCOUNT_CLOSED"}, {"unknown", "ACCOUNT_UNKNOWN"}, {"something_new", "ACCOUNT_REFUSED"}, {"elsewhere", "ONLINE_ELSEWHERE"}};
            OnlineStatus.Game game = new OnlineStatus.Game(true, Arrays.asList("4.0.1"), "4.0.1");
            for (String[] w : words) {
                f.routes.put("/api/online-status", in -> new Out(200, "{\"allow\":false,\"reason\":\"" + w[0] + "\"}"));
                check(a.gameToken(A).ok(), "the token comes even with a refusal");
                OnlineStatus.Reason r = NextendoAccount.refusal(m.read(A), NOW.get());
                check(r != null && r.name().equals(w[1]), w[0] + " -> " + r);
                check(OnlineStatus.decide(true, true, "tested", true, game, "4.0.1", 20 * 3600_000L, r).reason == r, w[0] + " holds the start back");
            }
            check(!NextendoAccount.recheck(m.read(A), NOW.get()) && NextendoAccount.recheck(m.read(A), NOW.get() + 61_000), "asked again before a start after a minute");
            check(NextendoAccount.refusal(m.read(A), NOW.get() + 5 * 60_000 + 1) == null, "elsewhere: only within Nextendo's five minutes");
            f.routes.put("/api/online-status", in -> new Out(200, "{\"allow\":true,\"reason\":\"\"}"));
            check(a.checkOnline(A).ok() && NextendoAccount.refusal(m.read(A), NOW.get()) == null, "fixed on nextendo.network: cleared at the next check");
            // The application turned away: on the refresh
            NextendoAccount cold = new NextendoAccount(api(f.base()), m);
            f.routes.put("/api/oauth/token", in -> new Out(403, "{\"error\":\"access_denied\",\"code\":\"app_suspended\"}"));
            check(cold.gameToken(A).outcome == NextendoAccount.Outcome.APP_SUSPENDED, "app_suspended");
            check(NextendoAccount.refusal(m.read(A), NOW.get()) == OnlineStatus.Reason.APP_SUSPENDED && NextendoAccount.refreshToken(m.read(A)) != null, "kept as the reason, the sign-in kept");
            check(OnlineStatus.refusal("app_blocked") == OnlineStatus.Reason.APP_BLOCKED && OnlineStatus.Reason.APP_BLOCKED.app(), "the player blocked the application");
            // The game token no longer opens online-status: dropped, a new one is due
            f.routes.put("/api/online-status", in -> new Out(401, "{}"));
            check(a.checkOnline(A).code() == 401 && NextendoAccount.game(m.read(A)) == null, "a refused game token is dropped");
        } finally { f.stop(); }
    }

    // ---- The signed catalog ----

    static String catalogPayload(long expiresAt, String type, long revision) {
        return "{\"document_type\":\"" + type + "\",\"revision\":" + revision + ",\"expires_at\":\"" + java.time.Instant.ofEpochMilli(expiresAt) + "\",\"games\":["
                + "{\"title_ids\":[\"0100152000022000\"],\"name\":\"A kart game\",\"enabled\":true,\"versions\":{\"policy\":\"exact\",\"accepted\":[\"4.0.1\"],\"recommended\":\"4.0.1\"}},"
                + "{\"title_ids\":[\"01006A800016E000\",\"not-an-id\"],\"enabled\":false,\"versions\":{\"accepted\":[\"13.0.5\",\"<script>\"]}}]}";
    }

    static Map<String, Object> envelope(KeyPair k, String payload, String keyId) throws Exception {
        Signature s = Signature.getInstance("Ed25519");
        s.initSign(k.getPrivate());
        byte[] p = payload.getBytes(StandardCharsets.UTF_8);
        s.update(p);
        Map<String, Object> e = new LinkedHashMap<>();
        e.put("key_id", keyId);
        e.put("payload", Base64.getEncoder().encodeToString(p));
        e.put("signature", Base64.getEncoder().encodeToString(s.sign()));
        return e;
    }

    static void catalog() throws Exception {
        KeyPairGenerator g = KeyPairGenerator.getInstance("Ed25519");
        KeyPair ours = g.generateKeyPair(), other = g.generateKeyPair();
        byte[] enc = ours.getPublic().getEncoded(), key = Arrays.copyOfRange(enc, enc.length - 32, enc.length);
        long now = NOW.get();
        NextendoApi.Log log = (warn, text) -> LOG.add(text);
        NextendoCatalog.Catalog cat = NextendoCatalog.check(envelope(ours, catalogPayload(now + 86_400_000L, "game_catalog", 3), "catalog-key-1"), key, now, log);
        check(cat != null && cat.revision == 3, "a good catalog");
        OnlineStatus.Game kart = NextendoCatalog.game(cat, "0100152000022000");
        check(kart != null && kart.enabled && kart.accepted.equals(Arrays.asList("4.0.1")), "its game, by title ID");
        OnlineStatus.Game off = NextendoCatalog.game(cat, "01006a800016e000");
        check(off != null && !off.enabled && off.accepted.equals(Arrays.asList("13.0.5")) && cat.games.size() == 2, "lower case ID; a bad ID and a bad version left out");
        check(OnlineStatus.decide(true, true, "tested", true, kart, "4.0.0", 20 * 3600_000L, null).reason == OnlineStatus.Reason.NEEDS_UPDATE, "a wrong version: update");
        check(OnlineStatus.decide(true, true, "tested", true, kart, "4.0.1.0", 20 * 3600_000L, null).available(), "4.0.1.0 is 4.0.1");
        check(OnlineStatus.decide(true, true, "tested", true, off, "13.0.5", 20 * 3600_000L, null).reason == OnlineStatus.Reason.NOT_VERIFIED, "switched off there");

        check(NextendoCatalog.check(envelope(other, catalogPayload(now + 86_400_000L, "game_catalog", 3), "catalog-key-1"), key, now, log) == null, "signed by another key");
        Map<String, Object> tampered = envelope(ours, catalogPayload(now + 86_400_000L, "game_catalog", 3), "catalog-key-1");
        tampered.put("payload", Base64.getEncoder().encodeToString(catalogPayload(now + 86_400_000L, "game_catalog", 3).replace("4.0.1", "4.0.0").getBytes(StandardCharsets.UTF_8)));
        check(NextendoCatalog.check(tampered, key, now, log) == null, "a changed payload");
        check(NextendoCatalog.check(envelope(ours, catalogPayload(now - 1, "game_catalog", 3), "catalog-key-1"), key, now, log) == null, "expired");
        check(NextendoCatalog.check(envelope(ours, catalogPayload(now + 86_400_000L, "other_doc", 3), "catalog-key-1"), key, now, log) == null, "not a game catalog");
        check(NextendoCatalog.check(envelope(ours, catalogPayload(now + 86_400_000L, "game_catalog", 0), "catalog-key-1"), key, now, log) == null, "revision 0");
        check(NextendoCatalog.check(envelope(ours, catalogPayload(now + 86_400_000L, "game_catalog", 3), "catalog-key-2"), key, now, log) == null, "an unknown key ID");
        Map<String, Object> junk = envelope(ours, catalogPayload(now + 86_400_000L, "game_catalog", 3), "catalog-key-1");
        junk.put("signature", "%%%");
        check(NextendoCatalog.check(junk, key, now, log) == null, "a signature that is no base64");
        check(NextendoCatalog.check(envelope(ours, catalogPayload(now + 86_400_000L, "game_catalog", 3), "catalog-key-1"), NextendoCatalog.PUBLIC_KEY, now, log) == null,
                "the test's catalog does not pass Nextendo's own key");

        File dir = Files.createTempDirectory("catalog").toFile();
        File f = new File(dir, NextendoCatalog.FILE);
        NextendoCatalog.write(f, cat);
        NextendoCatalog.write(f, cat);   // over the old one
        NextendoCatalog.Catalog back = NextendoCatalog.read(f, now);
        check(back != null && NextendoCatalog.game(back, "0100152000022000").accepted.equals(Arrays.asList("4.0.1")), "kept and read back");
        check(NextendoCatalog.read(f, now + 86_400_000L + 1) == null, "a kept catalog past its time is none");
        check(f.delete() && dir.delete(), "clean up");

        // Fetched from the fake: the bytes as Nextendo sends them
        Accounts acc = new Accounts();
        Fake fk = fake(acc);
        try {
            Map<String, Object> env = envelope(ours, catalogPayload(now + 86_400_000L, "game_catalog", 4), "catalog-key-1");
            fk.routes.put(NextendoCatalog.PATH, in -> new Out(200, NextendoJson.write(env)));
            NextendoAccount.Answer r = new NextendoAccount(api(fk.base()), new Mem()).once("GET", NextendoCatalog.PATH, null, null, null);
            check(r.ok() && NextendoCatalog.check(r.reply.json, key, now, log).revision == 4, "fetched and checked");
        } finally { fk.stop(); }
    }

    // ---- The loopback ----

    /** The browser's request to the loopback; the page it got, or null when the port is closed */
    static String browse(int port, String target) {
        try (Socket s = new Socket(InetAddress.getByName("127.0.0.1"), port)) {
            s.getOutputStream().write(("GET " + target + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
            ByteArrayOutputStream b = new ByteArrayOutputStream();
            InputStream in = s.getInputStream();
            byte[] buf = new byte[4096];
            for (int n; (n = in.read(buf)) > 0; ) b.write(buf, 0, n);
            return b.toString("UTF-8");
        } catch (IOException e) {
            return null;
        }
    }

    static int port(NextendoSignIn si) { return Integer.parseInt(si.redirect.replaceAll(".*:(\\d+)/callback", "$1")); }

    static void loopback() throws Exception {
        Function<Boolean, String> page = ok -> ok ? "SIGNED-IN" : "NOT-FINISHED";
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {
            String url = si.page("https://nextendo.network", "nxc_test", "game.matchmaking identity");
            check(url.startsWith("https://nextendo.network/api/oauth/authorize?") && url.contains("code_challenge_method=S256") && url.contains("state=" + si.state), "the authorize page");
            check(url.contains("redirect_uri=http%3A%2F%2F127.0.0.1%3A" + port(si) + "%2Fcallback") && url.contains("scope=game.matchmaking+identity"), "loopback redirect, scopes");
            String expected = Base64.getUrlEncoder().withoutPadding().encodeToString(MessageDigest.getInstance("SHA-256").digest(si.verifier.getBytes(StandardCharsets.US_ASCII)));
            check(si.challenge.equals(expected) && si.verifier.length() >= 43 && si.verifier.length() <= 128, "S256 of a 43 to 128 character verifier");
            check(!url.contains(si.verifier), "the verifier never leaves the phone before the exchange");
            String[] pages = new String[3];
            Thread browser = new Thread(() -> {
                pages[0] = browse(port(si), "/favicon.ico");
                pages[1] = browse(port(si), "/callback?code=evil&state=wrong");
                pages[2] = browse(port(si), "/callback?code=code-SECRET&state=" + si.state);
            });
            browser.start();
            NextendoSignIn.Result r = si.await(5000, page);
            browser.join();
            check("code-SECRET".equals(r.code), "the code after a favicon and another state: " + r.why);
            check(pages[0].startsWith("HTTP/1.1 404") && pages[1].contains("NOT-FINISHED") && pages[2].contains("SIGNED-IN"), "the pages");
            check(pages[2].contains("Cache-Control: no-store") && pages[2].contains("Referrer-Policy: no-referrer"), "the page is not kept and sends no referrer");
            check(browse(port(si), "/callback") == null, "the port is closed once the answer came");
        }
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {
            Thread b = new Thread(() -> browse(port(si), "/callback?code=x&state=nope"));
            b.start();
            NextendoSignIn.Result r = si.await(600, page);
            b.join();
            check(r.code == null && NextendoSignIn.MISMATCH.equals(r.why), "only another state came: mismatch");
        }
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {
            Thread b = new Thread(() -> browse(port(si), "/callback?code=x&code=y&state=" + si.state));
            b.start();
            NextendoSignIn.Result r = si.await(600, page);
            b.join();
            check(r.code == null && NextendoSignIn.MISMATCH.equals(r.why), "a name given twice is no answer");
        }
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {
            Thread b = new Thread(() -> browse(port(si), "/callback?error=access_denied&state=" + si.state));
            b.start();
            NextendoSignIn.Result r = si.await(5000, page);
            b.join();
            check(r.code == null && NextendoSignIn.DENIED.equals(r.why), "the player said no on Nextendo's page");
        }
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {
            int p = port(si);
            NextendoSignIn.Result r = si.await(300, page);
            check(r.code == null && NextendoSignIn.TIMEOUT.equals(r.why), "timed out");
            check(browse(p, "/callback?code=late&state=" + si.state) == null, "a late answer finds the port closed");
        }
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {   // a slow sign-in: the code comes late
            Thread b = new Thread(() -> { try { Thread.sleep(2500); } catch (InterruptedException e) { return; } browse(port(si), "/callback?code=late-SECRET&state=" + si.state); });
            b.start();
            NextendoSignIn.Result r = si.await(10_000, page);
            b.join();
            check("late-SECRET".equals(r.code), "a late code is taken: " + r.why);
        }
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {   // the open port is safe because state and PKCE are checked
            String[] pages = new String[4];
            int p = port(si);
            Thread b = new Thread(() -> {
                pages[0] = browse(p, "/callback?code=forged-SECRET&state=" + si.state.substring(1) + "x");   // another state
                pages[1] = browse(p, "/callback?code=forged-SECRET");                                         // no state
                pages[2] = browse(p, "/callback?code=real-SECRET&state=" + si.state);                        // the browser's answer
                pages[3] = browse(p, "/callback?code=again-SECRET&state=" + si.state);                       // a second one after it
            });
            b.start();
            NextendoSignIn.Result r = si.await(10_000, page);
            b.join();
            check("real-SECRET".equals(r.code), "requests with another state or none do not end the wait, the real answer does: " + r.why);
            check(pages[0].contains("NOT-FINISHED") && pages[1].contains("NOT-FINISHED") && pages[2].contains("SIGNED-IN"), "the refused ones get the didn't-finish page");
            check(pages[3] == null, "a second request after the code finds the port closed");
        }
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {   // Back without a code: only the player's Cancel or the time ends it
            long t0 = System.currentTimeMillis();
            new Thread(() -> { try { Thread.sleep(1500); } catch (InterruptedException e) { return; } si.cancel(); }).start();
            NextendoSignIn.Result r = si.await(10_000, page);
            check(r.code == null && NextendoSignIn.CANCELLED.equals(r.why) && System.currentTimeMillis() - t0 >= 1400, "nothing ends the wait before the Cancel: " + r.why);
            check(browse(port(si), "/callback?code=x&state=" + si.state) == null, "then the port is closed");
        }
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {
            new Thread(() -> { try { Thread.sleep(200); } catch (InterruptedException e) { return; } si.cancel(); }).start();
            NextendoSignIn.Result r = si.await(5000, page);
            check(r.code == null && NextendoSignIn.CANCELLED.equals(r.why), "cancelled");
        }
        try (NextendoSignIn si = new NextendoSignIn(new SecureRandom())) {
            Thread b = new Thread(() -> {
                try (Socket s = new Socket(InetAddress.getByName("127.0.0.1"), port(si))) {   // a line far past 8 KiB, then the real answer
                    byte[] junk = new byte[20_000];
                    Arrays.fill(junk, (byte) 'a');
                    s.getOutputStream().write(junk);
                } catch (IOException e) { /* the loopback closed it */ }
                browse(port(si), "/callback?code=ok-SECRET&state=" + si.state);
            });
            b.start();
            NextendoSignIn.Result r = si.await(5000, page);
            b.join();
            check("ok-SECRET".equals(r.code), "an endless line is dropped, the wait goes on");
        }
    }

    // ---- Two users ----

    static void twoUsers() throws IOException {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        try {
            Mem m = new Mem();
            NextendoAccount a = new NextendoAccount(api(f.base()), m);
            f.routes.put("/api/oauth/token", in -> {
                if ("authorization_code".equals(in.form.get("grant_type"))) return acc.tokens(in.form.get("code").endsWith("B") ? 2002 : 1001);
                return acc.token(in);
            });
            check(a.exchange(A, "code-SECRET-A", "http://127.0.0.1:1/callback", "v", "game.matchmaking identity").ok(), "user A signs in");
            check(a.exchange(B, "code-SECRET-B", "http://127.0.0.1:1/callback", "v", "game.matchmaking identity").ok(), "user B signs in");
            check(a.gameToken(A).ok() && a.gameToken(B).ok(), "both have a game token");
            check(NextendoJson.num(NextendoAccount.game(m.read(A)), NextendoAccount.PID, 0) == 1001 && NextendoJson.num(NextendoAccount.game(m.read(B)), NextendoAccount.PID, 0) == 2002,
                    "each user plays as their own account");
            String rtB = NextendoAccount.refreshToken(m.read(B));
            String revoke = a.signOut(A);
            check(revoke != null && acc.refresh.containsKey(revoke), "A's own refresh token is revoked");
            check(m.read(A).isEmpty() && rtB.equals(NextendoAccount.refreshToken(m.read(B))) && a.gameToken(B).ok(), "B stays signed in and plays");
            a.revoke(revoke);
            check(f.count("/api/oauth/revoke") == 1, "revoked at Nextendo");
            // Two users here on one Nextendo account: signing one out does not end the other's sign-in
            check(a.exchange(A, "code-SECRET-B", "http://127.0.0.1:1/callback", "v", "game.matchmaking identity").ok() && a.gameToken(A).ok(), "A signs in as B's account");
            check(a.signOut(A) == null, "not revoked: B keeps the same account here");
            check(a.gameToken(B).ok(), "B still plays");
            check(a.gameToken(A).outcome == NextendoAccount.Outcome.SIGNED_OUT, "A is signed out");
        } finally { f.stop(); }
    }

    // ---- The app's processes ----

    /** Another process replaced the refresh token while this one's was out: Nextendo refuses the spent one, the new one is asked, nobody is signed out */
    static void replacedMeanwhile() throws IOException {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        try {
            Mem m = new Mem();
            signedIn(f, m, A);
            AtomicInteger first = new AtomicInteger();
            f.routes.put("/api/oauth/token", in -> {
                if (first.getAndIncrement() == 0) {   // the other process got in first: it spent this token and kept a new one
                    Long pid = acc.refresh.remove(in.form.get("refresh_token"));
                    Map<String, Object> rec = m.read(A);
                    rec.put(NextendoAccount.REFRESH, acc.newRefresh(pid));
                    m.write(A, rec);
                    return new Out(400, "{\"error\":\"invalid_grant\"}");
                }
                return acc.token(in);
            });
            NextendoAccount cold = new NextendoAccount(api(f.base()), m);
            NextendoAccount.Answer t = cold.token(A, null);
            check(t.ok() && f.count("/api/oauth/token") == 3, "asked again with the new token: " + t);
            check(acc.refresh.containsKey(NextendoAccount.refreshToken(m.read(A))) && acc.refresh.size() == 1, "still signed in, the newest token kept");
        } finally { f.stop(); }
    }

    /** Three processes refresh the same sign-in at once: one at a time through the lock, each with the token the one before left, none refused */
    static void otherProcesses() throws Exception {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        File dir = Files.createTempDirectory("records").toFile();
        try {
            Files2 recs = new Files2(dir);
            NextendoAccount a = new NextendoAccount(api(f.base()), recs);
            check(a.exchange(A, "code-SECRET", "http://127.0.0.1:5555/callback", "verifier", "game.matchmaking identity").ok(), "signed in");
            acc.refreshDelayMs = 300;
            String javaBin = new File(new File(System.getProperty("java.home"), "bin"), "java").getPath();
            List<Process> kids = new ArrayList<>();
            for (int i = 0; i < 3; i++)
                kids.add(new ProcessBuilder(javaBin, "-cp", System.getProperty("java.class.path"), Child.class.getName(), dir.getPath(), f.base(), A).redirectErrorStream(true).start());
            for (Process k : kids) {
                check(k.waitFor(60, java.util.concurrent.TimeUnit.SECONDS), "a process did not finish");
                String out = new String(k.getInputStream().readAllBytes(), StandardCharsets.UTF_8);
                check(out.contains("OUTCOME OK"), "each process refreshed: " + out);
                for (String l : out.split("\n")) check(!l.contains("SECRET"), "a token in a process's log: " + l);
            }
            check(f.count("/api/oauth/token") == 4 && acc.refusedRefresh.get() == 0, "three refreshes one after another, none with a spent token");
            check(acc.refresh.containsKey(NextendoAccount.refreshToken(recs.read(A))) && acc.refresh.size() == 1, "the newest refresh token is kept");
        } finally {
            f.stop();
            File[] all = dir.listFiles();
            if (all != null) for (File x : all) check(x.delete(), "clean up");
            check(dir.delete(), "clean up the folder");
        }
    }

    // ---- A sign-out while a refresh is out ----

    static void signOutDuringRefresh() throws Exception {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        try {
            Mem m = new Mem();
            signedIn(f, m, A);
            NextendoAccount cold = new NextendoAccount(api(f.base()), m);
            acc.refreshDelayMs = 400;
            NextendoAccount.Answer[] got = new NextendoAccount.Answer[1];
            Thread t = new Thread(() -> got[0] = cold.token(A, null));
            t.start();
            Thread.sleep(150);
            String revoke = cold.signOut(A);   // the player signs out while the refresh is out
            t.join();
            check(revoke != null, "the old token is handed to revoke");
            check(got[0].outcome == NextendoAccount.Outcome.SIGNED_OUT && got[0].token == null, "the refresh keeps nothing: " + got[0]);
            check(m.read(A).isEmpty(), "the record stays empty: the new refresh token was not written back");
            check(f.count("/api/oauth/revoke") == 1, "the rotated grant nobody keeps is revoked");
        } finally { f.stop(); }
        dropLockDuringRefresh();
    }

    /** The sign-out's lock-file drop while a refresh in the same process holds the file lock: it waits for the refresh (a second FileChannel lock would throw) */
    static void dropLockDuringRefresh() throws Exception {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        File dir = Files.createTempDirectory("records").toFile();
        try {
            Files2 recs = new Files2(dir);
            NextendoAccount a = new NextendoAccount(api(f.base()), recs);
            check(a.exchange(A, "code-SECRET", "http://127.0.0.1:5555/callback", "verifier", "game.matchmaking identity").ok(), "signed in");
            NextendoAccount cold = new NextendoAccount(api(f.base()), recs);
            acc.refreshDelayMs = 400;
            Thread t = new Thread(() -> cold.token(A, null));
            t.start();
            Thread.sleep(150);
            cold.signOut(A);
            int[] revokes = new int[1];
            cold.notRefreshing(A, () -> { revokes[0] = f.count("/api/oauth/revoke"); recs.refreshLock(A).release(); });   // no OverlappingFileLockException
            t.join();
            check(revokes[0] == 1, "the drop ran once the refresh had ended (its rotated grant revoked under the lock)");
        } finally {
            f.stop();
            File[] all = dir.listFiles();
            if (all != null) for (File x : all) check(x.delete(), "clean up");
            check(dir.delete(), "clean up the folder");
        }
    }

    // ---- The chain's security review (2026-12-08) ----

    static void reviewFixes() throws Exception {
        Accounts acc = new Accounts();
        Fake f = fake(acc);
        try {
            Mem m = new Mem();
            NextendoAccount a = new NextendoAccount(api(f.base()), m);
            f.routes.put("/api/oauth/token", in -> {
                if ("authorization_code".equals(in.form.get("grant_type"))) return acc.tokens(in.form.get("code").endsWith("B") ? 2002 : 1001);
                return acc.token(in);
            });
            // A Disconnect (or Remove user) while the browser is open: the answer keeps nothing, and no code is spent
            long opened = a.signInGen(A);
            a.signOut(A);
            int asked = f.count("/api/oauth/token");
            check(a.exchange(A, opened, "code-SECRET", "http://127.0.0.1:1/callback", "v", "game.matchmaking identity").outcome == NextendoAccount.Outcome.SIGNED_OUT
                    && m.read(A).isEmpty() && f.count("/api/oauth/token") == asked, "a sign-in overtaken by a sign-out keeps nothing");
            // Signing in as another account: the old name, PID and friend code go, the new ones come with the game token
            check(a.exchange(A, "code-SECRET-A", "http://127.0.0.1:1/callback", "v", "game.matchmaking identity").ok() && a.gameToken(A).ok(), "signed in as 1001");
            check(a.exchange(A, "code-SECRET-B", "http://127.0.0.1:1/callback", "v", "game.matchmaking identity").ok(), "signed in again as 2002");
            Map<String, Object> rec = m.read(A);
            check(!rec.containsKey(NextendoAccount.NAME) && !rec.containsKey(NextendoAccount.PID) && !rec.containsKey(NextendoAccount.FRIEND_CODE), "nothing of 1001 kept: " + rec.keySet());
            check(a.gameToken(A).ok() && NextendoJson.num(m.read(A), NextendoAccount.PID, 0) == 2002 && "Player_2002".equals(NextendoJson.str(m.read(A), NextendoAccount.NAME, 32)), "2002's own");
            // An allowed online-status clears the account's refusal, not the application's; a refresh Nextendo answers clears that
            a.update(A, false, r -> { r.put(NextendoAccount.REFUSED, OnlineStatus.Reason.APP_SUSPENDED.name()); r.put(NextendoAccount.REFUSED_AT, NOW.get()); });
            a.checkOnline(A);
            check(NextendoAccount.refusal(m.read(A), NOW.get()) == OnlineStatus.Reason.APP_SUSPENDED, "allow keeps the application's refusal");
            check(new NextendoAccount(api(f.base()), m).token(A, null).ok() && NextendoAccount.refusal(m.read(A), NOW.get()) == null, "a refresh Nextendo answers clears it");
            // A token that is not printable ASCII never reaches a header, and nothing of it reaches the error
            String msg = null;
            try { a.api.call("GET", "/api/online-status", "nx2.SECRET\nX-Other: 1", null, null); } catch (IOException e) { msg = String.valueOf(e.getMessage()); }
            check(msg != null && !msg.contains("SECRET"), "a token that does not read is refused without its value: " + msg);
            // A Retry-After kept while the clock ran far ahead: dropped once the clock is back
            WAIT.set(NOW.get() + 2 * NextendoApi.WAIT_MAX_S * 1000);
            check(!a.api.waiting() && WAIT.get() == 0, "a wait past the longest one is stale");
            WAIT.set(NOW.get() + 30_000);
            check(a.api.waiting(), "a real one still holds");
            WAIT.set(0);
        } finally { f.stop(); }
        // A catalog older than the kept one is not taken (a replayed one would allow withdrawn versions again)
        KeyPair k = KeyPairGenerator.getInstance("Ed25519").generateKeyPair();
        byte[] enc = k.getPublic().getEncoded(), key = Arrays.copyOfRange(enc, enc.length - 32, enc.length);
        Map<String, Object> env = envelope(k, catalogPayload(NOW.get() + 86_400_000L, "game_catalog", 3), "catalog-key-1");
        NextendoApi.Log log = (warn, text) -> LOG.add(text);
        check(NextendoCatalog.check(env, key, NOW.get(), 4, log) == null && NextendoCatalog.check(env, key, NOW.get(), 3, log) != null, "revision 3 after 4: refused; after 3: taken");
    }
}
