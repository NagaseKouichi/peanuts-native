package dev.peanuts.online;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/**
 * The history scope (wiki.nextendo.network/developers, "history"): the player's own play history on Nextendo (GET /api/history; friends opens it too), read
 * only: writing it is not open to applications. A friend's history has the same entries (NextendoFriends.history). Entries are untrusted: a game's title
 * ID, its name as plain text, the seconds played and when last, at most {@link NextendoFriends#MAX}. Plain Java (NextendoSocialJvmTest).
 */
final class NextendoHistory {
    private NextendoHistory() {}

    static final String SCOPE = "history";

    /** One game in a history; icon: its picture's address on nextendo.network, or null */
    static final class Played {
        final String titleId, name, icon;
        final long seconds, lastPlayed;
        Played(String titleId, String name, String icon, long seconds, long lastPlayed) {
            this.titleId = titleId; this.name = name; this.icon = icon; this.seconds = seconds; this.lastPlayed = lastPlayed;
        }
    }

    /** GET /api/history with history's scope, else friends' */
    static NextendoAccount.Answer mine(NextendoAccount a, String uid) {
        return a.authed(uid, a.granted(uid, SCOPE) ? SCOPE : NextendoFriends.SCOPE, "GET", "/api/history", null, null);
    }

    static List<Played> parse(Map<String, Object> json) {
        List<Played> out = new ArrayList<>();
        for (Object o : NextendoJson.list(json, "history")) {
            if (out.size() >= NextendoFriends.MAX) break;
            Map<String, Object> h = NextendoJson.asObj(o);
            String id = NextendoFriends.titleId(NextendoJson.str(h, "title_id", 16));
            if (id == null) continue;
            out.add(new Played(id, NextendoJson.text(h, "name", 80), NextendoImages.address(NextendoJson.str(h, "icon", 512)),
                    Math.max(0, Math.min(NextendoJson.num(h, "seconds", 0), 100L * 365 * 24 * 3600)), Math.max(0, Math.min(NextendoJson.num(h, "last_played", 0), System.currentTimeMillis() / 1000 + 86_400))));   // seconds: a day ahead at most (no overflow later)
        }
        return out;
    }
}
