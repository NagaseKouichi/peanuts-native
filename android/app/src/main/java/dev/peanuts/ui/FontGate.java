package dev.peanuts.ui;

import android.app.Activity;
import android.app.AlertDialog;

import dev.peanuts.PeanutsPrefs;
import dev.peanuts.build.GameEnv;

/**
 * Before Play: a game known to stop at boot without the firmware's shared fonts says so, instead of crashing. Android's own fallback font lacks
 * characters such as U+25A1, and Echoes of Wisdom (dm/games/01008CF01BAAC000/README.md) dereferences a null glyph and crashes on the first frame it
 * draws. With the fonts in the app the start passes them (DM_SHARED_FONT: GameActivity.start, dev.peanuts.build.OwnEnv).
 */
final class FontGate {
    private FontGate() {}

    /**
     * Whether the game stops at boot with the fallback font: its profile's needs_firmware_fonts 1 (game.tsv, upstream's Profile.firmwareFonts, read by reflection
     * as dev.peanuts.local.LdnGames reads Profile.localPlay). Other games run without firmware fonts and are never held back. The JVM test puts its own table here
     */
    static java.util.function.Predicate<String> profile = FontGate::firmwareFontsOf;

    private static boolean firmwareFontsOf(String titleId) {
        try {
            java.lang.reflect.Method m = Class.forName("dev.nxnative.android.Profile").getDeclaredMethod("of", String.class);
            m.setAccessible(true);
            Object p = m.invoke(null, titleId);
            if (p == null) return false;
            java.lang.reflect.Field f = p.getClass().getDeclaredField("firmwareFonts");
            f.setAccessible(true);
            return f.getBoolean(p);
        } catch (Throwable t) { return false; }
    }

    static boolean needs(String titleId) {
        return titleId != null && profile.test(titleId.toUpperCase(java.util.Locale.ROOT));
    }

    /** Brings the game's env up to date for a start and says why the game should not start as it is, null when it can (the control interface's Play reports the sentence) */
    static String refusal(Activity a, String titleId, String name) {
        GameEnv.ensureDefaults(a, titleId);
        if (PeanutsPrefs.hasFonts(a)) return null;
        return needs(titleId) ? name + " stops at startup with Android's fonts. Add your firmware first (Settings › Console › Firmware), then play." : null;
    }

    /** Runs {@code go} at once when the game can start; else a dialog with "Choose firmware…" and "Play anyway" (which runs it) */
    static void check(Activity a, String titleId, String name, Runnable go) {
        String why = refusal(a, titleId, name);
        if (why == null) { go.run(); return; }
        new Sheet(a).setTitle("Firmware needed")
                .setMessage(why)
                .setPositiveButton("Choose firmware…", (d, w) -> LibrarySettings.pickFirmwareSource(a))
                .setNeutralButton("Play anyway", (d, w) -> go.run())
                .setNegativeButton("Cancel", null).show();
    }
}
