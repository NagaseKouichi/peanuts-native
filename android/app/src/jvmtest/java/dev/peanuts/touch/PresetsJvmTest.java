package dev.peanuts.touch;

import java.util.ArrayList;
import java.util.List;

/** Presets: a game's named layouts, the one in use and the others; prints "ok" */
public final class PresetsJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    private static ControlsDoc layout(String name, float ax) {
        ControlsDoc d = new ControlsDoc();
        d.name = name;
        List<ControlsDoc.Control> cs = Defaults.controls(true);
        for (ControlsDoc.Control c : cs) if (c.id.equals("a")) c.x = ax;
        d.screens.put("20x11", cs);
        return d;
    }

    public static void main(String[] args) {
        check("presets@0100152000022000".equals(Presets.key("0100152000022000")) && Presets.key("nope") == null, "the pref of a game's other layouts");
        // none yet: Save as makes the layout in use from what is drawn
        Presets.Set s = new Presets.Set(null, new ArrayList<>());
        s = Presets.saveAs(s, layout("ignored", 0.9f), "  Racing  ");
        check(s.active.name.equals("Racing") && s.others.isEmpty(), "the first: in use, its name cleaned");
        // a second: the first kept, the copy in use
        s = Presets.saveAs(s, s.active, "Menus");
        check(s.active.name.equals("Menus") && s.others.size() == 1 && s.others.get(0).name.equals("Racing"), "Save as keeps the one before");
        check(s.active.screens.equals(s.others.get(0).screens), "a copy of the layout in use");
        check(Presets.saveAs(s, s.active, "racing").active.name.equals("racing") && Presets.saveAs(s, s.active, "Racing").active.name.equals("Racing 2"), "a name taken gets a number; case counts");
        check(Presets.saveAs(s, s.active, "").active.name.equals("My layout") && Presets.clean("x".repeat(60)).length() == Presets.MAX_NAME, "an empty name; a long one cut");
        // the names sorted, case ignored
        s = Presets.saveAs(s, s.active, "boss fights");
        check(Presets.names(s).equals(List.of("boss fights", "Menus", "Racing")), "names sorted: " + Presets.names(s));
        // switching: the chosen one in use, the one before among the others, nothing lost
        Presets.Set t = Presets.use(s, "Racing");
        check(t.active.name.equals("Racing") && t.others.size() == 2 && Presets.names(t).equals(Presets.names(s)), "Racing in use, the others kept");
        check(Presets.use(t, "Racing") == t && Presets.use(t, "Nothing") == t, "in use already, or no such name: the same");
        // the pref: written and read back, none written as null
        List<ControlsDoc> back = Presets.read(Presets.write(t.others));
        check(back.size() == 2 && back.get(0).write().equals(t.others.get(0).write()), "written and read back");
        check(Presets.write(new ArrayList<>()) == null && Presets.read(null).isEmpty() && Presets.read("not json").isEmpty() && Presets.read("[{\"format\": \"x\"}, 3]").isEmpty(), "none, and broken entries left out");
        // removing: the next by name in use; the only one stays
        Presets.Set r = Presets.remove(t);
        check(r.active.name.equals("boss fights") && r.others.size() == 1 && r.others.get(0).name.equals("Menus"), "Remove: the first other by name in use");
        Presets.Set one = new Presets.Set(layout("Only", 0.5f), new ArrayList<>());
        check(Presets.remove(one) == one, "the only layout is never removed");
        // a game whose layout in use is gone (Reset > This game emptied it): the others still listed and usable
        Presets.Set gone = new Presets.Set(null, new ArrayList<>(List.of(layout("Racing", 0.8f))));
        check(Presets.names(gone).equals(List.of("Racing")) && Presets.use(gone, "Racing").active.name.equals("Racing") && Presets.use(gone, "Racing").others.isEmpty(), "none in use: one of the others taken");
        // at most MAX kept besides the one in use
        Presets.Set many = new Presets.Set(layout("L0", 0.5f), new ArrayList<>());
        for (int k = 1; k <= Presets.MAX + 3; k++) many = Presets.saveAs(many, many.active, "L" + k);
        check(many.others.size() == Presets.MAX, "at most " + Presets.MAX + " others: " + many.others.size());
        System.out.println("ok");
    }
}
