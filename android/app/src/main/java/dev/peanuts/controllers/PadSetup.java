package dev.peanuts.controllers;

import java.util.Locale;

/**
 * One controller model's own setup (the Controllers page and its set-up): the layout its face buttons are labelled in, whether A is the button labelled A
 * or the one on the right as on a Switch, its button map (the host's DM_PAD_MAP form, "" for the default), each stick's dead zone and range, and how strong
 * it rumbles. Kept per model (vendor, product, name: two of the same controller share it). Plain Java, so ControllersJvmTest checks it on the JVM.
 */
public final class PadSetup {
    public static final int UNKNOWN = 0, XBOX = 1, NINTENDO = 2, PLAYSTATION = 3;
    /** Rumble strength: off, weak, normal, strong; the factor on the game's rumble */
    public static final float[] RUMBLE = {0f, 0.5f, 1f, 1.5f};
    public static final String[] RUMBLE_NAMES = {"Off", "Weak", "Normal", "Strong"};

    public int layout = UNKNOWN;
    public boolean aByLabel = true;          // Xbox and PlayStation layouts: A is the button labelled A (or the bottom one); false: the right one, as on a Switch
    public String map = "";                  // DM_PAD_MAP form, "" for the default
    public float dzLeft = -1, dzRight = -1;  // 0..0.9; -1: the default (10 %)
    public float rangeLeft = 1, rangeRight = 1;   // 0.5..1.5
    public int rumble = 2;
    public boolean setUp;                    // the set-up ran to its end

    /**
     * The model's key: vendor and product ID with its name, so a genuine Switch Pro (057e:2009, by letter) and a clone that is also called "Pro Controller"
     * (by position) are two models. A pad AYN's mapping service re-sends on the Thor under AYN's IDs keeps only its name: "sent:" and the name (sentKey),
     * where PadPrefs also keeps a copy of the setup the pad has when it comes direct (its keys arrive the same on both paths, checked on the Thor with a
     * Switch Pro), so one setup serves both. Vendor and product ID alone for a pad without a name
     */
    public static String key(int vendor, int product, String name) {
        String n = name == null ? "" : name.trim(), ids = String.format(Locale.ROOT, "%04x:%04x", vendor & 0xffff, product & 0xffff);
        return n.isEmpty() ? ids : sentOn(vendor, n) ? sentKey(n) : ids + ":" + n;
    }

    /** Sent on by AYN's mapping service: AYN's vendor ID with another controller's name (not AYN's own controls) */
    public static boolean sentOn(int vendor, String name) { return vendor == PadKind.AYN && !PadKind.aynOwn(name); }

    /** Where the setup a pad AYN's service re-sends shares with the pad as it comes direct is kept: "sent:" and its name, null without a name */
    public static String sentKey(String name) { String n = name == null ? "" : name.trim(); return n.isEmpty() ? null : "sent:" + n; }

    /** The key a setup had before it was kept per vendor, product and name: the name alone (the IDs without one), read when the new key has none */
    public static String oldKey(int vendor, int product, String name) {
        String n = name == null ? "" : name.trim();
        return n.isEmpty() ? String.format(Locale.ROOT, "%04x:%04x", vendor & 0xffff, product & 0xffff) : n;
    }

    /** The layout a kind of controller has before any set-up */
    public static int layoutOf(PadKind k) { return layoutOf(k, false); }

    /** The same; thor: on an AYN Thor, whose own controls carry Nintendo's letters (X on top, A on the right) */
    public static int layoutOf(PadKind k, boolean thor) {
        switch (k) {
            case PS4: case PS5: return PLAYSTATION;
            case SWITCH_PRO: case JOYCON: case WIIU_PRO: return NINTENDO;
            case HANDHELD: return thor ? NINTENDO : XBOX;
            default: return XBOX;
        }
    }

    /**
     * Where a controller's face buttons sit before any set-up (keycode name to part, as the set-up records them): Android's positions (BUTTON_A at the bottom),
     * except controllers that send by letter: the AYN Thor's own controls (its A on the right is BUTTON_A, its X on top BUTTON_X), the Switch Pro
     * Controller, whose key layout in Android (Vendor_057e_Product_2009.kl) makes its right button BUTTON_A, and a Nintendo-style pad that AYN's mapping
     * service re-sends under AYN's IDs (it sends by letter: a Switch Pro's A as BTN_SOUTH, BUTTON_A on the Thor). "" for Android's positions.
     */
    public static String defaultParts(String drawing, int vendor, int product) {
        boolean resentNintendo = vendor == 0x2020 && ("pro".equals(drawing) || "joycon".equals(drawing));
        return "thor".equals(drawing) || vendor == 0x057e && product == 0x2009 || resentNintendo ? "BUTTON_A=east,BUTTON_B=south,BUTTON_X=north,BUTTON_Y=west" : "";
    }

    // ---- The Buttons list: which button of the controller presses which Switch button ----

    /** The Switch buttons the list shows, in its order */
    public static final String[] SWITCH_ROWS = {"A", "B", "X", "Y", "L", "R", "ZL", "ZR", "LS", "RS", "PLUS", "MINUS"};
    /** The keys a map can name (input_map.h's sources), and what the host gives each without a map: by position (Android's bottom one is the Switch's B) */
    static final String[] SOURCES = {"BUTTON_A", "BUTTON_B", "BUTTON_X", "BUTTON_Y", "BUTTON_L1", "BUTTON_R1", "BUTTON_L2", "BUTTON_R2", "BUTTON_THUMBL", "BUTTON_THUMBR",
            "BUTTON_START", "BUTTON_SELECT", "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT", "BUTTON_C", "BUTTON_Z"};
    private static final String[] BY_POSITION = {"B", "A", "Y", "X", "L", "R", "ZL", "ZR", "LS", "RS", "PLUS", "MINUS", "UP", "DOWN", "LEFT", "RIGHT", "NONE", "NONE"};

    /** What each key presses: the host's default, then base (DM_PAD_MAP: Settings' or the game's), then the controller's own map over it (as the host does) */
    public static java.util.Map<String, String> effective(String base, String own) {
        java.util.Map<String, String> m = new java.util.LinkedHashMap<>();
        for (int i = 0; i < SOURCES.length; i++) m.put(SOURCES[i], BY_POSITION[i]);
        for (String spec : new String[] {base, own}) {
            if (spec == null) continue;
            for (String e : spec.split(",")) {
                int eq = e.indexOf('=');
                if (eq > 0 && m.containsKey(e.substring(0, eq).trim())) m.put(e.substring(0, eq).trim(), e.substring(eq + 1).trim());
            }
        }
        return m;
    }

    /** The key that presses a Switch button, null for none */
    public static String sourceOf(java.util.Map<String, String> eff, String sw) {
        for (java.util.Map.Entry<String, String> e : eff.entrySet()) if (e.getValue().equals(sw)) return e.getKey();
        return null;
    }

    /** The controller's own map after src is set to press sw; the key that pressed sw before takes what src pressed (a swap, as Button mapping does) */
    public static String change(String base, String own, String sw, String src) {
        java.util.Map<String, String> eff = effective(base, own);
        if (!eff.containsKey(src)) return own;
        String old = sourceOf(eff, sw), was = eff.get(src);
        eff.put(src, sw);
        if (old != null && !old.equals(src)) eff.put(old, was);
        return over(base, eff);
    }

    /** The face buttons' targets swapped between by-label and by-position (A with B, X with Y), as the controller's own map */
    public static String swapFaces(String base, String own) {
        java.util.Map<String, String> eff = effective(base, own);
        String[][] pairs = {{"A", "B"}, {"X", "Y"}};
        for (java.util.Map.Entry<String, String> e : eff.entrySet())
            for (String[] p : pairs) { if (e.getValue().equals(p[0])) { e.setValue(p[1]); break; } if (e.getValue().equals(p[1])) { e.setValue(p[0]); break; } }
        return over(base, eff);
    }

    /**
     * The controller's own map after the set-up. found: what the set-up found (SetupSteps.map), as it presses the Switch's buttons. What it keeps of that is
     * what differs from the app's default mapping (def, the same for every controller), not from Settings' (base): only what this controller's hardware sends
     * elsewhere, or the player's "A is the right one", so Settings' mapping, a game's own and a game profile's still apply to the rest. What the player moved
     * in the Buttons list (against base) stays moved: after an earlier set-up (before: its map, setupMap) each Switch button moved there stays moved; without
     * one (before null), a key this set-up did not find keeps what own gave it.
     */
    public static String afterSetup(String base, String def, String own, String before, String found) {
        String fix = over(def, effective(def, found));
        java.util.Map<String, String> eff = effective(base, fix), plain = effective(base, fix), had = effective(base, own);
        java.util.Set<String> named = names(found);
        if (before == null) {
            for (String k : names(own)) if (!named.contains(k) && eff.containsKey(k)) eff.put(k, had.get(k));
        } else {
            java.util.Map<String, String> was = effective(base, over(def, effective(def, before))), moved = new java.util.HashMap<>();
            for (String k : SOURCES) if (!was.get(k).equals(had.get(k)) && !"NONE".equals(was.get(k))) moved.putIfAbsent(was.get(k), had.get(k));
            for (java.util.Map.Entry<String, String> e : eff.entrySet()) { String to = moved.get(e.getValue()); if (to != null) e.setValue(to); }
            for (String k : SOURCES) if ("NONE".equals(was.get(k)) && !"NONE".equals(had.get(k)) && !named.contains(k)) eff.put(k, had.get(k));   // a key with nothing by default that was given a button
        }
        java.util.Set<String> keep = names(fix);   // the set-up's own entries, and every key the moves change
        for (String k : SOURCES) if (!eff.get(k).equals(plain.get(k))) keep.add(k);
        StringBuilder s = new StringBuilder();
        for (String k : SOURCES) if (keep.contains(k)) s.append(s.length() > 0 ? "," : "").append(k).append('=').append(eff.get(k));
        return s.toString();
    }

    /** The map an earlier set-up gave (as SetupSteps.map) from what it found (SetupSteps.parts: keycode name to part), its layout and the A choice */
    public static String setupMap(String found, int layout, boolean aByLabel) {
        String[] face = new String[4];
        String[][] rest = {{"l", "L"}, {"r", "R"}, {"zl", "ZL"}, {"zr", "ZR"}, {"ls", "LS"}, {"rs", "RS"}, {"dup", "UP"}, {"dright", "RIGHT"}, {"plus", "PLUS"}, {"minus", "MINUS"}};
        StringBuilder b = new StringBuilder();
        if (found != null) for (String e : found.split(",")) {
            int eq = e.indexOf('=');
            if (eq <= 0) continue;
            String k = e.substring(0, eq).trim(), part = e.substring(eq + 1).trim();
            int pos = part.equals("north") ? TOP : part.equals("east") ? RIGHT : part.equals("south") ? BOTTOM : part.equals("west") ? LEFT : -1;
            if (pos >= 0) { face[pos] = k; continue; }
            for (String[] r : rest) if (r[0].equals(part)) b.append(b.length() > 0 ? "," : "").append(k).append('=').append(r[1]);
        }
        String f = faceMap(face, layout, aByLabel);
        return f.isEmpty() || b.length() == 0 ? f + b : f + "," + b;
    }

    /** The keys a map names */
    private static java.util.Set<String> names(String spec) {
        java.util.Set<String> s = new java.util.HashSet<>();
        if (spec != null) for (String e : spec.split(",")) { int eq = e.indexOf('='); if (eq > 0) s.add(e.substring(0, eq).trim()); }
        return s;
    }

    /** The entries of eff that differ from base alone: what the controller's own map has to say */
    private static String over(String base, java.util.Map<String, String> eff) {
        java.util.Map<String, String> b = effective(base, "");
        StringBuilder s = new StringBuilder();
        for (java.util.Map.Entry<String, String> e : eff.entrySet())
            if (!e.getValue().equals(b.get(e.getKey()))) s.append(s.length() > 0 ? "," : "").append(e.getKey()).append('=').append(e.getValue());
        return s.toString();
    }

    /** The Switch button's name as the list shows it */
    public static String switchName(String sw) { return sw.equals("PLUS") ? "+" : sw.equals("MINUS") ? "−" : sw; }

    /** What a part of a controller is called on it, in its layout's letters (the Thor's own names on the Thor) */
    public static String partName(String part, int layout, String drawing) {
        if (part == null) return "";
        boolean thor = "thor".equals(drawing);
        String[] face;   // north, east, south, west
        String[] sh;     // l, r, zl, zr, plus, minus
        switch (layout) {
            case NINTENDO: face = new String[] {"X", "A", "B", "Y"}; sh = thor ? new String[] {"L1", "R1", "L2", "R2", "Start", "Select"} : new String[] {"L", "R", "ZL", "ZR", "+", "−"}; break;
            case PLAYSTATION: face = new String[] {"Triangle", "Circle", "Cross", "Square"}; sh = new String[] {"L1", "R1", "L2", "R2", "Options", "Create"}; break;
            case XBOX: face = new String[] {"Y", "B", "A", "X"}; sh = new String[] {"LB", "RB", "LT", "RT", "Menu", "View"}; break;
            default: face = new String[] {"Top button", "Right button", "Bottom button", "Left button"}; sh = new String[] {"L", "R", "ZL", "ZR", "+", "−"}; break;
        }
        switch (part) {
            case "north": return face[0];
            case "east": return face[1];
            case "south": return face[2];
            case "west": return face[3];
            case "l": return sh[0];
            case "r": return sh[1];
            case "zl": return sh[2];
            case "zr": return sh[3];
            case "plus": return sh[4];
            case "minus": return sh[5];
            case "ls": return "Left stick press";
            case "rs": return "Right stick press";
            case "dup": return "D-pad up";
            case "ddown": return "D-pad down";
            case "dleft": return "D-pad left";
            case "dright": return "D-pad right";
            case "home": return "Home";
            default: return part;
        }
    }

    // Android's key names of the face buttons by position: top, right, bottom, left
    public static final int TOP = 0, RIGHT = 1, BOTTOM = 2, LEFT = 3;

    /**
     * The face buttons' part of the map from the set-up: src[pos] is the Android key name the controller sends for the button at each position (TOP, RIGHT,
     * BOTTOM, LEFT). By position the Switch has X on top, A right, B at the bottom, Y left; with aByLabel on an Xbox or PlayStation layout the labels decide:
     * A at the bottom, B right, X left, Y top.
     */
    public static String faceMap(String[] src, int layout, boolean aByLabel) {
        boolean label = aByLabel && (layout == XBOX || layout == PLAYSTATION);
        String[] sw = label ? new String[] {"Y", "B", "A", "X"} : new String[] {"X", "A", "B", "Y"};
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < 4; i++) {
            if (src[i] == null || src[i].isEmpty()) continue;
            if (b.length() > 0) b.append(',');
            b.append(src[i]).append('=').append(sw[i]);
        }
        return b.toString();
    }

    /** The layout from the set-up's "press A": the position the controller's A is at (TOP .. LEFT), UNKNOWN for none (symbols: PlayStation) */
    public static int layoutFromA(int pos) { return pos == BOTTOM ? XBOX : pos == RIGHT ? NINTENDO : UNKNOWN; }

    public String encode() {
        return String.format(Locale.ROOT, "v1;%d;%d;%.2f;%.2f;%.2f;%.2f;%d;%d;%s", layout, aByLabel ? 1 : 0, dzLeft, dzRight, rangeLeft, rangeRight, rumble, setUp ? 1 : 0, map);
    }

    /** A stored setup; the defaults when it cannot be read */
    public static PadSetup decode(String s) {
        PadSetup p = new PadSetup();
        if (s == null || !s.startsWith("v1;")) return p;
        String[] f = s.split(";", 10);
        if (f.length < 10) return p;
        try {
            p.layout = Integer.parseInt(f[1]);
            p.aByLabel = !f[2].equals("0");
            p.dzLeft = clampDz(Float.parseFloat(f[3]));
            p.dzRight = clampDz(Float.parseFloat(f[4]));
            p.rangeLeft = clampRange(Float.parseFloat(f[5]));
            p.rangeRight = clampRange(Float.parseFloat(f[6]));
            p.rumble = Math.max(0, Math.min(3, Integer.parseInt(f[7])));
            p.setUp = f[8].equals("1");
            p.map = f[9];
        } catch (NumberFormatException e) {
            return new PadSetup();
        }
        return p;
    }

    static float clampDz(float v) { return v < 0 ? -1 : Math.min(0.9f, v); }
    static float clampRange(float v) { return v < 0.5f ? 0.5f : Math.min(1.5f, v); }

    /** The parts of the drawing each key presses: Android's positions, the drawing's own (defaultParts), then what the set-up found */
    public static java.util.Map<String, String> parts(String drawing, String found) { return parts(drawing, 0, 0, found); }

    public static java.util.Map<String, String> parts(String drawing, int vendor, int product, String found) {
        String[] parts = {"north", "east", "south", "west", "l", "r", "zl", "zr", "ls", "rs", "dup", "ddown", "dleft", "dright", "plus", "minus", "home"};
        String[] keys = {"BUTTON_Y", "BUTTON_B", "BUTTON_A", "BUTTON_X", "BUTTON_L1", "BUTTON_R1", "BUTTON_L2", "BUTTON_R2", "BUTTON_THUMBL", "BUTTON_THUMBR",
                "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT", "BUTTON_START", "BUTTON_SELECT", "BUTTON_MODE"};
        java.util.Map<String, String> m = new java.util.LinkedHashMap<>();
        for (int i = 0; i < keys.length; i++) m.put(keys[i], parts[i]);
        for (String spec : new String[] {defaultParts(drawing, vendor, product), found}) {
            if (spec == null || spec.isEmpty()) continue;
            for (String e : spec.split(",")) { int eq = e.indexOf('='); if (eq > 0) m.put(e.substring(0, eq), e.substring(eq + 1)); }
        }
        return m;
    }

    /** A dead zone as the page shows it: "10 %" for the default */
    public static String percent(float dz) { return Math.round((dz < 0 ? 0.1f : dz) * 100) + " %"; }
}
