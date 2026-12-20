package dev.peanuts.online;

import java.util.LinkedHashMap;
import java.util.Map;

/**
 * The profil scope (wiki.nextendo.network/developers, "profil"; spelled so, "profile" is no alias): the player's flag on Nextendo (POST /api/country, the
 * same two letters Peanuts' flag picker keeps), appearing offline to friends (GET and POST /api/appear-offline), and the Nextendo name (POST /api/username:
 * 3 to 16 letters, digits, _ or -; 409 when taken). The profile page itself and the banner stay on nextendo.network. Every write takes a {@link Confirmed}
 * for that very change. Plain Java (NextendoSocialJvmTest).
 */
final class NextendoProfile {
    private NextendoProfile() {}

    static final String SCOPE = "profil";
    static final String COUNTRY = "country", APPEAR_OFFLINE = "appear_offline", USERNAME = "username";

    /** POST /api/country {country}: the flag on Nextendo */
    static NextendoAccount.Answer country(NextendoAccount a, String uid, String cc, Confirmed c) {
        if (cc == null || !cc.matches("[A-Z]{2}") || c == null || !c.is(COUNTRY, 0, cc)) return NextendoFriends.refused();
        return a.authed(uid, SCOPE, "POST", "/api/country", null, body(COUNTRY, cc));
    }

    /** GET /api/appear-offline: {appear_offline} */
    static NextendoAccount.Answer appearOffline(NextendoAccount a, String uid) { return a.authed(uid, SCOPE, "GET", "/api/appear-offline", null, null); }
    /** The answer's appear_offline, null when it does not say */
    static Boolean appearOffline(Map<String, Object> json) {
        Object v = json == null ? null : json.get(APPEAR_OFFLINE);
        if (v instanceof Boolean) return (Boolean) v;
        Map<String, Object> acct = NextendoJson.obj(json, "account");   // the POST's answer: {account}
        Object w = acct == null ? null : acct.get(APPEAR_OFFLINE);
        return w instanceof Boolean ? (Boolean) w : null;
    }

    /** POST /api/appear-offline {appear_offline}: friends see the player offline (true) or as they are */
    static NextendoAccount.Answer appearOffline(NextendoAccount a, String uid, boolean on, Confirmed c) {
        if (c == null || !c.is(APPEAR_OFFLINE, 0, on)) return NextendoFriends.refused();
        return a.authed(uid, SCOPE, "POST", "/api/appear-offline", null, body(APPEAR_OFFLINE, on));
    }

    /** Whether a name is one Nextendo takes: 3 to 16 letters, digits, _ or - */
    static boolean validName(String name) { return name != null && name.matches("[A-Za-z0-9_\\-]{3,16}"); }

    /** POST /api/username {username}: a new Nextendo name (409: taken) */
    static NextendoAccount.Answer username(NextendoAccount a, String uid, String name, Confirmed c) {
        if (!validName(name) || c == null || !c.is(USERNAME, 0, name)) return NextendoFriends.refused();
        NextendoAccount.Answer r = a.authed(uid, SCOPE, "POST", "/api/username", null, body(USERNAME, name));
        if (r.ok()) try { a.update(uid, false, rec -> rec.put(NextendoAccount.NAME, name)); } catch (java.io.IOException e) { a.api.log.line(true, "the new name is not kept here: " + e.getMessage()); }
        return r;
    }

    private static String body(String k, Object v) { Map<String, Object> b = new LinkedHashMap<>(); b.put(k, v); return NextendoJson.write(b); }
}
