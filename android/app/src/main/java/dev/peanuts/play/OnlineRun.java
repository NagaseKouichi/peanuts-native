package dev.peanuts.play;

import dev.peanuts.online.OnlineStatus;

/**
 * Whether one start goes online on Nextendo Network too, and why not (PlayMode): what the game page and the quick menu read. Plain Java, so the JVM test checks
 * every case. The order is the order a player fixes things in: the account and the game first (Nextendo's status), then the mods of this start.
 */
public final class OnlineRun {
    /** Why a start is not online; ON when it is */
    public enum Why {
        ON,
        STATUS,       // Nextendo.status was not available: status.reason says why (signed out, the version, no application in the build, ...)
        MODS,         // this start runs mods or cheats (its mods value is not ModsFingerprint.NONE): online play only without (contract 4)
        TURNED_OFF,   // the player turned Online play off for this game (its page's switch, dev.peanuts.online.OnlineArea)
        NO_START,     // no start asked yet in this process (the quick menu of a run PlayMode did not start, a shader preparation run)
    }

    public final Why why;
    public final OnlineStatus status;   // Nextendo's answer for the start; null for NO_START

    private OnlineRun(Why why, OnlineStatus status) { this.why = why; this.status = status; }

    /** Before any start */
    public static final OnlineRun NONE = new OnlineRun(Why.NO_START, null);

    public boolean on() { return why == Why.ON; }

    /** Whether the game plays online in Peanuts at all (its profile's online_play row): the quick menu says nothing about online for any other game */
    public boolean offered() { return status != null && status.offered; }

    /** The decision: Nextendo's status for the start's user and game, then the start's mods (modsOn: its mods value is not NONE, or it could not be read) */
    public static OnlineRun decide(OnlineStatus status, boolean modsOn) { return decide(status, modsOn, false); }

    /** The same, first whether the player turned Online play off for the game */
    public static OnlineRun decide(OnlineStatus status, boolean modsOn, boolean turnedOff) {
        if (status == null) return NONE;
        if (turnedOff) return new OnlineRun(Why.TURNED_OFF, status);
        if (!status.available()) return new OnlineRun(Why.STATUS, status);
        if (modsOn) return new OnlineRun(Why.MODS, status);
        return new OnlineRun(Why.ON, status);
    }

    @Override public String toString() {
        return why == Why.STATUS ? "off: " + status : why == Why.MODS ? "off: mods or cheats on" : why == Why.TURNED_OFF ? "off: turned off for this game" : why == Why.ON ? "on" : "no start";
    }
}
