package dev.peanuts.touch;

import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/** GameLayouts on the JVM (no argument; prints "ok" or throws): a game's pref, which layout a screen draws (the game's own, else all games'), the first edit
 *  in a game starting from all games' layout without changing it, Reset › This game, and the games list from the prefs. */
public final class GameLayoutsJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    public static void main(String[] args) {
        // ---- a game's pref
        check(GameLayouts.key("0100152000022000").equals("layout@0100152000022000"), "the game's pref");
        check(GameLayouts.key("01007EF00011E000").equals("layout@01007EF00011E000"), "hex letters as given");
        check(GameLayouts.key(null) == null && GameLayouts.key("null") == null && GameLayouts.key("0100") == null && GameLayouts.key("../layout") == null, "no game, no pref");
        check("0100152000022000".equals(GameLayouts.titleId("layout@0100152000022000")) && GameLayouts.titleId("layout") == null
                && GameLayouts.titleId("picture@20x9") == null && GameLayouts.titleId("layout@20x9") == null, "the title ID back from a pref");

        // ---- all games has a layout for 20x9 (A moved), none for 20x18
        ControlsDoc all = new ControlsDoc();
        List<ControlsDoc.Control> land = Defaults.controls(true);
        land.get(9).x = 0.8f;   // A
        all.screens.put("20x9", land);

        // a game without its own: every screen draws all games' (or the default where all games has none)
        check(GameLayouts.screen(null, all, "20x9", true) == land, "no own layout: all games'");
        check(GameLayouts.screen(null, all, "20x18", true) == null, "neither: the default");

        // ---- the first edit in a game: the editor starts from what the screen draws, all games', and keeps the change for the game only
        List<ControlsDoc.Control> edit = ControlsDoc.copy(GameLayouts.screen(null, all, "20x9", true));
        edit.get(9).x = 0.6f;
        ControlsDoc game = GameLayouts.with(null, "20x9", edit);
        check(game.screens.size() == 1 && game.screens.get("20x9").get(9).x == 0.6f, "the game's own: this screen, changed");
        check(all.screens.get("20x9").get(9).x == 0.8f, "all games' unchanged");
        edit.get(9).x = 0.1f;
        check(game.screens.get("20x9").get(9).x == 0.6f, "kept as a copy");
        check(GameLayouts.screen(game, all, "20x9", true).get(9).x == 0.6f, "the game draws its own");
        check(GameLayouts.screen(game, all, "20x9", false) == land, "the editor on All games: all games'");
        check(GameLayouts.screen(game, all, "20x18", true) == null, "a screen the game has none for: all games' (here the default)");
        all.screens.put("20x18", Defaults.controls(true));
        check(GameLayouts.screen(game, all, "20x18", true) == all.screens.get("20x18"), "and follows all games' later changes there");

        // the game's layout round-trips through its pref
        ControlsDoc back = ControlsDoc.read(game.write());
        check(back.screens.keySet().equals(game.screens.keySet()) && back.screens.get("20x9").equals(game.screens.get("20x9")), "written and read back");

        // a second screen edited in the game
        game = GameLayouts.with(game, "20x18", Defaults.controls(true));
        check(game.screens.size() == 2, "two screens of its own");

        // ---- Reset › This game: that screen draws all games' again; nothing left, no layout of its own
        game = GameLayouts.without(game, "20x9");
        check(game != null && !game.screens.containsKey("20x9") && GameLayouts.screen(game, all, "20x9", true) == land, "this screen: all games' again");
        check(GameLayouts.without(game, "20x18") == null && GameLayouts.without(null, "20x9") == null, "nothing left: none");

        // ---- the games list: games whose own layout has a screen, by title ID; other prefs, empty and broken layouts are none
        Map<String, Object> prefs = new LinkedHashMap<>();
        prefs.put("layout", all.write());
        prefs.put("layout@0100152000022000", GameLayouts.with(null, "20x9", land).write());
        prefs.put("layout@01007EF00011E000", GameLayouts.with(null, "20x18", land).write());
        prefs.put("layout@0100000000010000", new ControlsDoc().write());
        prefs.put("layout@0100000000020000", "not a layout");
        prefs.put("picture@20x9", "0.5 0.5");
        prefs.put("opacity", 0.7f);
        check(GameLayouts.games(prefs).equals(new java.util.TreeSet<>(List.of("0100152000022000", "01007EF00011E000"))), "games with their own: " + GameLayouts.games(prefs));
        System.out.println("ok");
    }
}
