package dev.nxnative.android;

import android.content.Context;   // PEANUTS: the page of a game without a build (openBuild)
import android.widget.LinearLayout;

import java.io.File;

/**
 * Peanuts-owned, in upstream's package (as CheatsBridge.java): a game's page in areas (dev.peanuts.ui.GamePage). Upstream's GameSettings and
 * MainActivity.gameTab still build every row, its value, its dialog and its switch; this builds the page once off the page (one column with every
 * section, Advanced too) and the Saves and Storage tabs when their area shows, and hands their views to GamePage, which lays them out in areas. The
 * hooks: GameSettings.build's first line ({@link #build}), its wide line and its sections line ({@link #harvesting}), stepTab ({@link #step}) and
 * openOn ({@link #at}). PEANUTS: a game the library found that has no build yet is in no list of upstream's: its page is made for it here
 * ({@link #openBuild}) with the areas it can have before its first build (Build, Files, Help) and none of upstream's rows.
 */
public final class GamePagePort {
    private GamePagePort() {}

    private static boolean harvesting;   // upstream's page is being built off the page for its rows: the hooks stand aside

    /** GameSettings.build's wide line (PEANUTS hook): while its rows are taken, upstream builds its narrow column, where every section is in the page */
    static boolean harvesting() { return harvesting; }

    /** GameSettings.build's first line (PEANUTS hook): the page in areas into content, true; false where GamePage is not used (upstream's page builds) */
    static boolean build(MainActivity a, LinearLayout content, Game g, Runnable again, Runnable close) {
        if (harvesting || !dev.peanuts.ui.GamePage.used(a)) return false;
        boolean listed = listed(a, g);   // PEANUTS: the Build area of a game without a build
        if (!listed) {   // a game without a build: its own page, until the build lists it (then upstream's page, with every area)
            Game now = byTitle(a, g.titleId);
            if (now != null) { content.post(() -> a.gameSettings(now)); return true; }   // (posted: this is inside the page's own build)
            scanned(a, content, g, again, close);
            return true;
        }
        dev.peanuts.ui.GamePage.Facts f = new dev.peanuts.ui.GamePage.Facts();
        f.titleId = g.titleId;
        f.name = g.name;
        f.gameDir = g.gameDir;
        f.packDir = g.packDir;
        f.missing = Profile.missing(g.titleId, g.name);
        f.again = again;
        f.close = close;
        f.top = a::gameSettingsTop;
        if (f.missing == null) f.play = () -> a.launch(g);
        f.edition = Edition.offered(g) && Edition.on(a, g.titleId);
        f.built = g.packDir != null && new File(g.packDir, "pack.tsv").isFile();
        if (f.missing == null) {
            java.util.List<Recommend.State> st = Prefs.recStates(a, g.titleId);
            if (Recommend.line(st, (s, v) -> Prefs.recCardName(a, g.titleId, s, v)) != null) f.recommended = Recommend.changedCount(st) == 0;
        }
        f.savesLine = UserSaves.several(a, g) ? UserSaves.saveOf(a, g, "save").replace(" of " + g.name, "") : null;
        f.meta = done -> GameMeta.loadControl(new File(g.gameDir), Edition.control(a, g), m -> done.meta(m.icon, m.version, m.publisher));
        f.sheet = dev.peanuts.ui.GameSheet.forPage(a, g.titleId, g.name);   // PEANUTS: its Build area
        String area = dev.peanuts.ui.GamePage.area(g.titleId);
        String was = tab();
        harvesting = true;
        try {
            if (f.missing == null) f.performance = off(a, g, GameSettings.PERFORMANCE, again, close);   // one build has every section's rows (the sections line's hook)
            if (dev.peanuts.ui.GamePage.SAVES_AREA.equals(area)) { f.saves = column(a); a.gameTab(f.saves, g, true); }
            if (dev.peanuts.ui.GamePage.storageWanted(area)) { f.storage = column(a); a.gameTab(f.storage, g, false); }
        } finally {
            harvesting = false;
            tab(was);
        }
        dev.peanuts.ui.GamePage.lay(a, content, f);
        return true;
    }

    // PEANUTS begin: a game without a build, the Builds page
    /** The page of a game the library found but that has no build yet: Build, Files and Help, none of upstream's rows (they need a game in its list) */
    private static void scanned(MainActivity a, LinearLayout content, Game g, Runnable again, Runnable close) {
        dev.peanuts.ui.GamePage.Facts f = new dev.peanuts.ui.GamePage.Facts();
        f.titleId = g.titleId;
        f.name = g.name;
        f.gameDir = g.gameDir;
        f.packDir = g.packDir;
        f.missing = Profile.missing(g.titleId, g.name);
        f.again = again;
        f.close = close;
        f.top = a::gameSettingsTop;
        f.scanned = true;
        f.built = false;
        f.sheet = dev.peanuts.ui.GameSheet.forPage(a, g.titleId, g.name);
        dev.peanuts.ui.GamePage.lay(a, content, f);
    }

    /** Whether the game is one of upstream's list (its page has upstream's rows) */
    private static boolean listed(MainActivity a, Game g) {
        for (Game x : Game.load(a)) if (x.gameDir.equals(g.gameDir) && !GameList.otherProgram(x.titleId, g.titleId, g.gameDir)) return true;   // not another game of a collection's .nup
        return false;
    }

    /** The games of upstream's list as {title ID, name, game folder, pack folder}, in its order, for a page outside MainActivity (dev.peanuts.mods.ModShareActivity) */
    public static java.util.List<String[]> games(Context c) {
        java.util.List<String[]> out = new java.util.ArrayList<>();
        for (Game g : Game.load(c)) out.add(new String[] {g.titleId, g.name, g.gameDir, g.packDir});
        return out;
    }

    private static Game byTitle(Context c, String titleId) {
        for (Game x : Game.load(c)) if (x.titleId.equalsIgnoreCase(titleId)) return x;
        return null;
    }

    /** The save folder the game's next start uses (Folders.save) and whether it was picked in Folders ("true" / "false"): the control interface's status file */
    public static String[] saveFolder(Context c, String titleId, String gameDir) {
        return new String[] {Folders.save(c, titleId, gameDir).getPath(), String.valueOf(Prefs.folder(c, "save_" + titleId) != null)};
    }

    /**
     * A game's page at its Build area (dev.peanuts.ui.GameSheet.open: a cover's tap on a game without a build, Update shaders, a stopped build's Open the game
     * page): the game in upstream's list, else a page made for the game the library found (its .nup, dump folder or base file as the game's folder until the
     * build lists it). Nothing when the library does not know the game
     */
    public static void openBuild(android.app.Activity act, String titleId) { open(act, titleId, dev.peanuts.ui.GameAreas.BUILD); }

    /** A game's page by its title ID, at an area (null: on its tiles): Settings › About › Games' Open game page opens a ready game on its tiles */
    public static void open(android.app.Activity act, String titleId, String area) {
        if (!(act instanceof MainActivity) || titleId == null) return;
        MainActivity a = (MainActivity) act;
        Game g = byTitle(a, titleId);
        if (g == null) {
            String[] t = dev.peanuts.ui.Library.scannedGame(titleId);   // {name, game file or folder}
            if (t == null) return;
            g = new Game(titleId.toUpperCase(java.util.Locale.ROOT), t[0], t[1], "");
        }
        dev.peanuts.ui.GamePage.openAt(area);
        dev.peanuts.ui.BottomScreen.page(a);   // off Home: the second screen explains the page, as from a held cover
        a.gameSettings(g);
    }

    /**
     * dev.peanuts.ui.BuildsPage: Home's place drawn again (the Builds page opened or closed there, or from a game's page or Settings). MainActivity's page and
     * build are its own (private): called as its Back and a rebuild would
     */
    public static void showHome(android.app.Activity act) {
        if (!(act instanceof MainActivity) || act.isFinishing() || act.isDestroyed()) return;
        try {
            java.lang.reflect.Method page = MainActivity.class.getDeclaredMethod("page", boolean.class);
            page.setAccessible(true);
            page.invoke(act, false);   // from Settings or a game's page: Home's place (nothing on Home)
            java.lang.reflect.Method build = MainActivity.class.getDeclaredMethod("build");
            build.setAccessible(true);
            build.invoke(act);
            java.lang.reflect.Field resumed = MainActivity.class.getDeclaredField("resumed");
            resumed.setAccessible(true);
            if (!resumed.getBoolean(act)) return;   // its onResume does it
            java.lang.reflect.Method views = MainActivity.class.getDeclaredMethod("onResumeViews");   // as after its own rebuilds: the file access card only when the access is missing
            views.setAccessible(true);
            views.invoke(act);
        } catch (ReflectiveOperationException | RuntimeException e) {
            android.util.Log.w("peanuts", "builds: Home's place was not drawn again: " + e);
        }
    }

    /** dev.peanuts.ui.BuildsPage's Settings: Settings at a section (SettingsPage.go: its name, or a group's); Back returns to the Builds page */
    public static void showSettings(android.app.Activity act, String section) {
        if (!(act instanceof MainActivity)) return;
        try {
            java.lang.reflect.Method page = MainActivity.class.getDeclaredMethod("page", boolean.class);
            page.setAccessible(true);
            page.invoke(act, true);
        } catch (ReflectiveOperationException | RuntimeException e) {
            android.util.Log.w("peanuts", "builds: Settings did not open: " + e);
            return;
        }
        if (section != null) act.getWindow().getDecorView().post(() -> dev.peanuts.ui.SettingsPage.go(act, section));
    }
    // PEANUTS end

    /** One of upstream's settings tabs, built off the page */
    private static LinearLayout off(MainActivity a, Game g, String t, Runnable again, Runnable close) {
        tab(t);
        LinearLayout c = column(a);
        GameSettings.build(a, c, g, again, close);
        return c;
    }

    private static LinearLayout column(MainActivity a) {
        LinearLayout c = new LinearLayout(a);
        c.setOrientation(LinearLayout.VERTICAL);
        return c;
    }

    /**
     * GameSettings.stepTab (PEANUTS hook, after Mods & Cheats' own): L1 / R1 on the page in areas: true when another area shows (the caller builds the
     * page again), false on the tiles (nothing to step); null where GamePage is not used (upstream's tabs step)
     */
    static Boolean step(Game g, int delta) { return dev.peanuts.ui.GamePage.step(g.titleId, delta); }

    /** GameSettings.openOn (Peanuts' line, #422): the page opens at the area of upstream's tab (Saves: a user's save in Settings › Users) */
    static void at(String upstreamTab) {
        dev.peanuts.ui.GamePage.openAt(GameSettings.SAVES.equals(upstreamTab) ? dev.peanuts.ui.GamePage.SAVES_AREA : GameSettings.STORAGE.equals(upstreamTab) ? "files" : null);
    }

    // GameSettings.tab is private: its tab is read and set here, as its own L1 / R1 would
    private static String tab() {
        try {
            java.lang.reflect.Field f = GameSettings.class.getDeclaredField("tab");
            f.setAccessible(true);
            return (String) f.get(null);
        } catch (ReflectiveOperationException e) {
            return GameSettings.PERFORMANCE;
        }
    }

    private static void tab(String t) {
        try {
            java.lang.reflect.Field f = GameSettings.class.getDeclaredField("tab");
            f.setAccessible(true);
            f.set(null, t);
        } catch (ReflectiveOperationException ignored) { /* the page builds what it has */ }
    }
}
