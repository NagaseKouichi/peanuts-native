package dev.peanuts.controllers;

import java.io.InputStreamReader;
import java.io.Reader;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;

/** PadArt on the JVM: the asset's drawings, their plane order, where planes sit for a tilt, the live parts (argument: controller-art.txt; prints "ok") */
public final class PadArtJvmTest {
    private static void eq(Object got, Object want, String what) {
        if (got == null ? want != null : !got.equals(want)) throw new AssertionError(what + ": got " + got + ", want " + want);
    }

    private static void near(double got, double want, String what) {
        if (Math.abs(got - want) > 0.01) throw new AssertionError(what + ": got " + got + ", want " + want);
    }

    private static void yes(boolean b, String what) { if (!b) throw new AssertionError(what); }

    /** Where a plane's point lands on the view */
    private static float[] at(float[] m, float x, float y) {
        float w = m[6] * x + m[7] * y + m[8];
        return new float[] {(m[0] * x + m[1] * y + m[2]) / w, (m[3] * x + m[4] * y + m[5]) / w};
    }

    public static void main(String[] args) throws Exception {
        PadArt a;
        try (Reader r = new InputStreamReader(Files.newInputStream(Paths.get(args[0])), StandardCharsets.UTF_8)) { a = PadArt.read(r).ready(); }
        float[] m = new float[9];

        // Every drawing: its planes deepest first, the face and its raised parts last; every path whole, every label a part
        for (String name : PadArt.KINDS) {
            PadArt.Kind k = a.kinds.get(name);
            int n = k.planes.size();
            yes(n > 10, name + ": planes");
            float[] face = {0, 3, 10, 16};
            for (int i = 0; i < 4; i++) {
                PadArt.Plane p = k.planes.get(n - 4 + i);
                eq(p.type, PadArt.FRONT, name + ": face plane type");
                near(p.z, face[i], name + ": face planes last, lowest first");
            }
            for (PadArt.Plane p : k.planes) {
                for (PadArt.Item it : p.items) {
                    if (it.text) { yes(it.label >= 0 && it.size > 0, name + ": label"); continue; }
                    int want = 0;
                    for (byte v : it.verbs) want += v == 'C' ? 6 : v == 'Z' ? 0 : 2;
                    eq(it.pts.length, want, name + ": path points");
                    eq(it.verbs[0], (byte) 'M', name + ": path starts with a move");
                    yes(it.fillKind != PadArt.NONE || it.strokeKind != PadArt.NONE, name + ": item paints something");
                    if (it.fillKind == PadArt.GRADIENT || it.strokeKind == PadArt.GRADIENT || it.fillKind == PadArt.LIVE) yes(it.bb != null, name + ": gradient box");
                }
            }
            if (name.equals("thor")) continue;
            for (int i = 1; i < n; i++) {
                eq(k.planes.get(i).type, PadArt.FRONT, name + ": a pad's planes all face the viewer");
                yes(k.planes.get(i).z >= k.planes.get(i - 1).z, name + ": deepest first");
            }
            yes(k.trig[1] > k.trig[0] && k.trig[3] > k.trig[2], name + ": trigger fronts");
        }

        // The Thor's own model: back, top edge, L2 block, L1 block, hinge, then the lid in front of them, then the face
        PadArt.Kind thor = a.kinds.get("thor");
        int[] types = {PadArt.FRONT, PadArt.TOP, PadArt.FRONT, PadArt.TOP, PadArt.FRONT, PadArt.TOP, PadArt.HINGE, PadArt.LID, PadArt.FRONT};
        float[] where = {-58, 72, -30, 44, -4, 60, 56, 56, 0};
        for (int i = 0; i < types.length; i++) { eq(thor.planes.get(i).type, types[i], "thor plane " + i); near(thor.planes.get(i).at, where[i], "thor plane " + i + " place"); }

        // Untilted, the face is the view itself; a deeper plane shrinks toward the middle
        PadArt.Kind xbox = a.kinds.get("xbox");
        PadArt.Plane faceP = xbox.planes.get(xbox.planes.size() - 4), deep = xbox.planes.get(0);
        PadArt.matrix(xbox, faceP, 0, m);
        float[] id = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        for (int i = 0; i < 9; i++) near(m[i], id[i], "face at 0 degrees, value " + i);
        PadArt.matrix(xbox, deep, 0, m);
        float[] c = at(m, 260, 180), o = at(m, 0, 0);
        near(c[0], 260, "middle stays"); near(c[1], 180, "middle stays");
        near(o[0], 260 - 260 * 2000 / (2000 - deep.z), "deeper is smaller");

        // Tilted 25 degrees: the top comes toward the viewer, so what lies behind the top edge (the triggers) shows above it
        PadArt.matrix(xbox, faceP, 25, m);
        float faceTop = at(m, 260, 20)[1], faceBottom = at(m, 260, 340)[1];
        PadArt.matrix(xbox, deep, 25, m);
        yes(at(m, 260, 20)[1] < faceTop, "the trigger shows above the face's top edge");
        yes(faceBottom < 340, "the bottom turns away");
        // the Thor's hinge always faces the viewer: no perspective along its height
        for (float t : new float[] {0, 10, 25, 35}) { PadArt.matrix(thor, thor.planes.get(6), t, m); near(m[7], 0, "hinge faces the viewer at " + t); }
        // the Thor's top edge lies flat: edge-on untilted, seen from above when tilted
        PadArt.matrix(thor, thor.planes.get(1), 0, m);
        yes(Math.abs(at(m, 260, 0)[1] - at(m, 260, 58)[1]) < 4, "top edge nearly edge-on at 0 degrees (seen from the middle, a little from below)");
        PadArt.matrix(thor, thor.planes.get(1), 25, m);
        yes(at(m, 260, 0)[1] - at(m, 260, 58)[1] > 15, "top edge shows when tilted");

        // Tilted, the big rear button sinks toward its real height: none head-on, the kind's sink from 30 degrees, straight down, only its planes
        String[] sinkKinds = {"xbox", "ps", "pro", "joycon", "generic", "thor"};
        float[] sinks = {6, 6, 2, 2, 4, 7};
        float[] m0 = new float[9];
        for (int i = 0; i < sinkKinds.length; i++) {
            PadArt.Kind k = a.kinds.get(sinkKinds[i]);
            near(k.sink, sinks[i], k.name + ": sink");
            near(PadArt.sink(k, 0), 0, k.name + ": head-on it stands high");
            near(PadArt.sink(k, 15), sinks[i] / 2, k.name + ": in step with the tilt");
            near(PadArt.sink(k, 30), sinks[i], k.name + ": all of it at 30 degrees");
            near(PadArt.sink(k, 35), sinks[i], k.name + ": no further");
            int sunk = 0;
            for (PadArt.Plane p : k.planes) {
                if (!p.sink) continue;
                sunk++;
                PadArt.matrix(k, p, 0, m);
                p.sink = false; PadArt.matrix(k, p, 0, m0); p.sink = true;
                for (int j = 0; j < 9; j++) near(m[j], m0[j], k.name + ": unmoved head-on");
                PadArt.matrix(k, p, 30, m);
                PadArt.Plane down = new PadArt.Plane(p.type, p.type == PadArt.TOP ? p.at + sinks[i] : p.at, p.z, 0, 0);
                PadArt.matrix(k, down, 30, m0);
                for (float[] q : new float[][] {{20, 10}, {260, 40}, {500, 70}}) {
                    float[] got = at(m, q[0], q[1]), want = at(m0, q[0], q[1] + (p.type == PadArt.TOP ? 0 : sinks[i]));
                    near(got[0], want[0], k.name + ": sunk plane x"); near(got[1], want[1], k.name + ": the plane " + sinks[i] + " lower");
                }
            }
            eq(sunk, k.name.equals("thor") ? 2 : 8, k.name + ": the sinking planes (pads: the four trigger slices a side; Thor: L2's front and top)");
        }
        for (PadArt.Plane p : thor.planes) eq(p.sink, p.type == PadArt.FRONT && p.at == -30 || p.type == PadArt.TOP && p.at == 44, "thor: only L2 sinks");

        // Nothing leaves the view far at any tilt
        for (String name : PadArt.KINDS) {
            PadArt.Kind k = a.kinds.get(name);
            for (float t : new float[] {0, 10, 25, 35}) {
                float minY = 1e9f, maxY = -1e9f, minX = 1e9f, maxX = -1e9f;
                for (PadArt.Plane p : k.planes) {
                    PadArt.matrix(k, p, t, m);
                    for (PadArt.Item it : p.items) {
                        if (it.text) continue;
                        for (int j = 0; j + 1 < it.pts.length; j += 2) {
                            float[] q = at(m, it.pts[j], it.pts[j + 1]);
                            minX = Math.min(minX, q[0]); maxX = Math.max(maxX, q[0]); minY = Math.min(minY, q[1]); maxY = Math.max(maxY, q[1]);
                        }
                    }
                }
                yes(minX > -30 && maxX < 550 && minY > -60 && maxY < 380, name + " at " + t + ": " + minX + " " + minY + " " + maxX + " " + maxY);
            }
        }

        // Live parts, as the design's script
        PadArt.Live live = new PadArt.Live();
        live.lt = 0.5f;
        near(live.num(PadArt.ref("tr:zlpy"), xbox), xbox.trig[1] - (xbox.trig[1] - xbox.trig[0]) * 0.5f, "LT half pulled: the front fills from below");
        near(live.num(PadArt.ref("tr:zlph"), xbox), (xbox.trig[1] - xbox.trig[0]) * 0.5f, "fill height");
        near(live.num(PadArt.ref("tr:zrph"), xbox), 0, "RT untouched");
        eq(live.paint(PadArt.ref("t:zl"), xbox, a), a.colourKey("onLit"), "label on the pulled trigger");
        eq(live.paint(PadArt.ref("fs:zl1"), xbox, a), a.colourKey("litSide"), "the first slice behind lights past a quarter");
        eq(live.paint(PadArt.ref("fs:zl2"), xbox, a), a.colourKey("side2"), "the next one only past half");
        live.lt = 0.2f;
        near(live.num(PadArt.ref("tr:zly"), thor), 60 - 9.2f, "Thor L2: up its face");
        near(live.num(PadArt.ref("tr:zlt"), thor), 0, "not over the top yet");
        yes(live.shoulder(), "a pulled trigger tips the drawing");
        near(live.num(PadArt.ref("k:l2y"), thor), 54, "Thor L2 label head-on");
        // sunk (30 degrees): the fills skip what sank out of sight, the Thor's label rides up
        live.sink = PadArt.sink(thor, 30);
        near(live.num(PadArt.ref("tr:zly"), thor), 60 - 7 - 7.8f, "Thor L2 sunk: from its visible face");
        near(live.num(PadArt.ref("tr:zlh"), thor), 7.8f + 12 + 7, "down to L1");
        near(live.num(PadArt.ref("tr:zlt"), thor), 0, "not over the top yet");
        live.lt = 1;
        near(live.num(PadArt.ref("tr:zly"), thor), 44, "fully pulled: the whole visible face");
        near(live.num(PadArt.ref("tr:zlt"), thor), 30, "and the whole top");
        near(live.num(PadArt.ref("k:l2y"), thor), 54 - 0.55f * 7, "the label rides up");
        PadArt.Item l2label = null;
        for (PadArt.Plane p : thor.planes) for (PadArt.Item it : p.items) if (it.text && it.label == PadArt.ZL) l2label = it;
        eq(l2label.yRef, PadArt.ref("k:l2y"), "the L2 label's height is live");
        near(l2label.size, 9.5, "L2 label size");
        live.sink = PadArt.sink(xbox, 30);
        live.lt = 0.5f;
        float base = xbox.trig[1] - 6;
        near(live.num(PadArt.ref("tr:zlpy"), xbox), base - (base - xbox.trig[0]) * 0.5f, "LT sunk: fills from the edge that still shows");
        near(live.num(PadArt.ref("tr:zlph"), xbox), (base - xbox.trig[0]) * 0.5f, "fill height sunk");
        for (PadArt.Plane p : xbox.planes) for (PadArt.Item it : p.items) if (it.text && (it.label == PadArt.ZL || it.label == PadArt.ZR)) near(it.size, 9.5, "trigger label size");
        live.sink = 0;
        live.lt = 0;
        live.lx = 1; live.ly = -0.5f;
        near(live.num(PadArt.ref("m:lsx"), xbox), 6, "stick cap moves right");
        near(live.num(PadArt.ref("m:lsy"), xbox), -3, "and up");
        near(live.num(PadArt.ref("m:lso"), xbox), 1, "the ring shows the push, at most full");
        live.lx = 2;
        near(live.num(PadArt.ref("m:lsx"), xbox), 6, "a stick past its range stays on the rim");
        live.on[PadArt.part("north")] = true;
        eq(live.paint(PadArt.ref("f:north"), xbox, a), a.colourKey("lit"), "a pressed button lights");
        near(live.num(PadArt.ref("p:north"), xbox), 1.4, "and sinks");
        eq(live.paint(PadArt.ref("t:north"), xbox, a), a.colourKey("onLit"), "its label on the light");
        eq(live.paint(PadArt.ref("f:east"), xbox, a), a.colourKey("dim"), "the others stay");
        eq(live.paint(PadArt.ref("f:ls"), xbox, a), PadArt.UNLIT, "a stick cap keeps its gradient");
        eq(a.unlitGradient(PadArt.ref("f:ls"), xbox), a.gradientNames.indexOf("cap"), "the cap's gradient");
        eq(a.unlitGradient(PadArt.ref("f:l"), xbox), a.gradientNames.indexOf("paddle"), "a pad's bumper: its paddle gradient");
        eq(live.paint(PadArt.ref("f:l"), thor, a), a.colourKey("l1front"), "the Thor's L1: a plain front");
        live.pulse("east");
        near(live.num(PadArt.ref("g:east"), xbox), 1, "the part looked for glows");
        eq(live.paint(PadArt.ref("s:east"), xbox, a), a.colourKey("lit"), "with a lit rim");
        near(live.num(PadArt.ref("g:west"), xbox), 0, "no other glows");
        live.pulse("ls-right");
        near(live.num(PadArt.ref("g:ls"), xbox), 1, "a stick step glows the stick");
        near(live.num(PadArt.ref("a:lsr"), xbox), 1, "and its arrow");
        near(live.num(PadArt.ref("a:lsd"), xbox), 0, "only that arrow");
        live.on[PadArt.part("north")] = false;
        yes(!live.shoulder(), "a stick step does not tip the drawing");
        live.pulse("zr");
        yes(live.shoulder(), "looking for ZR tips it");
        live.pulse(null);
        yes(!live.pulsing(), "no pulse");

        // The app's theme: night or day from its ground, the light from its yellow
        yes(PadArt.night(0xFF17120C), "Classic at night: dark ground");
        yes(!PadArt.night(0xFFFFF6E0), "Classic by day: cream ground");
        yes(PadArt.night(0xFF000000), "Black stays dark whatever Android says");
        yes(!PadArt.night(0xFFF4F1EA), "a light ground (Paper) stays day");
        int[] keys = a.themeKeys();
        for (int theme = 0; theme < 2; theme++) {   // Classic's yellows give the design's colours, within a little
            int[] p = a.palette(theme == 0, 0xFFFFD43B, 0xFFF2B705, 0xFF3B2611);
            for (int k : keys) {
                int got = p[k], want = a.colours[theme][k];
                for (int sh = 0; sh < 32; sh += 8) yes(Math.abs((got >>> sh & 0xFF) - (want >>> sh & 0xFF)) <= 14, a.colourKeys.get(k) + " in theme " + theme
                        + ": " + Integer.toHexString(got) + " for " + Integer.toHexString(want));
            }
            for (int i = 0; i < p.length; i++) {
                boolean themed = false;
                for (int k : keys) themed |= k == i;
                if (!themed) eq(p[i], a.colours[theme][i], "the controller's own colours stay: " + a.colourKeys.get(i));
            }
        }
        int[] blue = a.palette(true, 0xFF4A90E2, 0xFF2E6FC0, 0xFFFFFFFF);
        eq(blue[a.colourKey("lit")], 0xFF4A90E2, "another theme's accent lights the buttons");
        eq(blue[a.colourKey("onLit")], 0xFFFFFFFF, "with its own ink");
        eq(blue[a.colourKey("glow")] & 0x00FFFFFF, 0x4A90E2, "and glows in it");
        eq(a.palette(false, 0xFF4A90E2, 0xFF2E6FC0, 0xFFFFFFFF)[a.colourKey("lit")], 0xFF2E6FC0, "by day the deeper one");
        for (PadArt.Gradient g : a.gradients) for (int k : g.keys) for (int t : keys) yes(k != t, "no gradient uses the theme's yellow (gradients are built once)");

        // Labels by layout, drawings by kind
        eq(PadArt.labels(PadSetup.NINTENDO, "thor"), "thor", "the Thor's own names");
        eq(PadArt.labels(PadSetup.NINTENDO, "pro"), "nintendo", "Nintendo");
        eq(PadArt.labels(PadSetup.UNKNOWN, "xbox"), "none", "before the set-up knows");
        eq(a.labels.get("xbox")[PadArt.part("south")], "A", "Xbox: A at the bottom");
        eq(a.labels.get("nintendo")[PadArt.part("east")], "A", "Nintendo: A on the right");
        eq(a.labels.get("thor")[PadArt.part("l")], "L1", "Thor: L1");
        eq(a.labels.get("ps")[PadArt.part("south")], "", "PlayStation: shapes, no letters");
        eq(PadArt.kind(PadKind.HANDHELD, true), "thor", "the Thor's own controls");
        eq(PadArt.kind(PadKind.HANDHELD, false), "generic", "another handheld");
        eq(PadArt.kind(PadKind.PS5, false), "ps", "DualSense");
        eq(PadArt.kind(PadKind.WIIU_PRO, false), "pro", "Wii U Pro");
        eq(PadArt.kind(PadKind.STEAM, false), "generic", "Steam");
        System.out.println("ok");
    }
}
