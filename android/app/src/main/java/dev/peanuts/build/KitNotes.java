package dev.peanuts.build;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.regex.Pattern;

/**
 * A kit's versions and what each changed, the same for build kits ({@link Kits}) and mod kits ({@link ModKits}): numbers as 1.2.0, and note rows of a kind, a text for
 * players and the GitHub names of who made it (peanuts-docs/development/BUILD-KITS.md, "The versions"; written by peanuts/scripts/kits.py).
 */
public final class KitNotes {
    private KitNotes() {}

    /** The kinds: where it comes from, new, a game version it builds now, fixed, another default, shaders, and what is no longer (a mod kit: not) in it */
    public static final String ABOUT = "about", NEW = "new", GAME = "game", FIXED = "fixed", CHANGED = "changed", SHADERS = "shaders", NOT = "not";
    /** A build kit's known issue: a row of the history with no version ("-"), for as long as it is true (Kits.known); an app before it leaves the row out */
    public static final String KNOWN = "known";

    static final Pattern VERSION = Pattern.compile("(0|[1-9]\\d{0,2})\\.(0|[1-9]\\d{0,2})\\.(0|[1-9]\\d{0,2})");

    /** A line of a version's notes */
    public static final class Note {
        public final String titleId, port, version, kind, text;   // port: "-" for a build kit
        public final List<String> authors;                        // GitHub names, empty when the row names none
        Note(String titleId, String port, String version, String kind, String text, List<String> authors) {
            this.titleId = titleId; this.port = port; this.version = version; this.kind = kind; this.text = text; this.authors = authors;
        }
    }

    /** A version of a game's build kit */
    public static final class Version {
        public final String version, date, app;
        public final List<Note> notes = new ArrayList<>();
        Version(String version, String date, String app) { this.version = version; this.date = date; this.app = app; }
    }

    /**
     * The note of a list's row (note, title ID, port, version, kind, text, authors, pull requests), or null when it is not well formed. A kind this app does not know is
     * a later app's and is kept, and further columns are left out
     */
    static Note note(String[] c) {
        if (c.length < 6 || !VERSION.matcher(c[3]).matches() || !c[4].matches("[a-z]{1,16}") || c[5].trim().isEmpty()) return null;
        List<String> authors = new ArrayList<>();
        if (c.length > 6) for (String a : c[6].split(",")) if (a.matches("[A-Za-z0-9][A-Za-z0-9-]{0,38}")) authors.add(a);
        return new Note(c[1], c[2], c[3], c[4], c[5].trim(), Collections.unmodifiableList(authors));
    }

    /** The known issue of a history's row (known, title ID, "-", "-", text, authors, pull requests), or null when it is not one */
    static Note known(String[] c) {
        if (c.length < 5 || !c[0].equals(KNOWN) || !c[3].equals("-") || c[4].trim().isEmpty()) return null;
        List<String> authors = new ArrayList<>();
        if (c.length > 5) for (String a : c[5].split(",")) if (a.matches("[A-Za-z0-9][A-Za-z0-9-]{0,38}")) authors.add(a);
        return new Note(c[1], c[2], "", KNOWN, c[4].trim(), Collections.unmodifiableList(authors));
    }

    /**
     * The version a game page's What's new line shows: the newest of the history (newest first) that this app's kit has (now), while the pack was built with an
     * older one (built). null when the game is not built, its pack keeps no version, or it was built with that one: the line goes once the game is rebuilt.
     * Shown only when the Build kit row says a newer version is ready (KitsUi.sheetRow: built older than now)
     */
    public static Version news(List<Version> history, String built, String now) {
        if (history == null || built == null || built.isEmpty() || now == null || now.isEmpty()) return null;
        for (Version v : history) if (compare(v.version, now) <= 0) return compare(built, v.version) < 0 ? v : null;   // a newer one is a later app's kit
        return null;
    }

    /** Versions by their three numbers; a text that is no version is the oldest */
    public static int compare(String a, String b) {
        int[] x = numbers(a), y = numbers(b);   // not Arrays.compare(int[], int[]): API 33, and the app runs from 31
        for (int i = 0; i < 3; i++) if (x[i] != y[i]) return Integer.compare(x[i], y[i]);
        return 0;
    }

    private static int[] numbers(String v) {
        int[] out = {-1, -1, -1};
        if (v == null || !VERSION.matcher(v).matches()) return out;
        String[] c = v.split("\\.");
        for (int i = 0; i < 3; i++) out[i] = Integer.parseInt(c[i]);
        return out;
    }

    /** "By intermission88", "By davdxpx and igawa6", "By a, b and c"; "" without names */
    public static String by(List<String> authors) {
        int n = authors.size();
        return n == 0 ? "" : "By " + (n == 1 ? authors.get(0) : String.join(", ", authors.subList(0, n - 1)) + " and " + authors.get(n - 1));
    }
}
