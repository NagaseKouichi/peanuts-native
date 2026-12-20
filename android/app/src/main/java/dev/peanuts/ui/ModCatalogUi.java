package dev.peanuts.ui;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.util.List;
import java.util.function.Consumer;

import dev.nxnative.android.R;
import dev.peanuts.build.ModKits;
import dev.peanuts.mods.ModCatalog;
import dev.peanuts.mods.ModSource;
import dev.peanuts.mods.PortInstall;

/**
 * Get mods (peanuts-docs/development/BUILD-KITS.md, "The catalogue"): the game's catalogue entries as a store, a page of its own in the game's Mods &amp; Cheats
 * (dev.peanuts.mods.CheatsPage), opened from the Mods section's row. Its cards show each mod with its makers, its site, how it plays here and Get; a card opens
 * the mod's own page (who made it, its license, where it comes from, every test). Get opens the mod's download page in the browser; the download comes back
 * through Add mod (dev.peanuts.mods.ModShareActivity), which writes beside the mod where it came from (ModCatalog.record). The app downloads no mod itself.
 */
public final class ModCatalogUi {
    private ModCatalogUi() {}

    /** A game as the store has it */
    private static final class Game {
        final String titleId, name, version, gameDir, packDir;
        final File modsDir;
        Game(String titleId, String name, String version, String gameDir, String packDir, File modsDir) {
            this.titleId = titleId; this.name = name; this.version = version; this.gameDir = gameDir; this.packDir = packDir; this.modsDir = modsDir;
        }
    }

    /** The catalogue's entries of a game, in the list's order */
    static List<ModCatalog.Entry> catalog(Activity a, String titleId) {
        List<ModCatalog.Entry> out = new java.util.ArrayList<>();
        for (ModCatalog.Entry e : ModCatalog.parse(ModKits.entries(a))) if (e.titleId.equalsIgnoreCase(titleId)) out.add(e);
        return out;
    }

    /** The Mods section's row Get mods, opening the store; null when the catalogue has no entry for the game */
    public static View row(Activity a, ModKitUi.Row row, String titleId, String gameName, String gameDir, String packDir, File modsDir, boolean enabled) {
        List<ModCatalog.Entry> all = catalog(a, titleId);
        if (all.isEmpty()) return null;
        View v = row.make(all.size() == 1 ? all.get(0).name + ", tested in Peanuts Native" : all.size() + " mods tested in Peanuts Native",
                Feel.row(x -> { if (!dev.peanuts.mods.CheatsPage.getMods()) Toasts.makeText(a, "Open the game's Mods & Cheats again to get mods.", Toast.LENGTH_LONG).show(); }));
        v.setEnabled(enabled);
        v.setAlpha(enabled ? 1f : 0.5f);
        return v;
    }

    /** The name of an entry of the game; null when the catalogue has none by that id */
    public static String name(Activity a, String titleId, String entryId) {
        if (entryId != null) for (ModCatalog.Entry e : catalog(a, titleId)) if (e.id.equals(entryId)) return e.name;
        return null;
    }

    /**
     * The store's page under its top (CheatsPage builds the top: Back and the title): the cards, or the page of one entry (entryId). show: a card tapped, its
     * entry's page shown. Main thread
     */
    public static void store(Activity a, LinearLayout content, String titleId, String gameName, String gameVersion, String gameDir, String packDir, File modsDir,
                             String entryId, Consumer<String> show) {
        Game g = new Game(titleId, gameName, gameVersion, gameDir, packDir, modsDir);
        List<ModCatalog.Entry> all = catalog(a, titleId);
        for (ModCatalog.Entry e : all) if (e.id.equals(entryId)) { entry(a, content, g, e); return; }
        PUi.add(content, note(a, "Each mod comes from its makers' own site. Peanuts Native hosts none of them, and tried each on a device with the versions it names."), 12);
        boolean wide = a.getResources().getConfiguration().screenWidthDp >= 720;
        LinearLayout pair = null;
        for (int i = 0; i < all.size(); i++) {
            View c = card(a, g, all.get(i), show);
            if (!wide || i % 2 == 0 && i == all.size() - 1) { PUi.add(content, c, 12); continue; }   // a card alone in its row takes the whole width
            if (i % 2 == 0) {
                pair = PUi.add(content, PUi.row(a), 12);
                pair.setGravity(Gravity.TOP);
                pair.setBaselineAligned(false);
            }
            LinearLayout.LayoutParams lp = PUi.weight();
            if (i % 2 == 1) lp.leftMargin = PUi.dp(a, 12);
            pair.addView(c, lp);
        }
    }

    /** A mod's card: its picture tile, name, makers and site, how it plays here, Get. A tap opens its page */
    private static View card(Activity a, Game g, ModCatalog.Entry e, Consumer<String> show) {
        LinearLayout card = PUi.card(a);
        card.setFocusable(true);
        card.setClickable(true);
        card.setOnClickListener(Feel.row(v -> show.accept(e.id)));
        LinearLayout top = PUi.add(card, PUi.row(a), 0);
        top.addView(PUi.tile(a, e.name, 56));
        LinearLayout col = column(a);
        col.setPadding(PUi.dp(a, 14), 0, PUi.dp(a, 10), 0);
        col.addView(PUi.text(a, e.name, 16, R.color.bn_text, 700));
        PUi.add(col, PUi.small(a, byLine(e)), 2);
        PUi.add(col, chips(a, g, e), 8, PUi.wrap());
        top.addView(col, PUi.weight());
        Button get = action(a, g, e);
        if (get != null) top.addView(get, PUi.wrap());
        return card;
    }

    /** A mod's own page: what the card says, then who made it, its license, where it comes from, and every test */
    private static void entry(Activity a, LinearLayout content, Game g, ModCatalog.Entry e) {
        LinearLayout card = PUi.add(content, PUi.card(a), 12);
        LinearLayout top = PUi.add(card, PUi.row(a), 0);
        top.addView(PUi.tile(a, e.name, 72));
        LinearLayout col = column(a);
        col.setPadding(PUi.dp(a, 16), 0, 0, 0);
        TextView t = PUi.text(a, e.name, 22, R.color.bn_text, 800);
        col.addView(t);
        PUi.add(col, PUi.small(a, byLine(e)), 2);
        PUi.add(col, chips(a, g, e), 8, PUi.wrap());
        top.addView(col, PUi.weight());
        Button get = action(a, g, e);
        if (get != null) PUi.add(card, get, 14);

        ModSource src = e.source();
        LinearLayout facts = PUi.add(content, PUi.listCard(a), 12);
        fact(a, facts, "user", "Made by", e.by, null);
        if (e.site != null) fact(a, facts, "link", "Site", host(e.site), v -> open(a, e.site));   // site is not a field every entry has
        fact(a, facts, "key", "License", "download-install".equals(e.license) ? "You may download it and install it" : "ask-ok".equals(e.license) ? "Its makers were asked, and allow more" : e.license, null);
        fact(a, facts, "download", "Comes from", "Its download page on " + host(src.link()) + ", in your browser. Add the zip with Add mod.", null);
        if (e.kit != null) fact(a, facts, "kit", "Mod kit", "Converts it for your version of " + g.name + " when you add it", null);

        PUi.add(content, PUi.heading(a, "Tested in Peanuts Native"), 20);
        List<ModCatalog.Status> tests = new java.util.ArrayList<>(e.status);
        tests.sort((x, y) -> dev.peanuts.build.KitNotes.compare(y.mod, x.mod));
        LinearLayout box = PUi.add(content, PUi.card(a), 8);
        for (ModCatalog.Status s : tests) PUi.add(box, PUi.body(a, said(s)), box.getChildCount() == 0 ? 0 : 10);
        PUi.add(content, note(a, "Peanuts Native hosts none of these files. Get opens the makers' site in your browser."), 12);
    }

    private static void fact(Activity a, LinearLayout box, String icon, String label, String value, View.OnClickListener tap) {
        PUi.Setting s = new PUi.Setting(a, "", label, tap == null ? null : Feel.row(tap)).value(value);
        Icons.tile((TextView) s.view.getChildAt(0), icon);
        s.value.setMaxLines(4);   // where it comes from is a sentence
        if (tap != null) s.chevron(a);
        box.addView(s.view);
    }

    /** Get; none when the game has the mod, which its Installed chip says */
    private static Button action(Activity a, Game g, ModCatalog.Entry e) {
        if (installed(g.modsDir, e)) return null;
        return PUi.button(a, "Get", PUi.Kind.PRIMARY, Feel.button(v -> get(a, g, e)));
    }

    /** How the mod plays on this game version (its newest test when none is for it), and Installed */
    private static LinearLayout chips(Activity a, Game g, ModCatalog.Entry e) {
        LinearLayout r = PUi.row(a);
        ModCatalog.Status s = g.version == null ? null : e.on(g.version);
        if (s == null) s = newest(e);
        if (s != null) {
            TextView c = PUi.chip(a, state(s));
            if (s.state.equals("works") || s.state.equals("port")) { c.setBackground(PUi.round(PUi.col(a, R.color.bn_leaf), PUi.dp(a, 999), 0, 0)); c.setTextColor(PUi.col(a, R.color.bn_on_leaf)); }
            else if (s.state.equals("broken")) c.setBackground(PUi.round(PUi.col(a, R.color.bn_danger_tint), PUi.dp(a, 999), 0, 0));
            r.addView(c, PUi.wrap());
        }
        if (installed(g.modsDir, e)) {
            LinearLayout.LayoutParams lp = PUi.wrap();
            lp.leftMargin = PUi.dp(a, 6);
            r.addView(PUi.chip(a, "Installed"), lp);
        }
        return r;
    }

    /** A test in a chip's words */
    static String state(ModCatalog.Status s) {
        switch (s.state) {
            case "works": return "Works on " + s.game;
            case "port": return "Works on " + s.game + " with its mod kit";
            case "build": return "Needs a build with mods";
            case "broken": return "Does not work on " + s.game;
            default: return "Not tested yet";
        }
    }

    /** How an entry's test reads */
    static String said(ModCatalog.Status s) {
        String how;
        switch (s.state) {
            case "works": how = "works"; break;
            case "port": how = "plays through its mod kit"; break;
            case "build": how = "plays with a build with mods"; break;
            case "broken": how = "does not work"; break;
            default: how = "is not tested yet"; break;
        }
        String day = KitsUi.day(s.date);
        return "Version " + s.mod + " on game version " + s.game + " " + how + (day == null || s.device.equals("-") ? "." : ", tried" + (s.by == null ? "" : " by " + s.by) + " on " + day + " on " + s.device + ".")
                + (s.says.equals("-") ? "" : " " + s.says + ".");
    }

    private static ModCatalog.Status newest(ModCatalog.Entry e) {
        ModCatalog.Status out = null;
        for (ModCatalog.Status s : e.status) if (out == null || dev.peanuts.build.KitNotes.compare(s.mod, out.mod) > 0) out = s;
        return out;
    }

    private static String byLine(ModCatalog.Entry e) {
        return "By " + e.by + ". From " + host(e.site != null ? e.site : e.source().link()) + ".";
    }

    private static String host(String link) {
        String h = link == null ? null : Uri.parse(link).getHost();
        return h == null ? String.valueOf(link) : h.startsWith("www.") ? h.substring(4) : h;
    }

    /** Whether the game has the entry's mod: one that came from it, or one its mod kit converted */
    static boolean installed(File modsDir, ModCatalog.Entry e) {
        File[] l = modsDir == null ? null : modsDir.listFiles(File::isDirectory);
        if (l != null) for (File m : l) {
            String[] from = ModCatalog.from(m);
            if (from != null && from[1].equals(e.id)) return true;
            PortInstall.Receipt r = e.kit == null ? null : PortInstall.receipt(m);
            if (r != null && r.port.equals(e.kit)) return true;
        }
        return false;
    }

    /** Get: the mod's download page in the browser; the zip comes back through Add mod */
    private static void get(Activity a, Game g, ModCatalog.Entry e) {
        ModSource src = e.source();
        LinearLayout box = column(a);
        PUi.add(box, PUi.body(a, e.name + " comes from its makers' site, " + host(src.link()) + ". Download it there, then open the download with Add mod, or share it with Peanuts Native."), 0);
        if (e.kit != null) PUi.add(box, PUi.small(a, "It was made for another version of " + g.name + ". Its mod kit converts it for yours when you add it."), 6);
        PUi.sheet(a, "Get " + e.name, box).setPositiveButton("Open the download page", (x, w) -> open(a, src.link())).setNegativeButton("Cancel", null).show();
    }

    /**
     * A mod Add mod installed (ModShareActivity): when the catalogue has it, where it came from is written beside it. It is known by the mod kit that converted it,
     * since the list names no file
     */
    public static void recordShared(Activity a, String titleId, File mod) {
        PortInstall.Receipt r = PortInstall.receipt(mod);
        for (ModCatalog.Entry e : catalog(a, titleId))
            if (r != null && r.port.equals(e.kit) && e.source() != null) { record(mod, e, e.source()); return; }
    }

    private static void record(File mod, ModCatalog.Entry e, ModSource s) {
        try { ModCatalog.record(mod, e, s, java.time.LocalDate.now().toString()); }
        catch (IOException | RuntimeException x) { android.util.Log.w("peanuts", "mods: " + mod.getName() + ": where it came from not written: " + x); }
    }

    private static void open(Activity a, String link) {
        try { a.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(link))); }
        catch (RuntimeException x) { new Sheet(a).setTitle("No browser").setMessage("No app here opens web pages. Open " + link + " on another device.").setPositiveButton("OK", null).show(); }
    }

    private static TextView note(Activity a, CharSequence s) {
        TextView t = PUi.small(a, s);
        t.setPadding(PUi.dp(a, 4), 0, PUi.dp(a, 4), 0);
        return t;
    }

    private static LinearLayout column(Activity a) {
        LinearLayout box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        return box;
    }
}
