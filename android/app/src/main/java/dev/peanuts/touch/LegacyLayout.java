package dev.peanuts.touch;

import java.util.ArrayList;
import java.util.List;

/**
 * The on-screen controls' layout before every control was placed on its own: TouchControls.layout(), groups() and their clamp as they were up to
 * 8f11b3190, kept to move a player's layout over pixel for pixel. Fifteen controls are anchored to the view's sides and bottom band (in units of 1/135
 * inch, scaled by the overall size and shrunk on a screen under 340 units high), pushed apart where they overlap, then moved and scaled per group as the
 * player left them (group&lt;g&gt;@&lt;shape&gt; = "dx dy scale", dx dy in units, around the group's centre) and kept inside the view. Groups 6 and 7 are
 * L3 and R3 apart from their sticks (the "detach" switch of an earlier proposal); without it they belong to their stick's group.
 * Pure Java: checked on the JVM against numbers taken from that code (LegacyLayoutJvmTest).
 */
public final class LegacyLayout {
    private LegacyLayout() {}

    public static final int GROUPS = 8;
    /** The controls in the order the old layout added them, which is ControlsDoc.IDS without Home and Capture */
    public static final String[] IDS = {"zl", "l", "zr", "r", "minus", "plus", "stick_l", "dpad", "l3", "a", "b", "x", "y", "stick_r", "r3"};

    /** The pixels: centre and radius per control, in IDS order, and the group each belongs to */
    public static final class Result {
        public final float[] cx = new float[IDS.length], cy = new float[IDS.length], r = new float[IDS.length];
        public final int[] group = new int[IDS.length];
    }

    /** A group's "dx dy scale" as stored, {0, 0, 1} when missing or unreadable */
    public static float[] group(String v) {
        if (v == null) return new float[] {0, 0, 1};
        String[] s = v.split(" ");
        try { return new float[] {Float.parseFloat(s[0]), Float.parseFloat(s[1]), Float.parseFloat(s[2])}; }
        catch (RuntimeException e) { return new float[] {0, 0, 1}; }
    }

    /** Whether any group was moved or scaled (groups g: {dx, dy, scale}; null entries count as not moved) */
    public static boolean moved(float[][] g, boolean detach) {
        for (int i = 0; i < GROUPS; i++) {
            if (g[i] == null || i >= 6 && !detach) continue;
            if (g[i][0] != 0 || g[i][1] != 0 || g[i][2] != 1) return true;
        }
        return false;
    }

    private static int groupOf(int i, boolean detach) {
        switch (IDS[i]) {
            case "stick_l": return 0;
            case "stick_r": return 3;
            case "dpad": return 1;
            case "l3": return detach ? 6 : 0;
            case "r3": return detach ? 7 : 3;
            case "a": case "b": case "x": case "y": return 2;
            case "zl": case "l": case "minus": return 4;
            default: return 5;
        }
    }

    /**
     * The layout in a w x h view: u = pixels per unit, scale = the overall size, picX = the picture's left edge as a fraction of the view (PictureFit),
     * g = the eight groups' {dx, dy, scale} (null = not moved), detach = L3 and R3 in groups 6 and 7
     */
    public static Result layout(int w, int h, float u, float scale, float picX, float[][] g, boolean detach) {
        Result o = new Result();
        float[] cx = o.cx, cy = o.cy, r = o.r;
        float fit = Math.min(1f, h / u / 340f), d = u * scale * fit, m = 14 * u;
        float y0 = Math.max(0, h - 380 * d), bh = h - y0;
        float bar = picX * w;
        float rStick = 60 * d, rRight = 54 * d, rPad = 50 * d, rFace = 25 * d, rSh = 25 * d, rSmall = 17 * d, rClick = 17 * d, off = 1.65f * rFace;
        float shY = y0 + m + 0.7f * rSh;
        set(o, 0, m + rSh, shY, rSh);
        set(o, 1, m + 3 * rSh + 10 * d, shY, rSh);
        set(o, 2, w - m - rSh, shY, rSh);
        set(o, 3, w - m - 3 * rSh - 10 * d, shY, rSh);
        set(o, 4, m + 4 * rSh + 22 * d + rSmall, shY, rSmall);
        set(o, 5, w - m - 4 * rSh - 22 * d - rSmall, shY, rSmall);
        float top = shY + rSh + 10 * d;
        float lx = Math.max(m + rStick, bar / 2), ly = Math.max(y0 + bh * 0.45f, top + rStick);
        set(o, 6, lx, ly, rStick);
        set(o, 7, Math.max(m + rPad, bar / 2), h - m - rPad, rPad);
        float diag = (rStick + rClick + 6 * d) * 0.7071f;
        set(o, 8, lx + diag, ly + diag, rClick);
        float fx = Math.min(w - m - rFace - off, w - bar / 2), fy = ly;
        set(o, 9, fx + off, fy, rFace);
        set(o, 10, fx, fy + off, rFace);
        set(o, 11, fx, fy - off, rFace);
        set(o, 12, fx - off, fy, rFace);
        float rx = Math.min(w - m - rRight, w - bar / 2), ry = h - m - rRight;
        set(o, 13, rx, ry, rRight);
        float diagR = (rRight + rClick + 6 * d) * 0.7071f;
        set(o, 14, rx - diagR, ry - diagR, rClick);
        int n = IDS.length;
        for (int pass = 0; pass < 4; pass++)
            for (int j = 0; j < n; j++)
                for (int i = 0; i < j; i++) {
                    float dx = cx[j] - cx[i], dy = cy[j] - cy[i], need = r[i] + r[j] + 2 * d;
                    if (dx * dx + dy * dy >= need * need) continue;
                    float move = (float) Math.sqrt(Math.max(0, need * need - dy * dy)) - Math.abs(dx);
                    cx[j] += cx[j] < w / 2f ? move : -move;
                }
        for (int i = 0; i < n; i++) o.group[i] = groupOf(i, detach);
        for (int k = 0; k < GROUPS; k++) {
            float sx = 0, sy = 0; int cnt = 0;
            for (int i = 0; i < n; i++) if (o.group[i] == k) { sx += cx[i]; sy += cy[i]; cnt++; }
            if (cnt == 0) continue;
            float[] gv = g == null || g[k] == null ? new float[] {0, 0, 1} : g[k];
            float mx = sx / cnt, my = sy / cnt, sc = gv[2];
            float x0 = Float.MAX_VALUE, gy0 = Float.MAX_VALUE, x1 = -Float.MAX_VALUE, y1 = -Float.MAX_VALUE;
            for (int i = 0; i < n; i++) {
                if (o.group[i] != k) continue;
                cx[i] = mx + (cx[i] - mx) * sc + gv[0] * u; cy[i] = my + (cy[i] - my) * sc + gv[1] * u; r[i] *= sc;
                x0 = Math.min(x0, cx[i] - r[i]); gy0 = Math.min(gy0, cy[i] - r[i]); x1 = Math.max(x1, cx[i] + r[i]); y1 = Math.max(y1, cy[i] + r[i]);
            }
            float ox = x0 < 0 ? -x0 : x1 > w ? w - x1 : 0, oy = gy0 < 0 ? -gy0 : y1 > h ? h - y1 : 0;   // off the view: back inside
            if (ox != 0 || oy != 0) for (int i = 0; i < n; i++) if (o.group[i] == k) { cx[i] += ox; cy[i] += oy; }
        }
        return o;
    }

    private static void set(Result o, int i, float x, float y, float rad) { o.cx[i] = x; o.cy[i] = y; o.r[i] = rad; }

    /**
     * The same layout as placed controls: each centre as a fraction of the view, each size its group's scale; Home and Capture hidden at their default
     * place. Drawn again with the same view, overall size and unit (ControlsDoc.place), every centre and radius comes back within a pixel
     */
    public static List<ControlsDoc.Control> controls(int w, int h, float u, float scale, float picX, float[][] g, boolean detach) {
        Result o = layout(w, h, u, scale, picX, g, detach);
        List<ControlsDoc.Control> out = new ArrayList<>();
        for (int i = 0; i < IDS.length; i++) {
            float[] gv = g == null || g[o.group[i]] == null ? new float[] {0, 0, 1} : g[o.group[i]];
            ControlsDoc.Control c = ControlsDoc.control(IDS[i], Math.max(0, Math.min(1, o.cx[i] / w)), Math.max(0, Math.min(1, o.cy[i] / h)));
            c.size = Math.max(ControlsDoc.SIZE_MIN, Math.min(ControlsDoc.SIZE_MAX, gv[2]));
            out.add(c);
        }
        for (String id : new String[] {"home", "capture"}) out.add(Defaults.control(id, w >= h));
        return out;
    }
}
