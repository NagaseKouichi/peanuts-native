package dev.peanuts.touch;

import java.util.List;
import java.util.Map;
import java.util.TreeSet;
import java.util.regex.Pattern;

/**
 * A layout for each game. A game's own layout is a ControlsDoc kept in the touch_controls pref "layout@<title ID>", per screen shape as the layout for all
 * games ("layout"). A screen shape the game has its own controls for draws them; any other draws all games' layout. The editor in a game edits This game by
 * default: its first change on a screen starts from what that screen draws, all games' layout, so the game's own layout begins as a copy of it and all games'
 * stays as it was. Pure Java (no Android): checked on the JVM (GameLayoutsJvmTest).
 */
public final class GameLayouts {
    /** The pref of the layout for all games */
    public static final String ALL = "layout";
    private static final Pattern TITLE = Pattern.compile("[0-9A-Fa-f]{16}");

    private GameLayouts() {}

    /** The pref of a game's own layout; null without a game (Settings' editor) or for a title ID that is not one */
    public static String key(String titleId) { return titleId != null && TITLE.matcher(titleId).matches() ? ALL + "@" + titleId : null; }

    /** The title ID a pref belongs to when it is a game's own layout, else null */
    public static String titleId(String key) {
        String p = ALL + "@";
        return key != null && key.startsWith(p) && TITLE.matcher(key.substring(p.length())).matches() ? key.substring(p.length()) : null;
    }

    /** The games with a layout of their own (a layout that cannot be read, or has no screen left, is none), by title ID */
    public static TreeSet<String> games(Map<String, ?> prefs) {
        TreeSet<String> ids = new TreeSet<>();
        for (Map.Entry<String, ?> e : prefs.entrySet()) {
            String t = titleId(e.getKey());
            if (t == null || !(e.getValue() instanceof String)) continue;
            try { if (!ControlsDoc.read((String) e.getValue()).screens.isEmpty()) ids.add(t); }
            catch (IllegalArgumentException x) { /* not a layout: none */ }
        }
        return ids;
    }

    /** What a screen draws: the game's own controls for it (useGame false while the editor edits all games), else all games', else null (the default) */
    public static List<ControlsDoc.Control> screen(ControlsDoc game, ControlsDoc all, String shape, boolean useGame) {
        List<ControlsDoc.Control> own = useGame && game != null ? game.screens.get(shape) : null;
        return own != null ? own : all.screens.get(shape);
    }

    /** A screen screen() gave nothing for: the nearest screen of the game's own layout (ControlsDoc.nearest), else of all games'; null: the default. So a
     *  layout made on another device's screen is drawn here, not the default */
    public static List<ControlsDoc.Control> near(ControlsDoc game, ControlsDoc all, String shape, boolean useGame) {
        String k = useGame && game != null ? ControlsDoc.nearest(game.screens.keySet(), shape) : null;
        if (k != null) return game.screens.get(k);
        k = ControlsDoc.nearest(all.screens.keySet(), shape);
        return k == null ? null : all.screens.get(k);
    }

    /** The game's layout with this screen's controls (a copy); a game without one yet gets a new layout holding this screen only */
    public static ControlsDoc with(ControlsDoc game, String shape, List<ControlsDoc.Control> cs) {
        ControlsDoc g = game != null ? game : new ControlsDoc();
        g.screens.put(shape, ControlsDoc.copy(cs));
        return g;
    }

    /** The game's layout without this screen (Reset › This game: the screen draws all games' layout again); null when nothing is left */
    public static ControlsDoc without(ControlsDoc game, String shape) {
        if (game == null) return null;
        game.screens.remove(shape);
        return game.screens.isEmpty() ? null : game;
    }
}
