package dev.peanuts.touch;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

import dev.peanuts.ctl.Json;

/**
 * An ARMSX2 touch profile (its &lt;name&gt;.touch.json) turned into our controls, so an import never keeps ARMSX2's format: only ours is stored and
 * exported. The profile is {@code {"name", "layout": {"buttons": [...]}, "portraitLayout"}}; each button is {@code {"id", "x", "y", "size", "on", "hold",
 * "turbo"}}: its centre as a fraction of the screen (as ours), its outer size in dp, whether it is shown, tap to hold and rapid fire. The PlayStation
 * buttons map to the Switch button in the same place (circle → A, cross → B, triangle → X, square → Y; L1 / R1 → L / R, L2 / R2 → ZL / ZR, Start → +,
 * Select → −, L3, R3, the D-pad and both sticks; Screenshot → Capture). What has no Switch control (pause, fast forward, states, macros, pressure, the
 * gun) and tap to hold or rapid fire, which we have no switch for, are left out and listed. A control the profile does not have is hidden at its default
 * place, as the RetroArch import does. Pure Java: checked on the JVM (Armsx2ImportJvmTest).
 */
public final class Armsx2Import {
    private Armsx2Import() {}

    private static final int MAX_BUTTONS = 128;
    /** dp (1/160 inch) to TouchControls' units (1/135 inch) */
    private static final float UNITS_PER_DP = 135f / 160f;

    /** The profile's name, its screens (portrait null when it has none of its own), the names left out and how many controls came from it */
    public static final class Result {
        public String name;
        public List<ControlsDoc.Control> landscape, portrait;
        public final Set<String> skipped = new LinkedHashSet<>();
        public int taken;
    }

    /** Whether parsed JSON is an ARMSX2 touch profile: an object whose layout has a list of buttons */
    public static boolean looksLike(Object root) {
        return root instanceof Map && ((Map<?, ?>) root).get("layout") instanceof Map
                && ((Map<?, ?>) ((Map<?, ?>) root).get("layout")).get("buttons") instanceof List;
    }

    /** The profile in text; throws IllegalArgumentException with what a player is told when it is not one or has nothing we can use */
    public static Result read(String text) {
        Object root;
        try { root = Json.read(text == null ? "" : text); } catch (IllegalArgumentException e) { root = null; }
        if (!looksLike(root)) throw new IllegalArgumentException("This file is not an ARMSX2 touch profile.");
        Map<?, ?> m = (Map<?, ?>) root;
        Result r = new Result();
        r.name = m.get("name") instanceof String && !((String) m.get("name")).trim().isEmpty() ? ((String) m.get("name")).trim() : "ARMSX2 profile";
        r.landscape = screen((Map<?, ?>) m.get("layout"), true, r);
        if (m.get("portraitLayout") instanceof Map && ((Map<?, ?>) m.get("portraitLayout")).get("buttons") instanceof List) {
            int land = r.taken;
            r.taken = 0;
            r.portrait = screen((Map<?, ?>) m.get("portraitLayout"), false, r);
            r.taken = Math.max(land, r.taken);   // the larger screen's count, not both added
        }
        if (r.taken == 0) throw new IllegalArgumentException("This ARMSX2 touch profile has no buttons of a controller.");
        return r;
    }

    /** One screen's controls in our order; what has no Switch control goes to r.skipped, r.taken counts what came from the profile */
    private static List<ControlsDoc.Control> screen(Map<?, ?> layout, boolean landscape, Result r) {
        Map<String, ControlsDoc.Control> placed = new HashMap<>();
        List<?> buttons = (List<?>) layout.get("buttons");
        for (int i = 0; i < Math.min(buttons.size(), MAX_BUTTONS); i++) {
            if (!(buttons.get(i) instanceof Map)) continue;
            Map<?, ?> b = (Map<?, ?>) buttons.get(i);
            String theirs = b.get("id") instanceof String ? (String) b.get("id") : "";
            String id = id(theirs);
            if (id == null) { if (!theirs.isEmpty()) r.skipped.add(name(theirs)); continue; }
            if (placed.containsKey(id)) continue;   // the first of an id counts, as ARMSX2 has one of each
            ControlsDoc.Control c = ControlsDoc.control(id, fraction(b.get("x")), fraction(b.get("y")));
            float dp = number(b.get("size"), 64f);
            c.size = Math.max(ControlsDoc.SIZE_MIN, Math.min(ControlsDoc.SIZE_MAX, dp / 2 * UNITS_PER_DP / ControlsDoc.baseRadius(id)));
            c.shown = !Boolean.FALSE.equals(b.get("on"));
            if (Boolean.TRUE.equals(b.get("hold"))) r.skipped.add("tap to hold on " + name(theirs));
            if (number(b.get("turbo"), 0) > 0) r.skipped.add("rapid fire on " + name(theirs));
            placed.put(id, c);
        }
        List<ControlsDoc.Control> out = new ArrayList<>();
        for (String id : ControlsDoc.IDS) {
            ControlsDoc.Control c = placed.get(id);
            if (c == null) { c = Defaults.control(id, landscape); c.shown = false; }   // the profile has none: hidden where the default has it
            out.add(c);
        }
        r.taken += placed.size();
        return out;
    }

    /** Our control for an ARMSX2 button id, null for one without a Switch control */
    static String id(String theirs) {
        switch (theirs) {
            case "CIRCLE": return "a";
            case "CROSS": return "b";
            case "TRIANGLE": return "x";
            case "SQUARE": return "y";
            case "L1": return "l";
            case "R1": return "r";
            case "L2": return "zl";
            case "R2": return "zr";
            case "START": return "plus";
            case "SELECT": return "minus";
            case "L3": return "l3";
            case "R3": return "r3";
            case "DPAD": return "dpad";
            case "L_STICK": return "stick_l";
            case "R_STICK": return "stick_r";
            case "SCREENSHOT": return "capture";
            default: return null;
        }
    }

    /** An ARMSX2 id as a player reads it: FAST_FORWARD → Fast forward, MACRO1 → Macro 1, R1 as it is */
    static String name(String theirs) {
        if (theirs.matches("[LR][1-3]")) return theirs;
        String s = theirs.toLowerCase(Locale.ROOT).replace('_', ' ').replaceAll("([a-z])([0-9])", "$1 $2").trim();
        return s.isEmpty() ? s : Character.toUpperCase(s.charAt(0)) + s.substring(1);
    }

    private static float fraction(Object v) { return Math.max(0, Math.min(1, number(v, 0.5f))); }

    private static float number(Object v, float otherwise) {
        if (!(v instanceof Number)) return otherwise;
        float f = ((Number) v).floatValue();
        return Float.isFinite(f) ? f : otherwise;
    }
}
