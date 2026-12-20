package dev.peanuts.local;

import java.io.File;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;

/**
 * Home's newest scan of the game folders, for Peanuts Local's rooms. dev.peanuts.ui.Library hands each scan over here, so this package never
 * reaches into the UI (RoomBrowser compiles on its own: peanuts/tests/test_local_ready.py). Empty until this process scanned once.
 */
public final class ScannedGames {
    private ScannedGames() {}

    /** One scan: title ID (upper case) to name, and to its pack folder where it has one. Both maps are copies that never change */
    private static final class Scan {
        final Map<String, String> names, packs;
        Scan(Map<String, String> names, Map<String, String> packs) { this.names = names; this.packs = packs; }
    }

    private static volatile Scan now = new Scan(Collections.emptyMap(), Collections.emptyMap());   // replaced whole on the main thread, read by the rooms off it

    /** Library, after each scan: the games it found, title ID (upper case) to name, and title ID to pack folder (absent: none) */
    public static void set(Map<String, String> names, Map<String, String> packs) {
        now = new Scan(Collections.unmodifiableMap(new LinkedHashMap<>(names)), Collections.unmodifiableMap(new LinkedHashMap<>(packs)));
    }

    /** The newest scan's games, title ID (upper case) to name */
    static Map<String, String> names() { return now.names; }

    /** The newest scan's built games (a pack with its pack.tsv: the game page's rule), title ID upper case. Reads files: never on the main thread */
    static Set<String> built() {
        Set<String> out = new HashSet<>();
        for (Map.Entry<String, String> e : now.packs.entrySet()) if (new File(e.getValue(), "pack.tsv").isFile()) out.add(e.getKey());
        return out;
    }
}
