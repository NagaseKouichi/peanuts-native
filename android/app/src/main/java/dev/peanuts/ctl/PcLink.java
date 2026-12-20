package dev.peanuts.ctl;

import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * The PC link's plain parts (peanuts-docs/development/CONTROL.md, "A file from the PC" and "Requests"): ctl/pc.json read into a {@link Pc}, whether it still counts,
 * and the requests the player's taps add for the PC. No Android classes: the JVM tests run it ({@link PcWatch} is the app's side).
 */
public final class PcLink {
    static final int SCHEMA = 1;
    /** pc.json counts while it is younger than this; the PC writes it at least every 30 s while it is connected */
    public static final long FRESH_MS = 60_000;
    static final long KEEP_MS = 86_400_000L;   // a request older than a day is dropped
    static final int MAX = 20;                  // the most requests kept, the newest

    private PcLink() {}

    /** A game the PC can bring: kind new (not on this device) or update */
    public static final class Offer {
        public final String titleId, name, version, kind;
        public final long bytes;
        public final Double progress;    // 0..1 while the PC builds or copies this game, null: it does not yet
        Offer(String titleId, String name, String version, String kind, long bytes, Double progress) {
            this.titleId = titleId; this.name = name; this.version = version; this.kind = kind; this.bytes = bytes; this.progress = progress;
        }
    }

    /** One read of pc.json */
    public static final class Pc {
        public final String name;
        public final long written;
        public final String barText;     // null: no bar
        public final Double progress;    // 0..1, null: no progress line
        public final boolean hold;       // "Do not unplug"
        public final List<Offer> offers;
        public final List<String> handled;
        Pc(String name, long written, String barText, Double progress, boolean hold, List<Offer> offers, List<String> handled) {
            this.name = name; this.written = written; this.barText = barText; this.progress = progress; this.hold = hold; this.offers = offers; this.handled = handled;
        }

        /** It counts while it is younger than {@link #FRESH_MS}; one written more than that ahead of this device's clock does not count either */
        public boolean fresh(long now) { long age = now - written; return age < FRESH_MS && age > -FRESH_MS; }

        /** The offer for this game of this kind, null if none */
        public Offer offer(String titleId, String kind) {
            for (Offer o : offers) if (o.titleId.equalsIgnoreCase(titleId) && o.kind.equals(kind)) return o;
            return null;
        }
    }

    /** pc.json's text read; IllegalArgumentException for a file that is not JSON, not schema 1, or lacks written or pc. An offer it cannot read is left out */
    public static Pc parse(String text) {
        Object root = Json.read(text);
        if (!(root instanceof Map)) throw new IllegalArgumentException("not an object");
        Map<?, ?> m = (Map<?, ?>) root;
        if (!Integer.valueOf(SCHEMA).equals(m.get("schema"))) throw new IllegalArgumentException("schema " + m.get("schema") + " is not " + SCHEMA);
        if (!(m.get("written") instanceof Number)) throw new IllegalArgumentException("no written");
        if (!(m.get("pc") instanceof String)) throw new IllegalArgumentException("no pc");
        String barText = null; Double progress = null; boolean hold = false;
        Object bar = m.get("bar");
        if (bar instanceof Map) {
            Map<?, ?> b = (Map<?, ?>) bar;
            if (b.get("text") instanceof String && !((String) b.get("text")).isEmpty()) barText = (String) b.get("text");
            progress = fraction(b.get("progress"));
            hold = Boolean.TRUE.equals(b.get("hold"));
        } else if (bar != null) throw new IllegalArgumentException("bar is not an object");
        List<Offer> offers = new ArrayList<>();
        for (Object o : list(m.get("offers"), "offers")) {
            if (!(o instanceof Map)) continue;   // an offer it cannot read is left out, the rest of the file still counts
            Map<?, ?> x = (Map<?, ?>) o;
            Object id = x.get("title_id"), kind = x.get("kind");
            if (!(id instanceof String) || !((String) id).matches("[0-9A-Fa-f]{16}")) continue;
            if (!"new".equals(kind) && !"update".equals(kind)) continue;   // a kind this app does not know: left out
            offers.add(new Offer(((String) id).toUpperCase(java.util.Locale.ROOT), x.get("name") instanceof String ? (String) x.get("name") : (String) id,
                    x.get("version") instanceof String ? (String) x.get("version") : null, (String) kind, x.get("bytes") instanceof Number ? ((Number) x.get("bytes")).longValue() : -1,
                    fraction(x.get("progress"))));
        }
        List<String> handled = new ArrayList<>();
        for (Object h : list(m.get("handled"), "handled")) if (h instanceof String) handled.add((String) h);
        return new Pc((String) m.get("pc"), ((Number) m.get("written")).longValue(), barText, progress, hold, Collections.unmodifiableList(offers), Collections.unmodifiableList(handled));
    }

    /** A progress value: 0..1 (clamped), null when it is not a number */
    private static Double fraction(Object o) {
        if (!(o instanceof Number)) return null;
        double d = ((Number) o).doubleValue();
        return Double.isNaN(d) ? null : Math.max(0, Math.min(1, d));
    }

    private static List<?> list(Object o, String what) {
        if (o == null) return Collections.emptyList();
        if (!(o instanceof List)) throw new IllegalArgumentException(what + " is not a list");
        return (List<?>) o;
    }

    /**
     * The requests for the PC (status.json's pc_requests), kept in the app's own storage as {"next": n, "requests": [...]}: each id, title_id, want (copy or
     * update) and time. Not thread-safe: PcWatch holds its lock around every use.
     */
    public static final class Requests {
        final List<Map<String, Object>> items = new ArrayList<>();
        long next = 1;

        /** The kept text read back; text that cannot be read gives none */
        public static Requests of(String text) {
            Requests r = new Requests();
            if (text == null) return r;
            try {
                Map<?, ?> m = (Map<?, ?>) Json.read(text);
                if (m.get("next") instanceof Number) r.next = ((Number) m.get("next")).longValue();
                for (Object o : (List<?>) m.get("requests")) {
                    Map<?, ?> x = (Map<?, ?>) o;
                    Map<String, Object> q = new LinkedHashMap<>();
                    q.put("id", (String) x.get("id"));
                    q.put("title_id", (String) x.get("title_id"));
                    q.put("want", (String) x.get("want"));
                    q.put("time", ((Number) x.get("time")).longValue());
                    r.items.add(q);
                }
            } catch (IllegalArgumentException | ClassCastException | NullPointerException e) {
                r.items.clear();
            }
            return r;
        }

        public String text() {
            Map<String, Object> m = new LinkedHashMap<>();
            m.put("next", next);
            m.put("requests", items);
            return Json.write(m);
        }

        /** A request for this game, or the one that waits for it already; drops what {@link #drop} drops first. Returns its id */
        public String add(String titleId, String want, long now) {
            drop(Collections.<String>emptyList(), now);
            String id = waiting(titleId, want);
            if (id != null) return id;
            Map<String, Object> q = new LinkedHashMap<>();
            q.put("id", id = "r-" + next++);
            q.put("title_id", titleId.toUpperCase(java.util.Locale.ROOT));
            q.put("want", want);
            q.put("time", now);
            items.add(q);
            while (items.size() > MAX) items.remove(0);
            return id;
        }

        /** The id of the request for this game and want, null if none */
        public String waiting(String titleId, String want) {
            for (Map<String, Object> q : items) if (titleId.equalsIgnoreCase((String) q.get("title_id")) && want.equals(q.get("want"))) return (String) q.get("id");
            return null;
        }

        /** Drops the requests the PC has taken (pc.json's handled) and those older than a day; true when one went */
        public boolean drop(Collection<String> handled, long now) {
            int was = items.size();
            items.removeIf(q -> handled.contains(q.get("id")) || now - (Long) q.get("time") > KEEP_MS);
            return items.size() != was;
        }

        /** The games asked for, each its title ID (upper case) and want: what the cards say the PC is getting ready */
        public java.util.Set<String> asked() {
            java.util.Set<String> out = new java.util.HashSet<>();
            for (Map<String, Object> q : items) if (q.get("title_id") instanceof String) out.add(((String) q.get("title_id")).toUpperCase(java.util.Locale.ROOT) + q.get("want"));
            return out;
        }

        /** As status.json lists them, the oldest first */
        public List<Map<String, Object>> list() {
            List<Map<String, Object>> out = new ArrayList<>();
            for (Map<String, Object> q : items) out.add(new LinkedHashMap<>(q));
            return out;
        }
    }
}
