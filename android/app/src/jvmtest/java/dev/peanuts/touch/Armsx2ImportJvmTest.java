package dev.peanuts.touch;

import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Armsx2Import on the JVM (no argument; prints "ok" or throws): an ARMSX2 touch profile written here by hand in its format, read into screens of ours
 *  that ControlsDoc accepts, with the PlayStation buttons in the Switch's places, sizes from dp, hidden buttons hidden, what has no Switch control left
 *  out by name, and what is not a profile refused with the player's words. */
public final class Armsx2ImportJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    private static boolean near(float a, float b) { return Math.abs(a - b) < 1e-3f; }

    private static String button(String id, double x, double y, double size, String more) {
        return "{\"id\":\"" + id + "\",\"x\":" + x + ",\"y\":" + y + ",\"size\":" + size + (more.isEmpty() ? "" : "," + more) + "}";
    }

    private static final String PROFILE = "{\"name\":\"Thumbs\",\"layout\":{\"buttons\":["
            + String.join(",",
                button("CIRCLE", 0.90, 0.60, 64, "\"on\":true,\"hold\":false,\"turbo\":0"),
                button("CROSS", 0.84, 0.70, 64, "\"on\":false"),
                button("TRIANGLE", 0.84, 0.50, 64, ""),
                button("SQUARE", 0.78, 0.60, 64, "\"hold\":true"),
                button("L2", 0.06, 0.10, 80, ""),
                button("R1", 0.94, 0.20, 72, "\"turbo\":3"),
                button("START", 0.55, 0.92, 40, ""),
                button("DPAD", 0.14, 0.60, 160, ""),
                button("L_STICK", 0.22, 0.85, 1000, ""),
                button("R_STICK", 0.70, 0.85, 5, ""),
                button("PAUSE", 0.83, 0.05, 48, ""),
                button("MACRO1", 0.50, 0.50, 56, ""),
                button("FAST_FORWARD", 0.40, 0.05, 48, ""),
                button("CIRCLE", 0.10, 0.10, 64, ""),
                "{\"id\":\"SOMETHING_NEW\",\"x\":0.5}",
                "\"not a button\"")
            + "]},\"portraitLayout\":{\"buttons\":["
            + String.join(",", button("CIRCLE", 0.85, 0.70, 64, ""), button("CROSS", 0.75, 0.80, 64, ""))
            + "]}}";

    public static void main(String[] args) {
        Armsx2Import.Result r = Armsx2Import.read(PROFILE);
        check("Thumbs".equals(r.name), "the profile's name");
        check(r.taken == 10, "ten controls of the landscape screen came from the profile: " + r.taken);
        Map<String, ControlsDoc.Control> land = byId(r.landscape);
        check(r.landscape.size() == ControlsDoc.IDS.length, "every control of ours, once");

        ControlsDoc.Control a = land.get("a");
        check(near(a.x, 0.90f) && near(a.y, 0.60f) && a.shown, "circle is A, at its place: " + a.x + " " + a.y);
        check(near(a.size, 32 * 135f / 160 / 25), "64 dp across is A's size in our units: " + a.size);
        check(!land.get("b").shown && near(land.get("b").x, 0.84f), "cross is B, hidden as it was off, at its place");
        check(near(land.get("x").y, 0.50f) && near(land.get("y").x, 0.78f), "triangle is X, square is Y");
        check(land.get("zl").shown && near(land.get("zl").x, 0.06f), "L2 is ZL");
        check(near(land.get("r").x, 0.94f) && land.get("plus").shown, "R1 is R, Start is +");
        check(near(land.get("dpad").x, 0.14f) && near(land.get("dpad").size, 80 * 135f / 160 / 50), "the D-pad, its size from dp: " + land.get("dpad").size);
        check(land.get("stick_l").size == ControlsDoc.SIZE_MAX && land.get("stick_r").size == ControlsDoc.SIZE_MIN, "sizes kept within ours");
        check(!land.get("home").shown && !land.get("capture").shown && !land.get("minus").shown, "what the profile has not is hidden");
        check(near(land.get("home").x, Defaults.control("home", true).x), "hidden at the default place");

        check(r.skipped.contains("Pause") && r.skipped.contains("Macro 1") && r.skipped.contains("Fast forward") && r.skipped.contains("Something new"),
                "what has no Switch control is named: " + r.skipped);
        check(r.skipped.contains("tap to hold on Square") && r.skipped.contains("rapid fire on R1"), "hold and rapid fire are named: " + r.skipped);
        check(!r.skipped.contains("Circle"), "a second circle is not a skipped control");

        check(r.portrait != null, "its portrait layout is read");
        Map<String, ControlsDoc.Control> port = byId(r.portrait);
        check(near(port.get("a").x, 0.85f) && near(port.get("b").y, 0.80f) && port.get("b").shown, "the portrait screen's own places");
        check(!port.get("zl").shown && near(port.get("zl").x, Defaults.control("zl", false).x), "hidden at the portrait default place");

        ControlsDoc d = new ControlsDoc();
        d.screens.put("20x11", r.landscape);
        d.screens.put("11x20", r.portrait);
        ControlsDoc back = ControlsDoc.read(d.write());   // numbers are written to 5 places, so the written text is compared
        check(back.write().equals(d.write()) && back.screens.get("20x11").size() == ControlsDoc.IDS.length, "our document takes it as it is");

        Armsx2Import.Result plain = Armsx2Import.read("{\"layout\":{\"buttons\":[" + button("CROSS", 0.5, 0.5, 64, "") + "]}}");
        check("ARMSX2 profile".equals(plain.name) && plain.portrait == null && plain.taken == 1, "no name and no portrait layout");

        refused("{\"name\":\"x\"}", "This file is not an ARMSX2 touch profile.");
        refused("not json", "This file is not an ARMSX2 touch profile.");
        refused("{\"layout\":{\"buttons\":[" + button("PAUSE", 0.5, 0.5, 48, "") + "]}}", "This ARMSX2 touch profile has no buttons of a controller.");
        check(Armsx2Import.looksLike(dev.peanuts.ctl.Json.read(PROFILE)) && !Armsx2Import.looksLike(dev.peanuts.ctl.Json.read("{\"format\":\"peanuts-controls\"}")),
                "told apart from our document");
        System.out.println("ok");
    }

    private static Map<String, ControlsDoc.Control> byId(List<ControlsDoc.Control> cs) {
        Map<String, ControlsDoc.Control> m = new HashMap<>();
        for (ControlsDoc.Control c : cs) m.put(c.id, c);
        return m;
    }

    private static void refused(String text, String words) {
        try {
            Armsx2Import.read(text);
        } catch (IllegalArgumentException e) {
            check(words.equals(e.getMessage()), "refused with the player's words: " + e.getMessage());
            return;
        }
        throw new AssertionError("not refused: " + text);
    }
}
