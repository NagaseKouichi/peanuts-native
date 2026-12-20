package dev.peanuts;

import android.content.Context;
import android.content.SharedPreferences;

import org.json.JSONArray;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

import dev.peanuts.ui.StatsConfig;

/**
 * Peanuts Native's own settings (SharedPreferences "peanuts", never upstream's "prefs"): the setup (keys, firmware, the library's folders) and what the user chose per
 * title in its game sheet (the update file, the DLC files, the companion package). Paths are /storage paths the host can open (PathUtil's form), the keys and the
 * firmware's fonts live in the app's files folder (DESIGN-library.md "Folders and files").
 */
public final class PeanutsPrefs {
    private PeanutsPrefs() {}

    static SharedPreferences of(Context c) { return c.getSharedPreferences("peanuts", Context.MODE_PRIVATE); }

    // ---- Setup ----

    /** files/keys/prod.keys: where LibrarySettings copies the picked prod.keys (never shipped) — PEANUTS: fixed a stale comment naming the deleted SetupActivity */
    public static File keysFile(Context c) { return new File(new File(c.getFilesDir(), "keys"), "prod.keys"); }
    /** files/firmware/fonts: the shared fonts extracted from the user's firmware (standard.ttf, nintendo_ext.ttf) */
    public static File fontsDir(Context c) { return new File(new File(c.getFilesDir(), "firmware"), "fonts"); }
    /** files/icons: the titles' icons as PNG, <title ID>.png */
    public static File iconsDir(Context c) { return new File(c.getFilesDir(), "icons"); }

    public static boolean hasKeys(Context c) { return keysFile(c).isFile() && keysFile(c).length() > 0; }
    /** files/firmware/miimodel: the console's MiiModel system data extracted from the user's firmware beside the fonts (nximport.c font_try_mii), for DM_MII_MODEL */
    public static File miiModelDir(Context c) { return new File(fontsDir(c).getParentFile(), "miimodel"); }
    public static boolean hasFonts(Context c) { return new File(fontsDir(c), "standard.ttf").isFile(); }

    public static String firmwareDir(Context c) { return of(c).getString("firmware_dir", null); }
    public static void firmwareDir(Context c, String p) { put(c, "firmware_dir", p); }
    /** What the importer that last read the firmware takes from one (LibrarySettings.FIRMWARE_READ); 0 when it was read before the app kept this */
    public static int firmwareRead(Context c) { return of(c).getInt("firmware_read", 0); }
    public static void firmwareRead(Context c, int what) { of(c).edit().putInt("firmware_read", what).apply(); }
    /** The first game folder, null when there is none (where "is a game folder set" is all a caller asks; the list is {@link #gameDirs}) */
    public static String gameDir(Context c) {
        List<String> l = gameDirs(c);
        return l.isEmpty() ? null : l.get(0);
    }

    /**
     * The game folders (issue #546: several, on the phone and an SD card). The first stays in "game_dir", where the app kept its one game folder before, so an
     * install that had one has it here as the first, and the others follow in "game_dirs_extra". The same way as the build folders (buildDirs)
     */
    public static List<String> gameDirs(Context c) {
        return dev.peanuts.folders.FolderList.read(java.util.Collections.singletonList(of(c).getString("game_dir", null)), extra(c, "game_dirs_extra"));
    }
    public static void gameDirs(Context c, List<String> dirs) { list(c, new String[] {"game_dir"}, "game_dirs_extra", dirs); }

    /**
     * The folders with updates and DLC (one kind since issue #546: the scan tells an update from a DLC by what the file holds, never by its folder). The update
     * folder and the DLC folder an older version kept ("update_dir", "dlc_dir") are the first two; added ones follow in "addon_dirs_extra". A change keeps the
     * first in "update_dir" and the second in "dlc_dir", where 0.1.8 and older read them, so going back to one finds both folders again
     */
    public static List<String> addonDirs(Context c) {
        SharedPreferences p = of(c);
        return dev.peanuts.folders.FolderList.read(java.util.Arrays.asList(p.getString("update_dir", null), p.getString("dlc_dir", null)), extra(c, "addon_dirs_extra"));
    }
    public static void addonDirs(Context c, List<String> dirs) { list(c, new String[] {"update_dir", "dlc_dir"}, "addon_dirs_extra", dirs); }

    /** The folders with a frontend's scraped pictures (FolderKinds.MEDIA, GamePictures.sync), the first searched first */
    public static List<String> mediaDirs(Context c) { return dev.peanuts.folders.FolderList.read(java.util.Collections.emptyList(), extra(c, "media_dirs")); }
    public static void mediaDirs(Context c, List<String> dirs) { list(c, new String[0], "media_dirs", dirs); }

    /** A JSON list of paths in key ("[]" when none or unreadable) */
    private static List<String> extra(Context c, String key) {
        List<String> out = new ArrayList<>();
        try {
            JSONArray a = new JSONArray(of(c).getString(key, "[]"));
            for (int i = 0; i < a.length(); i++) { String d = a.optString(i, ""); if (!d.isEmpty()) out.add(d); }
        } catch (org.json.JSONException ignored) { /* the first folder still works */ }
        return out;
    }

    /**
     * A folder list kept as its first folders in singles (the keys an older version kept one folder each in, in their order: an older version going back
     * still finds them) and the others in extraKey. A key with no folder left for it is removed
     */
    private static void list(Context c, String[] singles, String extraKey, List<String> dirs) {
        SharedPreferences.Editor e = of(c).edit();
        for (int i = 0; i < singles.length; i++) {
            if (i < dirs.size()) e.putString(singles[i], dirs.get(i)); else e.remove(singles[i]);
        }
        JSONArray extra = new JSONArray();
        for (int i = singles.length; i < dirs.size(); i++) extra.put(dirs.get(i));
        if (extra.length() == 0) e.remove(extraKey); else e.putString(extraKey, extra.toString());
        e.apply();
    }

    /** The game folder an import of this game file writes its .nup into when no build folder is set: the game folder that holds it, else the first; null without one */
    public static File homeFor(Context c, File gameFile) {
        return dev.peanuts.folders.FolderList.home(gameDirs(c), gameFile == null ? null : gameFile.getAbsolutePath());
    }

    /** Settings › Library › Space › Load NSP / XCI directly: false (default in 0.1.10) = import to .nup; true = build and play uncompressed NSP/XCI directly without a .nup copy */
    public static boolean directNsp(Context c) { return of(c).getBoolean("direct_nsp", false); }
    public static void directNsp(Context c, boolean on) { of(c).edit().putBoolean("direct_nsp", on).apply(); }

    /** Settings › Library › Build folder: null (default) = beside the game, today's behaviour. A folder the user picked, on the phone or an SD card,
     *  to keep every build organized by title ID instead (one folder per game, nothing loose at its top level): {@code <build folder>/<title ID>/}. */
    public static String buildDir(Context c) { return of(c).getString("build_dir", null); }
    /** The default remains in the original build_dir preference. Other folders follow in the order added. */
    public static List<String> buildDirs(Context c) {
        SharedPreferences prefs = of(c);
        List<String> dirs = new ArrayList<>();
        String first = prefs.getString("build_dir", null);
        if (first != null && !first.isEmpty()) dirs.add(first);
        try {
            JSONArray extra = new JSONArray(prefs.getString("build_dirs_extra", "[]"));
            for (int i = 0; i < extra.length(); i++) {
                String dir = extra.optString(i, "");
                if (!dir.isEmpty() && !dirs.contains(dir)) dirs.add(dir);
            }
        } catch (org.json.JSONException ignored) { /* the saved default still works */ }
        return dirs;
    }

    public static void buildDirs(Context c, List<String> dirs) {
        SharedPreferences.Editor e = of(c).edit();
        if (dirs.isEmpty()) e.remove("build_dir"); else e.putString("build_dir", dirs.get(0));
        JSONArray extra = new JSONArray();
        for (int i = 1; i < dirs.size(); i++) extra.put(dirs.get(i));
        e.putString("build_dirs_extra", extra.toString()).apply();
    }

    /** Settings › Library's Frontend folder (FolderKinds.FRONTEND): null (default) = off. A folder the user picked, where every game ready to play gets its
     *  entry for frontends (dev.peanuts.launch.FrontendFolder) */
    public static String frontendDir(Context c) { return of(c).getString("frontend_dir", null); }
    public static void frontendDir(Context c, String p) { put(c, "frontend_dir", p); }
    /** Folders that were the Frontend folder and still hold the app's entries (turned off or swapped while they could not be cleared): cleared on a later run */
    public static List<String> frontendClear(Context c) {
        List<String> out = new ArrayList<>();
        for (String p : of(c).getString("frontend_clear", "").split("\n")) if (!p.isEmpty() && !out.contains(p)) out.add(p);
        return out;
    }
    public static void frontendClear(Context c, List<String> dirs) { put(c, "frontend_clear", android.text.TextUtils.join("\n", dirs)); }

    public static String chosenBuildDir(Context c, String titleId) {
        String dir = of(c).getString(key(titleId, "build_dir"), null);
        return dir != null && buildDirs(c).contains(dir) ? dir : null;
    }
    public static void chosenBuildDir(Context c, String titleId, String dir) { put(c, key(titleId, "build_dir"), dir); }

    private static final java.util.regex.Pattern TITLE_ID = java.util.regex.Pattern.compile("[0-9A-Fa-f]{16}");

    /** Whether titleId is the 16 hex digits a build folder's own subfolder is named after: a build folder's top level only ever gets one of these, never a
     *  loose file or a folder named after anything else. */
    public static boolean validTitleId(String titleId) { return titleId != null && TITLE_ID.matcher(titleId).matches(); }

    /** {@code <build folder>/<title ID>}, when a build folder is set and titleId passes {@link #validTitleId}; null otherwise, so a caller falls back to
     *  today's places (beside the game, the app's own storage). */
    public static File buildGameDir(Context c, String titleId) {
        return buildGameDir(buildDir(c), titleId);
    }

    public static File buildGameDir(String root, String titleId) {
        if (root == null || root.isEmpty() || !validTitleId(titleId)) return null;
        return new File(root, titleId.toUpperCase(Locale.ROOT));
    }

    public static List<File> buildGameDirs(Context c, String titleId) {
        List<File> out = new ArrayList<>();
        if (validTitleId(titleId)) for (String root : buildDirs(c)) out.add(buildGameDir(root, titleId));
        return out;
    }

    /** {@code <build folder>/<title ID>/pack}: where a NEW build's pack goes when a build folder is set (AppStorage.pack still prefers an existing pack
     *  already in the app's own storage, so a build made before the folder was set keeps working from there). null without a build folder, or an invalid titleId. */
    public static File buildPackDir(Context c, String titleId) {
        java.util.regex.Matcher m = VARIANT_ID.matcher(titleId == null ? "" : titleId);
        if (m.matches()) {   // a build with code mods (ModStore.variantId) stays inside its game's folder: <title ID>/mod-<hash>/pack
            File g = buildGameDir(c, m.group(1));
            return g == null ? null : new File(g, "mod-" + m.group(2).toLowerCase(Locale.ROOT) + "/pack");
        }
        File g = buildGameDir(c, titleId);
        return g == null ? null : new File(g, "pack");
    }

    private static final java.util.regex.Pattern VARIANT_ID = java.util.regex.Pattern.compile("([0-9A-Fa-f]{16})-mod-([0-9A-Fa-f]+)");

    /** Settings › Library's Saves folder (FolderKinds.SAVES, issue #1270): null (default) = each game's save in the app's own storage. Set: each game's save
     *  is {@code <folder>/<TITLE ID>} (its device save and other users' saves beside it), where a sync app such as Syncthing can reach them. A game with its own
     *  save folder picked in Folders keeps that one. A save already in the app's storage plays from there until it is copied in (AppStorage.save,
     *  AppStorage.defaultSaveDir, dev.nxnative.android.DefaultSaves) */
    public static String saveDir(Context c) { return of(c).getString("save_dir", null); }
    public static void saveDir(Context c, String dir) { of(c).edit().putString("save_dir", dir).commit(); }   // commit: the game's own process reads it next

    /** Settings › Library › Builds, both off by default: a new build of the queue starts only while the phone charges, or only at night (BuildQueue.night).
     *  The game that builds goes on either way (BuildService.waitFor) */
    public static boolean buildOnlyCharging(Context c) { return of(c).getBoolean("build_only_charging", false); }
    public static void buildOnlyCharging(Context c, boolean on) { of(c).edit().putBoolean("build_only_charging", on).apply(); }
    public static boolean buildOvernight(Context c) { return of(c).getBoolean("build_overnight", false); }
    public static void buildOvernight(Context c, boolean on) { of(c).edit().putBoolean("build_overnight", on).apply(); }

    public static boolean setupDone(Context c) { return of(c).getBoolean("setup_done", false); }
    public static void setupDone(Context c, boolean on) { of(c).edit().putBoolean("setup_done", on).apply(); }

    /** The first-run setup's step that shows (dev.peanuts.setup.SetupSteps.Step.key), kept while the setup is open; null: none yet */
    public static String setupStep(Context c) { return of(c).getString("setup_step", null); }
    public static void setupStep(Context c, String key) { put(c, "setup_step", key); }
    /** The furthest step the player has reached in the setup (its key): the peanut cracks only for a step reached; null: the welcome */
    public static String setupFurthest(Context c) { return of(c).getString("setup_furthest", null); }
    public static void setupFurthest(Context c, String key) { put(c, "setup_furthest", key); }
    /** What the player left in the setup: "keys_later", "firmware_later", "addons_skipped" */
    public static boolean setupMark(Context c, String what) { return of(c).getBoolean("setup_" + what, false); }
    public static void setupMark(Context c, String what, boolean on) { of(c).edit().putBoolean("setup_" + what, on).apply(); }
    /** The setup is over: its step and marks go */
    public static void setupClear(Context c) {
        of(c).edit().remove("setup_step").remove("setup_furthest").remove("setup_keys_later").remove("setup_firmware_later").remove("setup_addons_skipped").apply();
    }

    /** Off by default: dev.peanuts.Companion only shows the chains/scan developer readout on the second display (instead of leaving it free) when this is on -
     * a long press on Settings › Screens › Companions toggles it (LibrarySettings). A title with no companion package normally gets no second-screen window at
     * all, so the AYN Thor's own launcher stays on Screen-2, exactly as without Peanuts. */
    public static boolean developerReadout(Context c) { return of(c).getBoolean("developer_readout", false); }
    public static void developerReadout(Context c, boolean on) { of(c).edit().putBoolean("developer_readout", on).apply(); }

    /** Settings › Screens › Match main screen brightness (CompanionPage), off by default: off, Android lights each screen as its own settings say (#1666);
     *  on, the companion's screen follows the main screen's brightness slider */
    public static boolean companionBrightness(Context c) { return of(c).getBoolean("companion_brightness", false); }
    public static void companionBrightness(Context c, boolean on) { of(c).edit().putBoolean("companion_brightness", on).apply(); }

    /** Settings > Library > Bottom screen, on by default */
    public static boolean bottomScreen(Context c) { return of(c).getBoolean("bottom_screen", true); }
    public static void bottomScreen(Context c, boolean on) { of(c).edit().putBoolean("bottom_screen", on).apply(); }
    /** Settings > Library > Games without a companion: Peanuts' page (live stats or the cover) stays on the second display, on by default. A tap on another
     *  app's screen there (the AYN Thor's launcher) made that app the top one and moved the game's process from Android's top-app group to foreground, where the
     *  Thor's scheduler kept its threads on the small cores (94-97 % of their running time, measured 2026-11-24); a tap on Peanuts' page keeps the game the top
     *  app (the page is a window of the game's process). Off before: a player's own choice stays */
    public static boolean bottomScreenInGames(Context c) { return of(c).getBoolean("bottom_screen_games", true); }
    public static void bottomScreenInGames(Context c, boolean on) {
        SharedPreferences.Editor e = of(c).edit().putBoolean("bottom_screen_games", on);
        if (on && !of(c).contains("bottom_screen_games_page")) e.putString("bottom_screen_games_page", GAMES_STATS);   // turned on now: the stats page, not the upgrade's cover
        e.apply();
    }
    /** What those games show there: their live stats (dev.peanuts.ui.StatsView, the default) or their cover */
    public static final String GAMES_STATS = "stats", GAMES_COVER = "cover";
    /** A player who had "Games without a companion" on before the stats page existed keeps the cover they had; turning it on later starts on the stats page */
    public static String bottomScreenGamesPage(Context c) {
        SharedPreferences p = of(c);
        if (!p.contains("bottom_screen_games_page") && p.getBoolean("bottom_screen_games", false)) { p.edit().putString("bottom_screen_games_page", GAMES_COVER).apply(); return GAMES_COVER; }
        return GAMES_COVER.equals(p.getString("bottom_screen_games_page", GAMES_STATS)) ? GAMES_COVER : GAMES_STATS;
    }
    public static void bottomScreenGamesPage(Context c, String page) { of(c).edit().putString("bottom_screen_games_page", page).apply(); }
    /** A black bottom screen while the game runs (the quick menu's Peanuts tab only: one game's own choice, never the default above) */
    public static final String GAMES_OFF = "off";
    /** The page the running game shows there: its own (the quick menu's Peanuts tab, in the game's prefs file, which its process writes), else the default above */
    public static String gamePage(Context c, String titleId) {
        String p = c.getSharedPreferences("peanuts_panel", Context.MODE_PRIVATE).getString("page_" + titleId, null);
        return GAMES_STATS.equals(p) || GAMES_COVER.equals(p) || GAMES_OFF.equals(p) ? p : bottomScreenGamesPage(c);
    }
    public static void gamePage(Context c, String titleId, String page) { c.getSharedPreferences("peanuts_panel", Context.MODE_PRIVATE).edit().putString("page_" + titleId, page).apply(); }
    /** The stats page's items (dev.peanuts.ui.StatsConfig.format; null: never set, every item) and its burn-in guards (StatsConfig.GUARDS, all on by default), for every game */
    public static String statsShown(Context c) { statsMigrate(c); return of(c).getString("stats_shown", null); }
    public static void statsShown(Context c, String items) { of(c).edit().putString("stats_shown", items).apply(); }
    public static boolean statsGuard(Context c, String guard) { statsMigrate(c); return of(c).getBoolean("stats_guard_" + guard, true); }   // all on by default: the AMOLED page is black, a stored grey choice stays grey
    public static void statsGuard(Context c, String guard, boolean on) { of(c).edit().putBoolean("stats_guard_" + guard, on).apply(); }
    /** Once, for the stats page's choices from before "Fewer settings": a stored Normal or hand-picked set becomes Simple when it holds only Simple's items, Full otherwise;
     *  Black after 30 min on keeps the idle dim (its replacement, on by default) */
    private static void statsMigrate(Context c) {
        SharedPreferences p = of(c);
        if (p.getBoolean("stats_migrated", false)) return;
        SharedPreferences.Editor e = p.edit().putBoolean("stats_migrated", true);
        String s = StatsConfig.migrateShown(p.getString("stats_shown", null));
        if (s != null) e.putString("stats_shown", s);
        if (p.getBoolean("stats_guard_auto_off", false)) e.putBoolean("stats_guard_auto_dim", true);
        e.apply();
    }
    /** The stats page's graph opens live (true) or on the last 30 s (false, default); a tap on it still switches */
    public static boolean statsGraphLive(Context c) { return of(c).getBoolean("stats_graph_live", false); }
    public static void statsGraphLive(Context c, boolean on) { of(c).edit().putBoolean("stats_graph_live", on).apply(); }
    /** The stats page's brightness, 30..100 % (default 100): a black veil over the page, the system brightness and the top screen untouched */
    public static int statsBrightness(Context c) { return Math.max(30, Math.min(100, of(c).getInt("stats_brightness", 100))); }
    public static void statsBrightness(Context c, int pct) { of(c).edit().putInt("stats_brightness", pct).apply(); }

    /** Settings > Library > Haptics: false (default) = the launcher's haptics follow the system's touch feedback setting, true = none at all */
    public static boolean hapticsOff(Context c) { return of(c).getBoolean("haptics_off", false); }
    public static void hapticsOff(Context c, boolean off) { of(c).edit().putBoolean("haptics_off", off).apply(); }
    /** Settings > Library > Motion: false (default) = the launcher's animations follow the system's animator scale, true = fades and the progress fill only */
    /** Settings › App › Look › Theme (dev.peanuts.ui.Themes): the theme's key, "classic" when none was chosen */
    public static String theme(Context c) { return of(c).getString("theme", "classic"); }
    public static void theme(Context c, String key) { of(c).edit().putString("theme", key).commit(); }
    /** Game options › Pictures (dev.peanuts.ui.GamePictures): the game a picture is being picked for, so a pick survives Android making the app anew */
    public static String pictureFor(Context c) { return of(c).getString("picture_for", null); }
    public static void pictureFor(Context c, String titleId) { of(c).edit().putString("picture_for", titleId).apply(); }

    public static boolean motionReduced(Context c) { return of(c).getBoolean("motion_reduced", false); }
    /** Settings › App › Look › Theme › Glass (dev.peanuts.ui.ThemeParts): the panels of every theme with a background as clear glass. Off by default */
    public static boolean glassPanels(Context c) { return of(c).getBoolean("glass_panels", false); }
    /** Whether the player set Glass themselves (choosing Lens turns it on until then) */
    public static boolean glassPanelsSet(Context c) { return of(c).contains("glass_panels"); }
    public static void glassPanels(Context c, boolean on) { of(c).edit().putBoolean("glass_panels", on).commit(); }
    public static void motionReduced(Context c, boolean on) { of(c).edit().putBoolean("motion_reduced", on).apply(); }
    /** Settings > App > Extras > Smooth Experience (dev.peanuts.smooth.Smooth): the switch and each of its items (SmoothItems), on by default (SmoothItems.ON_BY_DEFAULT).
     *  commit, not apply: the game's process reads them at its start, which may come right after the change */
    public static boolean smooth(Context c) { return of(c).getBoolean("smooth", dev.peanuts.smooth.SmoothItems.ON_BY_DEFAULT); }
    public static void smooth(Context c, boolean on) { of(c).edit().putBoolean("smooth", on).commit(); }
    public static boolean smoothItem(Context c, String key) { return of(c).getBoolean("smooth_" + key, dev.peanuts.smooth.SmoothItems.PART_ON_BY_DEFAULT); }
    public static void smoothItem(Context c, String key, boolean on) { of(c).edit().putBoolean("smooth_" + key, on).commit(); }
    /** Settings > App > Extras > Play with other apps' sound (GameActivity.hostSetup, dev.nxnative.android.AudioFocus; #819): false (default) = a game asks for the
     *  audio focus as before, so starting it pauses music or a video; true = no focus, the game plays beside them and only a phone call interrupts its sound.
     *  commit, not apply: the game's process reads it at its start */
    public static boolean mixAudio(Context c) { return of(c).getBoolean("mix_audio", false); }
    public static void mixAudio(Context c, boolean on) { of(c).edit().putBoolean("mix_audio", on).commit(); }
    /** Settings > Library > Swap screens: false (default) = the game on the built-in screen and the companion on the other display, true = the other way round
     *  (a clip-on top screen that Android lists as the external display, GitHub issue #131). dev.peanuts.Screens applies it */
    public static boolean swapScreens(Context c) { return of(c).getBoolean("swap_screens", false); }
    public static void swapScreens(Context c, boolean on) { of(c).edit().putBoolean("swap_screens", on).apply(); }
    /** Home's Sort: "last" (default: last played, then A–Z), "az", "added" (newest game file first) or "time" (most play time first) */
    public static String librarySort(Context c) { return of(c).getString("library_sort", "last"); }
    public static void librarySort(Context c, String mode) { of(c).edit().putString("library_sort", mode).apply(); }
    /** Home's Sort: true (default) = Ready, Build needed and Not supported yet stay apart in All, the order applies inside each; false = one list */
    public static boolean librarySortGrouped(Context c) { return of(c).getBoolean("library_sort_grouped", true); }
    public static void librarySortGrouped(Context c, boolean on) { of(c).edit().putBoolean("library_sort_grouped", on).apply(); }
    /** Home's view (the View button, Settings › App › Look › Home view): "grid" (default), "row", "compact", "carousel" or "covers" (dev.peanuts.ui.HomeViews) */
    public static String homeView(Context c) { return of(c).getString("home_view", "grid"); }
    public static void homeView(Context c, String key) { of(c).edit().putString("home_view", key).apply(); }

    /** Columns a pinch added to (or took from) a view's grid, by view key (Grid, Covers) */
    public static int homeZoom(Context c, String view) { return of(c).getInt("home_zoom_" + view, 0); }
    public static void homeZoom(Context c, String view, int d) { of(c).edit().putInt("home_zoom_" + view, d).apply(); }

    /** Settings › TV and monitors (dev.peanuts.Screens, #358): true a game plays on a connected TV or monitor; false (the default) the system decides what the TV
     *  shows (Android mirrors the screen, a handheld's firmware may turn its own screens off), and Peanuts only keeps its pages off the TV */
    public static boolean tvPlay(Context c) { return of(c).getBoolean("tv_play", false); }
    public static void tvPlay(Context c, boolean on) { of(c).edit().putBoolean("tv_play", on).apply(); }
    /** Settings › Screens › Companion on a TV (#1087): while a game plays on the device, its companion goes to a connected TV or monitor. Play on the TV
     *  ({@link #tvPlay}) comes first: with it on, the game goes to the TV and the companion stays on the device */
    public static boolean tvCompanion(Context c) { return of(c).getBoolean("tv_companion", false); }
    public static void tvCompanion(Context c, boolean on) { of(c).edit().putBoolean("tv_companion", on).apply(); }

    /** Settings › Screens › Companion beside the game (CompanionBeside, #1013): on a device with one screen, with a controller connected, the companion shows
     *  beside the game. On by default */
    public static boolean beside(Context c) { return of(c).getBoolean("companion_beside", true); }
    public static void beside(Context c, boolean on) { of(c).edit().putBoolean("companion_beside", on).apply(); }

    /** A game's own arrangement beside its companion for one screen shape (Arrange screens; BesideLayout.save), null: the automatic one. In a file of its own,
     *  which only the game's process (:game) writes: kept in "peanuts", the launcher's copy of that file put its old contents back over it at its next write
     *  (as Prefs.open explains for the launcher's file). Read again when it changed on disk, and written with commit(), so Stop cannot drop it */
    public static String besideLayout(Context c, String titleId, String shape) { return besidePrefs(c).getString(key(titleId, shape), null); }
    public static void besideLayout(Context c, String titleId, String shape, String layout) {
        SharedPreferences.Editor e = besidePrefs(c).edit();
        if (layout == null) e.remove(key(titleId, shape)); else e.putString(key(titleId, shape), layout);
        e.commit();
    }
    @SuppressWarnings("deprecation")
    private static SharedPreferences besidePrefs(Context c) { return c.getSharedPreferences("peanuts_beside", Context.MODE_MULTI_PROCESS); }

    /** The roots the library scans: the game folders first, then the update and DLC folders, then the build folders (walked the same two levels deep, so their
     *  {@code <title ID>/<name>.nup} entries are found); a folder in two lists once */
    public static List<File> roots(Context c) {
        List<String> all = new ArrayList<>(gameDirs(c));
        all.addAll(addonDirs(c));
        all.addAll(buildDirs(c));
        List<File> out = new ArrayList<>();
        for (String p : dev.peanuts.folders.FolderList.read(all, null)) out.add(new File(p));
        return out;
    }

    // ---- Per title (the game sheet's choices) ----

    private static String key(String titleId, String what) { return "t." + titleId.toUpperCase(Locale.ROOT) + "." + what; }

    /** The update file the user chose for a title (null: the newest found) */
    /** When Home first saw the game (dev.peanuts.ui.LibrarySort.firstSeen; Sort's Recently added), 0 before that */
    public static long firstSeen(Context c, String titleId) { return of(c).getLong(key(titleId, "first_seen"), 0); }
    /** Keeps first-seen times by title ID, in one write */
    public static void firstSeen(Context c, java.util.Map<String, Long> seen) {
        SharedPreferences.Editor e = of(c).edit();
        for (java.util.Map.Entry<String, Long> s : seen.entrySet()) e.putLong(key(s.getKey(), "first_seen"), s.getValue());
        e.apply();
    }
    public static String chosenUpdate(Context c, String titleId) { return of(c).getString(key(titleId, "update"), null); }
    public static void chosenUpdate(Context c, String titleId, String path) { put(c, key(titleId, "update"), path); }
    /** The version of the update the user chose for a title (issue #867): dev.peanuts.build.FileChoice.ANY nothing chosen (the newest found), NONE no update */
    public static long takeUpdate(Context c, String titleId) { return of(c).getLong(key(titleId, "update_version"), dev.peanuts.build.FileChoice.ANY); }
    public static void takeUpdate(Context c, String titleId, long version) {
        SharedPreferences.Editor e = of(c).edit();
        if (version < 0) e.remove(key(titleId, "update_version")); else e.putLong(key(titleId, "update_version"), version);
        e.apply();
    }
    /** The title IDs of the DLC the user left out of a title's build (issue #867) */
    public static List<String> skipDlc(Context c, String titleId) { return strings(c, key(titleId, "dlc_out")); }
    public static void skipDlc(Context c, String titleId, List<String> ids) { of(c).edit().putString(key(titleId, "dlc_out"), new JSONArray(ids).toString()).apply(); }

    /** The newer update and add-ons found beside a built game that the player answered "Not now" for (dev.peanuts.build.UpdateFound.Found.key): those ask no more */
    public static String foundSeen(Context c, String titleId) { return of(c).getString(key(titleId, "found_seen"), ""); }
    public static void foundSeen(Context c, String titleId, String found) { put(c, key(titleId, "found_seen"), found); }

    /** The DLC files the user added by hand for a title (beside the ones the scan matched) */
    public static List<String> chosenDlc(Context c, String titleId) { return strings(c, key(titleId, "dlc")); }
    private static List<String> strings(Context c, String key) {
        List<String> out = new ArrayList<>();
        try {
            JSONArray a = new JSONArray(of(c).getString(key, "[]"));
            for (int i = 0; i < a.length(); i++) out.add(a.getString(i));
        } catch (org.json.JSONException e) { /* an unreadable list is an empty one */ }
        return out;
    }
    public static void chosenDlc(Context c, String titleId, List<String> paths) {
        JSONArray a = new JSONArray();
        for (String p : paths) a.put(p);
        of(c).edit().putString(key(titleId, "dlc"), a.toString()).apply();
    }

    /** The companion package the user wants installed for a title (null: none chosen) */
    public static String companion(Context c, String titleId) { return of(c).getString(key(titleId, "companion"), null); }
    public static void companion(Context c, String titleId, String packageName) { put(c, key(titleId, "companion"), packageName); }

    /** "Install the companion after the build" (the sheet's checkbox; on by default when the catalog has one: a second screen, a TV or the in-game menu shows it) */
    public static boolean installCompanion(Context c, String titleId) {   // not chosen: on with a second display only, so a phone downloads no companion it did not ask for
        String k = key(titleId, "install_companion");
        return of(c).contains(k) ? of(c).getBoolean(k, true) : Companion.hasSecondDisplay(c);
    }
    public static void installCompanion(Context c, String titleId, boolean on) { of(c).edit().putBoolean(key(titleId, "install_companion"), on).apply(); }

    /**
     * The game sheet's Import pack… while the system picker is open (dev.peanuts.pack.FirstImport.Pick's text; dev.peanuts.ui.PackImportUi): Android may end the
     * process meanwhile, and the picker's answer then comes to a new one. null when no picker of it is open
     */
    public static String packImportPick(Context c) { return of(c).getString("pack_import_pick", null); }
    public static void packImportPick(Context c, String pick) { put(c, "pack_import_pick", pick); }
    /** A game's Mods &amp; Cheats › Show in the game: its Mods tab in the in-game panel (SPEC-mod-menu.md, Package C); on by default */
    public static boolean modsTab(Context c, String titleId) { return of(c).getBoolean(key(titleId, "mods_tab"), true); }
    public static void modsTab(Context c, String titleId, boolean on) { of(c).edit().putBoolean(key(titleId, "mods_tab"), on).apply(); }

    /** Settings › App › Build kits (dev.peanuts.build.KitsAhead): "mine" keeps the kits of the library's games on the phone (the default), "all" every game's,
     *  "build" downloads a game's kit only when it is built */
    public static String kitsAhead(Context c) { String m = of(c).getString("kits_ahead", "mine"); return m.equals("all") || m.equals("build") ? m : "mine"; }
    public static void kitsAhead(Context c, String mode) { of(c).edit().putString("kits_ahead", mode).apply(); }
    /** The day (days since 1970) the player last tapped Play now on a game's cover question about a newer build kit: it asks again the next day */
    public static long kitFixSeen(Context c, String titleId) { return of(c).getLong(key(titleId, "kit_fix_seen"), -1); }
    public static void kitFixSeen(Context c, String titleId, long day) { of(c).edit().putLong(key(titleId, "kit_fix_seen"), day).apply(); }
    /** Settings › App › Build kits › Use mobile data: ready ahead also without Wi-Fi; off by default */
    public static boolean kitsMobile(Context c) { return of(c).getBoolean("kits_mobile", false); }
    public static void kitsMobile(Context c, boolean on) { of(c).edit().putBoolean("kits_mobile", on).apply(); }

    /** Settings › App › Beta updates: the update check offers pre-releases too (dev.nxnative.android.UpdateCheck.pick); off by default */
    public static boolean betaUpdates(Context c) { return of(c).getBoolean("beta_updates", false); }
    public static void betaUpdates(Context c, boolean on) { of(c).edit().putBoolean("beta_updates", on).apply(); }

    /** Settings › App › Mods tab: the in-game panel's Mods tab for every game; on by default */
    public static boolean modsTabAll(Context c) { return of(c).getBoolean("mods_tab", true); }
    public static void modsTabAll(Context c, boolean on) { of(c).edit().putBoolean("mods_tab", on).apply(); }

    /** Settings › Controls › Controller › Quick menu button (dev.peanuts.ui.QuickButton): the key code of the player's own button for the in-game quick menu,
     *  0 none; the launcher writes it, the game's process reads it at its start */
    public static int quickKey(Context c) { return of(c).getInt("quick_key", 0); }
    public static void quickKey(Context c, int keyCode) { of(c).edit().putInt("quick_key", keyCode).apply(); }

    /** When a game looks for an amiibo (the quick menu's amiibo tab): Suggest one of mine (a card over the game), Only light up the tab, Place my last one
     *  at once. In the game's prefs file ("peanuts_panel"): only the game's process reads and writes it */
    public static final int AMIIBO_SUGGEST = 0, AMIIBO_LIGHT = 1, AMIIBO_AUTO = 2;
    public static int amiiboWhen(Context c) { int v = panel(c).getInt("amiibo_when", AMIIBO_SUGGEST); return v < 0 || v > 2 ? AMIIBO_SUGGEST : v; }
    public static void amiiboWhen(Context c, int v) { panel(c).edit().putInt("amiibo_when", v).apply(); }

    /**
     * The in-game menus' layout: two menus (the game menu at the left, the quick menu at the right), one menu at the right, or one menu on the bottom screen.
     * Picked once in the launcher's question (dev.peanuts.ui.LayoutChoice, kept in "peanuts", which the launcher writes) and changed later in the menu's own
     * settings (Layout, dev.nxnative.android.InGamePanel, kept in the game's prefs file, which its process writes): each with when, the newer one counts.
     * Two menus until one is picked
     */
    public static final int LAYOUT_TWO = 0, LAYOUT_RIGHT = 1, LAYOUT_BOTTOM = 2;
    private static SharedPreferences panel(Context c) { return c.getSharedPreferences("peanuts_panel", Context.MODE_PRIVATE); }
    public static int menuLayout(Context c) {
        SharedPreferences game = panel(c), launcher = of(c);
        boolean inGame = game.contains("menu_layout") && game.getLong("menu_layout_at", 0) >= launcher.getLong("menu_layout_pick_at", 0);
        int v = inGame ? game.getInt("menu_layout", LAYOUT_TWO) : launcher.getInt("menu_layout_pick", LAYOUT_TWO);
        return v == LAYOUT_RIGHT || v == LAYOUT_BOTTOM ? v : LAYOUT_TWO;
    }
    /** The menu's own settings (the game's process) */
    public static void menuLayout(Context c, int layout) { panel(c).edit().putInt("menu_layout", layout).putLong("menu_layout_at", System.currentTimeMillis()).apply(); }
    /** The launcher's question */
    public static void menuLayoutPick(Context c, int layout) {
        of(c).edit().putInt("menu_layout_pick", layout).putLong("menu_layout_pick_at", System.currentTimeMillis()).apply();
    }
    /** A layout was picked, in the launcher's question or in the menu's own settings: the question is not asked again */
    public static boolean menuLayoutPicked(Context c) { return of(c).contains("menu_layout_pick") || panel(c).contains("menu_layout"); }
    /** How often the launcher's question showed (LayoutChoice.TIMES at most: closed without a pick, once more at the next start) */
    public static int menuLayoutAsked(Context c) { return of(c).getInt("menu_layout_asked", 0); }
    public static void menuLayoutAsked(Context c, int times) { of(c).edit().putInt("menu_layout_asked", times).apply(); }

    /** The in-game panel's tab shown last (its name), so it opens there again; "" none yet. In a file of its own: the game's process writes it, and the launcher's
     *  process, which keeps "peanuts" in memory, would write its older copy back over it */
    public static String panelTab(Context c) { return c.getSharedPreferences("peanuts_panel", Context.MODE_PRIVATE).getString("tab", ""); }
    public static void panelTab(Context c, String name) {
        SharedPreferences p = c.getSharedPreferences("peanuts_panel", Context.MODE_PRIVATE);
        if (!name.equals(p.getString("tab", ""))) p.edit().putString("tab", name).apply();
    }

    // (Removed: a dead, unread duplicate of the "second screen physical/off" pref - dev.peanuts.settings.CompanionSection.secondScreen() is the one
    // Companion.java actually reads, in its own SharedPreferences file ("peanuts", MODE_MULTI_PROCESS).)

    private static void put(Context c, String k, String v) {
        SharedPreferences.Editor e = of(c).edit();
        if (v == null || v.isEmpty()) e.remove(k); else e.putString(k, v);
        e.apply();
    }
}
