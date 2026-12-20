package dev.peanuts.online;

import dev.peanuts.online.OnlineStatus.Reason;

import java.util.Arrays;

/** OnlineStatus.decide and its helpers on the JVM (peanuts/tests/test_nextendo_account.py); OnlineEnv.launcherOnly has OnlineEnvJvmTest */
public final class OnlineStatusJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    private static final long H = 3600_000L;
    private static final OnlineStatus.Game GAME = new OnlineStatus.Game(true, Arrays.asList("4.0.1"), "4.0.1");
    private static final OnlineStatus.Game OFF = new OnlineStatus.Game(false, Arrays.asList("4.0.1"), "4.0.1");

    private static OnlineStatus d(boolean app, boolean in, String row, boolean read, OnlineStatus.Game g, String v, long left, Reason refused) {
        return OnlineStatus.decide(app, in, row, read, g, v, left, refused);
    }
    private static void is(OnlineStatus s, Reason r, String what) { check(s.reason == r, what + ": " + s); }

    public static void main(String[] args) {
        OnlineStatus ok = d(true, true, "tested", true, GAME, "4.0.1", 20 * H, null);
        is(ok, Reason.AVAILABLE, "all there");
        check(ok.offered && ok.tested && "4.0.1".equals(ok.requiredVersion), "offered, tested, the version");
        is(d(false, true, "tested", true, GAME, "4.0.1", 20 * H, null), Reason.NO_APPLICATION, "no client ID first");
        OnlineStatus none = d(true, true, "", true, GAME, "4.0.1", 20 * H, null);
        is(none, Reason.NOT_VERIFIED, "no online_play row");
        check(!none.offered && !none.tested, "a game without the row is not offered");
        check(!d(true, true, "0", true, GAME, "4.0.1", 20 * H, null).offered, "online_play 0");
        OnlineStatus untested = d(true, true, "maybe", true, GAME, "4.0.1", 20 * H, null);
        check(untested.offered && !untested.tested && untested.available(), "another word: offered, not tested yet");
        is(d(true, false, "tested", true, GAME, "4.0.1", 20 * H, null), Reason.SIGNED_OUT, "signed out");
        is(d(true, false, "tested", false, null, null, 0, null), Reason.SIGNED_OUT, "signed out comes before the catalog");
        is(d(true, true, "tested", false, null, "4.0.1", 20 * H, null), Reason.CATALOG_UNKNOWN, "no catalog read");
        is(d(true, true, "tested", true, null, "4.0.1", 20 * H, null), Reason.NOT_VERIFIED, "not in the catalog");
        is(d(true, true, "tested", true, OFF, "4.0.1", 20 * H, null), Reason.NOT_VERIFIED, "switched off in the catalog");
        is(d(true, true, "tested", true, GAME, null, 20 * H, null), Reason.BUILD_UNKNOWN, "the installed version not known");
        OnlineStatus up = d(true, true, "tested", true, GAME, "4.0.0", 20 * H, null);
        is(up, Reason.NEEDS_UPDATE, "another version");
        check("4.0.1".equals(up.requiredVersion), "the version it needs");
        is(d(true, true, "tested", true, GAME, "4.0.1.0", 20 * H, null), Reason.AVAILABLE, "4.0.1.0 is 4.0.1");
        is(d(true, true, "tested", true, GAME, "4.0.10", 20 * H, null), Reason.NEEDS_UPDATE, "4.0.10 is not 4.0.1");
        is(d(true, true, "tested", true, GAME, "4.0.1", 20 * H, Reason.DISCORD_NOT_LINKED), Reason.DISCORD_NOT_LINKED, "Discord");
        is(d(true, true, "tested", true, GAME, "4.0.1", 20 * H, Reason.APP_SUSPENDED), Reason.APP_SUSPENDED, "suspended");
        is(d(true, true, "tested", true, GAME, "4.0.0", 20 * H, Reason.APP_SUSPENDED), Reason.NEEDS_UPDATE, "the version before a refusal");
        is(d(true, true, "tested", true, GAME, "4.0.1", 4 * H - 1, null), Reason.NO_GAME_TOKEN, "less than 4 h of token");
        is(d(true, true, "tested", true, GAME, "4.0.1", 4 * H, null), Reason.AVAILABLE, "4 h of token");
        check(new OnlineStatus.Game(true, Arrays.asList("1.0.0", "1.0.1"), "").accepted.size() == 2
                && "1.0.0".equals(d(true, true, "tested", true, new OnlineStatus.Game(true, Arrays.asList("1.0.0", "1.0.1"), ""), "1.0.1", 20 * H, null).requiredVersion),
                "no recommended: the first accepted");

        check(OnlineStatus.refusal("discord_unlinked") == Reason.DISCORD_NOT_LINKED && OnlineStatus.refusal("unverified") == Reason.EMAIL_NOT_VERIFIED, "Discord, e-mail");
        check(OnlineStatus.refusal("suspended") == Reason.ACCOUNT_SUSPENDED && OnlineStatus.refusal("disabled") == Reason.ACCOUNT_CLOSED
                && OnlineStatus.refusal("unknown") == Reason.ACCOUNT_UNKNOWN && OnlineStatus.refusal(" Elsewhere ") == Reason.ONLINE_ELSEWHERE, "the account's state");
        check(OnlineStatus.refusal("app_suspended") == Reason.APP_SUSPENDED && OnlineStatus.refusal("app_blocked") == Reason.APP_BLOCKED, "the application turned away");
        check(OnlineStatus.refusal("") == null && OnlineStatus.refusal(null) == null && OnlineStatus.refusal("new_word") == null, "no known word");
        for (Reason r : Reason.values())
            check(r.refusal() == (OnlineStatus.refusal(r.name().toLowerCase(java.util.Locale.ROOT)) != null || r == Reason.APP_SUSPENDED || r == Reason.APP_BLOCKED
                    || r == Reason.EMAIL_NOT_VERIFIED || r == Reason.DISCORD_NOT_LINKED || r == Reason.ACCOUNT_SUSPENDED || r == Reason.ACCOUNT_CLOSED
                    || r == Reason.ACCOUNT_UNKNOWN || r == Reason.ONLINE_ELSEWHERE || r == Reason.ACCOUNT_REFUSED), r + ": a refusal of Nextendo's, or not");
        for (Reason r : new Reason[] {Reason.EMAIL_NOT_VERIFIED, Reason.ACCOUNT_SUSPENDED, Reason.ACCOUNT_CLOSED, Reason.ACCOUNT_UNKNOWN, Reason.ONLINE_ELSEWHERE, Reason.ACCOUNT_REFUSED, Reason.APP_BLOCKED})
            is(d(true, true, "tested", true, GAME, "4.0.1", 20 * H, r), r, r + " holds the start back");
        check("DE".equals(OnlineStatus.country("de", "fr", "US")), "the SIM's country first");
        check("FR".equals(OnlineStatus.country("", "fr", "US")), "then the mobile network's");
        check("US".equals(OnlineStatus.country(null, "", "US")), "then the region's");
        check(OnlineStatus.country(null, "", "419") == null, "no flag");
        System.out.println("ok");
    }
}
