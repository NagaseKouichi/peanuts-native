package dev.peanuts.touch;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

/**
 * LegacyLayout on the JVM (argument: touch-legacy-layout.txt; prints "ok" or throws). The file holds what TouchControls.layout() at 8f11b3190 did, run by
 * peanuts/scripts/touch_legacy_snapshots.py on screens of nine shapes (phone landscape and portrait, a 4:3 tablet, both screens of a foldable, a short screen
 * that shrinks the controls, the Thor's top screen, an ultrawide phone, a smaller picture), each with no group moved and with two sets of moved and scaled
 * groups. Each centre and radius must match within a pixel: from LegacyLayout itself, and after the move-over (placed controls, written into the layout,
 * read back and drawn again).
 */
public final class LegacyLayoutJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    public static void main(String[] args) throws Exception {
        List<String> lines = Files.readAllLines(Path.of(args[0]), StandardCharsets.UTF_8);
        int cases = 0, moved = 0, outside = 0;
        for (int at = 0; at < lines.size(); at++) {
            String[] c = lines.get(at).split(" ");
            if (!c[0].equals("case")) continue;
            String name = c[1];
            int w = Integer.parseInt(c[2]), h = Integer.parseInt(c[3]);
            float u = Float.parseFloat(c[4]), scale = Float.parseFloat(c[5]), picX = Float.parseFloat(c[6]);
            float[][] g = new float[LegacyLayout.GROUPS][];
            for (int k = 0; k < 6; k++) g[k] = new float[] {Float.parseFloat(c[7 + 3 * k]), Float.parseFloat(c[8 + 3 * k]), Float.parseFloat(c[9 + 3 * k])};
            float[][] want = new float[LegacyLayout.IDS.length][];
            for (int i = 0; i < want.length; i++) {
                String[] r = lines.get(at + 1 + i).split(" ");
                check(r[0].equals(LegacyLayout.IDS[i]), name + ": the controls in the old order");
                want[i] = new float[] {Float.parseFloat(r[1]), Float.parseFloat(r[2]), Float.parseFloat(r[3])};
            }
            cases++;
            // LegacyLayout as the old code
            LegacyLayout.Result o = LegacyLayout.layout(w, h, u, scale, picX, g, false);
            for (int i = 0; i < want.length; i++) {
                String id = name + " " + LegacyLayout.IDS[i];
                check(Math.abs(o.cx[i] - want[i][0]) <= 1 && Math.abs(o.cy[i] - want[i][1]) <= 1 && Math.abs(o.r[i] - want[i][2]) <= 1,
                        id + ": " + o.cx[i] + " " + o.cy[i] + " " + o.r[i] + " for " + want[i][0] + " " + want[i][1] + " " + want[i][2]);
            }
            // the move-over: placed controls, through the stored text, drawn as TouchControls draws a placed layout
            boolean mv = LegacyLayout.moved(g, false);
            check(mv == !name.endsWith("/none"), name + ": moved or not");
            if (mv) moved++;
            List<ControlsDoc.Control> cs = LegacyLayout.controls(w, h, u, scale, picX, g, false);
            ControlsDoc doc = new ControlsDoc();
            doc.screens.put("20x9", cs);
            List<ControlsDoc.Control> back = ControlsDoc.read(doc.write()).screens.get("20x9");
            check(back.size() == 17 && !back.get(15).shown && !back.get(16).shown, name + ": Home and Capture there, hidden");
            float d = u * scale * Math.min(1f, h / u / 340f);
            float[][] px = ControlsDoc.place(back, w, h, d, false);
            for (int i = 0; i < want.length; i++) {
                String id = name + " " + LegacyLayout.IDS[i] + " moved over";
                check(back.get(i).id.equals(LegacyLayout.IDS[i]), id + ": same order");
                // a control the old layout left partly outside the view (its group larger than the screen, or pushed past an edge) comes back inside it
                float r = want[i][2], wx = Math.max(r, Math.min(w - r, want[i][0])), wy = Math.max(r, Math.min(h - r, want[i][1]));
                if (wx != want[i][0] || wy != want[i][1]) outside++;
                check(Math.abs(px[0][i] - wx) <= 1 && Math.abs(px[1][i] - wy) <= 1 && Math.abs(px[2][i] - r) <= 1,
                        id + ": " + px[0][i] + " " + px[1][i] + " " + px[2][i] + " for " + wx + " " + wy + " " + r);
            }
        }
        check(cases >= 18 && moved >= 12, "screens with and without moved groups (" + cases + ")");
        check(outside > 0, "controls the old layout drew partly outside the view are among the cases");

        // ---- the stored groups
        check(java.util.Arrays.equals(LegacyLayout.group("1.5 -2.0 1.25"), new float[] {1.5f, -2f, 1.25f}), "dx dy scale");
        check(java.util.Arrays.equals(LegacyLayout.group(null), new float[] {0, 0, 1}), "missing: not moved");
        check(java.util.Arrays.equals(LegacyLayout.group("x y"), new float[] {0, 0, 1}), "unreadable: not moved, as before");
        float[][] none = new float[8][];
        none[2] = new float[] {0, 0, 1};
        check(!LegacyLayout.moved(none, false), "a group saved but not moved (the editor's Done, a picture move) is not moved");
        none[6] = new float[] {5, 0, 1};
        check(!LegacyLayout.moved(none, false) && LegacyLayout.moved(none, true), "group 6 counts only with L3 / R3 apart");

        // ---- L3 / R3 apart (groups 6 and 7): L3 moves alone, its stick stays
        float[][] g = new float[8][];
        g[6] = new float[] {20, -10, 1.5f};
        LegacyLayout.Result base = LegacyLayout.layout(2400, 1080, 3, 1, 0.1f, null, false), apart = LegacyLayout.layout(2400, 1080, 3, 1, 0.1f, g, true),
                together = LegacyLayout.layout(2400, 1080, 3, 1, 0.1f, g, false);
        int l3 = 8, ls = 6;
        check(apart.cx[l3] == base.cx[l3] + 60 && apart.cy[l3] == base.cy[l3] - 30 && apart.r[l3] == base.r[l3] * 1.5f, "L3 moved and scaled on its own");
        check(apart.cx[ls] == base.cx[ls] && apart.cy[ls] == base.cy[ls], "its stick stays");
        check(together.cx[l3] == base.cx[l3], "without the switch group 6 is not read");
        List<ControlsDoc.Control> mc = LegacyLayout.controls(2400, 1080, 3, 1, 0.1f, g, true);
        check(mc.get(l3).size == 1.5f && mc.get(ls).size == 1f, "L3's size is its own group's scale");
        List<String> ids = new ArrayList<>();
        for (ControlsDoc.Control c : mc) ids.add(c.id);
        check(ids.equals(List.of(ControlsDoc.IDS)), "the move-over has every id in the host's order");
        System.out.println("ok");
    }
}
