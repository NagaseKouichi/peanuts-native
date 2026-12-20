package dev.peanuts.controllers;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.DashPathEffect;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PathEffect;
import android.graphics.RadialGradient;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.os.Build;
import android.os.SystemClock;
import android.util.Log;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import java.io.IOException;
import java.io.InputStreamReader;
import java.io.Reader;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

import dev.nxnative.android.R;

/**
 * The player's controller drawn big and live (PadArt's planes: traced from photos, tilted forward so the shoulder buttons show on the real top edge): the
 * sticks stand up and move with the player's sticks, pressed buttons light and sink, ZL and ZR fill with the trigger's pull, and one part can pulse (the
 * set-up's "press the button that lights up"). A dark app theme shows a black controller, a light one a white one, lit in the theme's yellow. The face
 * buttons carry the layout's labels (PadSetup). Fed with the controller's own KeyEvents and MotionEvents (key, motion); parts by Android's positions, or
 * by the set-up's record of where each key sits (parts). It draws only when something changes, and nothing is allocated while it draws.
 */
public final class PadView extends View {
    /** The page's tilt, and a button test's (a slight tilt, the face first) */
    public static final float PAGE_TILT = 20, TEST_TILT = 10;
    public static final String[] PARTS = {"north", "east", "south", "west", "l", "r", "zl", "zr", "ls", "rs", "dup", "ddown", "dleft", "dright", "plus", "minus", "home"};

    private static PadArt art;
    private static boolean artFailed;
    private static final Map<String, Prep> PREPS = new HashMap<>();

    private final PadArt.Live live = new PadArt.Live();
    private final Map<Integer, String> parts = new HashMap<>();
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG), text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Matrix matrix = new Matrix();
    private final float[] m9 = new float[9];
    private final int theme;
    private final int[] pal;          // this theme's colours: the asset's controller, the app theme's yellow
    private String kind = "xbox";
    private int layout = PadSetup.XBOX;
    private String[] labels;
    private Prep prep;
    private float tilt = PAGE_TILT, shown = PAGE_TILT;
    private boolean shoulderTilt;
    private long holdUntil, lastFrame;

    public PadView(Context c) {
        super(c);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        boolean night = PadArt.night(c.getColor(R.color.bn_bg));   // the app's theme decides, not only Android's dark mode
        theme = night ? 0 : 1;
        fill.setStyle(Paint.Style.FILL);
        line.setStyle(Paint.Style.STROKE);
        text.setTextAlign(Paint.Align.CENTER);
        text.setTypeface(Typeface.DEFAULT_BOLD);
        load(c);
        pal = art == null ? null : art.palette(night, c.getColor(R.color.bn_banana), c.getColor(R.color.bn_banana_deep), c.getColor(R.color.bn_on_banana));
        defaults();
        kind(kind);
    }

    /** The drawing for a kind of controller (PadKind); the handheld's own controls show the AYN Thor on a Thor */
    public static String kind(PadKind k) { return PadArt.kind(k, Build.MODEL != null && Build.MODEL.toLowerCase(Locale.ROOT).contains("thor")); }

    /** Which drawing: PadArt.KINDS */
    public PadView kind(String k) {
        kind = k;
        prep = art == null ? null : prep(k, theme);
        labels();
        invalidate();
        return this;
    }

    public PadView layout(int l) { layout = l; labels(); invalidate(); return this; }

    /** The tilt in degrees (0 to 35): the top toward the viewer */
    public PadView tilt(float deg) { tilt = Math.max(0, Math.min(35, deg)); invalidate(); return this; }

    /** While a shoulder button is held (or looked for), the drawing eases to PadArt.SHOULDER_TILT, so the shoulder buttons show */
    public PadView shoulderTilt(boolean on) { shoulderTilt = on; invalidate(); return this; }

    /** Where each key sits, as the set-up found it (keycode to part); null: Android's positions */
    public PadView parts(Map<Integer, String> found) { defaults(); if (found != null) parts.putAll(found); invalidate(); return this; }

    /** One part pulses ("south", "zl", "ls", "ls-right"; null: none) */
    public void pulse(String part) { live.pulse(part); invalidate(); }

    /** Lets everything go (a new controller, the page left) */
    public void clear() {
        java.util.Arrays.fill(live.on, false);
        live.lx = live.ly = live.rx = live.ry = live.lt = live.rt = 0;
        invalidate();
    }

    /** The part a key presses on this drawing, null for none */
    public String partOf(int keyCode) { return parts.get(keyCode); }

    /** A key of the shown controller; true when it is one of its parts */
    public boolean key(KeyEvent e) {
        String p = parts.get(e.getKeyCode());
        if (p == null || (e.getFlags() & KeyEvent.FLAG_FALLBACK) != 0) return false;   // a D-pad key Android makes from a stick push is no press
        int i = PadArt.part(p);
        boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
        if (i >= 0 && i < PadArt.COUNT && live.on[i] != down) { live.on[i] = down; invalidate(); }
        return true;
    }

    /** A stick, trigger or hat event of the shown controller */
    public void motion(MotionEvent e) {
        android.view.InputDevice dev = e.getDevice();
        boolean z = dev != null && dev.getMotionRange(MotionEvent.AXIS_Z) != null;
        boolean changed = set(0, e.getAxisValue(MotionEvent.AXIS_X)) | set(1, e.getAxisValue(MotionEvent.AXIS_Y))
                | set(2, e.getAxisValue(z ? MotionEvent.AXIS_Z : MotionEvent.AXIS_RX)) | set(3, e.getAxisValue(z ? MotionEvent.AXIS_RZ : MotionEvent.AXIS_RY))
                | set(4, Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)))
                | set(5, Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)));
        float hx = e.getAxisValue(MotionEvent.AXIS_HAT_X), hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        if (dev != null && dev.getMotionRange(MotionEvent.AXIS_HAT_X) != null)   // a D-pad sent as keys stays lit while a stick moves
            changed |= hat(12, hx < -0.5f) | hat(13, hx > 0.5f) | hat(10, hy < -0.5f) | hat(11, hy > 0.5f);
        if (changed) invalidate();
    }

    private boolean set(int axis, float v) {
        float was = axis == 0 ? live.lx : axis == 1 ? live.ly : axis == 2 ? live.rx : axis == 3 ? live.ry : axis == 4 ? live.lt : live.rt;
        if (Math.abs(v - was) < 0.004f) return false;
        switch (axis) {
            case 0: live.lx = v; break;
            case 1: live.ly = v; break;
            case 2: live.rx = v; break;
            case 3: live.ry = v; break;
            case 4: live.lt = v; break;
            default: live.rt = v; break;
        }
        return true;
    }

    private boolean hat(int part, boolean down) {
        if (live.on[part] == down) return false;
        live.on[part] = down;
        return true;
    }

    private void defaults() {
        parts.clear();
        int[] k = {KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1,
                KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_THUMBR, KeyEvent.KEYCODE_DPAD_UP,
                KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_MODE};
        for (int i = 0; i < k.length; i++) parts.put(k[i], PARTS[i]);
    }

    private void labels() {
        String set = PadArt.labels(layout, kind);
        labels = art == null ? null : art.labels.get(set);
        live.ps = set.equals("ps");
    }

    @Override protected void onMeasure(int w, int h) {
        int width = MeasureSpec.getSize(w);
        setMeasuredDimension(width, MeasureSpec.getMode(h) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(h) : Math.round(width * PadArt.H / PadArt.W));
    }

    // ---- Drawing ----

    @Override protected void onDraw(Canvas c) {
        if (prep == null) return;
        long now = SystemClock.uptimeMillis();
        boolean again = false;
        if (live.pulsing()) {   // the canvas' glow: 0.2 to 1 and back in 1.6 s
            float ph = (now % 1600) / 1600f;
            live.wave = 0.2f + 0.8f * (1 - Math.abs(2 * ph - 1));
            again = true;
        }
        float target = tilt;
        boolean held = false;
        if (shoulderTilt) {
            if (live.shoulder()) holdUntil = now + 500;
            if (now < holdUntil) { target = Math.max(tilt, PadArt.SHOULDER_TILT); held = true; }
        }
        if (shown != target) {   // a quarter of the way every 33 ms, as in the design
            float dt = now - lastFrame > 100 ? 16 : now - lastFrame;
            shown += (target - shown) * (float) (1 - Math.pow(0.75, dt / 33.3));
            if (Math.abs(shown - target) < 0.05f) shown = target; else again = true;
        }
        lastFrame = now;
        PadArt.Kind k = prep.kind;
        live.lidO = Math.max(0, Math.min(1, 1 - shown / 6));
        live.sink = PadArt.sink(k, shown);
        float s = Math.min(getWidth() / PadArt.W, getHeight() / PadArt.H);
        c.save();
        c.translate((getWidth() - PadArt.W * s) / 2, (getHeight() - PadArt.H * s) / 2);
        c.scale(s, s);
        float fy = PadArt.floorY(k, shown), rx = PadArt.floorRx(shown);
        fill.setShader(null);
        fill.setColor(pal[art.floorKey()]);
        c.drawOval(PadArt.W / 2 - rx, fy - 8, PadArt.W / 2 + rx, fy + 8, fill);
        for (int p = 0; p < k.planes.size(); p++) {
            PadArt.Plane pl = k.planes.get(p);
            float alpha = pl.type == PadArt.LID ? live.lidO : 1;
            if (alpha <= 0) continue;
            PadArt.matrix(k, pl, shown, m9);
            matrix.setValues(m9);
            c.save();
            c.concat(matrix);
            for (int i = 0; i < pl.items.size(); i++) item(c, k, pl.items.get(i), prep, p, i, alpha);
            c.restore();
        }
        c.restore();
        if (again) postInvalidateOnAnimation();
        else if (held) postInvalidateDelayed(holdUntil - now + 1);   // tipped and still: look again when the hold ends
    }

    private void item(Canvas c, PadArt.Kind k, PadArt.Item it, Prep pr, int p, int i, float alpha) {
        float a = it.alpha * alpha;
        for (int r : it.ops) a *= live.num(r, k);
        if (a < 0.004f) return;
        int saves = 0;
        if (it.mvx != 0 || it.mvy != 0) {
            c.save(); saves++;
            c.translate(it.mvx == 0 ? 0 : live.num(it.mvx, k), it.mvy == 0 ? 0 : live.num(it.mvy, k));
        }
        if (it.cr != null) {   // a trigger's pull: its shape, cut to the filled height
            float x = v(it, 0, k), y = v(it, 1, k), w = v(it, 2, k), h = v(it, 3, k);
            if (w <= 0 || h <= 0) { restore(c, saves); return; }
            c.save(); saves++;
            c.clipRect(x, y, x + w, y + h);
        }
        if (it.text) {
            String s = labels == null || it.label < 0 ? null : labels[it.label];
            if (s != null && !s.isEmpty()) {
                text.setTextSize(it.size);
                colour(text, it.fillKind, it.fill, null, null, k, a);
                c.drawText(s, it.x, it.yRef != 0 ? live.num(it.yRef, k) : it.y, text);
            }
        } else {
            Path path = pr.paths[p][i];
            if (it.fillKind != PadArt.NONE) {
                colour(fill, it.fillKind, it.fill, pr.fill[p][i], pr.unlit[p][i], k, a);
                c.drawPath(path, fill);
            }
            if (it.strokeKind != PadArt.NONE) {
                line.setStrokeWidth(it.width);
                line.setStrokeJoin(it.join == 'r' ? Paint.Join.ROUND : it.join == 'b' ? Paint.Join.BEVEL : Paint.Join.MITER);
                line.setStrokeCap(it.cap == 'r' ? Paint.Cap.ROUND : it.cap == 's' ? Paint.Cap.SQUARE : Paint.Cap.BUTT);
                line.setPathEffect(pr.dash[p][i]);
                colour(line, it.strokeKind, it.stroke, pr.stroke[p][i], null, k, a);
                c.drawPath(path, line);
            }
        }
        restore(c, saves);
    }

    private float v(PadArt.Item it, int j, PadArt.Kind k) { return it.crRef[j] != 0 ? live.num(it.crRef[j], k) : it.cr[j]; }

    private static void restore(Canvas c, int saves) { for (int s = 0; s < saves; s++) c.restore(); }

    /** Sets a paint to an item's colour or gradient at an opacity */
    private void colour(Paint paint, int how, int value, Shader shader, Shader unlit, PadArt.Kind k, float a) {
        int col;
        Shader sh = null;
        switch (how) {
            case PadArt.COLOUR: col = pal[value]; break;
            case PadArt.ARGB: col = value; break;
            case PadArt.GRADIENT: col = 0xFF000000; sh = shader; break;
            default: {
                int key = live.paint(value, k, art);
                if (key == PadArt.UNLIT && unlit != null) { col = 0xFF000000; sh = unlit; }
                else col = pal[key == PadArt.UNLIT ? 0 : key];
                break;
            }
        }
        paint.setShader(sh);
        paint.setColor(col);
        paint.setAlpha(Math.round(Color.alpha(col) * a));
    }

    // ---- The drawings, read once and kept per kind and theme ----

    private static void load(Context c) {
        if (art != null || artFailed) return;
        try (Reader r = new InputStreamReader(c.getAssets().open("controller-art.txt"), StandardCharsets.UTF_8)) {
            art = PadArt.read(r).ready();
        } catch (IOException | RuntimeException e) {
            artFailed = true;   // the page still works, only without its drawing
            Log.w("PadView", "controller-art.txt", e);
        }
    }

    private static final class Prep {
        final PadArt.Kind kind;
        final Path[][] paths;
        final Shader[][] fill, stroke, unlit;
        final PathEffect[][] dash;

        Prep(PadArt.Kind k, int theme) {
            kind = k;
            int n = k.planes.size();
            paths = new Path[n][]; fill = new Shader[n][]; stroke = new Shader[n][]; unlit = new Shader[n][]; dash = new PathEffect[n][];
            for (int p = 0; p < n; p++) {
                PadArt.Plane pl = k.planes.get(p);
                int m = pl.items.size();
                paths[p] = new Path[m]; fill[p] = new Shader[m]; stroke[p] = new Shader[m]; unlit[p] = new Shader[m]; dash[p] = new PathEffect[m];
                for (int i = 0; i < m; i++) {
                    PadArt.Item it = pl.items.get(i);
                    if (it.text) continue;
                    paths[p][i] = path(it);
                    if (it.fillKind == PadArt.GRADIENT) fill[p][i] = shader(art.gradients.get(it.fill), it.bb, theme);
                    if (it.strokeKind == PadArt.GRADIENT) stroke[p][i] = shader(art.gradients.get(it.stroke), it.bb, theme);
                    int g = it.fillKind == PadArt.LIVE ? art.unlitGradient(it.fill, k) : -1;
                    if (g >= 0) unlit[p][i] = shader(art.gradients.get(g), it.bb, theme);
                    if (it.dash != null) dash[p][i] = new DashPathEffect(it.dash, 0);
                }
            }
        }
    }

    private static Prep prep(String kind, int theme) {
        String key = kind + theme;
        Prep p = PREPS.get(key);
        PadArt.Kind k = art.kinds.get(kind);
        if (p == null && k != null) PREPS.put(key, p = new Prep(k, theme));
        return p;
    }

    private static Path path(PadArt.Item it) {
        Path path = new Path();
        float[] q = it.pts;
        int j = 0;
        for (byte v : it.verbs) {
            switch (v) {
                case 'M': path.moveTo(q[j], q[j + 1]); j += 2; break;
                case 'L': path.lineTo(q[j], q[j + 1]); j += 2; break;
                case 'C': path.cubicTo(q[j], q[j + 1], q[j + 2], q[j + 3], q[j + 4], q[j + 5]); j += 6; break;
                default: path.close(); break;
            }
        }
        return path;
    }

    /** A gradient over an item's box, as the design's objectBoundingBox gradients */
    private static Shader shader(PadArt.Gradient g, float[] bb, int theme) {
        int[] cols = new int[g.keys.length];
        for (int i = 0; i < cols.length; i++) {
            int c = art.colours[theme][g.keys[i]];
            cols[i] = (c & 0x00FFFFFF) | Math.round(Color.alpha(c) * g.alphas[i]) << 24;
        }
        float bx = bb[0], by = bb[1], bw = Math.max(bb[2], 0.01f), bh = Math.max(bb[3], 0.01f);
        if (!g.radial) return new LinearGradient(bx + g.geo[0] * bw, by + g.geo[1] * bh, bx + g.geo[2] * bw, by + g.geo[3] * bh, cols, g.offsets, Shader.TileMode.CLAMP);
        float cx = bx + g.geo[0] * bw, cy = by + g.geo[1] * bh;
        RadialGradient r = new RadialGradient(cx, cy, g.geo[2] * bw, cols, g.offsets, Shader.TileMode.CLAMP);
        if (bh != bw) {   // a box that is not square stretches the circle to an ellipse
            Matrix m = new Matrix();
            m.setScale(1, bh / bw, cx, cy);
            r.setLocalMatrix(m);
        }
        return r;
    }
}
