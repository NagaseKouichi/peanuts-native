package dev.peanuts.play;

import dev.peanuts.online.OnlineStatus;
import dev.peanuts.online.OnlineStatus.Reason;

import java.util.Arrays;

/** OnlineRun.decide on the JVM (peanuts/tests/test_play_mode.py): Nextendo's status first, then the start's mods */
public final class OnlineRunJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    private static final long H = 3600_000L;
    private static final OnlineStatus.Game GAME = new OnlineStatus.Game(true, Arrays.asList("4.0.1"), "4.0.1");

    private static OnlineStatus s(boolean signedIn, String row, String installed) { return OnlineStatus.decide(true, signedIn, row, true, GAME, installed, 20 * H, null); }

    public static void main(String[] args) {
        OnlineStatus ok = s(true, "tested", "4.0.1");
        OnlineRun on = OnlineRun.decide(ok, false);
        check(on.on() && on.why == OnlineRun.Why.ON && on.offered(), "available, no mods: on");

        OnlineRun mods = OnlineRun.decide(ok, true);
        check(!mods.on() && mods.why == OnlineRun.Why.MODS && mods.offered(), "available, mods or cheats on: off for the mods");

        OnlineRun out = OnlineRun.decide(s(false, "tested", "4.0.1"), true);
        check(out.why == OnlineRun.Why.STATUS && out.status.reason == Reason.SIGNED_OUT && out.offered(), "signed out comes before the mods: " + out);

        OnlineRun update = OnlineRun.decide(s(true, "tested", "4.0.0"), false);
        check(update.why == OnlineRun.Why.STATUS && update.status.reason == Reason.NEEDS_UPDATE && "4.0.1".equals(update.status.requiredVersion), "the version: " + update);

        OnlineRun app = OnlineRun.decide(OnlineStatus.decide(false, false, "tested", false, null, null, 0, null), false);
        check(app.why == OnlineRun.Why.STATUS && app.status.reason == Reason.NO_APPLICATION && app.offered(), "a build without a Nextendo application: " + app);

        OnlineRun other = OnlineRun.decide(s(true, "", "4.0.1"), false);
        check(!other.on() && !other.offered(), "a game without online_play is not offered: " + other);

        check(OnlineRun.decide(null, false) == OnlineRun.NONE && !OnlineRun.NONE.on() && !OnlineRun.NONE.offered(), "no status: no start");
        OnlineRun off = OnlineRun.decide(ok, true, true);
        check(off.why == OnlineRun.Why.TURNED_OFF && off.offered() && !off.on(), "turned off for the game comes first: " + off);
        check(OnlineRun.decide(s(false, "tested", "4.0.1"), false, true).why == OnlineRun.Why.TURNED_OFF, "turned off before signed out");
        check("on".equals(on.toString()) && mods.toString().contains("mods"), "log words");
        System.out.println("ok");
    }
}
