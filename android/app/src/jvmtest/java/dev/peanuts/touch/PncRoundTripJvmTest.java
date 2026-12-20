package dev.peanuts.touch;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

import dev.peanuts.ctl.Json;

/**
 * The .pnc format's round trips: what a newer Peanuts wrote and this version does not know comes back out of Export in its place (in a layout, its look, a
 * screen and a control, and in controls.json's top, settings and games); the editor and a new look keep it; a file of 0.2.1 (revision 2), of 0.2.0
 * (version 1) and an ARMSX2 profile read to the same prefs again; a layout made on another screen shape is drawn on a near one. Prints "ok".
 */
public final class PncRoundTripJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    private static final String LAND = "20x11", GAME = "0100152000022000";

    private static byte[] zip(Object... kv) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(b)) {
            for (int k = 0; k < kv.length; k += 2) {
                z.putNextEntry(new ZipEntry((String) kv[k]));
                z.write(((String) kv[k + 1]).getBytes(StandardCharsets.UTF_8));
                z.closeEntry();
            }
        }
        return b.toByteArray();
    }

    private static Pnc.Bundle read(String name, byte[] bytes) { return Pnc.read(List.of(new Pnc.Input(name, bytes)), LAND, 800, 440); }

    private static Map<?, ?> controls(byte[] pnc) throws IOException {
        try (ZipInputStream z = new ZipInputStream(new ByteArrayInputStream(pnc))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) if (e.getName().equals(Pnc.ENTRY)) return (Map<?, ?>) Json.read(new String(z.readAllBytes(), StandardCharsets.UTF_8));
        }
        throw new AssertionError("no " + Pnc.ENTRY);
    }

    /** The prefs after an import into prefs now: the edits applied */
    private static Map<String, Object> imported(Pnc.Bundle b, Map<String, Object> now) {
        Map<String, Object> m = new HashMap<>(now);
        ControlsDoc all = now.get(GameLayouts.ALL) instanceof String ? ControlsDoc.read((String) now.get(GameLayouts.ALL)) : new ControlsDoc();
        for (Map.Entry<String, Object> e : Pnc.edits(b, now, all, Map.of()).entrySet()) { if (e.getValue() == null) m.remove(e.getKey()); else m.put(e.getKey(), e.getValue()); }
        return m;
    }

    /** Export of prefs, as TouchPage writes it */
    private static byte[] export(Map<String, Object> prefs, File skins) throws IOException {
        ControlsDoc all = prefs.get(GameLayouts.ALL) instanceof String ? ControlsDoc.read((String) prefs.get(GameLayouts.ALL)) : new ControlsDoc();
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        Pnc.write(Pnc.collect(all, prefs, skins), out);
        return out.toByteArray();
    }

    /** A layout of ours with a newer Peanuts' fields everywhere: the document, its look, the screen, two controls */
    @SuppressWarnings("unchecked")
    private static Map<String, Object> newerLayout(float ax) {
        ControlsDoc d = new ControlsDoc();
        d.screens.put(LAND, Defaults.controls(true));
        for (ControlsDoc.Control c : d.screens.get(LAND)) if (c.id.equals("a")) c.x = ax;
        Map<String, Object> m = (Map<String, Object>) Json.read(d.write());
        m.put("presets", List.of(Map.of("name", "Racing", "active", true)));
        ((Map<String, Object>) m.get("look")).put("glow", 0.25);
        Map<String, Object> screen = (Map<String, Object>) ((Map<String, Object>) m.get("screens")).get(LAND);
        screen.put("picture", Map.of("x", 0.5, "y", 0.0));
        for (Object o : (List<Object>) screen.get("controls")) {
            Map<String, Object> c = (Map<String, Object>) o;
            if (c.get("id").equals("dpad")) c.put("glide", "slow");   // fields this version does not know (a newer Peanuts')
            if (c.get("id").equals("a")) { c.put("tint", "#2EB88A"); c.put("fade", 0.35); }
        }
        return m;
    }

    public static void main(String[] args) throws IOException {
        // ---- 2. a layout's unknown fields stay where they were: read, written, read again
        String text = Json.write(newerLayout(0.9f));
        ControlsDoc d = ControlsDoc.read(text);
        check(d.extra.containsKey("presets") && d.look.extra.get("glow").equals(0.25) && d.screenExtra.get(LAND).containsKey("picture"), "kept: the document's, the look's and the screen's");
        ControlsDoc.Control a = null, pad = null;
        for (ControlsDoc.Control c : d.screens.get(LAND)) { if (c.id.equals("a")) a = c; if (c.id.equals("dpad")) pad = c; }
        check(a != null && "#2EB88A".equals(a.extra.get("tint")) && a.extra.get("fade").equals(0.35) && pad != null && "slow".equals(pad.extra.get("glide")), "kept: each control's own");
        check(Json.read(d.write()).equals(Json.read(text)), "written back where they were, the same document");
        // the editor: a moved control keeps its own; Reset gives the default, without them
        EditorModel ed = new EditorModel(d.screens.get(LAND), false);
        int ia = ed.index("a"), ip = ed.index("dpad");
        ed.begin(); ed.setSize(ia, 1.5f);
        check("#2EB88A".equals(ed.get(ia).extra.get("tint")) && ed.get(ia).size == 1.5f, "a changed control keeps its unknown fields");
        ed.reset(ip, true);
        check(ed.get(ip).extra.isEmpty(), "Reset: the default control, its unknown fields gone");
        // a new look keeps the newer Peanuts' parts of the one before
        ControlsDoc.Look four = Colors.replace(d.look, Colors.preset(Colors.FOUR));
        check(four.preset.equals(Colors.FOUR) && four.extra.get("glow").equals(0.25), "a preset picked: the look's unknown fields stay");
        check(Colors.copy(d.look).extra.equals(d.look.extra), "a look's copy keeps them");

        // ---- 2. a whole file from a newer Peanuts: everything it has comes out of Export again
        File tmp = Files.createTempDirectory("pnc-rt").toFile();
        try {
            Map<String, Object> root = new LinkedHashMap<>();
            root.put("format", ControlsDoc.FORMAT);
            root.put("version", 2);
            root.put("revision", 7);
            root.put("layout", newerLayout(0.9f));
            Map<String, Object> settings = new LinkedHashMap<>();
            settings.put("opacity", 0.55);
            settings.put("grid_size", 24);
            settings.put("haptics", false);
            settings.put("stick_r", "floating");
            settings.put("vibration_strength", 3);   // not a setting of this version: kept
            root.put("settings", settings);
            Map<String, Object> game = new LinkedHashMap<>();
            game.put("name", "Mario Kart 8 Deluxe");
            game.put("layout", newerLayout(0.6f));
            game.put("settings", new LinkedHashMap<>(Map.of("opacity", 0.9, "grid", true)));   // grid is not a game's own here: kept
            Map<String, Object> racing = newerLayout(0.7f), menus = newerLayout(0.5f);   // the game's other named layouts, with a newer Peanuts' fields in them too
            racing.put("name", "Racing"); menus.put("name", "Menus");
            game.put("presets", List.of(racing, menus));
            game.put("folders", List.of("Cups"));   // a newer Peanuts' field of a game: kept
            root.put("games", Map.of(GAME, game));
            root.put("designs", List.of(Map.of("name", "Night", "look", Map.of("preset", "custom", "base", "#202030", "colors", Map.of()))));
            root.put("editor", Map.of("backdrop", "own"));
            root.put("source", Map.of("from", "ARMSX2", "file", "Thumbs.touch.json"));
            String json = Json.write(root);
            Pnc.Bundle in = read("Newer.pnc", zip(Pnc.ENTRY, json));
            check(in.whole && in.revision == 7, "a later revision loads: " + in.revision);
            check(in.presets.get(GAME).size() == 2 && in.presets.get(GAME).get(0).name.equals("Racing") && in.presets.get(GAME).get(0).extra.containsKey("presets"), "a game's named layouts, read as layouts");
            check(in.keep.keySet().equals(java.util.Set.of("editor", "settings", "games")), "kept outside the layouts: " + in.keep.keySet());
            check(in.designs.containsKey("Night"), "the saved designs are this version's own: applied, not kept");
            check(Map.of("vibration_strength", 3).equals(in.keep.get("settings")), "an unknown setting kept, not applied: " + in.keep.get("settings"));
            check(!in.settings.containsKey("vibration_strength") && in.settings.get("grid_size").equals(24), "the known settings applied");
            Map<String, Object> prefs = imported(in, new HashMap<>());
            check(prefs.get(Pnc.KEEP) instanceof String && !prefs.containsKey("vibration_strength") && !prefs.containsKey("grid@" + GAME), "kept in pnc_keep, never applied");
            check(Presets.read((String) prefs.get(Presets.key(GAME))).size() == 2, "the game's named layouts in their pref");
            check(Colors.readDesigns((String) prefs.get("designs")).containsKey("Night"), "the design in its pref");
            check(ControlsDoc.read((String) prefs.get(GameLayouts.ALL)).extra.containsKey("presets"), "the layout keeps its own in its pref");
            byte[] out = export(prefs, new File(tmp, "skins"));
            Map<?, ?> back = controls(out);
            check(back.get("revision").equals(Pnc.REVISION), "Export writes this version's revision");
            Map<Object, Object> want = new LinkedHashMap<>((Map<?, ?>) Json.read(json)), got = new LinkedHashMap<>(back);
            want.remove("revision"); got.remove("revision");
            check(got.equals(want), "everything out again, known and unknown, as it came:\n" + Json.write(got) + "\n" + Json.write(want));
            // an import of something else (an ARMSX2 profile) leaves what was kept alone; a whole file without unknown parts clears it
            String profile = "{\"name\":\"Thumbs\",\"layout\":{\"buttons\":[{\"id\":\"CIRCLE\",\"x\":0.88,\"y\":0.62,\"size\":64}]}}";
            check(!Pnc.edits(read("Thumbs.touch.json", profile.getBytes(StandardCharsets.UTF_8)), prefs, ControlsDoc.read((String) prefs.get(GameLayouts.ALL)), Map.of()).containsKey(Pnc.KEEP), "a converted profile does not touch pnc_keep");

            // ---- 3. a file of 0.2.1 (revision 2, no unknown parts) reads to the same prefs, and Export gives it back
            Map<String, Object> r2 = new LinkedHashMap<>();
            r2.put("format", ControlsDoc.FORMAT);
            r2.put("version", 2);
            r2.put("layout", Json.read(ControlsDoc.read(Json.write(newerLayout(0.8f))).write()));
            r2.put("settings", new LinkedHashMap<>(Map.of("opacity", 0.4, "scale", 1.1)));
            Pnc.Bundle old = read("Old.pnc", zip(Pnc.ENTRY, Json.write(r2)));
            check(old.revision == 2, "no revision: 2");
            Map<String, Object> p2 = imported(old, prefs);
            check(!p2.containsKey(Pnc.KEEP), "a whole file without unknown parts clears what was kept");
            Map<String, Object> once = new HashMap<>(p2);
            Map<String, Object> twice = imported(read("Again.pnc", export(p2, new File(tmp, "skins"))), p2);
            check(twice.equals(once), "exported and imported again: the same prefs");

            // ---- 4. version 1 (0.2.0): imported, exported as version 2, imported again: the same prefs
            ControlsDoc v1 = ControlsDoc.read(Json.write(newerLayout(0.7f)));
            v1.look.opacity = 0.5f; v1.look.size = 0.9f;
            Map<String, Object> p1 = imported(read("Old.json", v1.write().getBytes(StandardCharsets.UTF_8)), new HashMap<>());
            check(p1.get("opacity").equals(0.5f) && p1.get("scale").equals(0.9f), "version 1: its opacity and size");
            check(imported(read("V2.pnc", export(p1, new File(tmp, "skins"))), p1).equals(p1), "version 1 through version 2: the same prefs");

            // ---- 5. an ARMSX2 profile: its layout, exported and imported again, is the same layout
            Pnc.Bundle ps = read("Thumbs.touch.json", profile.getBytes(StandardCharsets.UTF_8));
            Map<String, Object> pa = imported(ps, new HashMap<>());
            Map<String, Object> pb = imported(read("Thumbs.pnc", export(pa, new File(tmp, "skins"))), pa);
            check(ControlsDoc.read((String) pb.get(GameLayouts.ALL)).screens.equals(ControlsDoc.read((String) pa.get(GameLayouts.ALL)).screens) && "ARMSX2".equals(Json.read((String) pb.get(Pnc.SOURCE)) instanceof Map ? ((Map<?, ?>) Json.read((String) pb.get(Pnc.SOURCE))).get("from") : null),
                    "an ARMSX2 profile through a .pnc: the same layout, its source kept");

            // ---- 7. too much unknown to keep: named, not kept
            Map<String, Object> big = new LinkedHashMap<>(root);
            big.put("notes", "x".repeat(Pnc.MAX_KEEP + 1));
            Pnc.Bundle bb = read("Big.pnc", zip(Pnc.ENTRY, Json.write(big)));
            check(bb.keep.isEmpty() && bb.left.stream().anyMatch(s -> s.contains("too large to keep")), "too large to keep: named as left out");
            Map<String, Object> newer = new LinkedHashMap<>(root);
            newer.put("version", 3);
            try { read("V3.pnc", zip(Pnc.ENTRY, Json.write(newer))); throw new AssertionError("version 3 read"); }
            catch (IllegalArgumentException e) { check(e.getMessage().contains("newer version of Peanuts"), "a newer version: refused in the player's words"); }
        } finally {
            deleteTree(tmp);
        }

        // ---- 6. a layout made on another screen shape: the nearest of the same orientation, within 1.35 times its aspect
        check("20x9".equals(ControlsDoc.nearest(List.of("20x9", "9x20"), LAND)), "a phone's 20x9 on a Thor's 20x11");
        check("9x20".equals(ControlsDoc.nearest(List.of("20x9", "9x20"), "11x20")), "portrait takes portrait");
        check(ControlsDoc.nearest(List.of("20x9"), "17x15") == null, "a foldable's inner screen does not take its outer screen's layout");
        check(ControlsDoc.nearest(List.of("9x20"), LAND) == null, "never the other orientation");
        check(ControlsDoc.nearest(List.of(LAND), LAND) == null && ControlsDoc.nearest(List.of("wide", "20x0"), LAND) == null, "not itself, not a broken key");
        check("40x22".equals(ControlsDoc.nearest(List.of("60x33", "40x22"), LAND)), "the same aspect: the nearest size");
        ControlsDoc all = new ControlsDoc(), own = new ControlsDoc();
        all.screens.put("20x9", Defaults.controls(true));
        own.screens.put("22x10", Defaults.controls(true));
        check(GameLayouts.near(own, all, LAND, true) == own.screens.get("22x10"), "a game's own near screen first");
        check(GameLayouts.near(own, all, LAND, false) == all.screens.get("20x9"), "editing all games: all games' near screen");
        check(GameLayouts.near(null, all, "9x20", true) == null, "none near: the default");
        System.out.println("ok");
    }

    private static void deleteTree(File f) {
        File[] fs = f.listFiles();
        if (fs != null) for (File c : fs) deleteTree(c);
        if (!f.delete() && f.exists()) f.deleteOnExit();
    }
}
