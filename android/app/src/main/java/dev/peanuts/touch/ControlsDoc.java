package dev.peanuts.touch;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.regex.Pattern;

import dev.peanuts.ctl.Json;

/**
 * The on-screen controller's layout as one JSON document, recognised by its "format" field ("peanuts-controls", version 1): a look (the colours and, in an
 * exported file, the overall size and opacity) and one list of controls per screen shape. The shape key is TouchControls' (the view's size in steps of 40
 * units, "20x9"). Each control has its id, its kind, the Switch buttons it presses (buttons only), its centre as a fraction of the view, its size (0.5 to
 * 4.0 times its base radius), whether it is shown, for a stick which one and its mode, and for the D-pad its style (round, or cross: a "+"; written only
 * for a cross, and a style this version does not know is round), and its own look over the layout's when it has one: its colour ("color", #RRGGBB) and
 * opacity ("opacity", 0.1 to 1; written only when set). A newer version is refused. Fields this version does not know (a newer Peanuts' additions) are
 * kept where they were, on the document, its look, each screen and each control, and written back there, so they survive this version's editor and
 * Export (extra). A screen shape the layout lacks can take its nearest screen (nearest).
 * Pure Java (no Android): checked on the JVM (ControlsDocJvmTest). Stored in the touch_controls pref "layout".
 */
public final class ControlsDoc {
    public static final String FORMAT = "peanuts-controls";
    public static final int VERSION = 1;
    /** The most controls one screen sends to the host (input_map.h NXT_MAX) */
    public static final int HOST_MAX = 24;
    public static final float SIZE_MIN = 0.5f, SIZE_MAX = 4f;
    /** A control's own opacity */
    public static final float OPACITY_MIN = 0.1f;

    public static final String BUTTON = "button", DPAD = "dpad", STICK = "stick", HOME = "home", CAPTURE = "capture";
    public static final String[] MODES = {"fixed", "floating", "hidden", "swipe"};
    /** The D-pad's styles: a disc (the default) or a cross, a "+" of four arms */
    public static final String ROUND = "round", CROSS = "cross";
    /** Every control a layout has, in the order the host gets them (today's order, so ties in the host's hit test fall the same way) */
    public static final String[] IDS = {"zl", "l", "zr", "r", "minus", "plus", "stick_l", "dpad", "l3", "a", "b", "x", "y", "stick_r", "r3", "home", "capture"};
    /** The Switch buttons a control can press, at their bit (DM_BTN_*, dm/host/dm_input.h) */
    public static final String[] PRESS = {"a", "b", "x", "y", "l3", "r3", "l", "r", "zl", "zr", "plus", "minus", "left", "up", "right", "down"};
    private static final Pattern EXTRA = Pattern.compile("extra[1-9][0-9]?"), SHAPE = Pattern.compile("[0-9]{1,4}x[0-9]{1,4}"),
            COLOR = Pattern.compile("#([0-9A-Fa-f]{6}|[0-9A-Fa-f]{8})");

    /** The fields this version knows on the document, its look, a screen and a control; any other is kept in extra */
    private static final Set<String> DOC_FIELDS = Set.of("format", "version", "name", "look", "screens"), LOOK_FIELDS = Set.of("preset", "base", "colors", "opacity", "size"),
            SCREEN_FIELDS = Set.of("controls"), CONTROL_FIELDS = Set.of("id", "kind", "presses", "stick", "mode", "x", "y", "size", "shown", "style", "color", "opacity");

    public static final class Control {
        public String id, kind, stick, mode;
        public String style;   // the D-pad only: ROUND or CROSS
        /** Its own look: its fill (#RRGGBB) over the layout look's, its opacity (0.1 to 1) over the overall one; null and NaN: as the others */
        public String color;
        public float opacity = Float.NaN;
        /** Its fields this version does not know, as read (JSON values), written back after the known ones */
        public final Map<String, Object> extra = new LinkedHashMap<>();
        public List<String> presses;   // buttons only
        public float x, y, size = 1;
        public boolean shown = true;

        public Control copy() {
            Control c = new Control();
            c.id = id; c.kind = kind; c.stick = stick; c.mode = mode; c.style = style; c.presses = presses == null ? null : new ArrayList<>(presses);
            c.x = x; c.y = y; c.size = size; c.shown = shown; c.color = color; c.opacity = opacity; c.extra.putAll(extra);
            return c;
        }

        /** The control's host bits: its presses for a button, the four directions for the D-pad */
        public long bits() {
            if (DPAD.equals(kind)) return bit("up") | bit("down") | bit("left") | bit("right");
            long b = 0;
            if (presses != null) for (String p : presses) b |= bit(p);
            return b;
        }

        /** Whether the host gets it (Home and Capture stay in the launcher) */
        public boolean host() { return BUTTON.equals(kind) || DPAD.equals(kind) || STICK.equals(kind); }

        @Override public boolean equals(Object o) {
            if (!(o instanceof Control)) return false;
            Control c = (Control) o;
            return id.equals(c.id) && kind.equals(c.kind) && java.util.Objects.equals(stick, c.stick) && java.util.Objects.equals(mode, c.mode)
                    && java.util.Objects.equals(style, c.style) && java.util.Objects.equals(presses, c.presses) && x == c.x && y == c.y && size == c.size
                    && shown == c.shown && java.util.Objects.equals(color, c.color) && Float.compare(opacity, c.opacity) == 0 && extra.equals(c.extra);
        }

        @Override public int hashCode() { return id.hashCode(); }
    }

    /** The colours (PR D), and the overall size and opacity of an exported file (the app keeps those in its own prefs); NaN = not given */
    public static final class Look {
        public String preset = "default", base;
        public final Map<String, String> colors = new LinkedHashMap<>();
        public float opacity = Float.NaN, size = Float.NaN;
        /** Its fields this version does not know, kept as read */
        public final Map<String, Object> extra = new LinkedHashMap<>();
    }

    public String name = "My layout";
    public Look look = new Look();
    /** Per screen shape, its controls; a shape that is missing takes the default for its orientation */
    public final Map<String, List<Control>> screens = new LinkedHashMap<>();
    /** The document's fields this version does not know, and each screen's (by its shape), kept as read */
    public final Map<String, Object> extra = new LinkedHashMap<>();
    public final Map<String, Map<String, Object>> screenExtra = new LinkedHashMap<>();

    /** Whether text is a colour of the format: #RRGGBB, or #RRGGBBAA whose alpha is not used */
    public static boolean isColor(String text) { return text != null && COLOR.matcher(text).matches(); }

    private static long bit(String press) { int i = Arrays.asList(PRESS).indexOf(press); return i < 0 ? 0 : 1L << i; }

    /** The kind a known id has, null for an unknown id */
    public static String kindOf(String id) {
        if (id == null) return null;
        switch (id) {
            case "dpad": return DPAD;
            case "stick_l": case "stick_r": return STICK;
            case "home": return HOME;
            case "capture": return CAPTURE;
            default: return Arrays.asList(IDS).contains(id) || EXTRA.matcher(id).matches() ? BUTTON : null;
        }
    }

    /** A control's radius at size 1, in units of 1/135 inch (TouchControls' units) */
    public static float baseRadius(String id) {
        switch (id) {
            case "stick_l": return 60;
            case "stick_r": return 54;
            case "dpad": return 50;
            case "minus": case "plus": case "l3": case "r3": case "home": case "capture": return 17;
            default: return 25;   // face buttons, shoulders, added buttons
        }
    }

    /** A Switch button's name on a control: A, ZL, −, +, L3, and the D-pad's directions as arrows */
    public static String pressName(String p) {
        switch (p) {
            case "minus": return "−";
            case "plus": return "+";
            case "left": return "←";
            case "up": return "↑";
            case "right": return "→";
            case "down": return "↓";
            default: return p.toUpperCase(java.util.Locale.ROOT);
        }
    }

    /** What a button shows: its own name while it presses just that, else what it presses ("A+B"); empty for a stick, the D-pad, Home and Capture (drawn) */
    public static String label(Control c) {
        if (!BUTTON.equals(c.kind)) return "";
        if (c.presses != null && c.presses.size() == 1 && c.presses.get(0).equals(c.id)) return pressName(c.id);
        StringBuilder b = new StringBuilder();
        if (c.presses != null) for (String p : c.presses) b.append(b.length() > 0 ? "+" : "").append(pressName(p));
        return b.toString();
    }

    /** A control as it is when nothing is set: shown, size 1, a button pressing its own name, a stick fixed, the D-pad round */
    public static Control control(String id, float x, float y) {
        Control c = new Control();
        c.id = id; c.kind = kindOf(id); c.x = x; c.y = y;
        if (BUTTON.equals(c.kind)) c.presses = Arrays.asList(PRESS).contains(id) ? new ArrayList<>(List.of(id)) : new ArrayList<>();
        if (STICK.equals(c.kind)) { c.stick = id.equals("stick_l") ? "left" : "right"; c.mode = "fixed"; }
        if (DPAD.equals(c.kind)) c.style = ROUND;
        return c;
    }

    // ---- Reading ----
    /** The document in text; throws IllegalArgumentException with what a player is told (the file is changed nothing by a failure) */
    public static ControlsDoc read(String text) {
        Object root;
        try { root = Json.read(text == null ? "" : text); } catch (IllegalArgumentException e) { throw bad(); }
        if (!(root instanceof Map) || !FORMAT.equals(((Map<?, ?>) root).get("format"))) throw bad();
        Map<?, ?> m = (Map<?, ?>) root;
        Object v = m.get("version");
        if (!(v instanceof Integer) || (Integer) v < 1) throw bad();
        if ((Integer) v > VERSION) throw new IllegalArgumentException("This layout was made by a newer version of Peanuts. Update the app to use it.");
        ControlsDoc d = new ControlsDoc();
        if (m.get("name") instanceof String) d.name = (String) m.get("name");
        if (m.get("look") instanceof Map) d.look = readLook((Map<?, ?>) m.get("look"));
        unknown(m, DOC_FIELDS, d.extra);
        Object s = m.get("screens");
        if (s != null && !(s instanceof Map)) throw damaged("its screens are not a list of screens");
        if (s != null) for (Map.Entry<?, ?> e : ((Map<?, ?>) s).entrySet()) {
            String key = String.valueOf(e.getKey());
            if (!SHAPE.matcher(key).matches()) throw damaged("a screen has no size (" + key + ")");
            if (!(e.getValue() instanceof Map) || !(((Map<?, ?>) e.getValue()).get("controls") instanceof List)) throw damaged("screen " + key + " has no controls");
            d.screens.put(key, controls(key, (List<?>) ((Map<?, ?>) e.getValue()).get("controls")));
            Map<String, Object> se = new LinkedHashMap<>();
            unknown((Map<?, ?>) e.getValue(), SCREEN_FIELDS, se);
            if (!se.isEmpty()) d.screenExtra.put(key, se);
        }
        return d;
    }

    /** The fields of m not in known, into to (as read) */
    private static void unknown(Map<?, ?> m, Set<String> known, Map<String, Object> to) {
        for (Map.Entry<?, ?> e : m.entrySet()) if (e.getKey() instanceof String && !known.contains(e.getKey())) to.put((String) e.getKey(), e.getValue());
    }

    /** The kept fields into a map being written, after its own and never over one of them */
    private static void unknown(Map<String, Object> extra, Map<String, Object> to) {
        for (Map.Entry<String, Object> e : extra.entrySet()) to.putIfAbsent(e.getKey(), e.getValue());
    }

    private static IllegalArgumentException bad() { return new IllegalArgumentException("This file is not an on-screen controller layout."); }
    private static IllegalArgumentException damaged(String what) { return new IllegalArgumentException("This layout cannot be used: " + what + "."); }

    /** A look from its JSON object (a document's or a saved design's); throws as read does */
    public static Look readLook(Map<?, ?> m) {
        Look l = new Look();
        if (m.get("preset") instanceof String) l.preset = (String) m.get("preset");
        if (m.get("base") instanceof String) {
            l.base = (String) m.get("base");
            if (!COLOR.matcher(l.base).matches()) throw damaged("a colour is not a colour (" + l.base + ")");
        }
        if (m.get("colors") instanceof Map) for (Map.Entry<?, ?> e : ((Map<?, ?>) m.get("colors")).entrySet()) {
            String id = String.valueOf(e.getKey()), c = String.valueOf(e.getValue());
            if (kindOf(id) == null) throw damaged("a colour is for a control it does not have (" + id + ")");
            if (!COLOR.matcher(c).matches()) throw damaged("a colour is not a colour (" + c + ")");
            l.colors.put(id, c);
        }
        if (m.containsKey("opacity")) l.opacity = range(m.get("opacity"), 0.1f, 1f, "the opacity is outside 10 to 100 %");
        if (m.containsKey("size")) l.size = range(m.get("size"), 0.6f, 1.5f, "the overall size is outside 60 to 150 %");
        unknown(m, LOOK_FIELDS, l.extra);
        return l;
    }

    private static float range(Object v, float lo, float hi, String what) {
        if (!(v instanceof Number)) throw damaged(what);
        float f = ((Number) v).floatValue();
        if (!(f >= lo - 1e-6f && f <= hi + 1e-6f)) throw damaged(what);
        return Math.max(lo, Math.min(hi, f));
    }

    private static List<Control> controls(String screen, List<?> list) {
        List<Control> out = new ArrayList<>();
        Set<String> seen = new HashSet<>();
        int host = 0;
        for (Object o : list) {
            if (!(o instanceof Map)) throw damaged("screen " + screen + " has something that is not a control");
            Map<?, ?> m = (Map<?, ?>) o;
            String id = m.get("id") instanceof String ? (String) m.get("id") : null, kind = kindOf(id);
            if (kind == null) throw damaged("it has a control this version does not know (" + id + ")");
            if (!seen.add(id)) throw damaged("control " + id + " is there twice on one screen");
            if (m.containsKey("kind") && !kind.equals(m.get("kind"))) throw damaged("control " + id + " is of the wrong kind");
            Control c = control(id, 0, 0);
            c.x = range(m.get("x"), 0, 1, "control " + id + " is placed outside the screen");
            c.y = range(m.get("y"), 0, 1, "control " + id + " is placed outside the screen");
            if (m.containsKey("size")) c.size = range(m.get("size"), SIZE_MIN, SIZE_MAX, "control " + id + " has a size outside 0.5 to 4.0");
            if (m.containsKey("shown")) {
                if (!(m.get("shown") instanceof Boolean)) throw damaged("control " + id + " is neither shown nor hidden");
                c.shown = (Boolean) m.get("shown");
            }
            if (BUTTON.equals(kind) && m.containsKey("presses")) {
                if (!(m.get("presses") instanceof List) || ((List<?>) m.get("presses")).isEmpty()) throw damaged("button " + id + " presses nothing");
                List<String> p = new ArrayList<>();
                for (Object b : (List<?>) m.get("presses")) {
                    if (!Arrays.asList(PRESS).contains(b)) throw damaged("button " + id + " presses a button the Switch does not have (" + b + ")");
                    if (!p.contains(b)) p.add((String) b);
                }
                c.presses = p;
            } else if (BUTTON.equals(kind) && !Arrays.asList(PRESS).contains(id)) throw damaged("button " + id + " presses nothing");
            if (STICK.equals(kind) && m.containsKey("mode")) {
                Object md = m.get("mode");
                if (!Arrays.asList(MODES).contains(md) || "swipe".equals(md) && !"stick_r".equals(id)) throw damaged("stick " + id + " has a mode it cannot have (" + md + ")");
                c.mode = (String) md;
            }
            if (DPAD.equals(kind) && CROSS.equals(m.get("style"))) c.style = CROSS;
            if (m.containsKey("color")) {
                if (!(m.get("color") instanceof String) || !isColor((String) m.get("color"))) throw damaged("control " + id + " has a colour that is not a colour (" + m.get("color") + ")");
                c.color = (String) m.get("color");
            }
            if (m.containsKey("opacity")) c.opacity = range(m.get("opacity"), OPACITY_MIN, 1f, "control " + id + " has an opacity outside 10 to 100 %");
            unknown(m, CONTROL_FIELDS, c.extra);
            if (c.host() && ++host > HOST_MAX) throw damaged("screen " + screen + " has more than " + HOST_MAX + " controls");
            out.add(c);
        }
        return out;
    }

    // ---- Writing ----
    public String write() {
        Map<String, Object> m = new LinkedHashMap<>();
        m.put("format", FORMAT);
        m.put("version", VERSION);
        m.put("name", name);
        m.put("look", lookMap(look));
        Map<String, Object> sc = new LinkedHashMap<>();
        for (Map.Entry<String, List<Control>> e : screens.entrySet()) {
            List<Object> cs = new ArrayList<>();
            for (Control c : e.getValue()) {
                Map<String, Object> o = new LinkedHashMap<>();
                o.put("id", c.id);
                o.put("kind", c.kind);
                if (BUTTON.equals(c.kind)) o.put("presses", c.presses == null ? List.of() : new ArrayList<>(c.presses));
                if (STICK.equals(c.kind)) { o.put("stick", c.stick); o.put("mode", c.mode); }
                if (CROSS.equals(c.style)) o.put("style", CROSS);   // round, the default, is not written: a file without it reads the same in any version
                o.put("x", num(c.x));
                o.put("y", num(c.y));
                o.put("size", num(c.size));
                o.put("shown", c.shown);
                if (c.color != null) o.put("color", c.color);
                if (!Float.isNaN(c.opacity)) o.put("opacity", num(c.opacity));
                unknown(c.extra, o);
                cs.add(o);
            }
            Map<String, Object> s = new LinkedHashMap<>();
            s.put("controls", cs);
            if (screenExtra.containsKey(e.getKey())) unknown(screenExtra.get(e.getKey()), s);
            sc.put(e.getKey(), s);
        }
        m.put("screens", sc);
        unknown(extra, m);
        return Json.write(m);
    }

    /** A look as its JSON object */
    public static Map<String, Object> lookMap(Look look) {
        Map<String, Object> lk = new LinkedHashMap<>();
        lk.put("preset", look.preset);
        lk.put("base", look.base);
        lk.put("colors", new LinkedHashMap<>(look.colors));
        if (!Float.isNaN(look.opacity)) lk.put("opacity", num(look.opacity));
        if (!Float.isNaN(look.size)) lk.put("size", num(look.size));
        unknown(look.extra, lk);
        return lk;
    }

    /** 5 decimals: a hundredth of a pixel on a 2400 px screen, so a placed control comes back where it was */
    private static Double num(float v) { return Math.round(v * 1e5) / 1e5; }

    // ---- Pixels ----
    /**
     * Where a list's controls go in a w x h view: {cx[], cy[], r[]} in list order, r = base radius × size × d (d = pixels per unit × overall size × fit);
     * a hidden control gets r = 0. Each is kept inside the view. With overlap (the defaults only, never controls a player
     * placed), what overlaps is first pushed apart, the later control towards the middle, as the layout before always did
     */
    public static float[][] place(List<Control> cs, int w, int h, float d, boolean overlap) {
        int n = cs.size();
        float[] cx = new float[n], cy = new float[n], r = new float[n];
        for (int i = 0; i < n; i++) {
            Control c = cs.get(i);
            cx[i] = c.x * w; cy[i] = c.y * h;
            r[i] = c.shown ? baseRadius(c.id) * c.size * d : 0;
        }
        if (overlap)
            for (int pass = 0; pass < 4; pass++)
                for (int j = 0; j < n; j++)
                    for (int i = 0; i < j; i++) {
                        if (r[i] == 0 || r[j] == 0) continue;
                        float dx = cx[j] - cx[i], dy = cy[j] - cy[i], need = r[i] + r[j] + 2 * d;
                        if (dx * dx + dy * dy >= need * need) continue;
                        float move = (float) Math.sqrt(Math.max(0, need * need - dy * dy)) - Math.abs(dx);
                        cx[j] += cx[j] < w / 2f ? move : -move;
                    }
        for (int i = 0; i < n; i++) {
            if (r[i] == 0) continue;
            cx[i] = Math.max(r[i], Math.min(w - r[i], cx[i]));
            cy[i] = Math.max(r[i], Math.min(h - r[i], cy[i]));
        }
        return new float[][] {cx, cy, r};
    }

    // shortcut: a fixed limit; a screen of another shape is used when its aspect is within 1.35 times this one's (a phone's 20x9 on a Thor's 20x11), not for
    // a foldable's outer and inner screens, whose own default stays. Widen it if shared layouts look stretched less than the default would
    static final double NEAR = 1.35;

    /**
     * The screen of shapes to draw on a screen of shape that has none of its own: the same orientation (wide or tall, as TouchControls' w >= h) with the
     * nearest aspect, within NEAR; on a tie the nearest size, then the first in order. Null when none fits (the default is drawn). The positions are
     * fractions of the view, so the controls keep their places relative to it
     */
    public static String nearest(Collection<String> shapes, String shape) {
        int[] s = dims(shape);
        if (s == null) return null;
        String best = null; double bd = 0, bs = 0;
        for (String k : shapes) {
            int[] o = dims(k);
            if (o == null || k.equals(shape) || (o[0] >= o[1]) != (s[0] >= s[1])) continue;
            double d = Math.abs(Math.log((double) o[0] / o[1] * s[1] / s[0])), size = Math.abs((double) o[0] * o[1] - (double) s[0] * s[1]);
            if (d > Math.log(NEAR) + 1e-9) continue;
            if (best == null || d < bd - 1e-9 || Math.abs(d - bd) <= 1e-9 && size < bs) { best = k; bd = d; bs = size; }
        }
        return best;
    }

    /** Whether text is a screen shape key ("20x11") */
    public static boolean isShape(String text) { return dims(text) != null; }

    private static int[] dims(String shape) {
        if (shape == null || !SHAPE.matcher(shape).matches()) return null;
        int x = shape.indexOf('x'), w = Integer.parseInt(shape.substring(0, x)), h = Integer.parseInt(shape.substring(x + 1));
        return w > 0 && h > 0 ? new int[] {w, h} : null;
    }

    /** A list's deep copy */
    public static List<Control> copy(List<Control> cs) {
        List<Control> out = new ArrayList<>();
        for (Control c : cs) out.add(c.copy());
        return out;
    }
}
