package dev.peanuts.build;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

/**
 * The app's own env lines for every game: the player's Miis (DM_MII_DB, dev.peanuts.mii.MiiStore), the users' pictures (DM_USER_IMAGES,
 * dev.peanuts.users.UserImages) and, once Setup's firmware step has put them in place, the console's shared fonts and MiiModel (DM_SHARED_FONT,
 * DM_SHARED_FONT_EXT, DM_MII_MODEL). GameActivity.start sets them with its other own lines (DM_FONT_DIR, the paths), before the player's lines, which win.
 * Up to 0.2.0 the library wrote them into the game's Extra environment, so every run's log listed them as lines the player had set; {@link #without}
 * takes those copies out. Plain Java: OwnEnvJvmTest (dm/tools/tests/test_android_advanced.py).
 */
public final class OwnEnv {
    private OwnEnv() {}

    /** The lines for these files (GameEnv.own gives them for the device); present: only those whose file is there, as a start sets them; else every line the app may set */
    public static List<String> lines(File miiDb, File userImages, File fontsDir, File miiModel, boolean present) {
        List<String> out = new ArrayList<>();
        out.add("DM_MII_DB=" + miiDb.getPath());   // always: without the file the host lists no Miis
        if (!present || userImages.isDirectory()) out.add("DM_USER_IMAGES=" + userImages.getPath());
        File std = new File(fontsDir, "standard.ttf"), ext = new File(fontsDir, "nintendo_ext.ttf");
        if (present && !std.isFile()) return out;
        out.add("DM_SHARED_FONT=" + std.getPath());
        if (!present || ext.isFile()) out.add("DM_SHARED_FONT_EXT=" + ext.getPath());
        if (!present || new File(miiModel, "ShapeHigh.dat").isFile()) out.add("DM_MII_MODEL=" + miiModel.getPath());
        return out;
    }

    /** text (a game's Extra environment) without the lines that are one of own; a line of the player's, the same key with another value included, stays. text itself when none is there */
    public static String without(String text, List<String> own) {
        if (text == null) return "";
        List<String> kept = new ArrayList<>();
        for (String l : text.split("\n", -1)) if (!own.contains(l.trim())) kept.add(l);
        return kept.size() == text.split("\n", -1).length ? text : String.join("\n", kept);
    }
}
