package dev.peanuts.touch;

import java.util.HashMap;
import java.util.Map;

/** OverlayImport on the JVM (no argument; prints "ok" or throws): a RetroArch overlay written here by hand in its documented format, read into one screen
 *  of ours that ControlsDoc accepts, with the RetroPad names in the Switch's places, the directions as one D-pad, presses together as added buttons,
 *  hotkeys left out, and what is not an overlay refused with the player's words. */
public final class OverlayImportJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    private static boolean near(float a, float b) { return Math.abs(a - b) < 1e-3f; }

    private static final String PAD = String.join("\n",
            "# a pad for this test, landscape",
            "overlays = 2",
            "overlay0_name = \"landscape\"",
            "overlay0_full_screen = true",
            "overlay0_normalized = true",
            "overlay0_descs = 16",
            "overlay0_desc0 = \"a,0.90,0.60,radial,0.04,0.0711\"",
            "overlay0_desc1 = \"b,0.84,0.70,radial,0.04,0.0711\"",
            "overlay0_desc2 = \"x,0.84,0.50,radial,0.04,0.0711\"",
            "overlay0_desc3 = \"y,0.78,0.60,radial,0.04,0.0711\"",
            "overlay0_desc4 = \"left,0.08,0.60,rect,0.03,0.0533\"",
            "overlay0_desc5 = \"right,0.20,0.60,rect,0.03,0.0533\"",
            "overlay0_desc6 = \"up,0.14,0.50,rect,0.03,0.0533\"",
            "overlay0_desc7 = \"down,0.14,0.70,rect,0.03,0.0533\"",
            "overlay0_desc8 = \"left|up,0.08,0.50,rect,0.03,0.0533\"",
            "overlay0_desc9 = \"l2,0.06,0.10,rect,0.05,0.05\"",
            "overlay0_desc10 = \"start,0.55,0.92,radial,0.02,0.0356\"",
            "overlay0_desc11 = \"select,0.45,0.92,radial,0.02,0.0356\"",
            "overlay0_desc12 = \"analog_left,0.22,0.85,radial,0.07,0.1244\"",
            "overlay0_desc13 = \"a|b,0.95,0.80,radial,0.025,0.0444\"",
            "overlay0_desc14 = \"overlay_next,0.50,0.05,radial,0.02,0.0356\"",
            "overlay0_desc15 = \"menu_toggle,0.50,0.15,radial,0.02,0.0356\"   # the menu",
            "overlay1_name = \"hidden\"",
            "overlay1_normalized = true",
            "overlay1_descs = 1",
            "overlay1_desc0 = \"overlay_next,0.5,0.05,radial,0.02,0.0356\"");

    public static void main(String[] args) {
        float w = 640, h = 360;   // a 16:9 landscape screen in units
        OverlayImport.Result r = OverlayImport.read(PAD.replace("\n", "\r\n"), w, h);   // a Windows file too
        Map<String, ControlsDoc.Control> by = new HashMap<>();
        for (ControlsDoc.Control c : r.controls) by.put(c.id, c);

        // the RetroPad names in the Switch's places: A east, B south, X north, Y west, as on both pads
        check(near(by.get("a").x, 0.90f) && near(by.get("a").y, 0.60f) && by.get("a").shown, "A where the overlay's a is");
        check(near(by.get("b").y, 0.70f) && near(by.get("x").y, 0.50f) && near(by.get("y").x, 0.78f), "B, X and Y");
        check(by.get("zl").shown && near(by.get("zl").x, 0.06f), "l2 is ZL");
        check(by.get("plus").shown && near(by.get("plus").x, 0.55f) && by.get("minus").shown && near(by.get("minus").x, 0.45f), "start is +, select is −");
        check(by.get("home").shown && near(by.get("home").y, 0.15f), "menu_toggle is Home");
        // a's area: 0.04 x 640 = 25.6 units across, 0.0711 x 360 = 25.6 up and down: a radius of 25.6, size 25.6 / 25
        check(near(by.get("a").size, 25.6f / 25), "A's size from its area: " + by.get("a").size);
        // the four directions and the diagonal: one D-pad over their area (x 0.05 .. 0.23, y 0.4467 .. 0.7533)
        ControlsDoc.Control pad = by.get("dpad");
        check(pad.shown && near(pad.x, 0.14f) && near(pad.y, 0.60f), "the D-pad in the middle of the directions: " + pad.x + " " + pad.y);
        check(near(pad.size, (0.23f - 0.05f) * w / 2 / 50), "the D-pad as wide as the directions: " + pad.size);
        check(by.get("stick_l").shown && near(by.get("stick_l").x, 0.22f) && "fixed".equals(by.get("stick_l").mode), "analog_left is the left stick");
        // what the overlay does not have is hidden where the default has it
        for (String id : new String[] {"l", "r", "zr", "l3", "r3", "stick_r", "capture"}) check(!by.get(id).shown, id + " hidden");
        // a and b together: an added button pressing both; the next overlay left out
        check(by.containsKey("extra1") && by.get("extra1").presses.equals(java.util.List.of("a", "b")) && "A+B".equals(ControlsDoc.label(by.get("extra1"))), "a|b is an added A+B");
        check(r.skipped.contains("overlay_next") && r.skipped.size() == 1, "overlay_next left out: " + r.skipped);

        // ControlsDoc takes the screen as a file of ours: written and read back the same
        ControlsDoc d = new ControlsDoc();
        d.screens.put("16x9", r.controls);
        ControlsDoc back = ControlsDoc.read(d.write());
        check(back.screens.get("16x9").size() == r.controls.size(), "read back");

        // placement: overlay_rect moves the overlay on the screen; positions outside it are kept on the screen
        OverlayImport.Result moved = OverlayImport.read("overlays = 1\noverlay0_normalized = true\noverlay0_rect = \"0.5,0,0.5,1\"\noverlay0_descs = 2\n"
                + "overlay0_desc0 = \"a,0.5,0.5,radial,0.1,0.1\"\noverlay0_desc1 = \"b,1.4,-0.2,radial,0.1,0.1\"", w, h);
        for (ControlsDoc.Control c : moved.controls) by.put(c.id, c);
        check(near(by.get("a").x, 0.75f), "the rect's half: " + by.get("a").x);
        check(by.get("b").x == 1 && by.get("b").y == 0, "kept on the screen");

        // a size outside ours is kept in 0.5 .. 4
        OverlayImport.Result big = OverlayImport.read("overlays=1\noverlay0_normalized=true\noverlay0_descs=2\noverlay0_desc0=\"a,0.5,0.5,radial,0.9,0.9\"\n"
                + "overlay0_desc1=\"b,0.5,0.5,radial,0.0001,0.0001\"", w, h);
        for (ControlsDoc.Control c : big.controls) by.put(c.id, c);
        check(by.get("a").size == ControlsDoc.SIZE_MAX && by.get("b").size == ControlsDoc.SIZE_MIN, "sizes kept in range");

        // the same button twice: the second an added button pressing it
        OverlayImport.Result twice = OverlayImport.read("overlays=1\noverlay0_normalized=true\noverlay0_descs=2\noverlay0_desc0=\"a,0.8,0.5,radial,0.05,0.05\"\n"
                + "overlay0_desc1=\"a,0.2,0.5,radial,0.05,0.05\"", w, h);
        boolean extraA = false;
        for (ControlsDoc.Control c : twice.controls) extraA |= c.id.equals("extra1") && c.presses.equals(java.util.List.of("a"));
        check(extraA, "a second a is an added button");

        // more presses-together than the host takes: the rest left out and listed
        StringBuilder many = new StringBuilder("overlays=1\noverlay0_normalized=true\noverlay0_descs=12\n");
        for (int i = 0; i < 12; i++) many.append("overlay0_desc").append(i).append("=\"a|b,0.5,0.5,radial,0.05,0.05\"\n");
        OverlayImport.Result capped = OverlayImport.read(many.toString(), w, h);
        int host = 0;
        for (ControlsDoc.Control c : capped.controls) if (c.host()) host++;
        check(host == ControlsDoc.HOST_MAX && capped.skipped.contains("A+B"), "at most " + ControlsDoc.HOST_MAX + " for the host: " + host);
        ControlsDoc full = new ControlsDoc();
        full.screens.put("16x9", capped.controls);
        ControlsDoc.read(full.write());   // accepted

        // refused, in the player's words
        refused("{\"format\": \"peanuts-controls\"}", "neither");   // never reaches here for JSON in the app, but says what it is
        refused("hello = 1", "neither");
        refused("overlays = 1\noverlay0_descs = 1\noverlay0_desc0 = \"a,500,300,radial,40,40\"", "pixels");
        refused("overlays = 1\noverlay0_normalized = true\noverlay0_descs = 1\noverlay0_desc0 = \"toggle_fast_forward,0.5,0.5,radial,0.05,0.05\"", "no buttons");
        refused("overlays = 1\noverlay0_normalized = true\noverlay0_descs = 1\noverlay0_desc0 = \"a,NaN,0.5,radial,0.05,0.05\"", "no buttons");
        check(OverlayImport.looksLike("overlays = 1") && !OverlayImport.looksLike("  {\"format\": 1}"), "JSON is ours, the rest an overlay");
        System.out.println("ok");
    }

    private static void refused(String text, String word) {
        try {
            OverlayImport.read(text, 640, 360);
        } catch (IllegalArgumentException e) {
            check(e.getMessage().contains(word), "message: " + e.getMessage());
            return;
        }
        throw new AssertionError("not refused: " + text);
    }
}
