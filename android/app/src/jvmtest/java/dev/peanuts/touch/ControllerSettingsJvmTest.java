package dev.peanuts.touch;

import java.util.List;

/** ControllerSettings on the JVM (no argument; prints "ok" or throws): the page's defaults, Buttons shown's count, and Spacing and offset applied to a
 *  layout before the view keeps it inside. */
public final class ControllerSettingsJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    private static boolean near(float a, float b) { return Math.abs(a - b) < 1e-5f; }

    public static void main(String[] args) {
        // ---- defaults for a player who never set them
        check(ControllerSettings.OPACITY == 0.7f && ControllerSettings.SIZE == 1f, "opacity 70 %, size 100 %");
        check(ControllerSettings.FIT && ControllerSettings.GRID && ControllerSettings.HAPTICS && ControllerSettings.BUTTON, "fit, grid, vibrate and the button on");
        check(ControllerSettings.GRID_DP == 16 && java.util.Arrays.binarySearch(ControllerSettings.GRID_SIZES, 16) >= 0, "a 16 dp grid, one of the sizes");
        check(ControllerSettings.shiftKey("offset_y", false).equals("offset_y@portrait") && ControllerSettings.shiftKey("spacing_x", true).equals("spacing_x@landscape"), "a pref per orientation");

        // ---- Buttons shown: the default has 15 of its 17 controls, Home and Capture off
        for (boolean land : new boolean[] {true, false}) {
            List<ControlsDoc.Control> d = Defaults.controls(land);
            check(ControllerSettings.shown(d) == 15, "15 shown");
            check(ControllerSettings.shownLabel(d).equals("15 of 17. Home and Capture are off"), "the row's value: " + ControllerSettings.shownLabel(d));
        }
        List<ControlsDoc.Control> cs = Defaults.controls(true);
        cs.get(9).shown = false;   // A hidden
        check(ControllerSettings.shownLabel(cs).equals("14 of 17. Home and Capture are off"), "one hidden");
        for (ControlsDoc.Control c : cs) if (ControlsDoc.HOME.equals(c.kind)) c.shown = true;
        check(ControllerSettings.shownLabel(cs).equals("15 of 17"), "Home on: not said to be off");

        // ---- Spacing and offset: zero changes nothing
        List<ControlsDoc.Control> p1 = Defaults.controls(true), same = ControllerSettings.shifted(p1, 0, 0, 0, 0);
        check(same.equals(p1) && same != p1 && same.get(0) != p1.get(0), "zero: the same places, in a copy");

        // spacing moves each half outward (or, negative, towards the middle); a centre on the middle line stays
        ControlsDoc.Control left = ControlsDoc.control("y", 0.2f, 0.3f), right = ControlsDoc.control("a", 0.8f, 0.7f), mid = ControlsDoc.control("plus", 0.5f, 0.5f);
        List<ControlsDoc.Control> s = ControllerSettings.shifted(List.of(left, right, mid), 0.05f, -0.1f, 0, 0);
        check(near(s.get(0).x, 0.15f) && near(s.get(1).x, 0.85f), "across: left goes left, right goes right");
        check(near(s.get(0).y, 0.4f) && near(s.get(1).y, 0.6f), "up and down, negative: towards the middle");
        check(near(s.get(2).x, 0.5f) && near(s.get(2).y, 0.5f), "the middle stays");
        check(near(left.x, 0.2f) && near(right.y, 0.7f), "the list given is not changed");

        // offset moves every centre the same way: positive is right and down
        List<ControlsDoc.Control> o = ControllerSettings.shifted(List.of(left, right, mid), 0, 0, -0.1f, 0.2f);
        check(near(o.get(0).x, 0.1f) && near(o.get(1).x, 0.7f) && near(o.get(2).x, 0.4f), "across");
        check(near(o.get(0).y, 0.5f) && near(o.get(1).y, 0.9f) && near(o.get(2).y, 0.7f), "down");

        // the view keeps a control moved past the edge inside it (ControlsDoc.place); the shift's other controls keep their size and order
        List<ControlsDoc.Control> far = ControllerSettings.shifted(Defaults.controls(true), 0.2f, 0.2f, 0, 0);
        float[][] at = ControlsDoc.place(far, 2400, 1080, 3, false);
        for (int i = 0; i < far.size(); i++) {
            check(far.get(i).id.equals(p1.get(i).id) && far.get(i).size == p1.get(i).size, "order and size kept");
            if (at[2][i] == 0) continue;
            check(at[0][i] >= at[2][i] - 1e-3f && at[0][i] <= 2400 - at[2][i] + 1e-3f && at[1][i] >= at[2][i] - 1e-3f && at[1][i] <= 1080 - at[2][i] + 1e-3f, far.get(i).id + " inside the view");
        }
        int a = 9;
        check(far.get(a).id.equals("a") && at[0][a] > p1.get(a).x * 2400 - 1e-3f, "A moved right, to the edge at most");
        // ---- a game's own settings: its pref when it has one, else every game's; "Use the settings for all games" removes only its own, never its layout
        java.util.Set<String> keys = new java.util.HashSet<>(java.util.List.of("opacity", "scale", "opacity@0100152000022000", "stick_r@0100152000022000",
                "layout@0100152000022000", "opacity@01007EF00011E000"));
        check(ControllerSettings.own(keys, "opacity", "0100152000022000").equals("opacity@0100152000022000"), "the game's own opacity");
        check(ControllerSettings.own(keys, "scale", "0100152000022000").equals("scale"), "no own size: every game's");
        check(ControllerSettings.own(keys, "opacity", null).equals("opacity"), "no game: every game's");
        check(ControllerSettings.gameKey("mode", "0100152000022000").equals("mode@0100152000022000") && ControllerSettings.gameKey("mode", null).equals("mode"), "the game's pref name");
        check(new java.util.HashSet<>(ControllerSettings.owned(keys, "0100152000022000")).equals(java.util.Set.of("opacity@0100152000022000", "stick_r@0100152000022000")),
                "owned: the game's settings, not its layout, not another game's: " + ControllerSettings.owned(keys, "0100152000022000"));
        check(ControllerSettings.owned(keys, null).isEmpty(), "no game: nothing of its own");
        System.out.println("ok");
    }
}
