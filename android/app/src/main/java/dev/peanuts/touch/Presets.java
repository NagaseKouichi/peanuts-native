package dev.peanuts.touch;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import java.util.Map;

import dev.peanuts.ctl.Json;

/**
 * A game's named layouts: the one in use is its own layout (the pref "layout@<title ID>", GameLayouts), named by its ControlsDoc name; the others wait in the
 * pref "presets@<title ID>", a JSON list of layouts, each with its own name. Switching puts the one in use among the others and takes the chosen one out, so
 * every reader of a game's layout keeps working unchanged. Pure Java: checked on the JVM (PresetsJvmTest).
 */
public final class Presets {
    private Presets() {}

    /** The pref of a game's other layouts; null for a title ID that is not one */
    public static String key(String titleId) { return GameLayouts.key(titleId) == null ? null : "presets@" + titleId; }

    /** The most layouts a game keeps besides the one in use; a file with more is cut there, and the question says so */
    public static final int MAX = 32;
    public static final int MAX_NAME = 40;

    /** A game's layouts: the one in use (null: it draws the layout for all games) and the others */
    public static final class Set {
        public final ControlsDoc active;
        public final List<ControlsDoc> others;
        public Set(ControlsDoc active, List<ControlsDoc> others) { this.active = active; this.others = others; }
    }

    /** The others from their pref; an entry that cannot be read is left out */
    public static List<ControlsDoc> read(String pref) {
        List<ControlsDoc> out = new ArrayList<>();
        if (pref == null) return out;
        Object root;
        try { root = Json.read(pref); } catch (IllegalArgumentException e) { return out; }
        if (!(root instanceof List)) return out;
        for (Object o : (List<?>) root) {
            if (!(o instanceof Map) || out.size() >= MAX) continue;
            try { out.add(ControlsDoc.read(Json.write(o))); } catch (IllegalArgumentException e) { /* left out */ }
        }
        return out;
    }

    /** The others as their pref, or null when there are none (the pref is removed) */
    public static String write(List<ControlsDoc> others) {
        if (others.isEmpty()) return null;
        List<Object> l = new ArrayList<>();
        for (ControlsDoc d : others) l.add(Json.read(d.write()));
        return Json.write(l);
    }

    /** Every name, sorted as the player reads them (case ignored); the one in use among them */
    public static List<String> names(Set s) {
        List<String> n = new ArrayList<>();
        if (s.active != null) n.add(s.active.name);
        for (ControlsDoc d : s.others) n.add(d.name);
        n.sort(Comparator.comparing((String x) -> x.toLowerCase(java.util.Locale.ROOT)).thenComparing(x -> x));
        return n;
    }

    /** The layout named name in use, the one in use before among the others; the same set when it is in use already or there is none of that name */
    public static Set use(Set s, String name) {
        if (s.active != null && s.active.name.equals(name)) return s;
        List<ControlsDoc> others = new ArrayList<>(s.others);
        ControlsDoc chosen = null;
        for (ControlsDoc d : others) if (d.name.equals(name)) { chosen = d; break; }
        if (chosen == null) return s;
        others.remove(chosen);
        if (s.active != null) others.add(s.active);
        return new Set(chosen, others);
    }

    /** The layout in use kept under its name, and a copy of it named name in use (name made unique: "Racing 2"). Without one in use, now becomes it */
    public static Set saveAs(Set s, ControlsDoc now, String name) {
        String n = clean(name);
        ControlsDoc copy = ControlsDoc.read(now.write());
        copy.name = unique(s, n.isEmpty() ? "My layout" : n);
        List<ControlsDoc> others = new ArrayList<>(s.others);
        if (s.active != null) others.add(s.active);
        while (others.size() > MAX) others.remove(0);
        return new Set(copy, others);
    }

    /** The layout in use removed and the first other (as names sorts them) in use; nothing when it is the only one */
    public static Set remove(Set s) {
        if (s.active == null || s.others.isEmpty()) return s;
        List<ControlsDoc> others = new ArrayList<>(s.others);
        String first = null;
        for (String n : names(new Set(null, others))) { first = n; break; }
        ControlsDoc next = null;
        for (ControlsDoc d : others) if (d.name.equals(first)) { next = d; break; }
        others.remove(next);
        return new Set(next, others);
    }

    /** A name as typed: trimmed, at most MAX_NAME characters */
    public static String clean(String name) {
        String n = name == null ? "" : name.trim().replaceAll("\\s+", " ");
        return n.length() > MAX_NAME ? n.substring(0, MAX_NAME).trim() : n;
    }

    private static String unique(Set s, String name) {
        List<String> taken = names(s);
        if (!taken.contains(name)) return name;
        for (int k = 2; ; k++) if (!taken.contains(name + " " + k)) return name + " " + k;
    }
}
