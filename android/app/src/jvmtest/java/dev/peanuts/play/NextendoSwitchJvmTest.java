package dev.peanuts.play;

import dev.peanuts.online.OnlineStatus;
import dev.peanuts.online.OnlineStatus.Reason;

import java.util.Arrays;

/**
 * Nextendo parked on the JVM (peanuts/tests/test_nextendo_switch.py): with -PnxNextendo off PlayMode takes OnlineRun.NONE and the build has no application
 * (Nextendo.configured), so no start goes online with Nextendo and no Online card is wanted; on, every status and start is what it was
 */
public final class NextendoSwitchJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    private static final long H = 3600_000L;
    private static final OnlineStatus.Game GAME = new OnlineStatus.Game(true, Arrays.asList("4.0.1"), "4.0.1");

    public static void main(String[] args) {
        // off: PlayMode.hold's choice. Not on: no online lines (complete), no beat (OnlineBeat.tick); not offered: no Online card (OnlineCard.wanted), no Players tab for it
        OnlineRun parked = OnlineRun.NONE;
        check(!parked.on() && !parked.offered() && parked.why == OnlineRun.Why.NO_START && parked.status == null, "off: no online start, nothing offered");

        // off: no client ID in the build, so whatever the stored sign-in, catalog or game says, the status is never available and no start goes online
        for (boolean signedIn : new boolean[] {true, false})
            for (String row : new String[] {"tested", "offered", ""})
                for (boolean catalog : new boolean[] {true, false})
                    for (String installed : new String[] {"4.0.1", "4.0.0", null}) {
                        String what = signedIn + "/" + row + "/" + catalog + "/" + installed;
                        OnlineStatus off = OnlineStatus.decide(false, signedIn, row, catalog, catalog ? GAME : null, installed, 20 * H, null);
                        check(off.reason == Reason.NO_APPLICATION && !off.available(), "off: no application, " + what);
                        for (boolean mods : new boolean[] {true, false})
                            for (boolean turnedOff : new boolean[] {true, false})
                                check(!OnlineRun.decide(off, mods, turnedOff).on(), "off: never online, " + what);
                        // on: the same inputs decide as before the switch
                        OnlineStatus on = OnlineStatus.decide(true, signedIn, row, catalog, catalog ? GAME : null, installed, 20 * H, null);
                        boolean ready = signedIn && !row.isEmpty() && catalog && "4.0.1".equals(installed);
                        check(on.available() == ready, "on: available as before, " + what);
                        check(OnlineRun.decide(on, false).on() == ready, "on: online as before, " + what);
                    }
        System.out.println("ok");
    }
}
