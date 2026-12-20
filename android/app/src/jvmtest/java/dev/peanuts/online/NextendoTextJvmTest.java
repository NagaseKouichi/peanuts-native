package dev.peanuts.online;

import java.lang.reflect.Field;
import java.lang.reflect.Modifier;
import java.util.ArrayList;
import java.util.List;

/** NextendoText on the JVM (peanuts/tests/test_users_online.py): every string against the UI text rules, and the sign-in's failure lines */
public final class NextendoTextJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    /** UI-RULES.md: no separator glyph or dash between values, no exclamation mark, no emoji or AI glyph, player words only */
    static void rules(String s) {
        for (String bad : new String[] {"·", "•", " - ", "–", "—", "!", "Oops", "Let's", "DM_", "PN_", "token", "PID", "OAuth", "PKCE", "loopback"})
            check(!s.contains(bad), "'" + bad + "' in: " + s);
        s.codePoints().forEach(cp -> check(cp < 0x2190 || cp == 0x203a, "a symbol " + Integer.toHexString(cp) + " in: " + s));
        check(s.equals(s.trim()) && !s.contains("  "), "spacing: [" + s + "]");
    }

    public static void main(String[] args) throws Exception {
        List<String> all = new ArrayList<>();
        for (Field f : NextendoText.class.getFields()) {
            if (!Modifier.isStatic(f.getModifiers())) continue;
            Object v = f.get(null);
            if (v instanceof String) all.add((String) v);
            if (v instanceof String[]) for (String x : (String[]) v) all.add(x);
        }
        String kai = "Kai", user = "kai_k";
        all.add(NextendoText.connected(user)); all.add(NextendoText.connected("")); all.add(NextendoText.expired(user));
        for (OnlineStatus.Reason r : OnlineStatus.Reason.values()) if (r.refusal()) all.add(NextendoText.refused(r));
        all.add(NextendoText.rowSpoken(NextendoText.connected(user), NextendoText.DISCONNECT));
        all.add(NextendoText.accountOf(kai)); all.add(NextendoText.flagHelp(kai)); all.add(NextendoText.onNextendoLine(user)); all.add(NextendoText.onNextendoLine(""));
        all.add(NextendoText.disconnectTitle(user, kai)); all.add(NextendoText.disconnectTitle(null, kai));
        all.add(NextendoText.disconnectText(kai, false)); all.add(NextendoText.disconnectText(kai, true));
        all.add(NextendoText.askTitle(kai)); all.add(NextendoText.askText(kai));
        all.add(NextendoText.connectedNote(kai, user)); all.add(NextendoText.connectedNote(kai, null));
        all.add(NextendoText.flagTitle("Germany"));
        all.add(NextendoText.phoneFlag("Germany")); all.add(NextendoText.phoneFlag(null)); all.add(NextendoText.failTitle(kai));
        String[] whys = {"timeout", "denied", "mismatch", "no_tokens", "no_game_token:HTTP_403", "no_game_token:DISCORD_NOT_LINKED", "no_game_token:APP_SUSPENDED",
            "no_game_token:ONLINE_ELSEWHERE", "no_game_token:NOT_GRANTED", "wait", "busy", "no_application", "network", "cancelled", null};
        for (String w : whys) all.add(NextendoText.failLine(w));
        check(all.size() > 40, "strings found: " + all.size());
        for (String s : all) { check(s != null && !s.isEmpty(), "an empty string"); rules(s); }

        for (OnlineStatus.Reason r : OnlineStatus.Reason.values()) check((NextendoText.refused(r) != null) == r.refusal(), r + ": a line for each of Nextendo's refusals, none else");
        check(NextendoText.failLine("no_game_token:EMAIL_NOT_VERIFIED").contains("e-mail") && NextendoText.failLine("no_game_token:ONLINE_ELSEWHERE").contains("another device"), "each refusal its own words");
        check(NextendoText.failLine("no_game_token:NOT_GRANTED").contains("online pass"), "no reason of Nextendo's: the pass");
        check(NextendoText.failLine("wait").contains("wait"), "Nextendo's rate limit");
        check(NextendoText.failLine("denied").contains("Nothing changed"), "a refused sign-in changed nothing");
        check(NextendoText.failLine("no_game_token:DISCORD_NOT_LINKED").contains("Discord"), "Discord's refusal says what to do");
        check(NextendoText.failLine("network").contains("internet"), "anything else points at the connection");
        check(NextendoText.failLine("no_application").equals(NextendoText.NO_APPLICATION), "a build without an application");
        check(NextendoText.connected(user).equals("Nextendo, kai_k") && NextendoText.connected(null).equals("Nextendo, connected"), "connected");
        check(NextendoText.expired(user).startsWith("Nextendo, kai_k. "), "expired keeps the name");
        check("DE".equals(OnlineStatus.country("de", "fr", "US")), "the SIM's country first");
        check("FR".equals(OnlineStatus.country("", "fr", "US")) && "FR".equals(OnlineStatus.country(null, "FR", "US")), "then the mobile network's");
        check("US".equals(OnlineStatus.country(null, "", "US")), "then the region setting's");
        check(OnlineStatus.country(null, "", "419") == null && OnlineStatus.country() == null, "none: no flag");
        // the game page's and the quick menu's state: every reason, in the text rules, with its way out
        List<NextendoText.Say> says = new ArrayList<>();
        says.add(NextendoText.say(NextendoText.Reach.OK, true, null, 0, false, kai, user, "4.0.1", "4.0.1"));
        for (OnlineStatus.Reason r : OnlineStatus.Reason.values()) for (boolean exp : new boolean[] {false, true})
            for (String inst : new String[] {null, "4.0.0"}) says.add(NextendoText.say(NextendoText.Reach.OK, false, r, 0, exp, kai, user, r == OnlineStatus.Reason.NOT_VERIFIED ? null : "4.0.1", inst));
        says.add(NextendoText.say(NextendoText.Reach.OK, false, OnlineStatus.Reason.NEEDS_UPDATE, 0, false, kai, user, null, null));
        for (int m : new int[] {-1, 0, 1, 3}) { says.add(NextendoText.say(NextendoText.Reach.OK, false, null, m, false, kai, user, "4.0.1", "4.0.1")); says.add(NextendoText.say(NextendoText.Reach.OK, false, null, m, false, kai, "", "4.0.1", null)); }
        for (NextendoText.Say s : says) {
            rules(s.tile); rules(s.sentence);
            if (s.action != null) rules(s.action);
            check((s.action == null) == (s.way == NextendoText.Way.NONE), "a way out has its button and no other: " + s.sentence);
        }
        rules(NextendoText.SECTION); rules(NextendoText.SWITCH_LINE); rules(NextendoText.playingAs(kai)); rules(NextendoText.playingLine(user));
        rules(NextendoText.noAccount(kai)); rules(NextendoText.version("4.0.1", null)); rules(NextendoText.version("4.0.1", "4.0.1")); rules(NextendoText.intro("A game"));
        check(NextendoText.say(NextendoText.Reach.OK, true, OnlineStatus.Reason.SIGNED_OUT, 2, false, kai, null, "4.0.1", null).way == NextendoText.Way.TURN_ON, "turned off comes first");
        for (OnlineStatus.Reason r : OnlineStatus.Reason.values()) {
            NextendoText.Say x = NextendoText.say(NextendoText.Reach.OK, false, r, 0, false, kai, user, "4.0.1", "4.0.1");
            check((r == OnlineStatus.Reason.AVAILABLE) == x.sentence.startsWith("Ready to play online"), r + ": only AVAILABLE says ready");
        }
        check(NextendoText.say(NextendoText.Reach.OK, false, OnlineStatus.Reason.EMAIL_NOT_VERIFIED, 0, false, kai, user, "4.0.1", null).way == NextendoText.Way.NEXTENDO, "an account matter opens nextendo.network");
        check(NextendoText.say(NextendoText.Reach.OK, false, OnlineStatus.Reason.SIGNED_OUT, 2, false, kai, null, "4.0.1", null).way == NextendoText.Way.CONNECT, "then the account, before the mods");
        check(NextendoText.say(NextendoText.Reach.OK, false, OnlineStatus.Reason.SIGNED_OUT, 0, true, kai, user, "4.0.1", null).way == NextendoText.Way.SIGN_IN_AGAIN, "a sign-in that ran out");
        NextendoText.Say up = NextendoText.say(NextendoText.Reach.OK, false, OnlineStatus.Reason.NEEDS_UPDATE, 0, false, kai, user, "4.0.1", "4.0.0");
        check(up.sentence.contains("4.0.1") && up.sentence.contains("4.0.0") && up.way == NextendoText.Way.BUILD, "the version: " + up.sentence);
        NextendoText.Say mods = NextendoText.say(NextendoText.Reach.OK, false, null, 2, false, kai, user, "4.0.1", "4.0.1");
        check(mods.way == NextendoText.Way.MODS && mods.sentence.endsWith("2 are on."), "mods: " + mods.sentence);
        check(NextendoText.say(NextendoText.Reach.OK, false, null, 1, false, kai, user, "4.0.1", "4.0.1").sentence.endsWith("1 is on."), "one mod");
        NextendoText.Say ok = NextendoText.say(NextendoText.Reach.OK, false, OnlineStatus.Reason.AVAILABLE, -1, false, kai, user, "4.0.1", null);
        check(ok.way == NextendoText.Way.NONE && ok.tile.equals("Plays online as kai_k"), "ready: " + ok.tile);
        check(NextendoText.version("4.0.1", "4.0.1").endsWith("Yours is the same."), "same version");
        // the reach: no network first, then a request without an answer in the last NO_ANSWER_MS; it changes the ready state alone
        long t = 1_000_000_000L, w = NextendoText.NO_ANSWER_MS;
        check(NextendoText.reach(false, 0, t) == NextendoText.Reach.NO_NETWORK && NextendoText.reach(false, t, t) == NextendoText.Reach.NO_NETWORK
                && NextendoText.reach(true, t - 20_000, t) == NextendoText.Reach.NO_ANSWER && NextendoText.reach(true, 0, t) == NextendoText.Reach.OK, "the reach's order");
        check(NextendoText.reach(true, t - w + 1, t) == NextendoText.Reach.NO_ANSWER && NextendoText.reach(true, t - w, t) == NextendoText.Reach.OK
                && NextendoText.reach(true, t + 60_000, t) == NextendoText.Reach.OK, "no answer holds NO_ANSWER_MS, never sticks (a clock set back neither)");
        for (NextendoText.Reach r : new NextendoText.Reach[] {NextendoText.Reach.NO_NETWORK, NextendoText.Reach.NO_ANSWER}) {
            NextendoText.Say off = NextendoText.say(r, false, OnlineStatus.Reason.AVAILABLE, 0, false, kai, user, "4.0.1", "4.0.1");
            rules(off.tile);
            rules(off.sentence);
            check(off.tile.equals(r.pill) && off.sentence.equals(r.line) && off.way == NextendoText.Way.NONE && !off.sentence.startsWith("Ready")
                    && off.sentence.endsWith("Playing offline works."), "not reachable is not ready: " + off.sentence);
            check(NextendoText.say(r, false, OnlineStatus.Reason.SIGNED_OUT, 0, false, kai, null, "4.0.1", null).way == NextendoText.Way.CONNECT
                    && NextendoText.say(r, false, null, 2, false, kai, user, "4.0.1", "4.0.1").way == NextendoText.Way.MODS
                    && NextendoText.say(r, true, null, 0, false, kai, user, "4.0.1", "4.0.1").way == NextendoText.Way.TURN_ON, "other reasons stay: " + r);
        }
        check(NextendoText.Reach.OK.pill.equals(NextendoText.READY_STATE), "reachable: the account page's ready pill");
        NextendoText.Say some = NextendoText.say(NextendoText.Reach.OK, false, null, NextendoText.SOME, false, kai, user, "4.0.1", null);
        rules(some.sentence);
        check(some.sentence.endsWith("without mods and cheats.") && some.way == NextendoText.Way.MODS, "mods on, count not known: " + some.sentence);
        check(NextendoText.connection("tls_ok 2 tls_failed 1 connect_failed 0") == NextendoText.Connection.CONNECTED, "one finished handshake is connected");
        check(NextendoText.connection("tls_ok 0 tls_failed 0 connect_failed 3") == NextendoText.Connection.NO_ANSWER, "failures alone: no answer");
        check(NextendoText.connection("") == NextendoText.Connection.WAITING && NextendoText.connection(null) == NextendoText.Connection.WAITING
                && NextendoText.connection("tls_ok x") == NextendoText.Connection.WAITING, "nothing yet, no host, garbage: waiting");
        check(NextendoText.connection("tls_ok 2 tls_failed 0 connect_failed 0 session 1") == NextendoText.Connection.PLAYING
                && NextendoText.connection("tls_ok 2 tls_failed 0 connect_failed 0 session 0") == NextendoText.Connection.CONNECTED, "the game's online play open: playing online");
        check(NextendoText.playingOnline("session 1") && !NextendoText.playingOnline("session 0") && !NextendoText.playingOnline(""), "session 1 only");
        check(NextendoText.onlineNow("tls_ok 1 tls_failed 0 connect_failed 0 tls_open 1 session 0") && NextendoText.onlineNow("tls_open 0 session 1")
                && !NextendoText.onlineNow("tls_ok 3 tls_failed 0 connect_failed 0 tls_open 0 session 0") && !NextendoText.onlineNow(""), "in the online menus or a session");
        check(NextendoText.connection("tls_ok 1 tls_failed 0 connect_failed 0 tls_open 1 session 0") == NextendoText.Connection.CONNECTED, "the online menus: connected");
        java.util.List<String> met = NextendoText.players("Ann\nBob\nAnn\n\u202Eevil\u200B\n\u3164\u2800\n  Cy  \n");
        check(met.equals(java.util.Arrays.asList("Ann", "Bob", "evil", "Cy")), "names cleaned: no repeats, no marks, no blank ones: " + met);
        StringBuilder many = new StringBuilder();
        for (int i = 0; i < 20; i++) many.append("P").append(i).append('\n');
        check(NextendoText.players(many.toString()).size() == 12 && NextendoText.players(null).isEmpty(), "12 at most");
        for (NextendoText.Connection cn : NextendoText.Connection.values()) { rules(cn.pill); rules(cn.line); }
        for (String x : new String[] {NextendoText.CARD_ON, NextendoText.CARD_OFF, NextendoText.RESTART, NextendoText.RESTART_LINE, NextendoText.SIGN_IN_FIRST,
                NextendoText.cardAccount(user), NextendoText.cardAccount(null), NextendoText.cardFlag("Germany"), NextendoText.cardFlag(null)}) rules(x);
        String lena = "Lena", code = "SW-1234-5678-9012";
        for (String x : new String[] {NextendoText.playing("Mario Kart 8 Deluxe"), NextendoText.playing(null), NextendoText.yourCode(code), NextendoText.sendTitle(code),
                NextendoText.acceptTitle(lena), NextendoText.declineTitle(lena), NextendoText.unblockTitle(lena), NextendoText.favoriteTitle(lena, true),
                NextendoText.favoriteTitle(lena, false), NextendoText.removeTitle(lena), NextendoText.removeText(lena), NextendoText.blockTitle(lena),
                NextendoText.blockText(lena)}) rules(x);
        for (long d : new long[] {-1, 0, 1, 3, 7, 400}) rules(NextendoText.playedLine(7 * 3600, NextendoText.lastPlayed(d, "Jan 5, 2026")));
        rules(NextendoText.playedLine(0, null));
        check(NextendoText.playedLine(7 * 3600, NextendoText.lastPlayed(1, "x")).equals("7 hours, last played yesterday"), "yesterday");
        check(NextendoText.lastPlayed(30, "Jan 5, 2026").equals("on Jan 5, 2026"), "a date as the phone writes it");
        for (String o : new String[] {"NETWORK", "UNAVAILABLE", "WAITING", "NOT_GRANTED", "SIGNED_OUT", "SIGN_IN_AGAIN", "APP_SUSPENDED", "REFUSED"})
            for (int c : new int[] {0, 400, 404, 409, 500}) for (int k : new int[] {NextendoText.TROUBLE_LIST, NextendoText.TROUBLE_CHANGE, NextendoText.TROUBLE_REQUEST}) rules(NextendoText.trouble(o, c, k));
        check(NextendoText.trouble("REFUSED", 404, NextendoText.TROUBLE_REQUEST).contains("friend code") && !NextendoText.trouble("REFUSED", 400, NextendoText.TROUBLE_CHANGE).contains("friend code"),
                "the friend code's words only for a request");
        for (String x : new String[] {NextendoText.profileFlagTitle("Germany"), NextendoText.profileFlagDone("Germany")}) rules(x);
        System.out.println("ok");
    }
}
