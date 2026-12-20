package dev.peanuts.touch;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * A RetroArch overlay (its .cfg text) turned into the controls of one screen, so an import never keeps RetroArch's format: only ours is stored and
 * exported. Written from the overlay format's description: lines {@code key = value} (a value may be quoted, {@code #} starts a comment),
 * {@code overlays} (how many), and for overlay i {@code overlayI_descs}, {@code overlayI_normalized}, {@code overlayI_rect} ("x,y,w,h", where it sits on the
 * screen) and {@code overlayI_descJ = "names,x,y,shape,range_x,range_y"}: the names (several with {@code |} press together), the centre and the half width
 * and half height, fractions of the screen when normalized. The overlay with the most buttons we know is taken (a file's others are its menu or
 * other pages). RetroPad names map to the Switch button in the same place (a b x y l r, l2 → ZL, r2 → ZR, l3, r3, start → +, select → −); the four
 * directions (and their diagonals) become the D-pad over their area, {@code dpad_area} too; {@code analog_left} / {@code analog_right} the sticks;
 * {@code menu_toggle} Home and {@code screenshot} Capture; a desc that presses several buttons, or a button a second time, an added button. What has
 * no Switch button (hotkeys, the next overlay) is left out and listed. A control the overlay does not have is hidden at its default place.
 */
public final class OverlayImport {
    private OverlayImport() {}

    private static final int MAX_OVERLAYS = 16, MAX_DESCS = 128;

    /** The screen's controls, the names left out, and how many controls came from the overlay */
    public static final class Result {
        public final List<ControlsDoc.Control> controls = new ArrayList<>();
        public final Set<String> skipped = new LinkedHashSet<>();
        public int taken;
    }

    /** Whether a file's text is a RetroArch overlay rather than our layout (which is JSON) */
    public static boolean looksLike(String text) { return !text.trim().startsWith("{"); }

    /**
     * The overlay in text for a landscape screen of w x h units (TouchControls' units, at Size 100 %); throws IllegalArgumentException with what a player
     * is told when it is not an overlay or has nothing we can use
     */
    public static Result read(String text, float w, float h) {
        Map<String, String> kv = keys(text);
        int overlays = count(kv.get("overlays"), MAX_OVERLAYS);
        if (overlays == 0) throw new IllegalArgumentException("This file is neither a Peanuts controller (.pnc) nor a RetroArch overlay.");
        Result best = null;
        for (int i = 0; i < overlays; i++) {
            Result r = overlay(kv, "overlay" + i + "_", w, h);
            if (r != null && (best == null || r.taken > best.taken)) best = r;
        }
        if (best == null) throw new IllegalArgumentException("This RetroArch overlay places its buttons in pixels of its picture. Only overlays with normalized positions can be read.");
        if (best.taken == 0) throw new IllegalArgumentException("This RetroArch overlay has no buttons of a controller.");
        return best;
    }

    /** One overlay's controls; null when it is not normalized (its positions are pixels of a picture we do not have) */
    private static Result overlay(Map<String, String> kv, String o, float w, float h) {
        int descs = count(kv.get(o + "descs"), MAX_DESCS);
        if (descs > 0 && !"true".equalsIgnoreCase(kv.get(o + "normalized"))) return null;
        float[] rect = numbers(kv.get(o + "rect"), 4);
        if (rect == null || rect[2] <= 0 || rect[3] <= 0) rect = new float[] {0, 0, 1, 1};
        // shortcut: an overlay that is not full_screen is placed over the whole view too, not over the picture; fine for 16:9 overlays on a 16:9-ish screen
        Map<String, ControlsDoc.Control> placed = new HashMap<>();
        List<ControlsDoc.Control> extras = new ArrayList<>();
        float[] pad = null;   // the directions' area: left, top, right, bottom in units
        Result r = new Result();
        for (int j = 0; j < descs; j++) {
            String d = kv.get(o + "desc" + j);
            if (d == null) continue;
            String[] f = d.split(",");
            if (f.length < 6) continue;
            float[] n = numbers(f[1] + "," + f[2] + "," + f[4] + "," + f[5], 4);
            if (n == null) continue;
            float x = rect[0] + n[0] * rect[2], y = rect[1] + n[1] * rect[3];
            float rx = Math.abs(n[2] * rect[2]) * w, ry = Math.abs(n[3] * rect[3]) * h;   // half width and half height in units
            List<String> presses = new ArrayList<>();
            String own = null;
            boolean directions = true;
            for (String name : f[0].trim().toLowerCase(Locale.ROOT).split("\\|")) {
                String id = id(name.trim()), press = press(name.trim());
                if (id == null && press == null) { if (!name.trim().isEmpty() && !"null".equals(name.trim())) r.skipped.add(name.trim()); continue; }
                if (!"dpad".equals(id)) directions = false;
                if (press != null) presses.add(press);
                own = own == null ? id : own;
            }
            if (own == null) continue;
            if (directions) {   // up, down, left, right, their diagonals, dpad_area: the D-pad over all of them
                float[] a = {x * w - rx, y * h - ry, x * w + rx, y * h + ry};
                pad = pad == null ? a : new float[] {Math.min(pad[0], a[0]), Math.min(pad[1], a[1]), Math.max(pad[2], a[2]), Math.max(pad[3], a[3])};
                continue;
            }
            float radius = (float) Math.sqrt(rx * ry);   // a round control as large as the desc's area
            if (presses.size() <= 1 && !placed.containsKey(own)) {
                placed.put(own, at(own, x, y, radius));
                r.taken++;
            } else if (!presses.isEmpty()) {
                ControlsDoc.Control c = at("extra" + (extras.size() + 1), x, y, radius);
                c.presses = presses;
                extras.add(c);
            }
        }
        if (pad != null) {
            placed.put("dpad", at("dpad", (pad[0] + pad[2]) / 2 / w, (pad[1] + pad[3]) / 2 / h, Math.max(pad[2] - pad[0], pad[3] - pad[1]) / 2));
            r.taken++;
        }
        int host = 0;
        for (String id : ControlsDoc.IDS) {
            ControlsDoc.Control c = placed.get(id);
            if (c == null) { c = Defaults.control(id, true); c.shown = false; }   // the overlay has none: hidden where the default has it
            r.controls.add(c);
            if (c.host()) host++;
        }
        for (ControlsDoc.Control c : extras) {
            if (host >= ControlsDoc.HOST_MAX) { r.skipped.add(ControlsDoc.label(c)); continue; }
            r.controls.add(c);
            host++;
            r.taken++;
        }
        return r;
    }

    /** A control of ours at an overlay's centre (kept on the screen) and radius in units */
    private static ControlsDoc.Control at(String id, float x, float y, float radius) {
        ControlsDoc.Control c = ControlsDoc.control(id, Math.max(0, Math.min(1, x)), Math.max(0, Math.min(1, y)));
        c.size = Math.max(ControlsDoc.SIZE_MIN, Math.min(ControlsDoc.SIZE_MAX, radius / ControlsDoc.baseRadius(id)));
        return c;
    }

    /** Our control for a RetroPad name ("dpad" for the directions), null for one without a Switch control */
    static String id(String name) {
        switch (name) {
            case "a": case "b": case "x": case "y": case "l": case "r": case "l3": case "r3": return name;
            case "l2": return "zl";
            case "r2": return "zr";
            case "start": return "plus";
            case "select": return "minus";
            case "up": case "down": case "left": case "right": case "dpad_area": return "dpad";
            case "analog_left": return "stick_l";
            case "analog_right": return "stick_r";
            case "menu_toggle": return "home";
            case "screenshot": return "capture";
            default: return null;
        }
    }

    /** The Switch button a RetroPad name presses (ControlsDoc.PRESS), null for a stick, the D-pad's area, Home, Capture or a name without one */
    static String press(String name) {
        String id = id(name);
        if (id == null) return null;
        switch (name) {
            case "up": case "down": case "left": case "right": return name;
            case "dpad_area": case "analog_left": case "analog_right": case "menu_toggle": case "screenshot": return null;
            default: return id;
        }
    }

    /** The file's keys and values: the last of a key counts, quotes taken off, comments and other lines skipped */
    static Map<String, String> keys(String text) {
        Map<String, String> kv = new HashMap<>();
        for (String line : text.split("\n")) {
            String t = line.trim();
            if (t.isEmpty() || t.startsWith("#")) continue;
            int eq = t.indexOf('=');
            if (eq <= 0) continue;
            String v = t.substring(eq + 1).trim();
            if (v.startsWith("\"")) { int end = v.indexOf('"', 1); v = end > 0 ? v.substring(1, end) : v.substring(1); }
            else { int hash = v.indexOf('#'); if (hash >= 0) v = v.substring(0, hash).trim(); }
            kv.put(t.substring(0, eq).trim().toLowerCase(Locale.ROOT), v);
        }
        return kv;
    }

    /** A count from 0 to max; 0 when missing or not a number */
    private static int count(String v, int max) {
        try { return v == null ? 0 : Math.max(0, Math.min(max, Integer.parseInt(v.trim()))); } catch (NumberFormatException e) { return 0; }
    }

    /** n finite numbers separated by commas, null when the text is not that */
    private static float[] numbers(String v, int n) {
        if (v == null) return null;
        String[] f = v.split(",");
        if (f.length != n) return null;
        float[] out = new float[n];
        try {
            for (int i = 0; i < n; i++) { out[i] = Float.parseFloat(f[i].trim()); if (!Float.isFinite(out[i])) return null; }
        } catch (NumberFormatException e) { return null; }
        return out;
    }
}
