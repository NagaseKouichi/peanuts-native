package dev.peanuts.touch;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

import dev.peanuts.ctl.Json;

/**
 * The on-screen controls' colours, the look of the layout for all games (ControlsDoc.Look): a preset (Default, Light, App theme, Red and blue, Four colors)
 * or Custom, a base colour and each control's own colour or the base. Gives each control's fill and whether its label reads better dark or white on it.
 * Pressed stays white in every look. Saved designs are kept as a list of named looks (touch_controls pref "designs").
 * Pure Java: checked on the JVM (ColorsJvmTest).
 */
public final class Colors {
    private Colors() {}

    public static final String DEFAULT = "default", LIGHT = "light", APP_THEME = "app_theme", RED_BLUE = "red_blue", FOUR = "four_colors", CUSTOM = "custom";
    public static final String[] PRESETS = {DEFAULT, LIGHT, APP_THEME, RED_BLUE, FOUR};
    public static final String[] NAMES = {"Default", "Light", "App theme", "Red and blue", "Four colors"};
    /** No colour of its own: the default dark look, drawn more see-through than a colour */
    public static final int NONE = -1;
    public static final int DARK = 0x121213, LIGHT_FILL = 0xF4F4F6, BLUE = 0x0096C8, RED = 0xE63728;
    private static final List<String> LEFT = List.of("zl", "l", "minus", "l3", "dpad", "stick_l", "capture"),
            RIGHT = List.of("zr", "r", "plus", "r3", "a", "b", "x", "y", "stick_r", "home");
    private static final Map<String, Integer> FOUR_COLORS = Map.of("a", 0xCD2D2D, "b", 0xEBB919, "x", 0x2D5FCD, "y", 0x23964B);

    /** A preset's name for the player ("Custom" for a custom look, Default for one this version does not know) */
    public static String name(ControlsDoc.Look look) {
        if (CUSTOM.equals(look.preset)) return "Custom";
        int i = Arrays.asList(PRESETS).indexOf(look.preset);
        return NAMES[Math.max(0, i)];
    }

    /** Control id's fill (0xRRGGBB) in look, or NONE for the default dark look; accent is the app theme's colour */
    public static int fill(ControlsDoc.Look look, String id, int accent) {
        String own = look.colors.get(id);
        if (own != null) return rgb(own);
        if (look.base != null) return rgb(look.base);
        String p = look.preset == null ? DEFAULT : look.preset;
        switch (p) {
            case LIGHT: return LIGHT_FILL;
            case APP_THEME: return accent & 0xFFFFFF;
            case RED_BLUE: return LEFT.contains(id) ? BLUE : RIGHT.contains(id) ? RED : NONE;
            case FOUR: return FOUR_COLORS.getOrDefault(id, NONE);
            default: return NONE;
        }
    }

    /** A preset as a look: only its name, the colours follow from it */
    public static ControlsDoc.Look preset(String name) {
        ControlsDoc.Look l = new ControlsDoc.Look();
        l.preset = Arrays.asList(PRESETS).contains(name) ? name : DEFAULT;
        return l;
    }

    /** The look as a custom design to change (Custom on the Colors page): one colour for every control becomes the base, the others each control's own */
    public static ControlsDoc.Look custom(ControlsDoc.Look look, int accent) {
        ControlsDoc.Look c = copy(look);
        if (CUSTOM.equals(look.preset)) return c;
        c.preset = CUSTOM;
        if (LIGHT.equals(look.preset) || APP_THEME.equals(look.preset)) { if (c.base == null) c.base = hex(fill(preset(look.preset), "a", accent)); }
        else for (String id : ControlsDoc.IDS) { int f = fill(look, id, accent); if (f != NONE) c.colors.put(id, hex(f)); }
        return c;
    }

    public static ControlsDoc.Look copy(ControlsDoc.Look look) {
        ControlsDoc.Look c = new ControlsDoc.Look();
        c.preset = look.preset; c.base = look.base; c.colors.putAll(look.colors); c.opacity = look.opacity; c.size = look.size; c.extra.putAll(look.extra);
        return c;
    }

    /** The look chosen in place of the one in use: a copy of chosen that keeps the fields of now this version does not know (a newer Peanuts' parts of the
     *  look), where chosen has none of its own */
    public static ControlsDoc.Look replace(ControlsDoc.Look now, ControlsDoc.Look chosen) {
        ControlsDoc.Look c = copy(chosen);
        for (Map.Entry<String, Object> e : now.extra.entrySet()) c.extra.putIfAbsent(e.getKey(), e.getValue());
        return c;
    }

    /**
     * Whether a fill takes a dark label instead of the white one (NONE, the dark default: white): white while it has the 3:1 contrast large bold text needs
     * (WCAG), so red, blue, green and most theme colours keep white labels, and a yellow or light fill gets a dark one
     */
    public static boolean darkInk(int rgb) {
        return rgb != NONE && 1.05 / (luminance(rgb) + 0.05) < 3;
    }

    static double luminance(int rgb) {
        double[] c = {(rgb >> 16 & 255) / 255.0, (rgb >> 8 & 255) / 255.0, (rgb & 255) / 255.0};
        for (int i = 0; i < 3; i++) c[i] = c[i] <= 0.04045 ? c[i] / 12.92 : Math.pow((c[i] + 0.055) / 1.055, 2.4);
        return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
    }

    /** A colour of the format ("#RRGGBB", or "#RRGGBBAA" whose alpha is not used) as 0xRRGGBB */
    public static int rgb(String hex) { return Integer.parseInt(hex.substring(1, 7), 16); }
    public static String hex(int rgb) { return String.format(Locale.ROOT, "#%06X", rgb & 0xFFFFFF); }

    // ---- Saved designs: [{"name": ..., "look": {...}}, ...], in the order they were saved; a broken entry is left out ----
    public static LinkedHashMap<String, ControlsDoc.Look> readDesigns(String json) {
        LinkedHashMap<String, ControlsDoc.Look> out = new LinkedHashMap<>();
        if (json == null) return out;
        Object root;
        try { root = Json.read(json); } catch (IllegalArgumentException e) { return out; }
        if (!(root instanceof List)) return out;
        for (Object o : (List<?>) root) {
            if (!(o instanceof Map) || !(((Map<?, ?>) o).get("name") instanceof String) || !(((Map<?, ?>) o).get("look") instanceof Map)) continue;
            String name = ((String) ((Map<?, ?>) o).get("name")).trim();
            if (name.isEmpty()) continue;
            try { out.put(name, ControlsDoc.readLook((Map<?, ?>) ((Map<?, ?>) o).get("look"))); } catch (IllegalArgumentException e) { /* left out */ }
        }
        return out;
    }

    public static String writeDesigns(Map<String, ControlsDoc.Look> designs) {
        List<Object> out = new ArrayList<>();
        for (Map.Entry<String, ControlsDoc.Look> e : designs.entrySet()) {
            Map<String, Object> d = new LinkedHashMap<>();
            d.put("name", e.getKey());
            ControlsDoc.Look l = copy(e.getValue());
            l.opacity = Float.NaN; l.size = Float.NaN;   // a design is its colours only
            d.put("look", ControlsDoc.lookMap(l));
            out.add(d);
        }
        return Json.write(out);
    }

    /** An exported file: the layout with its look, and the overall size and opacity the app keeps in its own prefs */
    public static String export(ControlsDoc layout, float opacity, float size) {
        ControlsDoc d = ControlsDoc.read(layout.write());
        d.look.opacity = opacity; d.look.size = size;
        return d.write();
    }
}
