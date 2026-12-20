package dev.peanuts.touch;

/** EditorModel on the JVM (no argument; prints "ok" or throws): moving with and without the grid, sizes, hiding, Buttons' Show all, Reset, Undo for the
 *  session, the control bar's Cancel and OK, and which control a touch is on. */
public final class EditorModelJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    private static boolean near(float a, float b) { return Math.abs(a - b) < 1e-5f; }

    public static void main(String[] args) {
        EditorModel m = new EditorModel(Defaults.controls(true), false);
        int a = m.index("a"), b = m.index("b");
        check(a == 9 && m.get(a).id.equals("a") && m.index("nothing") == -1, "index by id");
        check(!m.changed() && !m.canUndo(), "nothing changed yet");

        // ---- moving: free, then onto the grid; kept inside the view
        m.begin();
        m.moveTo(a, 0.5013f, 0.25f, 2000, 1000, 48);
        check(near(m.get(a).x, 0.5013f) && near(m.get(a).y, 0.25f), "free: where the finger is");
        m.grid = true;
        m.begin();
        m.moveTo(a, 0.5013f, 0.2620f, 2000, 1000, 48);   // 1002.6 px, 262 px
        check(near(m.get(a).x * 2000, 1008) && near(m.get(a).y * 1000, 240), "grid: the centre on the nearest 48 px line");
        m.begin();
        m.moveTo(a, 1.4f, -0.2f, 2000, 1000, 48);
        check(m.get(a).x <= 1 && m.get(a).y >= 0, "never off the view");
        check(m.changed() && m.canUndo(), "changed, and Undo can go back");

        // ---- sizes: 0.5 to 4.0 in steps of 0.1
        m.begin();
        m.setSize(b, 1.26f);
        check(near(m.get(b).size, 1.3f), "a tenth step");
        m.setSize(b, 9);
        check(m.get(b).size == 4f, "at most 4.0");
        m.setSize(b, 0.1f);
        check(m.get(b).size == 0.5f, "at least 0.5");

        // ---- Undo: one step per begin, back to the start
        check(m.undo() && near(m.get(b).size, 1f), "the size step undone");
        check(m.undo() && near(m.get(a).x * 2000, 1008), "the third move undone");
        check(m.undo() && near(m.get(a).x, 0.5013f), "the grid move undone");
        check(m.undo() && m.get(a).equals(Defaults.control("a", true)), "back to the start");
        check(!m.undo() && !m.canUndo(), "nothing more to undo");
        check(m.changed(), "an editor that changed something stays changed");

        // ---- the control bar: Cancel puts back all of it, OK keeps it as one step
        m.openBar(b);
        check(m.barOpen() && m.selected() == b && !m.canUndo(), "the bar is open on B; Undo waits for it");
        m.setSize(b, 2.5f);
        m.begin();   // a drag while the bar is open belongs to the bar
        m.moveTo(b, 0.1f, 0.1f, 2000, 1000, 48);
        m.cancelBar();
        check(!m.barOpen() && m.selected() == -1 && m.get(b).equals(Defaults.control("b", true)), "Cancel: B as before the bar");
        check(!m.canUndo(), "Cancel leaves no step");
        m.openBar(b);
        m.setSize(b, 2.5f);
        m.setShown(b, false);
        m.okBar();
        check(m.get(b).size == 2.5f && !m.get(b).shown, "OK keeps it");
        check(m.undo() && m.get(b).equals(Defaults.control("b", true)), "and one Undo takes the whole bar back");
        m.openBar(b);
        m.okBar();
        check(!m.canUndo(), "OK with nothing changed leaves no step");
        m.openBar(a);
        m.setSize(a, 3);
        m.openBar(b);   // tapping another control keeps the first's bar
        check(m.get(a).size == 3f && m.selected() == b && m.barOpen(), "the next control's bar, the first kept");
        m.cancelBar();
        check(m.get(a).size == 3f, "Cancel on the second leaves the first");

        // ---- Reset: one control, then all of them; Hide and Show all
        m.begin();
        m.reset(a, true);
        check(m.get(a).equals(Defaults.control("a", true)), "A as the default has it");
        m.begin();
        m.setShown(m.index("x"), false); m.setShown(m.index("stick_r"), false);
        m.showAll();
        check(m.get(m.index("x")).shown && m.get(m.index("stick_r")).shown, "Show all");
        check(!m.get(m.index("home")).shown && !m.get(m.index("capture")).shown, "Home and Capture stay as they are (not drawn yet)");
        m.grid = false;
        m.begin();
        m.moveTo(b, 0.2f, 0.2f, 2000, 1000, 48);
        m.begin();
        m.resetAll(false);
        check(m.controls().equals(Defaults.controls(false)), "Reset: every control as the default for this screen");
        check(m.undo() && near(m.get(b).x, 0.2f), "and Undo takes Reset back");
        EditorModel e = new EditorModel(java.util.List.of(ControlsDoc.control("extra1", 0.3f, 0.3f)), false);
        e.setSize(0, 2); e.setShown(0, false);
        e.reset(0, true);
        check(e.get(0).size == 1 && e.get(0).shown && e.get(0).x == 0.3f, "an added button: size 1, shown, where it is");

        // ---- which control a touch is on: within reach, the nearest for its size, a hidden one never
        float[] cx = {100, 160, 400}, cy = {100, 100, 400}, r = {50, 20, 0};
        check(EditorModel.hit(cx, cy, r, 3, 100, 100, 0) == 0, "on the first");
        check(EditorModel.hit(cx, cy, r, 3, 145, 100, 0) == 1, "both in reach: the nearer for its size (0.9 r against 0.75 r)");
        check(EditorModel.hit(cx, cy, r, 3, 400, 400, 30) == -1, "not drawn: never");
        check(EditorModel.hit(cx, cy, r, 3, 100, 160, 0) == -1 && EditorModel.hit(cx, cy, r, 3, 100, 160, 10) == 0, "the pad widens the reach");
        check(EditorModel.hit(cx, cy, r, 1, 160, 100, 0) == -1, "only the first n");
        // a stick's Mode in its bar: the format's order, Swipe for the right stick only; a button has none
        EditorModel sm = new EditorModel(Defaults.controls(true), false);
        int sl = sm.index("stick_l"), sr = sm.index("stick_r"), sa = sm.index("a");
        StringBuilder seen = new StringBuilder();
        for (int k = 0; k < 4; k++) { sm.nextMode(sl); seen.append(sm.get(sl).mode).append(' '); }
        check(seen.toString().equals("floating hidden fixed floating "), "left stick: " + seen);
        seen.setLength(0);
        for (int k = 0; k < 4; k++) { sm.nextMode(sr); seen.append(sm.get(sr).mode).append(' '); }
        check(seen.toString().equals("floating hidden swipe fixed "), "right stick: " + seen);
        sm.nextMode(sa);
        check(sm.get(sa).mode == null, "a button has no mode");
        sm.openBar(sr); sm.nextMode(sr); sm.cancelBar();
        check("fixed".equals(sm.get(sr).mode), "Cancel puts the mode back");
        // the D-pad's Round / Cross in its bar: a tap gives the other; Cancel and Reset put it back; a button and a stick have none
        int sd = sm.index("dpad");
        check(ControlsDoc.ROUND.equals(sm.get(sd).style), "the default D-pad is round");
        sm.nextStyle(sd); check(ControlsDoc.CROSS.equals(sm.get(sd).style), "round to cross");
        sm.nextStyle(sd); check(ControlsDoc.ROUND.equals(sm.get(sd).style), "cross to round");
        sm.openBar(sd); sm.nextStyle(sd); sm.cancelBar();
        check(ControlsDoc.ROUND.equals(sm.get(sd).style), "Cancel puts the style back");
        sm.nextStyle(sd); sm.reset(sd, true);
        check(ControlsDoc.ROUND.equals(sm.get(sd).style), "Reset: round again");
        sm.nextStyle(sa); sm.nextStyle(sl);
        check(sm.get(sa).style == null && sm.get(sl).style == null, "a button and a stick have no style");
        // a control's own look (its bar's Look): a colour or none, an opacity 10 to 100 % in steps of 5 or none; Cancel and Reset put them back
        sm.setColor(sa, "#2EB88A"); sm.setOpacity(sa, 0.33f);
        check("#2EB88A".equals(sm.get(sa).color) && sm.get(sa).opacity == 0.35f, "its own color, its opacity in steps of 5 %: " + sm.get(sa).opacity);
        sm.setColor(sa, "green"); sm.setOpacity(sa, 0.01f);
        check("#2EB88A".equals(sm.get(sa).color) && sm.get(sa).opacity == 0.1f, "not a colour: unchanged; the opacity at least 10 %");
        sm.setColor(sa, null); sm.setOpacity(sa, Float.NaN);
        check(sm.get(sa).color == null && Float.isNaN(sm.get(sa).opacity), "as the others again");
        sm.openBar(sa); sm.setColor(sa, "#CD2D2D"); sm.setOpacity(sa, 0.5f); sm.cancelBar();
        check(sm.get(sa).color == null && Float.isNaN(sm.get(sa).opacity), "Cancel puts the look back");
        sm.setColor(sa, "#CD2D2D"); sm.setOpacity(sa, 0.5f); sm.reset(sa, true);
        check(sm.get(sa).color == null && Float.isNaN(sm.get(sa).opacity), "Reset: as the others");
        // ---- buttons of your own and what a button presses (several ORed: R9); at most 24 controls for the host
        EditorModel x = new EditorModel(Defaults.controls(true), false);
        check(x.hostCount() == 15, "15 for the host (Home and Capture stay in the launcher): " + x.hostCount());
        int e1 = x.add(java.util.List.of("a", "b"), 0.5f, 0.4f);
        check(e1 >= 0 && x.get(e1).id.equals("extra1") && x.get(e1).shown && x.get(e1).size == 1f && x.get(e1).x == 0.5f, "an added button: extra1, shown, size 1, where asked");
        check(x.get(e1).bits() == 3L && ControlsDoc.label(x.get(e1)).equals("A+B"), "it presses A and B: bits " + x.get(e1).bits() + ", label " + ControlsDoc.label(x.get(e1)));
        check(x.add(java.util.List.of(), 0.5f, 0.5f) == -1, "nothing to press: none added");
        int e2 = x.add(java.util.List.of("zl", "up"), 2f, -1f);
        check(x.get(e2).id.equals("extra2") && x.get(e2).x == 1f && x.get(e2).y == 0f && ControlsDoc.label(x.get(e2)).equals("ZL+↑"), "extra2, kept inside the view, ZL+up");
        check(x.remove(e1) && x.index("extra1") < 0 && x.add(java.util.List.of("x"), 0.5f, 0.5f) >= 0 && x.index("extra1") >= 0, "removed; its name is free again");
        check(!x.remove(x.index("a")), "a Switch button is never removed (it is hidden)");
        int k = 0;
        while (x.add(java.util.List.of("y"), 0.5f, 0.5f) >= 0) k++;
        check(x.hostCount() == ControlsDoc.HOST_MAX && k == ControlsDoc.HOST_MAX - 17, "the limit: " + x.hostCount() + " after " + k + " more");
        ControlsDoc kept = new ControlsDoc();
        kept.screens.put("20x9", x.controls());
        check(ControlsDoc.read(kept.write()).screens.get("20x9").size() == x.controls().size(), "24 for the host plus Home and Capture read back");
        int ia = x.index("a");
        x.setPresses(ia, java.util.List.of("a", "x"));
        check(x.get(ia).bits() == 5L && ControlsDoc.label(x.get(ia)).equals("A+X"), "A pressing A and X: its label says so");
        x.setPresses(ia, java.util.List.of());
        check(x.get(ia).bits() == 5L, "nothing to press changes nothing");
        x.setPresses(x.index("dpad"), java.util.List.of("a"));
        check(x.get(x.index("dpad")).presses == null, "the D-pad presses its directions only");
        check(ControlsDoc.label(Defaults.control("minus", true)).equals("−") && ControlsDoc.label(Defaults.control("l3", true)).equals("L3")
                && ControlsDoc.label(Defaults.control("stick_l", true)).isEmpty() && ControlsDoc.label(Defaults.control("home", true)).isEmpty(), "labels as before");
        System.out.println("ok");
    }
}
