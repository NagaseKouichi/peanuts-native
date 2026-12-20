package dev.peanuts.online;

import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

/**
 * While a game plays online on Nextendo, its device session: POST /api/nex-session with the game token, so the account's page on nextendo.network shows
 * Peanuts connected (Nextendo counts a device that is playing as online for five minutes after its last word). With the presence scope, and while the
 * player's own switch Show friends what I play is on (the account's page; the launcher passes it, Nextendo.showPlaying), also the player's presence: POST /api/presence with the account's access token, so friends see the game ("Peanuts (Unofficial)"); without a new word within 90 seconds the
 * player is offline again, and the game's end says offline at once. Every {@link #EVERY_MS} while the game runs in front, nothing while it is paused or the
 * screen is off, at once again when it runs after a longer pause (OnlineBeat drives it from the game; it runs in the launcher's process, NextendoProvider).
 * A 401 with the game token drops it, so the next start takes a new one. A long session's game token is renewed on the way when it runs low (a start takes
 * one with 4 hours left), and the new one goes to the running host (OnlineBeat, Native.nextendoToken). Plain Java (NextendoSessionJvmTest).
 */
final class NextendoSession {
    private NextendoSession() {}

    /** Once a minute: well inside Nextendo's five minutes, and inside presence's 90 seconds */
    static final long EVERY_MS = 60_000;
    static final String PRESENCE = "presence";
    /** Presence's status: offline, playing */
    static final long OFFLINE = 0, PLAYING = 2;

    /** A running game's token is renewed when less than this is left (the host's id_tokens last 3 hours), at most every RETRY_MS while that fails */
    static final long RENEW_IN_RUN_MS = 3 * 3600_000L, RETRY_MS = 10 * 60_000L;
    /** When a renewal was last tried, a user (the launcher's process) */
    static final Map<String, Long> TRIED = new ConcurrentHashMap<>();

    /** A beat's outcome (the device session's), and the kept game token when it is not the one the running host has (to hand over), else null */
    static final class Beat {
        final NextendoAccount.Outcome outcome;
        final String renewed;
        Beat(NextendoAccount.Outcome outcome, String renewed) { this.outcome = outcome; this.renewed = renewed; }
    }

    /** As below, for a host that has the game token kept now (the tests' long session) */
    static Beat beat(NextendoAccount a, String uid, String titleId, boolean showPlaying) {
        return beat(a, uid, titleId, NextendoJson.str(NextendoAccount.game(a.read(uid)), NextendoAccount.NX2, 8192), showPlaying);
    }

    /**
     * One beat for a user playing a title online: the game token renewed first when it runs low or a 401 dropped it, then the device session, and presence
     * while showPlaying. given: the game token the running host has; a kept one that differs (renewed here, or by the launcher before a start) is handed over
     */
    static synchronized Beat beat(NextendoAccount a, String uid, String titleId, String given, boolean showPlaying) {   // one at a time with end: a beat under way sends its "playing" before the end's offline
        if (titleId == null || !titleId.matches("[0-9A-Fa-f]{16}")) return new Beat(NextendoAccount.Outcome.REFUSED, null);
        Map<String, Object> rec = a.read(uid), g = NextendoAccount.game(rec);
        long now = a.api.now();
        boolean low = g == null || NextendoJson.num(g, NextendoAccount.UNTIL, 0) - now < RENEW_IN_RUN_MS;
        if (low && NextendoAccount.refreshToken(rec) != null && now - TRIED.getOrDefault(uid, 0L) > RETRY_MS) {
            TRIED.put(uid, now);
            if (a.gameToken(uid).ok()) g = NextendoAccount.game(a.read(uid));
        }
        if (g == null) return new Beat(NextendoAccount.Outcome.SIGNED_OUT, null);
        String nx2 = NextendoJson.str(g, NextendoAccount.NX2, 8192), renewed = nx2 != null && !nx2.equals(given) ? nx2 : null;
        if (renewed != null) a.api.log.line(false, "the running game's token renewed");
        NextendoAccount.Answer h = a.once("POST", "/api/nex-session", nx2, null, null);
        if (h.code() == 401) a.dropGame(uid);
        else if (!h.ok()) a.api.log.line(true, "device session: " + h);
        if (showPlaying && a.granted(uid, PRESENCE)) {
            NextendoAccount.Answer p = a.authed(uid, PRESENCE, "POST", "/api/presence", null, presence(PLAYING, titleId));
            if (!p.ok()) a.api.log.line(true, "presence: " + p);
        }
        return new Beat(h.outcome, renewed);
    }

    /** The game's end: presence offline at once when the sign-in allows it (the device session needs no word: it ages out on Nextendo's side) */
    static synchronized NextendoAccount.Outcome end(NextendoAccount a, String uid) {
        if (!a.granted(uid, PRESENCE)) return NextendoAccount.Outcome.OK;
        return a.authed(uid, PRESENCE, "POST", "/api/presence", null, presence(OFFLINE, null)).outcome;
    }

    /** Presence's body: the status, the game's title ID (upper case) while playing, the platform */
    static String presence(long status, String titleId) {
        Map<String, Object> b = new LinkedHashMap<>();
        b.put("status", status);
        if (titleId != null) b.put("app_id", titleId.toUpperCase(Locale.ROOT));
        b.put("platform", "emulator");
        return NextendoJson.write(b);
    }
}
