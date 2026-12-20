package dev.peanuts.online;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Base64;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Nextendo's signed game catalog (wiki.nextendo.network/integration, "Signed game catalog"): which games play online there and the exact versions it
 * accepts, so no version is written into Peanuts. The launcher fetches it at most every 12 hours and before it expires (Nextendo.prepare), checks its
 * Ed25519 signature with Nextendo's published key and keeps the checked games; any process reads that. A catalog that is missing, does not check, or is
 * out of date is no catalog: a start then stays offline (OnlineStatus.Reason.CATALOG_UNKNOWN), never on a guessed version. Plain Java (the JVM test signs
 * its own catalogs with its own key).
 */
final class NextendoCatalog {
    private NextendoCatalog() {}

    static final String PATH = "/service-catalog/v1/game-catalog", KEY_ID = "catalog-key-1", FILE = "catalog.json";
    /** Nextendo's catalog key (raw Ed25519 public key, as the integration guide publishes it) */
    static final byte[] PUBLIC_KEY = Base64.getDecoder().decode("xI+atR6VesrCH89ZDZD4t3WQLcYOFEhk5F0HLMzgWk4=");
    private static final long REFRESH_MS = 12 * 3600_000L;
    private static final int MAX_GAMES = 2000, MAX_IDS = 32, MAX_VERSIONS = 32;

    /** A checked catalog: its games by title ID, when it expires and when it was fetched */
    static final class Catalog {
        final Map<String, OnlineStatus.Game> games;   // title ID (16 hex digits, upper case)
        final long expires, fetched, revision;
        Catalog(Map<String, OnlineStatus.Game> games, long expires, long fetched, long revision) {
            this.games = Collections.unmodifiableMap(games); this.expires = expires; this.fetched = fetched; this.revision = revision;
        }
        boolean fresh(long now) { return expires > now; }
        boolean due(long now) { return expires - now < 3600_000L || now - fetched > REFRESH_MS; }
    }

    /** A title's entry, or null when it is not listed (or there is no catalog) */
    static OnlineStatus.Game game(Catalog cat, String titleId) { return cat == null || titleId == null ? null : cat.games.get(titleId.toUpperCase(Locale.ROOT)); }

    /**
     * Checks a fetched envelope ({key_id, payload, signature}) against the key: the signature over the payload's bytes, then a game_catalog of revision 1 or
     * later that has not expired. The checked catalog, or null (why goes to the log)
     */
    static Catalog check(Map<String, Object> envelope, byte[] key, long now, NextendoApi.Log log) { return check(envelope, key, now, 0, log); }

    /** As above, and not older than the kept catalog's revision (an older one, replayed while it has not expired, would allow withdrawn versions again) */
    static Catalog check(Map<String, Object> envelope, byte[] key, long now, long keptRevision, NextendoApi.Log log) {
        if (!KEY_ID.equals(NextendoJson.str(envelope, "key_id", 64))) { log.line(true, "game catalog: an unknown key, not taken"); return null; }
        byte[] payload = b64(NextendoJson.str(envelope, "payload", NextendoJson.MAX_CHARS)), sig = b64(NextendoJson.str(envelope, "signature", 256));
        if (payload == null || sig == null) { log.line(true, "game catalog: not base64, not taken"); return null; }
        if (!Ed25519.verify(key, payload, sig)) { log.line(true, "[RED] game catalog: the signature does not check: not taken"); return null; }
        Map<String, Object> doc = NextendoJson.object(new String(payload, StandardCharsets.UTF_8));
        long expires = time(doc == null ? null : doc.get("expires_at")), revision = NextendoJson.num(doc, "revision", 0);
        if (doc == null || !"game_catalog".equals(NextendoJson.str(doc, "document_type", 64)) || revision < 1 || expires <= now) {
            log.line(true, "game catalog: not a catalog, or out of date: not taken");
            return null;
        }
        if (revision < keptRevision) { log.line(true, "game catalog: revision " + revision + " is older than the kept " + keptRevision + ": not taken"); return null; }
        Map<String, OnlineStatus.Game> games = new LinkedHashMap<>();
        for (Map<String, Object> g : entries(doc.get("games"))) {
            Map<String, Object> v = NextendoJson.obj(g, "versions");
            List<String> accepted = new ArrayList<>();
            for (Object a : NextendoJson.list(v, "accepted")) if (a instanceof String && version((String) a) && accepted.size() < MAX_VERSIONS) accepted.add((String) a);
            String rec = NextendoJson.str(v, "recommended", 32);
            OnlineStatus.Game e = new OnlineStatus.Game(NextendoJson.bool(g, "enabled", false), accepted, rec != null && version(rec) ? rec : null);
            int ids = 0;
            for (Object id : NextendoJson.list(g, "title_ids")) {
                if (!(id instanceof String) || !((String) id).matches("[0-9A-Fa-f]{16}") || ids++ >= MAX_IDS) continue;
                games.put(((String) id).toUpperCase(Locale.ROOT), e);
            }
            if (games.size() >= MAX_GAMES) break;
        }
        log.line(false, "game catalog revision " + revision + ": " + games.size() + " title IDs");
        return new Catalog(games, expires, now, revision);
    }

    /** A version as the catalog may give it: digits and dots, at most 32 characters */
    private static boolean version(String v) { return v.length() <= 32 && v.matches("[0-9]+(\\.[0-9]+){0,5}"); }

    private static byte[] b64(String s) {
        if (s == null || s.isEmpty()) return null;
        try { return Base64.getDecoder().decode(s.trim()); }
        catch (IllegalArgumentException e) {
            try { return Base64.getUrlDecoder().decode(s.trim()); } catch (IllegalArgumentException x) { return null; }
        }
    }

    /** The games of a payload: an array of entries, or an object whose values are entries */
    private static List<Map<String, Object>> entries(Object games) {
        List<Map<String, Object>> out = new ArrayList<>();
        Iterable<?> all = games instanceof List ? (List<?>) games : games instanceof Map ? ((Map<?, ?>) games).values() : Collections.emptyList();
        for (Object g : all) { Map<String, Object> m = NextendoJson.asObj(g); if (m != null && out.size() < MAX_GAMES) out.add(m); }
        return out;
    }

    /** expires_at as ms since the epoch: an ISO-8601 time, or a number in seconds (below 10^12) or ms; 0 when it does not read */
    static long time(Object v) {
        if (v instanceof Long) { long n = (Long) v; return n < 1_000_000_000_000L ? n * 1000 : n; }
        if (v instanceof String) {
            try { return java.time.Instant.parse((String) v).toEpochMilli(); } catch (RuntimeException e) { /* below */ }
            try { long n = Long.parseLong(((String) v).trim()); return n < 1_000_000_000_000L ? n * 1000 : n; } catch (NumberFormatException e) { return 0; }
        }
        return 0;
    }

    // ---- Kept on the phone (a plain file: it holds nothing of an account) ----

    /** The kept catalog, or null (none, damaged, or out of date) */
    static Catalog read(File f, long now) {
        if (!f.isFile() || f.length() > NextendoJson.MAX_CHARS) return null;
        try {
            Map<String, Object> j = NextendoJson.object(new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8));
            Map<String, Object> g = NextendoJson.obj(j, "games");
            if (g == null) return null;
            Map<String, OnlineStatus.Game> games = new LinkedHashMap<>();
            for (Map.Entry<String, Object> e : g.entrySet()) {
                Map<String, Object> m = NextendoJson.asObj(e.getValue());
                List<String> acc = new ArrayList<>();
                for (Object a : NextendoJson.list(m, "accepted")) if (a instanceof String) acc.add((String) a);
                games.put(e.getKey(), new OnlineStatus.Game(NextendoJson.bool(m, "enabled", false), acc, NextendoJson.str(m, "recommended", 32)));
            }
            Catalog cat = new Catalog(games, NextendoJson.num(j, "expires", 0), NextendoJson.num(j, "fetched", 0), NextendoJson.num(j, "revision", 0));
            return cat.fresh(now) ? cat : null;
        } catch (IOException e) {
            return null;
        }
    }

    /** Keeps a checked catalog (a temporary file renamed over the old one) */
    static void write(File f, Catalog cat) throws IOException {
        Map<String, Object> games = new LinkedHashMap<>();
        for (Map.Entry<String, OnlineStatus.Game> e : cat.games.entrySet()) {
            Map<String, Object> g = new LinkedHashMap<>();
            g.put("enabled", e.getValue().enabled);
            g.put("accepted", new ArrayList<>(e.getValue().accepted));
            if (e.getValue().recommended != null) g.put("recommended", e.getValue().recommended);
            games.put(e.getKey(), g);
        }
        Map<String, Object> kept = new LinkedHashMap<>();
        kept.put("games", games);
        kept.put("expires", cat.expires);
        kept.put("fetched", cat.fetched);
        kept.put("revision", cat.revision);
        File tmp = new File(f.getPath() + ".tmp");
        if (!f.getParentFile().isDirectory() && !f.getParentFile().mkdirs()) throw new IOException("cannot make the accounts folder");
        try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(NextendoJson.write(kept).getBytes(StandardCharsets.UTF_8)); o.getFD().sync(); }
        Files.move(tmp.toPath(), f.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING, java.nio.file.StandardCopyOption.ATOMIC_MOVE);
    }
}
