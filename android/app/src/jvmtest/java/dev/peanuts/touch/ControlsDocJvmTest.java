package dev.peanuts.touch;

import java.util.List;

/** ControlsDoc and Defaults on the JVM (no argument; prints "ok" or throws): the format's round trip, what reading refuses and why, the host bits, and the
 *  defaults P1 / P2 inside the view on screens of every shape. */
public final class ControlsDocJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    private static String refused(String json) {
        try { ControlsDoc.read(json); } catch (IllegalArgumentException e) { return e.getMessage(); }
        throw new AssertionError("read: " + json);
    }

    private static String doc(String controls) {
        return "{\"format\": \"peanuts-controls\", \"version\": 1, \"screens\": {\"20x9\": {\"controls\": [" + controls + "]}}}";
    }

    public static void main(String[] args) {
        // ---- round trip: what is written reads back the same, numbers to 5 decimals
        ControlsDoc d = new ControlsDoc();
        d.name = "Mine \"quoted\"";
        d.look.colors.put("a", "#CD2D2D");
        d.look.opacity = 0.7f;
        List<ControlsDoc.Control> cs = Defaults.controls(true);
        cs.get(0).size = 2.5f; cs.get(1).shown = false; cs.get(9).presses = List.of("a", "b");
        cs.get(13).mode = "swipe";
        d.screens.put("20x9", cs);
        d.screens.put("9x20", Defaults.controls(false));
        String text = d.write();
        ControlsDoc back = ControlsDoc.read(text);
        check(back.name.equals(d.name) && back.look.colors.equals(d.look.colors) && Math.abs(back.look.opacity - 0.7f) < 1e-6 && Float.isNaN(back.look.size), "name and look come back");
        check(back.screens.keySet().equals(d.screens.keySet()), "both screens come back");
        check(back.screens.get("20x9").equals(cs) && back.screens.get("9x20").equals(Defaults.controls(false)), "every control comes back as it was");
        check(back.write().equals(text), "written again, the same text");
        check(text.contains("\"format\": \"peanuts-controls\"") && text.contains("\"version\": 1"), "the format is named");
        check(ControlsDoc.read(text.replace("\"name\":", "\"later\": {\"x\": [1, 2]}, \"name\":")).screens.size() == 2, "an unknown field is ignored");

        // ---- the format's limits
        check(refused("not json").equals("This file is not an on-screen controller layout."), "not JSON: the player's words");
        check(refused("{\"format\": \"something else\", \"version\": 1}").equals("This file is not an on-screen controller layout."), "another format");
        check(refused("[1, 2]").startsWith("This file is not"), "not an object");
        check(refused("{\"format\": \"peanuts-controls\", \"version\": 2}").contains("newer version"), "a newer version is refused, saying so");
        check(refused(doc("{\"id\": \"a\", \"x\": 1.2, \"y\": 0.5}")).contains("outside the screen"), "x past the screen");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5}")).contains("outside the screen"), "no y");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"size\": 4.5}")).contains("0.5 to 4.0"), "size above 4.0");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"size\": 0.4}")).contains("0.5 to 4.0"), "size below 0.5");
        check(ControlsDoc.read(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"size\": 4.0}")).screens.get("20x9").get(0).size == 4f, "4.0 is in");
        check(refused(doc("{\"id\": \"zz\", \"x\": 0.5, \"y\": 0.5}")).contains("(zz)"), "an unknown id is named");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5}, {\"id\": \"a\", \"x\": 0.2, \"y\": 0.5}")).contains("twice"), "an id twice");
        check(refused(doc("{\"id\": \"a\", \"kind\": \"stick\", \"x\": 0.5, \"y\": 0.5}")).contains("wrong kind"), "a kind that does not fit the id");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"presses\": [\"home\"]}")).contains("(home)"), "presses a button the host has no bit for");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"presses\": []}")).contains("presses nothing"), "presses nothing");
        check(refused(doc("{\"id\": \"extra1\", \"x\": 0.5, \"y\": 0.5}")).contains("presses nothing"), "an added button needs its presses");
        check(ControlsDoc.read(doc("{\"id\": \"extra1\", \"x\": 0.5, \"y\": 0.5, \"presses\": [\"a\", \"b\"]}")).screens.get("20x9").get(0).bits() == 3, "an added button pressing A and B");
        check(refused(doc("{\"id\": \"stick_l\", \"x\": 0.5, \"y\": 0.5, \"mode\": \"swipe\"}")).contains("mode"), "swipe is the right stick's only");
        check(ControlsDoc.read(doc("{\"id\": \"stick_r\", \"x\": 0.5, \"y\": 0.5, \"mode\": \"swipe\"}")).screens.get("20x9").get(0).mode.equals("swipe"), "the right stick swipes");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"shown\": \"yes\"}")).contains("shown"), "shown is true or false");
        // the D-pad's style: round unless the file says cross; only a cross is written, so a round D-pad's text is as before; a style this version does not know is round
        ControlsDoc.Control dr = ControlsDoc.read(doc("{\"id\": \"dpad\", \"x\": 0.2, \"y\": 0.7}")).screens.get("20x9").get(0);
        check(ControlsDoc.ROUND.equals(dr.style), "no style: round");
        ControlsDoc crossDoc = ControlsDoc.read(doc("{\"id\": \"dpad\", \"x\": 0.2, \"y\": 0.7, \"style\": \"cross\"}"));
        check(ControlsDoc.CROSS.equals(crossDoc.screens.get("20x9").get(0).style), "style cross is read");
        check(crossDoc.write().contains("\"style\": \"cross\"") && ControlsDoc.read(crossDoc.write()).screens.get("20x9").get(0).equals(crossDoc.screens.get("20x9").get(0)), "a cross is written and read back");
        check(!ControlsDoc.read(doc("{\"id\": \"dpad\", \"x\": 0.2, \"y\": 0.7}")).write().contains("style"), "round is not written");
        check(ControlsDoc.ROUND.equals(ControlsDoc.read(doc("{\"id\": \"dpad\", \"x\": 0.2, \"y\": 0.7, \"style\": \"wavy\"}")).screens.get("20x9").get(0).style), "an unknown style is round");
        check(ControlsDoc.read(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"style\": \"cross\"}")).screens.get("20x9").get(0).style == null, "a button has no style");
        check(!dr.equals(crossDoc.screens.get("20x9").get(0)), "the style counts in equals (the same D-pad, round and cross)");
        // a control's own look: color and opacity, written only when set, read back; a bad one refused with the player's words
        ControlsDoc.Control own = ControlsDoc.read(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"color\": \"#2EB88A\", \"opacity\": 0.35}")).screens.get("20x9").get(0);
        check("#2EB88A".equals(own.color) && own.opacity == 0.35f, "its own color and opacity");
        ControlsDoc ownDoc = ControlsDoc.read(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"color\": \"#2EB88A\", \"opacity\": 0.35}"));
        check(ControlsDoc.read(ownDoc.write()).screens.get("20x9").get(0).equals(own), "written and read back");
        ControlsDoc.Control plain = ControlsDoc.read(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5}")).screens.get("20x9").get(0);
        check(plain.color == null && Float.isNaN(plain.opacity) && !plain.equals(own), "none: as the others");
        check(!ControlsDoc.read(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5}")).write().contains("\"color\"") && !ControlsDoc.read(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5}")).write().contains("\"opacity\""), "not written when not set");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"color\": \"green\"}")).contains("colour"), "a control's colour is #RRGGBB");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"opacity\": 0.05}")).contains("10 to 100 %"), "a control's opacity is 10 to 100 %");
        check(refused(doc("{\"id\": \"a\", \"x\": 0.5, \"y\": 0.5, \"opacity\": \"half\"}")).contains("10 to 100 %"), "an opacity is a number");
        check(refused("{\"format\": \"peanuts-controls\", \"version\": 1, \"screens\": {\"wide\": {\"controls\": []}}}").contains("no size"), "a screen key is a shape");
        check(refused("{\"format\": \"peanuts-controls\", \"version\": 1, \"look\": {\"base\": \"red\"}}").contains("colour"), "a colour is #RRGGBB");
        check(refused("{\"format\": \"peanuts-controls\", \"version\": 1, \"look\": {\"opacity\": 3}}").contains("opacity"), "the opacity's range");
        StringBuilder many = new StringBuilder();
        for (int i = 1; i <= 25; i++) many.append(i > 1 ? ", " : "").append("{\"id\": \"extra").append(i).append("\", \"x\": 0.5, \"y\": 0.5, \"presses\": [\"a\"]}");
        check(refused(doc(many.toString())).contains("more than 24"), "at most 24 controls go to the host");
        check(ControlsDoc.read(doc(many.toString().substring(0, many.lastIndexOf(", {")) + ", {\"id\": \"home\", \"x\": 0.5, \"y\": 0.5}")).screens.get("20x9").size() == 25,
                "24 to the host and Home beside them");

        // ---- defaults: SPEC's places, Home and Capture hidden, a button presses itself
        ControlsDoc.Control a1 = Defaults.control("a", true), a2 = Defaults.control("a", false);
        check(a1.x == 0.962f && a1.y == 0.556f && a2.x == 0.885f && a2.y == 0.634f, "A's places in P1 and P2");
        check(Defaults.control("stick_r", true).x == 0.755f && Defaults.control("r3", false).y == 0.889f, "the right stick and R3");
        check(!Defaults.control("home", true).shown && !Defaults.control("capture", false).shown, "Home and Capture hidden");
        check(Defaults.controls(true).size() == ControlsDoc.IDS.length, "every id once");
        for (int i = 0; i < ControlsDoc.IDS.length; i++) check(Defaults.controls(true).get(i).id.equals(ControlsDoc.IDS[i]), "in the host's order");
        check(a1.bits() == 1 && Defaults.control("minus", true).bits() == 1 << 11 && Defaults.control("dpad", true).bits() == 0xF000L && Defaults.control("r3", true).bits() == 1 << 5,
                "the host bits (DM_BTN_*)");
        check(Defaults.control("extra1", true) == null, "an added button has no default");

        // ---- every default control inside the view, on each screen shape, at the overall sizes the panel offers
        int[][] screens = {{2400, 1080}, {1080, 2400}, {2048, 1536}, {1536, 2048}, {2316, 904}, {904, 2316}, {2176, 1812}, {1920, 720}, {1920, 1080}, {2960, 1080}};
        for (int[] s : screens)
            for (float scale : new float[] {0.6f, 1f, 1.5f}) {
                float u = 3f, px = u * scale * Math.min(1f, s[1] / u / 340f);
                List<ControlsDoc.Control> def = Defaults.controls(s[0] >= s[1], Defaults.band(s[1], px));
                float[][] at = ControlsDoc.place(def, s[0], s[1], px, true);
                int drawn = 0;
                for (int i = 0; i < def.size(); i++) {
                    if (at[2][i] == 0) continue;
                    drawn++;
                    String where = s[0] + "x" + s[1] + " at " + scale + ": " + def.get(i).id;
                    check(at[0][i] - at[2][i] >= -0.01f && at[0][i] + at[2][i] <= s[0] + 0.01f, where + " inside the view across");
                    check(at[1][i] - at[2][i] >= -0.01f && at[1][i] + at[2][i] <= s[1] + 0.01f, where + " inside the view down");
                }
                check(drawn == 15, "15 drawn, Home and Capture not");
            }
        // a tall landscape screen (2352x2172, u = 3): the shoulders stay in the old bottom band of 380 units, as before; a phone keeps the whole view
        float tallBand = Defaults.band(2172, 3f), phoneBand = Defaults.band(1080, 3f * Math.min(1f, 1080 / 3f / 340f));
        check(Math.abs(tallBand - 1140f / 2172f) < 1e-5f && phoneBand == 1f, "the band: 380 units on a tall screen, the whole view on a phone");
        float zlTall = Defaults.control("zl", true, tallBand).y * 2172;
        check(zlTall > 1100 && zlTall < 1300, "ZL in the bottom band of a tall landscape screen, not at 17 % of the height");
        check(Defaults.control("zl", true, 1f).y == 0.169f && Defaults.control("zl", false, tallBand).y == 0.838f, "a phone and a portrait view are as they were");
        // a document nested far deeper than any layout is refused as an IllegalArgumentException, not a StackOverflowError
        StringBuilder deep = new StringBuilder();
        for (int i = 0; i < 100000; i++) deep.append('[');
        check(refused(deep.toString()).startsWith("This file is not"), "deep nesting refused");
        deep.setLength(0);
        for (int i = 0; i < 100000; i++) deep.append("{\"a\":");
        check(refused(deep.toString()).startsWith("This file is not"), "deep objects refused");
        // a placed control is never pushed: only the defaults are
        List<ControlsDoc.Control> two = List.of(ControlsDoc.control("a", 0.5f, 0.5f), ControlsDoc.control("b", 0.5f, 0.5f));
        check(ControlsDoc.place(two, 1000, 1000, 3, false)[0][1] == 500f, "placed: left where it is");
        check(ControlsDoc.place(two, 1000, 1000, 3, true)[0][1] != 500f, "default: pushed apart");
        System.out.println("ok");
    }
}
