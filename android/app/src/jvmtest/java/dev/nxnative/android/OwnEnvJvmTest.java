package dev.nxnative.android;

import java.io.File;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

import dev.peanuts.build.OwnEnv;

/**
 * The app's own env lines (OwnEnv) and the run log's [adv] lines of a game's Extra environment (AdvancedTable.note, as GameActivity.start and
 * AdvancedSettings.notes make them): the lines the app wrote there up to 0.2.0 no longer show as the player's, a DM_ line the player set still does.
 * dm/tools/tests/test_android_advanced.py runs it. Prints "ok" or throws
 */
public final class OwnEnvJvmTest {
    private static void check(boolean c, String what) { if (!c) throw new AssertionError(what); }

    /** The [adv] lines of a game's Extra environment text, as the start makes them: GameActivity.envLines, less the app's own lines (own; null: 0.2.0, none), then AdvancedSettings.notes */
    private static List<String> adv(String text, List<String> own) {
        List<String> extra = new ArrayList<>();
        for (String l : text.split("\n")) {
            l = l.trim();
            if (!l.isEmpty() && !l.startsWith("#") && l.indexOf('=') > 0) extra.add(l);
        }
        if (own != null) extra.removeAll(own);
        List<String> out = new ArrayList<>();
        for (String l : extra) {
            String n = AdvancedTable.note(l, "Extra environment");
            if (n != null) out.add(n);
        }
        return out;
    }

    public static void main(String[] args) throws Exception {
        File files = Files.createTempDirectory("ownenv").toFile();
        try {
            File mii = new File(new File(files, "mii"), "database.bin"), pics = new File(new File(files, "users"), "images");
            File fonts = new File(new File(files, "firmware"), "fonts"), model = new File(new File(files, "firmware"), "miimodel");
            List<String> all = OwnEnv.lines(mii, pics, fonts, model, false);
            check(all.size() == 5, "every line the app may set: " + all);

            // a fresh device: only the Miis' line, whose file the host may find missing
            check(OwnEnv.lines(mii, pics, fonts, model, true).equals(List.of("DM_MII_DB=" + mii.getPath())), "nothing set up yet");
            check(pics.mkdirs() && fonts.mkdirs() && model.mkdirs(), "folders");
            Files.write(new File(fonts, "standard.ttf").toPath(), new byte[] {1});
            check(OwnEnv.lines(mii, pics, fonts, model, true).equals(List.of("DM_MII_DB=" + mii.getPath(), "DM_USER_IMAGES=" + pics.getPath(),
                    "DM_SHARED_FONT=" + new File(fonts, "standard.ttf").getPath())), "the pictures' folder and the standard font");
            Files.write(new File(fonts, "nintendo_ext.ttf").toPath(), new byte[] {1});
            Files.write(new File(model, "ShapeHigh.dat").toPath(), new byte[] {1});
            check(OwnEnv.lines(mii, pics, fonts, model, true).equals(all), "the firmware step done: all five");
            check(new File(fonts, "standard.ttf").delete(), "delete");
            check(OwnEnv.lines(mii, pics, fonts, model, true).size() == 2, "no standard font: no font or MiiModel line, as before");

            // a game's Extra environment as 0.2.0 left it: the app's five lines, and two lines of the player's (one of them the same key, another value)
            String stored = String.join("\n", all) + "\nDM_WATCH_STALL=25\nDM_SHARED_FONT=/storage/emulated/0/fonts/mine.ttf\n# a comment\n  " + all.get(2) + "  ";   // a copy with spaces around it too
            List<String> before = adv(stored, null);
            check(before.size() == 8 && before.get(0).startsWith("[adv] DM_MII_DB=") && before.get(3).startsWith("[adv] DM_SHARED_FONT_EXT="),
                    "0.2.0: the app's lines in the log as the player's: " + before);   // their paths show as <path> on a device (they start with /), not in a Windows temp folder
            List<String> after = adv(stored, all);
            check(after.equals(List.of("[adv] DM_WATCH_STALL=25 (Extra environment)", "[adv] DM_SHARED_FONT=<path> (Extra environment)")),
                    "now: only the player's lines: " + after);

            String left = OwnEnv.without(stored, all);
            check(left.equals("DM_WATCH_STALL=25\nDM_SHARED_FONT=/storage/emulated/0/fonts/mine.ttf\n# a comment"), "the player's text keeps its own lines in order: " + left);
            check(OwnEnv.without(left, all) == left, "nothing of the app's: the same text (no write)");
            check(OwnEnv.without(null, all).isEmpty() && OwnEnv.without(all.get(0), all).isEmpty(), "no text, or only the app's line: empty");
            check(OwnEnv.without("  " + all.get(1) + "  \nDM_X=1", all).equals("DM_X=1"), "a line with spaces around it is still the app's");
        } finally {
            Files.walk(files.toPath()).sorted(java.util.Comparator.reverseOrder()).forEach(p -> p.toFile().delete());
        }
        System.out.println("ok");
    }
}
