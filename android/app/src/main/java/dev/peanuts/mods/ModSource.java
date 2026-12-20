package dev.peanuts.mods;

/**
 * Where a catalogue entry's mod comes from (ModCatalog): one small interface, a kind each. page: the mod's own download page, which the player's browser opens;
 * the file comes back through Add mod (ModShareActivity). The app downloads no mod itself. A kind this app does not know is passed over ({@link #of} null), so a
 * later kind needs no new list.
 */
public interface ModSource {
    /** Its kind, as the list names it */
    String kind();

    /** The page to open */
    String link();

    /** A source row's values (kind, then the kind's own); null: a kind this app does not know. IllegalArgumentException: a known kind not well formed */
    static ModSource of(String[] v) {
        if (v.length == 0) throw new IllegalArgumentException("no kind");
        if (!v[0].equals("page")) return null;
        if (v.length < 2 || !ModCatalog.https(v[1])) throw new IllegalArgumentException("page: not an https link");
        String link = v[1];
        return new ModSource() {
            @Override public String kind() { return "page"; }
            @Override public String link() { return link; }
        };
    }
}
