package dev.peanuts.build;

import android.content.Context;
import android.util.Log;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

import dev.peanuts.PeanutsPrefs;

/**
 * The game's own env lines (upstream's Game settings, Prefs.gameEnv) that the library fills in for the player: PN_BUILD_ID and Peanuts' per-title defaults. The
 * app's lines for every game (the Miis, the users' pictures, the console's shared fonts and MiiModel: {@link OwnEnv}) are not written here: GameActivity.start sets
 * them, and {@link #ensureDefaults} takes out the copies earlier versions wrote here, which the run's log listed as the player's own lines.
 */
public final class GameEnv {
    private static final String TAG = Prepare.TAG;

    private GameEnv() {}

    /** Peanuts' own per-title defaults ({title ID, key, value}), each a line the player can override in the game's settings. None now */
    private static final String[][] DEFAULTS = {};

    public static void ensureDefaults(Context c, String titleId) {
        if (titleId == null) return;
        for (String[] d : DEFAULTS) {
            if (!d[0].equalsIgnoreCase(titleId)) continue;
            try {
                String env = Upstream.gameEnv(c, titleId);
                String out = withDefault(env, d[1], d[2]);
                if (!out.equals(env == null ? "" : env)) { Upstream.gameEnv(c, titleId, out); Log.i(TAG, "env " + titleId + ": " + d[1] + "=" + d[2] + " (Peanuts default)"); }
            } catch (ReflectiveOperationException e) {
                Log.w(TAG, "env " + titleId + ": " + e);
            }
        }
        try {   // the app's own lines that earlier versions wrote into the player's Extra environment (OwnEnv); the start sets them now
            String env = Upstream.gameEnv(c, titleId);
            String out = OwnEnv.without(env, own(c, false));
            if (!out.equals(env == null ? "" : env)) { Upstream.gameEnv(c, titleId, out); Log.i(TAG, "env " + titleId + ": the app's own lines taken out"); }
        } catch (ReflectiveOperationException e) {
            Log.w(TAG, "env " + titleId + ": " + e);
        }
    }

    /** The app's own lines on this device (OwnEnv); present: only those whose file is there, as GameActivity.start sets them */
    public static List<String> own(Context c, boolean present) {
        return OwnEnv.lines(dev.peanuts.mii.MiiStore.database(c.getFilesDir()), dev.peanuts.users.UserImages.dir(c), PeanutsPrefs.fontsDir(c), PeanutsPrefs.miiModelDir(c), present);
    }

    /**
     * PN_BUILD_ID=<main's whole NSO build id, 64 hex digits> for the companion runtime: the host knows a build by its first 8 bytes, a package's native module may list the
     * whole id (Echoes of Wisdom's) and refuses a prefix. From upstream's DumpLayout.find (the launcher's own version check), for the dump as it is now; set anew each time
     */
    public static void ensureBuildId(Context c, String titleId, File dump) {
        if (titleId == null || dump == null) return;
        if (Upstream.collectionApp(titleId) != null) return;   // a collection's game: DumpLayout.find reads program 0, the menu, whose build ID is not the game's
        try {
            Object found = Upstream.call(Upstream.k("DumpLayout"), null, "find", new Class<?>[] {File.class, boolean.class}, dump, true);
            Object ids = Upstream.get(found, "buildIds");
            Object main = ids instanceof java.util.Map ? ((java.util.Map<?, ?>) ids).get("main") : null;
            if (main == null || main.toString().length() < 16) {   // no PN_BUILD_ID: a companion module that lists whole build ids then refuses the game, so say why
                Log.w(TAG, "env " + titleId + " build id: none from " + dump + ": " + Upstream.get(found, "error"));
                return;
            }
            String env = Upstream.gameEnv(c, titleId);
            String out = RuntimeShaders.withLine(env, "PN_BUILD_ID=" + main.toString().toUpperCase(java.util.Locale.ROOT));
            if (!out.equals(env == null ? "" : env)) Upstream.gameEnv(c, titleId, out);
        } catch (ReflectiveOperationException | RuntimeException e) {
            Log.w(TAG, "env " + titleId + " build id: " + e);
        }
    }

    /** text with KEY=value added when no line sets KEY */
    static String withDefault(String text, String key, String value) {
        List<String> out = new ArrayList<>();
        for (String l : (text == null ? "" : text).split("\n")) {
            if (l.trim().isEmpty()) continue;
            if (l.trim().startsWith(key + "=")) return text;
            out.add(l);
        }
        out.add(key + "=" + value);
        return String.join("\n", out);
    }
}
