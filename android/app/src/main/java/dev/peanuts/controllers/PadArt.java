package dev.peanuts.controllers;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.Reader;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * The six big controller drawings (Xbox, PlayStation, Switch Pro, Joy-Con pair, AYN Thor, generic) as flat planes in space: what each plane holds, where it
 * sits for a tilt, and what the live parts show for an input. The planes come from the asset controller-art.txt, generated from vector drawings traced
 * from photos: each drawing split by height (face, button tops, stick cap rims and tops), the body as depth slices, the shoulder buttons as slice stacks
 * on the real top edge, the AYN Thor as its own model (top edge, L1 and L2 blocks, hinge, lid). The tilt turns the drawing about its middle, top toward the viewer, with perspective,
 * so the shoulder buttons show. Planes are listed in drawing order, deepest first. Plain Java: PadArtJvmTest checks it on the JVM; PadView draws it.
 * The six models, drawings and pseudo-3D planes alike, are drawn by davdxpx (the asset names him on each kind).
 */
public final class PadArt {
    /** Live parts; LT and RT only name the Thor's L1 and R1 tops */
    public static final String[] PARTS = {"north", "east", "south", "west", "l", "r", "zl", "zr", "ls", "rs", "dup", "ddown", "dleft", "dright",
            "minus", "plus", "home", "capture", "back", "ayn", "mute", "heart", "lt", "rt"};
    public static final int L = 4, R = 5, ZL = 6, ZR = 7, LS = 8, RS = 9, AYN = 19, LT = 22, RT = 23, COUNT = 22;
    public static final String[] KINDS = {"xbox", "ps", "pro", "joycon", "thor", "generic"};
    public static final int FRONT = 0, TOP = 1, LID = 2, HINGE = 3;
    /** How a fill or stroke is given */
    public static final int NONE = 0, COLOUR = 1, GRADIENT = 2, ARGB = 3, LIVE = 4;
    /** A live paint that is the item's own unlit gradient (a stick cap, a pad's bumper) */
    public static final int UNLIT = -1;
    /** The view box every plane is laid out in, the viewer's distance, the tilt while a shoulder button is held */
    public static final float W = 520, H = 360, EYE = 2000, SHOULDER_TILT = 25;

    // live names: table << 16 | index
    static final int F = 1, S = 2, T = 3, FS = 4, G = 5, P = 6, A = 7, M = 8, TR = 9, K = 10, PS = 11, AN = 12;
    private static final String[] DIRS = {"up", "down", "left", "right"};

    public static final class Item {
        public boolean text;
        public int fillKind, fill, strokeKind, stroke;      // a colour key, a gradient, an ARGB, or a live name
        public float width = 1, alpha = 1;
        public char join = 'm', cap = 'b';
        public float[] dash;
        public int[] ops = new int[0];                       // live opacities multiplied in
        public int mvx, mvy;                                 // a live move (0: none)
        public float[] cr;                                   // a clip rect x, y, w, h whose live values come from crRef
        public int[] crRef;
        public float[] bb;                                   // the box a gradient spans
        public byte[] verbs;                                 // 'M', 'L', 'C', 'Z'
        public float[] pts;
        public float x, y, size;                             // a label: where, how big, which part's
        public int yRef;                                     // a label whose height is live (0: y)
        public int label = -1;
    }

    public static final class Plane {
        public final int type;
        public final float at, z, angle, height;            // FRONT: at = z; TOP: at = y; LID and HINGE: the hinge axis at (y at, z), the lid's angle and height
        public boolean sink;                                 // moves down by the kind's sink as the drawing tilts
        public final List<Item> items = new ArrayList<>();
        Plane(int type, float at, float z, float angle, float height) { this.type = type; this.at = at; this.z = z; this.angle = angle; this.height = height; }
    }

    public static final class Kind {
        public final String name;
        public final float oy, oz, bottom;
        public final float[] trig = new float[4];           // where ZL's and ZR's fronts run, top and bottom: the pull fills them from below
        public float sink;                                   // how far the big rear button (a trigger, the Thor's L2) has sunk at 30 degrees
        public final List<Plane> planes = new ArrayList<>();
        Kind(String name, float oy, float oz, float bottom) { this.name = name; this.oy = oy; this.oz = oz; this.bottom = bottom; }
    }

    public static final class Gradient {
        public final boolean radial;
        public final float[] geo;                            // in the item's box: x1 y1 x2 y2, or cx cy r
        public final float[] offsets, alphas;
        public final int[] keys;
        Gradient(boolean radial, float[] geo, int n) { this.radial = radial; this.geo = geo; offsets = new float[n]; alphas = new float[n]; keys = new int[n]; }
    }

    public final List<String> colourKeys = new ArrayList<>();
    public final int[][] colours = new int[2][];             // night, day
    public final List<String> gradientNames = new ArrayList<>();
    public final List<Gradient> gradients = new ArrayList<>();
    public final Map<String, String[]> labels = new HashMap<>();
    public final Map<String, Kind> kinds = new HashMap<>();

    public int colourKey(String key) {
        int i = colourKeys.indexOf(key);
        if (i < 0) throw new IllegalArgumentException("colour " + key);
        return i;
    }

    public static int part(String name) {
        for (int i = 0; i < PARTS.length; i++) if (PARTS[i].equals(name)) return i;
        return -1;
    }

    // ---- Reading the asset ----

    public static PadArt read(Reader in) throws IOException {
        PadArt a = new PadArt();
        BufferedReader r = new BufferedReader(in);
        Kind kind = null;
        Plane plane = null;
        List<String[]> themes = new ArrayList<>();
        String line;
        while ((line = r.readLine()) != null) {
            if (line.isEmpty() || line.charAt(0) == '#') continue;
            String[] t = line.split(" ");
            switch (t[0]) {
                case "version":
                    if (!t[1].equals("1")) throw new IOException("controller-art version " + t[1]);
                    break;
                case "theme":
                    for (int i = 2; i < t.length; i++) a.key(t[i].substring(0, t[i].indexOf('=')));
                    themes.add(t);
                    break;
                case "grad": a.gradient(t); break;
                case "labels": {
                    String[] l = new String[PARTS.length];
                    for (int i = 2; i < t.length; i++) { int eq = t[i].indexOf('='); String v = t[i].substring(eq + 1); l[need(part(t[i].substring(0, eq)), t[i])] = v.equals("-") ? "" : v; }
                    a.labels.put(t[1], l);
                    break;
                }
                case "kind": {
                    Map<String, String> f = fields(t, 2);
                    kind = new Kind(t[1], num(f.get("oy")), num(f.get("oz")), num(f.get("bottom")));
                    if (f.containsKey("sink")) kind.sink = num(f.get("sink"));
                    String trig = f.get("trig");
                    if (trig != null) for (String s : trig.split(",")) { String[] v = s.split(":"); int o = v[0].equals("zl") ? 0 : 2; kind.trig[o] = num(v[1]); kind.trig[o + 1] = num(v[2]); }
                    a.kinds.put(kind.name, kind);
                    plane = null;
                    break;
                }
                case "plane": {
                    if (kind == null) throw new IOException("plane before kind");
                    switch (t[1]) {
                        case "front": plane = new Plane(FRONT, num(t[2]), num(t[2]), 0, 0); break;
                        case "top": plane = new Plane(TOP, num(t[2]), 0, 0, 0); break;
                        case "lid": plane = new Plane(LID, num(t[2]), num(t[3]), num(t[4]), num(t[5])); break;
                        case "hinge": plane = new Plane(HINGE, num(t[2]), num(t[3]), 0, 0); break;
                        default: throw new IOException("plane " + t[1]);
                    }
                    plane.sink = t[t.length - 1].equals("sink");
                    kind.planes.add(plane);
                    break;
                }
                case "p": case "t":
                    if (plane == null) throw new IOException("item before plane");
                    plane.items.add(a.item(t));
                    break;
                default: throw new IOException("line " + t[0]);
            }
        }
        for (String[] t : themes) {   // the keys are known once every line is read; both themes carry the same keys
            int[] c = new int[a.colourKeys.size()];
            for (int i = 2; i < t.length; i++) {
                int eq = t[i].indexOf('=');
                int k = a.colourKeys.indexOf(t[i].substring(0, eq));
                if (k >= 0) c[k] = (int) Long.parseLong(t[i].substring(eq + 1), 16);
            }
            a.colours[t[1].equals("day") ? 1 : 0] = c;
        }
        if (a.colours[0] == null || a.colours[1] == null) throw new IOException("themes");
        for (String k : KINDS) if (!a.kinds.containsKey(k)) throw new IOException("kind " + k);
        return a;
    }

    private void gradient(String[] t) {
        boolean radial = t[2].equals("rad");
        int n = radial ? 3 : 4;
        float[] geo = new float[n];
        for (int i = 0; i < n; i++) geo[i] = num(t[3 + i]);
        Gradient g = new Gradient(radial, geo, t.length - 3 - n);
        for (int i = 0; i < g.keys.length; i++) {
            String[] s = t[3 + n + i].split(":");
            g.offsets[i] = num(s[0]); g.keys[i] = key(s[1]); g.alphas[i] = num(s[2]);
        }
        gradientNames.add(t[1]);
        gradients.add(g);
    }

    private int key(String k) {
        int i = colourKeys.indexOf(k);
        if (i >= 0) return i;
        colourKeys.add(k);
        return colourKeys.size() - 1;
    }

    private Item item(String[] t) throws IOException {
        Item it = new Item();
        it.text = t[0].equals("t");
        for (int i = 1; i < t.length; i++) {
            int eq = t[i].indexOf('=');
            String k = t[i].substring(0, eq), v = t[i].substring(eq + 1);
            switch (k) {
                case "f": { long p = paint(v); it.fillKind = (int) (p >> 32); it.fill = (int) p; break; }
                case "s": { long p = paint(v); it.strokeKind = (int) (p >> 32); it.stroke = (int) p; break; }
                case "w": it.width = num(v); break;
                case "j": it.join = v.charAt(0); break;
                case "c": it.cap = v.charAt(0); break;
                case "dash": { String[] d = v.split(","); it.dash = new float[d.length]; for (int j = 0; j < d.length; j++) it.dash[j] = num(d[j]); break; }
                case "o": it.alpha = num(v); break;
                case "op": { String[] o = v.split("\\+"); it.ops = new int[o.length]; for (int j = 0; j < o.length; j++) it.ops[j] = ref(o[j]); break; }
                case "mv": { String[] m = v.split(","); it.mvx = m[0].equals("0") ? 0 : ref(m[0]); it.mvy = m[1].equals("0") ? 0 : ref(m[1]); break; }
                case "cr": {
                    String[] c = v.split(",");
                    it.cr = new float[4]; it.crRef = new int[4];
                    for (int j = 0; j < 4; j++) { if (c[j].indexOf(':') > 0) it.crRef[j] = ref(c[j]); else it.cr[j] = num(c[j]); }
                    break;
                }
                case "bb": { String[] b = v.split(","); it.bb = new float[] {num(b[0]), num(b[1]), num(b[2]), num(b[3])}; break; }
                case "d": path(it, v); break;
                case "x": it.x = num(v); break;
                case "y": if (v.indexOf(':') > 0) it.yRef = ref(v); else it.y = num(v); break;
                case "size": it.size = num(v); break;
                case "weight": break;   // every label is bold
                case "text": it.label = need(part(v), v); break;
                default: throw new IOException("item field " + k);
            }
        }
        return it;
    }

    /** A paint: kind in the high word, its value below */
    private long paint(String v) throws IOException {
        int c = v.indexOf(':');
        String a = v.substring(0, c), b = v.substring(c + 1);
        switch (a) {
            case "c": return ((long) COLOUR << 32) | key(b);
            case "u": { int g = gradientNames.indexOf(b); if (g < 0) throw new IOException("gradient " + b); return ((long) GRADIENT << 32) | g; }
            case "#": return ((long) ARGB << 32) | (Long.parseLong(b, 16) & 0xFFFFFFFFL);
            default: return ((long) LIVE << 32) | ref(v);
        }
    }

    /** A live name ("g:north", "m:lsx", "tr:zlpy", "an") as table << 16 | index */
    static int ref(String v) throws IOException {
        if (v.equals("an")) return AN << 16;
        int c = v.indexOf(':');
        String tb = v.substring(0, c), n = v.substring(c + 1);
        switch (tb) {
            case "f": return F << 16 | need(part(n), v);
            case "s": return S << 16 | need(part(n), v);
            case "t": return T << 16 | need(part(n), v);
            case "g": return G << 16 | need(part(n), v);
            case "p": return P << 16 | need(part(n), v);
            case "fs": return FS << 16 | need(part(n.substring(0, n.length() - 1)), v) << 2 | (n.charAt(n.length() - 1) - '0');
            case "a": return A << 16 | stick(n, v) << 2 | "udlr".indexOf(n.charAt(2));
            case "m": return M << 16 | stick(n, v) << 2 | "xyod".indexOf(n.charAt(2));
            case "tr": { int x = java.util.Arrays.asList("y", "h", "t", "py", "ph").indexOf(n.substring(2)); if (x < 0) throw new IOException(v); return TR << 16 | (n.startsWith("zl") ? 0 : 8) | x; }
            case "k": if (n.equals("lidO")) return K << 16; if (n.equals("l2y")) return K << 16 | 1; break;
            case "ps": if (n.equals("on")) return PS << 16; break;
            default: break;
        }
        throw new IOException("live name " + v);
    }

    private static int stick(String n, String v) throws IOException {
        if (n.startsWith("ls")) return 0;
        if (n.startsWith("rs")) return 1;
        throw new IOException("stick " + v);
    }

    private static int need(int i, String v) throws IOException {
        if (i < 0) throw new IOException("part " + v);
        return i;
    }

    private static void path(Item it, String d) {
        float[] pts = new float[64];
        int np = 0, nv = 0, i = 0, n = d.length();
        byte[] verbs = new byte[16];
        while (i < n) {
            char ch = d.charAt(i);
            if (ch == 'M' || ch == 'L' || ch == 'C' || ch == 'Z') {
                if (nv == verbs.length) verbs = java.util.Arrays.copyOf(verbs, nv * 2);
                verbs[nv++] = (byte) ch;
                i++;
                continue;
            }
            int j = i;
            while (j < n && d.charAt(j) != ',' && "MLCZ".indexOf(d.charAt(j)) < 0) j++;
            if (np == pts.length) pts = java.util.Arrays.copyOf(pts, np * 2);
            pts[np++] = Float.parseFloat(d.substring(i, j));
            i = j < n && d.charAt(j) == ',' ? j + 1 : j;
        }
        it.verbs = java.util.Arrays.copyOf(verbs, nv);
        it.pts = java.util.Arrays.copyOf(pts, np);
    }

    private static Map<String, String> fields(String[] t, int from) {
        Map<String, String> m = new HashMap<>();
        for (int i = from; i < t.length; i++) { int eq = t[i].indexOf('='); m.put(t[i].substring(0, eq), t[i].substring(eq + 1)); }
        return m;
    }

    private static float num(String s) { return Float.parseFloat(s); }

    // ---- Where a plane sits ----

    /**
     * The 3x3 matrix (android.graphics.Matrix's order) that puts a plane's own coordinates on the 520 x 360 view at a tilt: the plane placed in space,
     * the drawing turned about its middle (y oy, z oz) with the top toward the viewer, then seen from EYE in front of the view's centre. The same as the
     * design pictures' CSS (perspective 2000, rotateX(-tilt)); plain math rather than android.graphics.Camera, so the JVM test checks it.
     */
    public static void matrix(Kind k, Plane p, float tilt, float[] out) {
        double th = Math.toRadians(tilt);
        // the plane: origin o, and the directions of its own x and y
        double oy, oz, ey, ez;
        switch (p.type) {
            case TOP: oy = p.at; oz = 0; ey = 0; ez = -1; break;          // lying on top: its y runs backward
            case LID: { double a = Math.toRadians(p.angle); oy = p.at - p.height * Math.cos(a); oz = p.z - p.height * Math.sin(a); ey = Math.cos(a); ez = Math.sin(a); break; }
            case HINGE: oy = p.at - p.at * Math.cos(th); oz = p.z - p.at * Math.sin(th); ey = Math.cos(th); ez = Math.sin(th); break;   // turned back: it faces the viewer
            default: oy = 0; oz = p.z; ey = 1; ez = 0; break;
        }
        if (p.sink) oy += sink(k, tilt);
        // turned by -tilt about the x axis through (oy, oz): y' = y cos a - z sin a, z' = y sin a + z cos a with a = -tilt
        double c = Math.cos(-th), s = Math.sin(-th);
        double y0 = oy - k.oy, z0 = oz - k.oz;
        double wy0 = k.oy + y0 * c - z0 * s, wz0 = k.oz + y0 * s + z0 * c;
        double wyy = ey * c - ez * s, wzy = ey * s + ez * c;               // the plane's y direction, turned; its x direction stays (1, 0, 0)
        // seen from EYE: sx = (EYE x - 260 z) / (EYE - z), sy = (EYE y - 180 z) / (EYE - z)
        out[0] = 1; out[1] = (float) (-W / 2 * wzy / EYE); out[2] = (float) (-W / 2 * wz0 / EYE);
        out[3] = 0; out[4] = (float) ((EYE * wyy - H / 2 * wzy) / EYE); out[5] = (float) ((EYE * wy0 - H / 2 * wz0) / EYE);
        out[6] = 0; out[7] = (float) (-wzy / EYE); out[8] = (float) ((EYE - wz0) / EYE);
    }

    /**
     * How far the big rear button has sunk at a tilt: none head-on, the kind's sink from 30 degrees, in between in step. Head-on it stands high to
     * show; tilted its top shows anyway, so it sinks toward its real height.
     */
    public static float sink(Kind k, float tilt) { return k.sink * Math.max(0, Math.min(1, tilt / 30)); }

    /** Where the floor shadow's middle sits under the drawing, and its half width */
    public static float floorY(Kind k, float tilt) {
        double th = Math.toRadians(tilt);
        return (float) (k.oy + (k.bottom - k.oy) * Math.cos(th) - k.oz * Math.sin(th) + 6);
    }

    public static float floorRx(float tilt) { return 240 - tilt; }

    // ---- What the live parts show ----

    /** The input shown, and what it makes the drawing's live names */
    public static final class Live {
        public final boolean[] on = new boolean[COUNT];
        public float lx, ly, rx, ry, lt, rt;
        public boolean ps;                    // PlayStation shapes on the face buttons
        public float lidO = 1;
        public float sink;                    // how far the big rear button has sunk now (PadArt.sink for the tilt shown)
        public float wave = 1;                // the pulse's glow, 0.2 to 1
        int pulsePart = -1, pulseDir = -1;
        boolean pulseExact;

        /** The part looked for ("north", "zl", "ls", "ls-right"), null for none */
        public void pulse(String p) {
            pulsePart = -1; pulseDir = -1; pulseExact = false;
            if (p == null || p.isEmpty()) return;
            int dash = p.indexOf('-');
            pulsePart = part(dash < 0 ? p : p.substring(0, dash));
            pulseExact = dash < 0;
            if (dash > 0) for (int i = 0; i < DIRS.length; i++) if (DIRS[i].equals(p.substring(dash + 1))) pulseDir = i;
        }

        public boolean pulsing() { return pulsePart >= 0; }

        /** A shoulder button held, pulled or looked for: the drawing tips to SHOULDER_TILT */
        public boolean shoulder() {
            return on[L] || on[R] || on[ZL] || on[ZR] || lt > 0.1f || rt > 0.1f || pulseExact && (pulsePart == L || pulsePart == R || pulsePart == ZL || pulsePart == ZR);
        }

        private float trigger(int n) { return Math.max(on[n] ? 1 : 0, Math.max(0, Math.min(1, n == ZL ? lt : rt))); }

        private static float clamp(float v) { return Math.max(-1, Math.min(1, v)); }

        /** A live number (opacity, move, fill height) */
        public float num(int ref, Kind k) {
            int i = ref & 0xFFFF;
            switch (ref >>> 16) {
                case G: return (i == LS || i == RS ? pulsePart == i : pulseExact && pulsePart == i) ? 1 : 0;
                case P: return on[i] ? 1.4f : 0;
                case A: return pulsePart == (i >> 2 == 0 ? LS : RS) && pulseDir == (i & 3) ? 1 : 0;
                case M: {
                    int st = i >> 2 == 0 ? LS : RS;
                    float x = clamp(st == LS ? lx : rx), y = clamp(st == LS ? ly : ry);
                    switch (i & 3) {
                        case 0: return x * 6;
                        case 1: return y * 6 + (on[st] ? 1.5f : 0);
                        case 2: return Math.min(1, (float) Math.hypot(x, y));
                        default: return on[st] ? 0 : 1;
                    }
                }
                case TR: {
                    int n = (i & 8) == 0 ? ZL : ZR;
                    // both skip what sank out of sight
                    float v = trigger(n), face = 16 - sink, run = (face + 30) * v, up = Math.min(face, run);
                    float y0 = k.trig[n == ZL ? 0 : 2], y1 = k.trig[n == ZL ? 1 : 3] - sink;
                    switch (i & 7) {
                        case 0: return 60 - sink - up;                // the Thor's L2: up the paddle's face and over its top
                        case 1: return v > 0 ? up + 12 + sink : 0;
                        case 2: return Math.max(0, run - face);
                        case 3: return y1 - (y1 - y0) * v;            // a pad's trigger: its face fills from below
                        default: return (y1 - y0) * v;
                    }
                }
                case K: return i == 1 ? 54 - 0.55f * sink : lidO;   // the Thor's L2 label rides up as L2 sinks
                case PS: return ps ? 1 : 0;
                case AN: return wave;
                default: return 1;
            }
        }

        /** A live paint: the theme colour key to use, or UNLIT for the item's own gradient */
        public int paint(int ref, Kind k, PadArt a) {
            int i = ref & 0xFFFF;
            switch (ref >>> 16) {
                case F:
                    if (i == LT || i == RT) return on[i == LT ? L : R] ? a.lit : a.l1top;
                    if (on[i]) return a.lit;
                    if (i == LS || i == RS) return UNLIT;
                    if (i == L || i == R) return k.name.equals("thor") ? a.l1front : UNLIT;
                    return i == AYN ? a.chin1 : a.dim;
                case S:
                    if (on[i]) return a.litEdge;
                    return i != LS && i != RS && pulseExact && pulsePart == i ? a.lit : a.dimEdge;
                case T:
                    if (i == ZL || i == ZR) return trigger(i) > 0.3f ? a.onLit : a.ink;
                    return on[i] ? a.onLit : a.ink;
                case FS: {
                    int n = i >> 2, s = i & 3;
                    boolean lit = n == L || n == R ? on[n] : trigger(n) > s / 4f;
                    return lit ? a.litSide : s == 1 ? a.side1 : a.side2;
                }
                default: return a.dim;
            }
        }
    }

    /** The gradient an unlit live fill uses on this kind: a stick cap's, a pad's bumper's; -1 for a plain colour */
    public int unlitGradient(int ref, Kind k) {
        int i = ref & 0xFFFF;
        if (ref >>> 16 != F) return -1;
        if (i == LS || i == RS) return gradientNames.indexOf("cap");
        if ((i == L || i == R) && !k.name.equals("thor")) return gradientNames.indexOf("paddle");
        return -1;
    }

    int lit, litEdge, litSide, side1, side2, dim, dimEdge, onLit, ink, l1top, l1front, chin1, floor, glow;

    private PadArt() {}

    /** Ready to draw: the colour keys the live parts use */
    public PadArt ready() {
        lit = colourKey("lit"); litEdge = colourKey("litEdge"); litSide = colourKey("litSide"); side1 = colourKey("side1"); side2 = colourKey("side2");
        dim = colourKey("dim"); dimEdge = colourKey("dimEdge"); onLit = colourKey("onLit"); ink = colourKey("ink"); l1top = colourKey("l1top");
        l1front = colourKey("l1front"); chin1 = colourKey("chin1"); floor = colourKey("floor"); glow = colourKey("glow");
        return this;
    }

    public int floorKey() { return floor; }

    // ---- The app's theme ----

    /** Night (a black controller) on a dark ground, day (a white one) on a light one: the theme's own ground (bn_bg), so Paper and Liquid frost stay
     * light, Black and Monochrome dark, Custom follows its ground, Classic follows Android's dark mode */
    public static boolean night(int ground) {
        return 0.299 * (ground >> 16 & 0xFF) + 0.587 * (ground >> 8 & 0xFF) + 0.114 * (ground & 0xFF) < 128;
    }

    /**
     * The colours for one theme of the app: the controller's own from the asset (black at night, white by day), the light from the theme's yellow
     * (bn_banana at night, the deeper bn_banana_deep by day, as the design has it), its rim, its sides and its glow made from that yellow, the ink on
     * it bn_on_banana. With Classic's colours this gives the design's yellows.
     */
    public int[] palette(boolean night, int banana, int bananaDeep, int onBanana) {
        int[] c = colours[night ? 0 : 1].clone();
        int y = (night ? banana : bananaDeep) | 0xFF000000;
        c[lit] = y;
        c[litEdge] = night ? mix(y, 0xFFFFFFFF, 0.38f) : mix(y, 0xFF000000, 0.24f);
        c[litSide] = mix(y, 0xFF000000, night ? 0.3f : 0.175f);
        c[glow] = (y & 0x00FFFFFF) | Math.round(255 * (night ? 0.34f : 0.36f)) << 24;
        c[onLit] = onBanana;
        return c;
    }

    /** The keys palette sets: the theme's, not the asset's */
    public int[] themeKeys() { return new int[] {lit, litEdge, litSide, glow, onLit}; }

    static int mix(int a, int b, float t) {
        int r = Math.round((a >> 16 & 0xFF) * (1 - t) + (b >> 16 & 0xFF) * t), g = Math.round((a >> 8 & 0xFF) * (1 - t) + (b >> 8 & 0xFF) * t);
        int bl = Math.round((a & 0xFF) * (1 - t) + (b & 0xFF) * t);
        return 0xFF000000 | r << 16 | g << 8 | bl;
    }

    // ---- Which drawing and labels a controller gets ----

    /** The drawing for a kind of controller; the handheld's own controls are the AYN Thor's on a Thor, else the generic pad */
    public static String kind(PadKind k, boolean thor) {
        switch (k) {
            case XBOX_360: case XBOX_ONE: case XBOX_SERIES: return "xbox";
            case PS4: case PS5: return "ps";
            case SWITCH_PRO: case WIIU_PRO: return "pro";
            case JOYCON: return "joycon";
            case HANDHELD: return thor ? "thor" : "generic";
            default: return "generic";
        }
    }

    /** The labels for a layout (PadSetup): the Thor's own names (L1, R1) on its Nintendo-placed buttons */
    public static String labels(int layout, String kind) {
        switch (layout) {
            case PadSetup.XBOX: return "xbox";
            case PadSetup.NINTENDO: return kind.equals("thor") ? "thor" : "nintendo";
            case PadSetup.PLAYSTATION: return "ps";
            default: return "none";
        }
    }
}
