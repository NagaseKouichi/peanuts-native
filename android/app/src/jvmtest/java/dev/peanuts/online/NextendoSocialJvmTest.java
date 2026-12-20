package dev.peanuts.online;

import dev.peanuts.online.NextendoAccountJvmTest.Accounts;
import dev.peanuts.online.NextendoAccountJvmTest.Fake;
import dev.peanuts.online.NextendoAccountJvmTest.In;
import dev.peanuts.online.NextendoAccountJvmTest.Mem;
import dev.peanuts.online.NextendoAccountJvmTest.Out;

import java.io.IOException;
import java.util.List;
import java.util.Map;

/**
 * The friends, profil and history scopes (NextendoFriends, NextendoProfile, NextendoHistory, NextendoImages) against the account test's fake Nextendo: a
 * 300-friend list and one more, names as plain text (no control or direction marks, markup kept as text), blocked players, recent players, the live
 * counts, a friend's and the player's own history, every write only with a confirm of that very change (none without, none for another player or value),
 * Nextendo's 404, 400 and 409 on a request, appear offline, the flag, the name, and pictures only from nextendo.network over https within their limits.
 * Every token holds SECRET: no log line may. Run by peanuts/tests/test_nextendo_social.py; prints "ok".
 */
public final class NextendoSocialJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    static final String A = NextendoAccountJvmTest.A;

    static String friend(long pid, String name) {
        return "{\"pid\":" + pid + ",\"username\":\"u" + pid + "\",\"name\":\"" + name + "\",\"friend_code\":\"SW-0000-0000-" + String.format("%04d", pid % 10000)
                + "\",\"favorite\":" + (pid % 2 == 0) + ",\"since\":1700000000,\"presence\":{\"status\":2,\"app_id\":\"0100152000022000\",\"app_detail\":\"Racing\"}}";
    }

    public static void main(String[] args) throws IOException {
        Accounts acc = new Accounts();
        acc.scope = "game.matchmaking identity friends profil history";
        Fake f = NextendoAccountJvmTest.fake(acc);
        try {
            Mem m = new Mem();
            NextendoAccount a = NextendoAccountJvmTest.signedIn(f, m, A);

            // A full list: 300 friends, and one more that is not taken
            StringBuilder list = new StringBuilder("{\"friends\":[");
            for (int i = 1; i <= 301; i++) list.append(i > 1 ? "," : "").append(friend(i, "Friend " + i));
            list.append("],\"requests\":[").append(friend(9001, "\\u202Eevil\\u200B<b>x</b>\\u0007")).append(",{\"pid\":0,\"username\":\"nobody\"},{\"pid\":\"7\",\"username\":\"str\"}],\"sent\":[]}");
            String body = list.toString();
            f.routes.put("/api/friends", in -> in.method.equals("GET") ? new Out(200, body) : new Out(200, "{\"friend\":{\"pid\":5,\"username\":\"u5\"},\"already\":false}"));
            NextendoAccount.Answer r = NextendoFriends.lists(a, A);
            check(r.ok() && "images=0".equals(f.calls.get(f.calls.size() - 1).query), "GET /api/friends without pictures");
            check(acc.access.containsKey(f.calls.get(f.calls.size() - 1).bearer), "with the access token");
            NextendoFriends.Lists l = NextendoFriends.lists(r.reply.json);
            check(l.friends.size() == NextendoFriends.MAX && l.cut, "300 friends taken, the list marked cut");
            check(l.friends.get(0).pid == 1 && "Friend 1".equals(l.friends.get(0).shown()) && "SW-0000-0000-0001".equals(l.friends.get(0).friendCode), "a friend");
            check(l.friends.get(1).favorite && l.friends.get(0).presence.status == 2 && "0100152000022000".equals(l.friends.get(0).presence.titleId), "favorite, presence");
            check(l.requests.size() == 1 && "evil<b>x</b>".equals(l.requests.get(0).shown()), "direction and zero-width marks out, markup kept as text: " + l.requests.get(0).shown());
            check(l.sent.isEmpty(), "none sent");

            // Writes: only with a confirm of that very change
            int calls = f.calls.size();
            check(NextendoFriends.send(a, A, "SW-1234-5678-9012", null).outcome == NextendoAccount.Outcome.REFUSED, "no confirm, no request");
            check(NextendoFriends.send(a, A, "SW-1234-5678-9012", new Confirmed(NextendoFriends.SEND, 0, "SW-9999-5678-9012")).outcome == NextendoAccount.Outcome.REFUSED, "a confirm of another code");
            check(NextendoFriends.send(a, A, "not a code", new Confirmed(NextendoFriends.SEND, 0, "NOT A CODE")).outcome == NextendoAccount.Outcome.REFUSED, "not a friend code");
            check(NextendoFriends.act(a, A, NextendoFriends.BLOCK, 5, new Confirmed(NextendoFriends.REMOVE, 5, null)).outcome == NextendoAccount.Outcome.REFUSED, "a confirm to remove does not block");
            check(NextendoFriends.act(a, A, NextendoFriends.BLOCK, 6, new Confirmed(NextendoFriends.BLOCK, 5, null)).outcome == NextendoAccount.Outcome.REFUSED, "nor block another player");
            check(NextendoFriends.act(a, A, "delete_account", 5, new Confirmed("delete_account", 5, null)).outcome == NextendoAccount.Outcome.REFUSED, "only the known actions");
            check(NextendoFriends.favorite(a, A, 5, true, new Confirmed(NextendoFriends.FAVORITE, 5, false)).outcome == NextendoAccount.Outcome.REFUSED, "a favorite confirm of the other value");
            check(f.calls.size() == calls, "none of them made a call");
            check(NextendoFriends.send(a, A, "sw-1234-5678-9012", new Confirmed(NextendoFriends.SEND, 0, "SW-1234-5678-9012")).ok(), "a confirmed request");
            In sent = f.calls.get(f.calls.size() - 1);
            check("POST".equals(sent.method) && "SW-1234-5678-9012".equals(NextendoJson.str(NextendoJson.object(sent.body), "friend_code", 32)), "its body");
            for (int code : new int[] {404, 400, 409}) {
                f.routes.put("/api/friends", in -> new Out(code, "{\"error\":\"x\"}"));
                NextendoAccount.Answer x = NextendoFriends.send(a, A, "SW-1234-5678-9012", new Confirmed(NextendoFriends.SEND, 0, "SW-1234-5678-9012"));
                check(x.outcome == NextendoAccount.Outcome.REFUSED && x.code() == code, code + " comes back for the words");
            }
            f.routes.put("/api/friends/block", in -> new Out(200, "{\"ok\":true}"));
            check(NextendoFriends.act(a, A, NextendoFriends.BLOCK, 5, new Confirmed(NextendoFriends.BLOCK, 5, null)).ok(), "a confirmed block");
            check(NextendoJson.num(NextendoJson.object(f.calls.get(f.calls.size() - 1).body), "pid", 0) == 5, "with the PID");
            f.routes.put("/api/friends/favorite", in -> new Out(200, "{\"pid\":5,\"favorite\":true}"));
            check(NextendoFriends.favorite(a, A, 5, true, new Confirmed(NextendoFriends.FAVORITE, 5, true)).ok(), "a confirmed favorite");

            // Blocked, recent, live, histories
            f.routes.put("/api/friends/blocked", in -> new Out(200, "{\"blocked\":[" + friend(77, "Blocked one") + "]}"));
            List<NextendoFriends.Person> blocked = NextendoFriends.blocked(NextendoFriends.blocked(a, A).reply.json);
            check(blocked.size() == 1 && blocked.get(0).pid == 77, "the blocked list");
            f.routes.put("/api/recent-players", in -> new Out(200, "{\"players\":[{\"pid\":12,\"name\":\"Met\",\"known\":false,\"friend_code\":\"SW-0000-0000-0012\","
                    + "\"avatar_url\":\"https://elsewhere.example/a.png\",\"title_id\":\"0100152000022000\",\"seen_at\":1700000100,\"jeu\":\"A kart game\"},{\"pid\":-3}]}"));
            List<NextendoFriends.Recent> recent = NextendoFriends.recent(NextendoFriends.recent(a, A).reply.json);
            check(recent.size() == 1 && "Met".equals(recent.get(0).name) && "A kart game".equals(recent.get(0).game) && !recent.get(0).known, "recent players");
            f.routes.put("/api/status/live", in -> new Out(200, "{\"updated\":1700000000,\"games\":[{\"title_id\":\"0100152000022000\",\"players\":42,\"lobbies\":3},{\"title_id\":\"x\"}]}"));
            Map<String, long[]> live = NextendoFriends.live(NextendoFriends.live(a, A).reply.json);
            check(live.size() == 1 && live.get("0100152000022000")[0] == 42 && live.get("0100152000022000")[1] == 3, "the live counts");
            String hist = "{\"history\":[{\"title_id\":\"0100152000022000\",\"name\":\"A kart game\",\"icon\":\"https://nextendo.network/icons/1.png\",\"seconds\":7200,\"last_played\":1700000000},"
                    + "{\"title_id\":\"01006A800016E000\",\"name\":\"Other\",\"icon\":\"http://tracker.example/p.gif\",\"seconds\":-5},{\"title_id\":\"../x\"}]}";
            f.routes.put("/api/history", in -> new Out(200, hist));
            f.routes.put("/api/friends/history", in -> "pid=5".equals(in.query) ? new Out(200, hist) : new Out(403, "{}"));
            List<NextendoHistory.Played> mine = NextendoHistory.parse(NextendoHistory.mine(a, A).reply.json);
            check(mine.size() == 2 && mine.get(0).seconds == 7200 && "https://nextendo.network/icons/1.png".equals(mine.get(0).icon), "the player's history");
            check(mine.get(1).icon == null && mine.get(1).seconds == 0, "an icon elsewhere is not loaded, a negative time is 0");
            check(NextendoFriends.history(a, A, 5).ok() && NextendoFriends.history(a, A, 6).code() == 403, "a friend's history; 403 for no friend");
            check(NextendoFriends.history(a, A, 0).outcome == NextendoAccount.Outcome.REFUSED, "no PID, no call");
            // Favorites first, the one played with most lately at the top; then the others by what they do, each by name
            NextendoFriends.Presence playing = new NextendoFriends.Presence(2, "0100152000022000", "A kart game", null);
            List<NextendoFriends.Person> fr = java.util.Arrays.asList(
                    new NextendoFriends.Person(1, "ann", null, null, false, 0, playing), new NextendoFriends.Person(2, "bob", null, null, true, 0, null),
                    new NextendoFriends.Person(3, "cat", null, null, true, 0, null), new NextendoFriends.Person(4, "dan", null, null, false, 0, null),
                    new NextendoFriends.Person(5, "eve", null, null, true, 0, playing));
            Map<Long, Long> seenAt = new java.util.HashMap<>();
            seenAt.put(3L, 200L);
            seenAt.put(2L, 100L);
            StringBuilder order = new StringBuilder();
            for (NextendoFriends.Person x : NextendoFriends.ordered(fr, seenAt)) order.append(x.username).append(' ');
            check("cat bob eve ann dan ".equals(order.toString()), "favorites first by the last play together, then the rest by what they do: " + order);
            check(NextendoFriends.seenAt(java.util.Arrays.asList(new NextendoFriends.Recent(7, null, null, null, null, true, 5), new NextendoFriends.Recent(7, null, null, null, null, true, 9))).get(7L) == 9L,
                    "a player met twice: the latest time");
            List<NextendoHistory.Played> far = NextendoHistory.parse(NextendoJson.object("{\"history\":[{\"title_id\":\"0100152000022000\",\"seconds\":1,\"last_played\":99999999999999}]}"));
            check(far.size() == 1 && far.get(0).lastPlayed <= System.currentTimeMillis() / 1000 + 86_400, "a last play far ahead is a day ahead at most");
            Map<String, Object> names = new java.util.LinkedHashMap<>();
            names.put("blank", "\u3164\u2800\u3000 ");
            names.put("lines", "Kai\u2028\u2029Lee");
            names.put("wide", "\u3000Kai\u3000");
            check(NextendoJson.text(names, "blank", 40) == null, "a name of blank-looking letters is no name (the Nextendo name is shown)");
            check("KaiLee".equals(NextendoJson.text(names, "lines", 40)) && "Kai".equals(NextendoJson.text(names, "wide", 40)), "no line breaks; wide spaces trimmed");

            // Profil
            f.routes.put("/api/appear-offline", in -> in.method.equals("GET") ? new Out(200, "{\"appear_offline\":false}") : new Out(200, "{\"account\":{\"appear_offline\":true}}"));
            check(Boolean.FALSE.equals(NextendoProfile.appearOffline(NextendoProfile.appearOffline(a, A).reply.json)), "read: shown as they are");
            check(NextendoProfile.appearOffline(a, A, true, null).outcome == NextendoAccount.Outcome.REFUSED, "no confirm, no change");
            NextendoAccount.Answer off = NextendoProfile.appearOffline(a, A, true, new Confirmed(NextendoProfile.APPEAR_OFFLINE, 0, true));
            check(off.ok() && Boolean.TRUE.equals(NextendoProfile.appearOffline(off.reply.json)), "appear offline");
            f.routes.put("/api/country", in -> new Out(200, "{\"account\":{}}"));
            check(NextendoProfile.country(a, A, "DE", new Confirmed(NextendoProfile.COUNTRY, 0, "FR")).outcome == NextendoAccount.Outcome.REFUSED, "a confirm of another flag");
            check(NextendoProfile.country(a, A, "DE", new Confirmed(NextendoProfile.COUNTRY, 0, "DE")).ok()
                    && "DE".equals(NextendoJson.str(NextendoJson.object(f.calls.get(f.calls.size() - 1).body), "country", 2)), "the flag on Nextendo");
            check(!NextendoProfile.validName("ab") && !NextendoProfile.validName("a b c") && !NextendoProfile.validName("x".repeat(17)) && NextendoProfile.validName("Kai_K-1"), "names");
            f.routes.put("/api/username", in -> "Taken".equals(NextendoJson.str(NextendoJson.object(in.body), "username", 16)) ? new Out(409, "{}") : new Out(200, "{\"account\":{}}"));
            check(NextendoProfile.username(a, A, "Taken", new Confirmed(NextendoProfile.USERNAME, 0, "Taken")).code() == 409, "409: taken");
            check(NextendoProfile.username(a, A, "NewName", new Confirmed(NextendoProfile.USERNAME, 0, "NewName")).ok()
                    && "NewName".equals(NextendoJson.str(m.read(A), NextendoAccount.NAME, 32)), "a new name, kept here too");

            // A scope the sign-in does not have: no call
            m.write(A, withScope(m.read(A), "game.matchmaking identity"));
            calls = f.calls.size();
            check(NextendoFriends.lists(a, A).outcome == NextendoAccount.Outcome.NOT_GRANTED && NextendoHistory.mine(a, A).outcome == NextendoAccount.Outcome.NOT_GRANTED
                    && NextendoProfile.appearOffline(a, A).outcome == NextendoAccount.Outcome.NOT_GRANTED && f.calls.size() == calls, "not granted: no call");

            // Pictures: nextendo.network over https only, within their limits
            check("https://nextendo.network/api/avatar?pid=5".equals(NextendoImages.address("https://nextendo.network/api/avatar?pid=5")), "an avatar");
            for (String bad : new String[] {"http://nextendo.network/a.png", "https://nextendo.network.evil.example/a.png", "https://evil.example/nextendo.network/a.png",
                    "https://user@nextendo.network/a.png", "https://nextendo.network:8443/a.png", "javascript:alert(1)", "data:image/png;base64,AAAA", "//nextendo.network/a.png", null})
                check(NextendoImages.address(bad) == null, "not loaded: " + bad);
            check(NextendoImages.sample(1024, 512, 256) == 4 && NextendoImages.sample(200, 200, 256) == 1 && NextendoImages.sample(5000, 10, 256) == 0 && NextendoImages.sample(0, 10, 256) == 0, "sample");
            byte[] big = new byte[NextendoImages.MAX_BYTES + 1];
            f.routes.put("/big.png", in -> new Out(200, new String(big, java.nio.charset.StandardCharsets.ISO_8859_1)));
            f.routes.put("/small.png", in -> new Out(200, "PNG"));
            check(a.api.bytes(f.base() + "/big.png", NextendoImages.MAX_BYTES) == null, "past the limit: nothing");
            check(a.api.bytes(f.base() + "/small.png", NextendoImages.MAX_BYTES).length == 3, "a small picture");
            boolean refused = false;
            try { a.api.bytes("https://evil.example/x.png", NextendoImages.MAX_BYTES); } catch (IOException e) { refused = true; }
            check(refused, "another host is refused");
            check(f.calls.get(f.calls.size() - 1).bearer == null, "a picture goes without a token");
        } finally { f.stop(); }
        synchronized (NextendoAccountJvmTest.LOG) { for (String l : NextendoAccountJvmTest.LOG) check(!l.contains("SECRET"), "a token in the log: " + l); }
        System.out.println("ok");
    }

    static Map<String, Object> withScope(Map<String, Object> rec, String scope) { rec.put(NextendoAccount.SCOPE, scope); return rec; }
}
