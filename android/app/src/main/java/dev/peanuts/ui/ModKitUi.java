package dev.peanuts.ui;

import android.app.Activity;
import android.content.Context;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.function.Consumer;

import dev.nxnative.android.R;
import dev.peanuts.build.KitNotes;
import dev.peanuts.build.ModKits;
import dev.peanuts.mods.ModStore;
import dev.peanuts.mods.PortInstall;

/**
 * A converted mod's mod kit on Mods &amp; Cheats (peanuts-docs/development/BUILD-KITS.md, "Mod kits"): the row under the mod (dev.peanuts.settings.ModsSection) with the version
 * it has and whether a newer one is ready, and What's new behind it with Update and Go back. Nothing changes without one of the two.
 */
public final class ModKitUi {
    private ModKitUi() {}

    /** What the row and What's new say of one mod */
    private static final class State {
        String port, version;           // port null: no mod kit of it
        ModKits.Mod raw, old;           // the mod it is, added as it is (it can be converted here) or by a port before mod kits (adding it once more); null: it has a record
        ModKits.Kit update, back, newer;   // a newer version this app runs (raw, old: the one it would get); the version it had before; a newer one that needs a newer app. null: none
        long stamp; int changes;
    }

    private static final Map<String, State> STATES = new HashMap<>();   // a section is drawn again five times a second while a mod is installed: the record is read when it changed

    private static State state(Context c, String titleId, ModStore.Mod m) {
        long stamp = new File(m.dir, ".port/port.tsv").lastModified();
        State s = STATES.get(m.dir.getPath());
        if (s != null && s.stamp == stamp && s.changes == ModKits.changes) return s;
        s = new State();
        s.stamp = stamp;
        s.changes = ModKits.changes;
        String id = titleId.toUpperCase(Locale.ROOT);
        PortInstall.Receipt r = PortInstall.receipt(m.dir);
        if (r != null && r.titleId.equals(id)) {
            s.port = r.port;
            s.version = r.version;
            ModKits.Kit n = ModKits.newest(c, id, r.port, false);
            if (n != null && KitNotes.compare(n.version, r.version) > 0) s.update = n;
            if (KitNotes.compare(r.before, r.version) < 0) s.back = ModKits.find(c, id, r.port, r.before);
            s.newer = ModKits.needsApp(c, id, r.port);
        } else if (r == null) {
            for (ModKits.Mod k : ModKits.mods(c, id)) {
                boolean raw = k.is(m.dir);
                if (!raw && (m.hasCode() || !PortInstall.named(m.name, k.name))) continue;
                s.port = k.port;
                if (raw) s.raw = k; else s.old = k;
                s.update = ModKits.newest(c, id, k.port, false);
                s.newer = ModKits.needsApp(c, id, k.port);
            }
        }
        STATES.put(m.dir.getPath(), s);
        return s;
    }

    /** The section's own row, titled Mod kit: its value, and what a tap does */
    public interface Row { View make(CharSequence value, View.OnClickListener tap); }

    /** What the section does for a row: the mod changes to another version, is converted where it lies, or is to be added once more */
    public interface Actions { void change(ModKits.Kit k); void convert(ModKits.Mod of); void again(ModKits.Mod of); }

    /** The mod m is, when it was added as it is and its port converts it (ModsSection asks before a build or a start of it); null: not so, or this app cannot */
    public static ModKits.Mod convertible(Context c, String titleId, ModStore.Mod m) { State s = state(c, titleId, m); return s.raw != null && s.update != null ? s.raw : null; }

    /** The row under a mod that has a mod kit; null: it has none. enabled: nothing is installed or deleted now */
    public static View row(Activity a, Row row, String titleId, ModStore.Mod m, boolean enabled, Actions act) {
        State s = state(a, titleId, m);
        if (s.port == null) return null;
        String id = titleId.toUpperCase(Locale.ROOT);
        if (s.raw != null || s.old != null) {
            if (s.update == null) return row.make("Its mod kit needs a newer Peanuts Native.", null);
            return shut(chip(a, row.make(s.raw != null ? "Made for another version of the game. Version " + s.update.version + " converts it, without adding it again."
                    : "Converted without its mod kit's record. Add the mod's own download once more to get version " + s.update.version + " and its updates.",
                    Haptics.on(Haptics.Word.TICK, v -> { if (s.raw != null) act.convert(s.raw); else act.again(s.old); })), s.raw != null ? "Convert" : "Add again"), enabled);
        }
        View.OnClickListener tap = Haptics.on(Haptics.Word.TICK, v -> whatsNew(a, id, m.name, s, act::change));
        String date = KitsUi.day(ModKits.date(a, id, s.port, s.version)), now = s.version + (date == null ? "" : ", " + date);
        View r;
        if (s.update != null) {
            String line = "";
            for (KitNotes.Note n : ModKits.notes(a, id, s.port)) if (n.version.equals(s.update.version) && !n.kind.equals(KitNotes.ABOUT)) { line = " " + n.text; break; }
            r = chip(a, row.make(s.update.version + " is ready." + line, tap), "Update");
        } else r = row.make(now + (s.newer != null ? ". Version " + s.newer.version + " needs a newer Peanuts Native." : ". What's new"), tap);
        return shut(r, enabled);
    }

    private static View shut(View row, boolean enabled) {
        row.setEnabled(enabled);
        row.setAlpha(enabled ? 1f : 0.4f);
        return row;
    }

    /** The yellow chip before a row's chevron: what a tap offers */
    private static View chip(Activity a, View row, String text) {
        TextView chip = PUi.chip(a, text);
        chip.setSingleLine(true);
        chip.setBackground(PUi.round(PUi.col(a, R.color.bn_banana), PUi.dp(a, 999), 0, 0));
        chip.setTextColor(PUi.col(a, R.color.bn_on_banana));
        LinearLayout.LayoutParams p = PUi.wrap();
        p.rightMargin = PUi.dp(a, 6);
        if (row instanceof LinearLayout) ((LinearLayout) row).addView(chip, Math.max(0, ((LinearLayout) row).getChildCount() - 1), p);
        return row;
    }

    /** What's new: every version's notes, newest first, the one in use marked, and the way to another version */
    private static void whatsNew(Activity a, String titleId, String name, State s, Consumer<ModKits.Kit> change) {
        Sheet.Body wrap = new Sheet.Body(a);
        List<KitNotes.Note> notes = ModKits.notes(a, titleId, s.port);
        for (int from = 0, to; from < notes.size(); from = to) {
            String v = notes.get(from).version;
            for (to = from; to < notes.size() && notes.get(to).version.equals(v); ) to++;
            ModKits.Kit k = ModKits.find(a, titleId, s.port, v);
            wrap.group(KitsUi.version(a, v + (v.equals(s.version) ? ", in use" : k != null && !k.runs() ? ", needs a newer Peanuts Native" : ""), k == null ? null : KitsUi.day(k.date),
                    notes.subList(from, to), true));
        }
        if (notes.isEmpty()) wrap.text("No notes for this mod kit yet.");
        android.app.AlertDialog.Builder d = PUi.sheet(a, "What's new in " + name, wrap).setNegativeButton(s.update != null ? "Later" : "Close", null);
        if (s.update != null) d.setPositiveButton("Update to " + s.update.version, Feel.confirm((x, w) -> change.accept(s.update)));
        if (s.back != null) d.setNeutralButton("Go back to " + s.back.version, Feel.confirm((x, w) -> change.accept(s.back)));
        d.show();
    }
}
