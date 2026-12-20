package dev.peanuts.touch;

import java.util.LinkedHashMap;
import java.util.Map;

/** Colors on the JVM (no argument; prints "ok" or throws): each preset's fills, Custom's base and own colours, the label colour by contrast, saved designs,
 *  and the file: an exported layout reads back with its look, size and opacity, and a bad file is refused before anything is kept. */
public final class ColorsJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    private static void refused(String text, String what) {
        try { ControlsDoc.read(text); } catch (IllegalArgumentException e) { return; }
        throw new AssertionError("not refused: " + what);
    }

    public static void main(String[] args) {
        int accent = 0xFF9A6400;
        // ---- presets
        ControlsDoc.Look def = new ControlsDoc.Look();
        for (String id : ControlsDoc.IDS) check(Colors.fill(def, id, accent) == Colors.NONE, "default: dark " + id);
        check(Colors.fill(Colors.preset(Colors.LIGHT), "a", accent) == Colors.LIGHT_FILL && Colors.fill(Colors.preset(Colors.LIGHT), "stick_l", accent) == Colors.LIGHT_FILL, "light");
        check(Colors.fill(Colors.preset(Colors.APP_THEME), "zr", accent) == 0x9A6400, "app theme: the accent without its alpha");
        ControlsDoc.Look rb = Colors.preset(Colors.RED_BLUE);
        check(Colors.fill(rb, "dpad", accent) == Colors.BLUE && Colors.fill(rb, "zl", accent) == Colors.BLUE && Colors.fill(rb, "a", accent) == Colors.RED
                && Colors.fill(rb, "stick_r", accent) == Colors.RED && Colors.fill(rb, "extra1", accent) == Colors.NONE, "red and blue: left blue, right red");
        ControlsDoc.Look four = Colors.preset(Colors.FOUR);
        check(Colors.fill(four, "a", accent) == 0xCD2D2D && Colors.fill(four, "y", accent) == 0x23964B && Colors.fill(four, "l", accent) == Colors.NONE, "four colors: A B X Y only");
        check(Colors.preset("nonsense").preset.equals(Colors.DEFAULT) && Colors.name(Colors.preset("nonsense")).equals("Default"), "an unknown preset is the default");
        check(Colors.name(four).equals("Four colors"), "names");

        // ---- custom: own colour, else base, else the dark default
        ControlsDoc.Look c = Colors.custom(def, accent);
        check(c.preset.equals(Colors.CUSTOM) && c.base == null && c.colors.isEmpty() && Colors.name(c).equals("Custom"), "custom from the default: nothing set");
        c.base = "#336699";
        c.colors.put("a", "#F08C14");
        check(Colors.fill(c, "a", accent) == 0xF08C14 && Colors.fill(c, "b", accent) == 0x336699, "own colour, then base");
        c.colors.remove("a");
        check(Colors.fill(c, "a", accent) == 0x336699, "Use base color");
        ControlsDoc.Look fromFour = Colors.custom(four, accent);
        for (String id : ControlsDoc.IDS) check(Colors.fill(fromFour, id, accent) == Colors.fill(four, id, accent), "custom from four colors keeps " + id);
        ControlsDoc.Look fromLight = Colors.custom(Colors.preset(Colors.LIGHT), accent);
        check("#F4F4F6".equals(fromLight.base) && fromLight.colors.isEmpty(), "custom from light: its colour as the base");
        ControlsDoc.Look fromTheme = Colors.custom(Colors.preset(Colors.APP_THEME), accent);
        check("#9A6400".equals(fromTheme.base), "custom from app theme: the accent of now as the base");
        check(Colors.custom(c, accent) != c && Colors.custom(c, accent).colors.equals(c.colors), "custom from custom: a copy");

        // ---- the label: whichever reads better
        check(!Colors.darkInk(Colors.NONE) && !Colors.darkInk(Colors.DARK), "dark fill: white label");
        check(Colors.darkInk(Colors.LIGHT_FILL) && Colors.darkInk(0xEBB919) && Colors.darkInk(0xFFFFFF), "light and yellow: dark label");
        check(!Colors.darkInk(0xCD2D2D) && !Colors.darkInk(0x2D5FCD) && !Colors.darkInk(0x23964B) && !Colors.darkInk(0x9A6400), "red, blue, green, the accent: white label");
        check(Colors.hex(0x0096C8).equals("#0096C8") && Colors.rgb("#0096c8") == 0x0096C8 && Colors.rgb("#0096C880") == 0x0096C8, "hex both ways");

        // ---- saved designs: in order, colours only, broken entries left out
        Map<String, ControlsDoc.Look> ds = new LinkedHashMap<>();
        ControlsDoc.Look withSize = Colors.copy(c);
        withSize.opacity = 0.5f;
        ds.put("Mine", withSize);
        ds.put("Four", four);
        Map<String, ControlsDoc.Look> back = Colors.readDesigns(Colors.writeDesigns(ds));
        check(back.keySet().equals(ds.keySet()), "names in order");
        check(back.get("Mine").colors.equals(c.colors) && "#336699".equals(back.get("Mine").base) && Float.isNaN(back.get("Mine").opacity), "a design is its colours only");
        check(back.get("Four").preset.equals(Colors.FOUR), "a preset kept by name");
        check(Colors.readDesigns("[{\"name\":\"ok\",\"look\":{}},{\"name\":\"bad\",\"look\":{\"base\":\"red\"}},{\"name\":\" \",\"look\":{}},{\"look\":{}},7]").keySet().equals(java.util.Set.of("ok")), "broken entries left out");
        check(Colors.readDesigns("not json").isEmpty() && Colors.readDesigns(null).isEmpty() && Colors.readDesigns("{}").isEmpty(), "nothing readable: none");

        // ---- the file: export keeps layout, look, size and opacity; read() refuses a bad file as a whole
        ControlsDoc layout = new ControlsDoc();
        layout.screens.put("20x9", Defaults.controls(true));
        layout.look = Colors.copy(c);
        ControlsDoc file = ControlsDoc.read(Colors.export(layout, 0.55f, 1.2f));
        check(file.look.opacity == 0.55f && file.look.size == 1.2f, "size and opacity in the file");
        check(file.look.colors.equals(c.colors) && "#336699".equals(file.look.base) && Colors.CUSTOM.equals(file.look.preset), "colours in the file");
        check(file.screens.get("20x9").equals(layout.screens.get("20x9")), "the layout in the file");
        check(Float.isNaN(layout.look.opacity), "export leaves the layout as it was");
        String ok = Colors.export(layout, 0.7f, 1f);
        refused(ok.replace("\"#336699\"", "\"blue\""), "a base that is not a colour");
        refused("{\"format\": \"peanuts-controls\", \"version\": 1, \"look\": {\"colors\": {\"nose\": \"#FFFFFF\"}}}", "a colour for a control it does not have");
        refused("{\"format\": \"peanuts-controls\", \"version\": 1, \"look\": {\"colors\": {\"a\": \"#FFF\"}}}", "a colour cut short");
        refused(ok.replace("\"opacity\": 0.7", "\"opacity\": 3"), "an opacity outside 10 to 100 %");
        refused(ok.replace("\"version\": 1", "\"version\": 2"), "a newer version");
        refused(ok.replace("peanuts-controls", "something-else"), "another format");
        refused(ok.substring(0, ok.length() / 2), "a cut file");
        System.out.println("ok");
    }
}
