package dev.peanuts.mods;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collection;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * The catalogue (peanuts-docs/development/BUILD-KITS.md, "The catalogue"): the mods Get mods offers, each with where it comes from (a {@link ModSource}), what its makers
 * allow, the mod kit that converts it, and how it plays in Peanuts Native per mod version and game version. Its rows are the entry rows of the signed mod kit
 * list (dev.peanuts.build.ModKits): entry, title ID, entry, field, value... An app of 0.1.10 or later passes that kind over. No Android here: ModCatalogJvmTest.
 */
public final class ModCatalog {
    private ModCatalog() {}

    /** How a mod version plays on a game version: works, broken, port (through its mod kit), build (a build with mods), untested; by: who tried it, or null */
    public static final class Status {
        public final String mod, game, state, date, device, says, by;
        Status(String[] v) { mod = v[0]; game = v[1]; state = v[2]; date = v[3]; device = v[4]; says = v[5]; by = v.length > 6 ? v[6] : null; }
    }

    public static final class Entry {
        public final String titleId, id;
        public String name, by, site, license, kit;
        public final List<ModSource> sources = new ArrayList<>();
        public final List<Status> status = new ArrayList<>();
        Entry(String titleId, String id) { this.titleId = titleId; this.id = id; }

        /** The first source this app knows the kind of; null: none (a later kind only) */
        public ModSource source() { return sources.isEmpty() ? null : sources.get(0); }

        /** The status of a game version, the newest mod version's first; null: none for it */
        public Status on(String gameVersion) {
            Status out = null;
            for (Status s : status) if (s.game.equals(gameVersion) && (out == null || dev.peanuts.build.KitNotes.compare(s.mod, out.mod) > 0)) out = s;
            return out;
        }
    }

    /**
     * The entries of a list's entry rows (each split at its tabs), in their order. A field this app does not know, or a source of a kind it does not know, is passed
     * over; a value that is not well formed, or an entry without a name, its makers, a source it knows or a status, leaves that entry out and no other
     */
    public static List<Entry> parse(Collection<String[]> rows) {
        Map<String, Entry> all = new LinkedHashMap<>();
        java.util.Set<String> bad = new java.util.HashSet<>();
        for (String[] c : rows) {
            if (c.length < 5 || !c[0].equals("entry") || !c[1].matches("[0-9A-F]{16}") || !c[2].matches("[a-z0-9-]{1,32}")) continue;
            String key = c[1] + "/" + c[2];
            Entry e = all.computeIfAbsent(key, k -> new Entry(c[1], c[2]));
            String[] v = java.util.Arrays.copyOfRange(c, 4, c.length);
            switch (c[3]) {
                case "name": e.name = v[0]; break;
                case "by": e.by = v[0]; break;
                case "site": if (https(v[0])) e.site = v[0]; else bad.add(key); break;
                case "license": e.license = v[0]; break;
                case "kit": if (v[0].matches("[a-z0-9-]{1,32}")) e.kit = v[0]; else bad.add(key); break;
                case "source": {
                    try { ModSource s = ModSource.of(v); if (s != null) e.sources.add(s); }
                    catch (IllegalArgumentException x) { bad.add(key); }
                    break;
                }
                case "status": {
                    if (v.length >= 6 && v[0].matches("\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}") && v[1].matches("\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}") && v[3].matches("\\d{4}-\\d{2}-\\d{2}")) e.status.add(new Status(v));
                    else bad.add(key);
                    break;
                }
                default: break;   // a later field
            }
        }
        List<Entry> out = new ArrayList<>();
        for (Map.Entry<String, Entry> x : all.entrySet()) {
            Entry e = x.getValue();
            if (!bad.contains(x.getKey()) && e.name != null && e.by != null && e.source() != null && !e.status.isEmpty()) out.add(e);
        }
        return out;
    }

    static boolean https(String u) { return u != null && u.matches("https://[a-z0-9.-]+\\.[a-z]{2,}(/[^\\s@]*)?"); }

    // ---- where a mod came from: <mod>/source.tsv (ModStore, the mods' fingerprint and PortInstall read none of it)

    public static final String SOURCE = "source.tsv";

    /** Writes where an installed mod came from: the entry, its source (kind and link), the day */
    public static void record(File mod, Entry e, ModSource s, String date) throws IOException {
        StringBuilder b = new StringBuilder("# mod source\tformat 1\n");
        b.append("entry\t").append(e.titleId).append('\t').append(e.id).append('\n');
        b.append("source\t").append(s.kind()).append('\t').append(s.link()).append('\n');
        b.append("date\t").append(date).append('\n');
        File part = new File(mod, SOURCE + ".part");
        Files.write(part.toPath(), b.toString().getBytes(StandardCharsets.UTF_8));
        Files.move(part.toPath(), new File(mod, SOURCE).toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING, java.nio.file.StandardCopyOption.ATOMIC_MOVE);
    }

    /** The entry an installed mod came from, as {title ID, entry}; null: it has no record */
    public static String[] from(File mod) {
        File f = new File(mod, SOURCE);
        if (!f.isFile()) return null;
        try {
            for (String l : new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8).split("\n")) {
                String[] c = l.split("\t");
                if (c.length == 3 && c[0].equals("entry")) return new String[] {c[1], c[2]};
            }
        } catch (IOException e) { return null; }
        return null;
    }
}
