package dev.peanuts.ui;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BlurMaskFilter;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PathMeasure;
import android.graphics.PixelFormat;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.drawable.Drawable;
import android.os.SystemClock;
import android.view.View;
import android.view.animation.AnimationUtils;

import java.util.ArrayList;
import java.util.Random;

/**
 * Winter, the limited theme (unlocked by a file, ThemeUnlock): everything it draws that the other themes do not.
 * The field (Backdrop): a snowy night over both screens. The moon and twinkling stars in the sky, snowy ridges with firs below the horizon, a cabin with
 * a warm window and a little smoke, one fir dressed with lights, and snow falling through all of it in three layers (far specks, soft flakes, a few
 * turning crystals), from the top screen down over the hinge to the bottom one. A tap on the background shakes a puff of snow loose.
 * The start ring (ThemeRing): a wreath of fir with berries, small lights and a red bow. The progress bar (Strip): a candy cane, its stripes moving.
 * Under reduced motion the snow and the lights stand still.
 */
final class Winter {
    private Winter() {}

    private static final Paint FILL = new Paint(Paint.ANTI_ALIAS_FLAG), LINE = new Paint(Paint.ANTI_ALIAS_FLAG), BITMAP = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
    static { LINE.setStyle(Paint.Style.STROKE); LINE.setStrokeCap(Paint.Cap.ROUND); LINE.setStrokeJoin(Paint.Join.ROUND); }
    private static final RectF R = new RectF();
    private static final Matrix M = new Matrix();

    // ---- The field ----

    /** The field at (ox, oy) of vw x vh dp, the canvas already in field dp (Backdrop.paint). hz: the horizon */
    static void paint(Canvas c, float ox, float oy, float fw, float fh, float hz, float vw, float vh, double t) {
        Scene s = scene(fw, fh, hz);
        FILL.setShader(s.sky);
        c.drawRect(ox, oy, ox + vw, Math.min(oy + vh, hz + 40 * s.u), FILL);
        FILL.setShader(s.halo);
        c.drawCircle(s.moonX, s.moonY, 110 * s.u, FILL);
        FILL.setShader(null);
        FILL.setColor(0xFFF3F0E4);
        c.drawCircle(s.moonX, s.moonY, 15 * s.u, FILL);
        FILL.setColor(0xFFE3DECD);   // the moon's seas
        c.drawCircle(s.moonX - 4 * s.u, s.moonY - 3 * s.u, 3.6f * s.u, FILL);
        c.drawCircle(s.moonX + 5 * s.u, s.moonY + 4 * s.u, 2.6f * s.u, FILL);
        c.drawCircle(s.moonX + 1 * s.u, s.moonY + 8 * s.u, 1.6f * s.u, FILL);
        FILL.setColor(0xFFDCE8FF);
        for (int i = 0; i < s.stars.length; i++) {
            float[] st = s.stars[i];
            FILL.setAlpha((int) (255 * st[3] * (0.65 + 0.35 * Math.sin(t * 1.3 + i * 1.7))));
            c.drawCircle(st[0], st[1], st[2], FILL);
        }
        FILL.setAlpha(255);
        for (int i = 0; i < s.ridges.length; i++) {
            FILL.setShader(s.ridgeFill[i]);
            c.drawPath(s.ridges[i], FILL);
            FILL.setShader(null);
            LINE.setColor(0xFFB4CAE8);
            LINE.setAlpha(i == 0 ? 50 : 80);
            LINE.setStrokeWidth(1.2f * s.u);
            c.drawPath(s.crests[i], LINE);
            FILL.setColor(i == 0 ? 0xFF14243F : i == 1 ? 0xFF0F1D33 : 0xFF0C1729);
            c.drawPath(s.trees[i], FILL);
            FILL.setColor(0xFFCFDDF0);
            FILL.setAlpha(i == 0 ? 90 : i == 1 ? 150 : 190);
            c.drawPath(s.snowOnTrees[i], FILL);
            FILL.setAlpha(255);
            if (i == 1) cabin(c, s, t);
        }
        dressedFir(c, s, t);
        FILL.setColor(0xFFFFFFFF);   // glints on the near snow
        for (int i = 0; i < s.glints.length; i++) {
            float[] g = s.glints[i];
            double tw = Math.sin(t * 2.1 + i * 2.3);
            if (tw < 0.6) continue;
            FILL.setAlpha((int) (200 * (tw - 0.6) / 0.4));
            c.drawCircle(g[0], g[1], 0.9f * s.u, FILL);
        }
        FILL.setAlpha(255);
        snow(c, s, fw, fh, t);
        puffs(c, t);
    }

    /** The cabin on the middle ridge: snow on its roof, a warm window and its glow, smoke rising slowly from the chimney */
    private static void cabin(Canvas c, Scene s, double t) {
        float u = s.u, x = s.cabinX, y = s.cabinY, w = 26 * u, h = 15 * u;
        FILL.setShader(s.windowGlow);
        c.drawCircle(x + 6 * u, y - h * 0.45f, 34 * u, FILL);
        FILL.setShader(null);
        FILL.setColor(0xFF1A2236);
        c.drawRect(x - w / 2, y - h, x + w / 2, y + 2 * u, FILL);
        FILL.setColor(0xFF141B2B);
        c.drawRect(x + 5 * u, y - h - 13 * u, x + 9 * u, y - h - 3 * u, FILL);   // the chimney
        Path roof = s.roof;
        FILL.setColor(0xFF121826);
        c.drawPath(roof, FILL);
        FILL.setColor(0xFFDCE7F5);
        c.drawPath(s.roofSnow, FILL);
        FILL.setColor(0xFFFFC76B);
        c.drawRect(x + 2 * u, y - h * 0.72f, x + 9 * u, y - h * 0.25f, FILL);
        FILL.setColor(0xFFFFE2A6);
        c.drawRect(x - 9 * u, y - h * 0.72f, x - 3 * u, y - h * 0.25f, FILL);
        FILL.setColor(0xFF1A2236);   // the window's cross
        c.drawRect(x + 5.2f * u, y - h * 0.72f, x + 5.8f * u, y - h * 0.25f, FILL);
        c.drawRect(x + 2 * u, y - h * 0.5f, x + 9 * u, y - h * 0.47f, FILL);
        for (int i = 0; i < 3; i++) {   // smoke: three soft puffs that rise, widen and fade, one after the other
            double a = (t / 6.0 + i / 3.0) % 1.0;
            float sx = x + 7 * u + (float) (6 * u * Math.sin(a * 3 + t * 0.3) * a), sy = y - h - 14 * u - (float) (a * 42 * u);
            float rr = (5 + (float) a * 12) * u;
            BITMAP.setAlpha((int) (90 * (1 - a) * Math.min(1, a * 5)));
            R.set(sx - rr, sy - rr, sx + rr, sy + rr);
            c.drawBitmap(dot(), null, R, BITMAP);
        }
        BITMAP.setAlpha(255);
    }

    private static final int[] LIGHTS = {0xFFFFD46B, 0xFFFF5A64, 0xFF7CE39E, 0xFF8FCBFF};

    /** The near ridge's dressed fir: a garland of small lights, each twinkling on its own, and a star on top */
    private static void dressedFir(Canvas c, Scene s, double t) {
        float u = s.u;
        for (int i = 0; i < s.lights.length; i++) {
            float[] l = s.lights[i];
            double on = 0.55 + 0.45 * Math.sin(t * 1.6 + i * 1.9);
            int col = LIGHTS[i % LIGHTS.length];
            FILL.setColor(col);
            FILL.setAlpha((int) (70 * on));
            c.drawCircle(l[0], l[1], 3.2f * u, FILL);
            FILL.setAlpha((int) (255 * (0.5 + 0.5 * on)));
            c.drawCircle(l[0], l[1], 1.3f * u, FILL);
        }
        FILL.setAlpha(255);
        FILL.setColor(0x55FFD46B);
        c.drawCircle(s.starX, s.starY, 7 * u, FILL);
        FILL.setColor(0xFFFFD46B);
        c.drawPath(s.star, FILL);
    }

    // ---- The snow ----

    /** One flake: x, y as parts of the field, size dp, fall dp/s, sway dp, sway period s, phase, alpha, turn deg/s */
    private static float[][] flakes(int n, long seed, float size0, float size1, float speed0, float speed1, float sway, float alpha0, float alpha1, boolean turns) {
        Random r = new Random(seed);
        float[][] out = new float[n][];
        for (int i = 0; i < n; i++)
            out[i] = new float[] {r.nextFloat(), r.nextFloat(), size0 + r.nextFloat() * (size1 - size0), speed0 + r.nextFloat() * (speed1 - speed0),
                    sway * (0.5f + r.nextFloat() * 0.5f), 5 + r.nextFloat() * 6, r.nextFloat() * 6.28f, alpha0 + r.nextFloat() * (alpha1 - alpha0),
                    turns ? (r.nextBoolean() ? 1 : -1) * (8 + r.nextFloat() * 18) : 0};
        return out;
    }

    // far specks, soft flakes, turning crystals: for a 731 x 822 dp field (a Thor's two screens), more or fewer with the field's area
    private static final float[][] FAR = flakes(90, 2412, 0.9f, 1.6f, 9, 15, 5, 0.30f, 0.55f, false),
            MID = flakes(55, 1224, 2.0f, 3.2f, 17, 26, 11, 0.55f, 0.85f, false),
            NEAR = flakes(14, 2512, 9, 15, 26, 38, 18, 0.65f, 0.9f, true);

    private static void snow(Canvas c, Scene s, float fw, float fh, double t) {
        layer(c, FAR, s.share, fw, fh, t, dot(), false);
        layer(c, MID, s.share, fw, fh, t, dot(), false);
        layer(c, NEAR, s.share, fw, fh, t, crystal(), true);
    }

    private static void layer(Canvas c, float[][] layer, float share, float fw, float fh, double t, Bitmap sprite, boolean turn) {
        int n = Math.min(layer.length, Math.max(4, Math.round(layer.length * share)));
        float margin = 20, span = fh + 2 * margin;
        for (int i = 0; i < n; i++) {
            float[] f = layer[i];
            float y = (float) ((f[1] * span + f[3] * t) % span) - margin;
            float x = (float) (f[0] * fw + f[4] * Math.sin(2 * Math.PI * t / f[5] + f[6]) + 4 * Math.sin(t * 0.05 + f[6]));   // a sway, and a slow wind for all
            x = ((x % fw) + fw) % fw;
            BITMAP.setAlpha((int) (255 * f[7]));
            if (turn) {
                float sc = f[2] / sprite.getWidth();
                M.setTranslate(-sprite.getWidth() / 2f, -sprite.getHeight() / 2f);
                M.postRotate((float) ((f[8] * t) % 360));
                M.postScale(sc, sc);
                M.postTranslate(x, y);
                c.drawBitmap(sprite, M, BITMAP);
            } else {
                R.set(x - f[2], y - f[2], x + f[2], y + f[2]);
                c.drawBitmap(sprite, null, R, BITMAP);
            }
        }
        BITMAP.setAlpha(255);
    }

    private static Bitmap dot, crystal;

    /** A soft round flake: white, its edge fading out */
    private static Bitmap dot() {
        if (dot == null) {
            Bitmap b = Bitmap.createBitmap(32, 32, Bitmap.Config.ARGB_8888);
            Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            p.setShader(new RadialGradient(16, 16, 16, new int[] {0xFFFFFFFF, 0xCCFFFFFF, 0x00FFFFFF}, new float[] {0, 0.45f, 1}, Shader.TileMode.CLAMP));
            new Canvas(b).drawCircle(16, 16, 16, p);
            dot = b;
        }
        return dot;
    }

    /** A crystal: six arms, each with two pairs of small branches, a little soft at its edges */
    private static Bitmap crystal() {
        if (crystal == null) {
            int px = 64;
            Bitmap b = Bitmap.createBitmap(px, px, Bitmap.Config.ARGB_8888);
            Canvas c = new Canvas(b);
            Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeCap(Paint.Cap.ROUND);
            p.setColor(0xFFFFFFFF);
            p.setStrokeWidth(3.2f);
            p.setMaskFilter(new BlurMaskFilter(1.1f, BlurMaskFilter.Blur.NORMAL));
            c.translate(px / 2f, px / 2f);
            for (int a = 0; a < 6; a++) {
                c.drawLine(0, 0, 0, -28, p);
                c.drawLine(0, -12, -7, -18, p);
                c.drawLine(0, -12, 7, -18, p);
                c.drawLine(0, -20, -5, -25, p);
                c.drawLine(0, -20, 5, -25, p);
                c.rotate(60);
            }
            p.setStyle(Paint.Style.FILL);
            c.drawCircle(0, 0, 3.4f, p);
            crystal = b;
        }
        return crystal;
    }

    // ---- A tap shakes a puff of snow loose ----

    private static final ArrayList<float[]> PUFFS = new ArrayList<>();   // field x, y (dp), the time it started (s)
    private static final float PUFF_S = 1.4f;

    /** Backdrop.taps: a puff where the tap was, in the field, so it may fall over the hinge too */
    static void puff(View v, float x, float y) {
        float d = v.getResources().getDisplayMetrics().density;
        float[] f = BackgroundFlow.place(v);
        float fx = x / d + (f != null ? f[0] : 0), fy = y / d + (f != null ? f[1] : 0);
        synchronized (PUFFS) {
            if (PUFFS.size() > 12) PUFFS.remove(0);
            PUFFS.add(new float[] {fx, fy, (float) (AnimationUtils.currentAnimationTimeMillis() / 1000.0)});
        }
        v.invalidate();
    }

    private static void puffs(Canvas c, double t) {
        synchronized (PUFFS) {
            if (PUFFS.isEmpty()) return;
            Bitmap sprite = dot();
            for (int i = PUFFS.size() - 1; i >= 0; i--) {
                float[] p = PUFFS.get(i);
                float age = (float) (t - p[2]);
                if (age > PUFF_S || age < -1) { PUFFS.remove(i); continue; }
                if (age < 0) continue;
                Random r = new Random(Float.floatToIntBits(p[0]) * 31L + Float.floatToIntBits(p[1]));
                for (int k = 0; k < 16; k++) {
                    double a = -Math.PI / 2 + (r.nextFloat() - 0.5) * 2.6;
                    float speed = 35 + r.nextFloat() * 55, size = 1.4f + r.nextFloat() * 1.8f;
                    float x = p[0] + (float) (Math.cos(a) * speed * age), y = p[1] + (float) (Math.sin(a) * speed * age) + 60 * age * age;
                    BITMAP.setAlpha((int) (235 * (1 - age / PUFF_S)));
                    R.set(x - size, y - size, x + size, y + size);
                    c.drawBitmap(sprite, null, R, BITMAP);
                }
            }
            BITMAP.setAlpha(255);
        }
    }

    // ---- The scene's shapes, made once for a field's size ----

    /** The scenes made for the last few field sizes: the screens and the Theme page's previews */
    private static final java.util.LinkedHashMap<String, Scene> SCENES = new java.util.LinkedHashMap<String, Scene>(8, 0.75f, true) {
        @Override protected boolean removeEldestEntry(java.util.Map.Entry<String, Scene> e) { return size() > 6; }
    };

    private static Scene scene(float fw, float fh, float hz) {
        String key = fw + "x" + fh + "x" + hz;
        Scene s = SCENES.get(key);
        if (s == null) SCENES.put(key, s = new Scene(fw, fh, hz));
        return s;
    }

    private static final class Scene {
        final float fw, u, share, moonX, moonY, cabinX, cabinY, starX, starY;
        final Shader sky, halo, windowGlow;
        final Shader[] ridgeFill = new Shader[3];
        final Path[] ridges = new Path[3], crests = new Path[3], trees = new Path[3], snowOnTrees = new Path[3];
        final Path roof = new Path(), roofSnow = new Path(), star = new Path();
        final float[][] stars, glints, lights;
        private final float[][] ridgeY = new float[3][];

        Scene(float fw, float fh, float hz) {
            this.fw = fw;
            u = Math.max(0.75f, Math.min(fw / 731f, 1.4f));
            share = Math.max(0.5f, Math.min(1.6f, fw * fh / (731f * 822f)));
            float below = Math.max(40, fh - hz);
            sky = new LinearGradient(0, 0, 0, hz, new int[] {0xFF050B18, 0xFF0A1630, 0xFF15284A, 0xFF22385D}, new float[] {0, 0.45f, 0.82f, 1}, Shader.TileMode.CLAMP);
            moonX = fw * 0.8f;
            moonY = Math.max(40 * u, hz * 0.24f);
            halo = new RadialGradient(moonX, moonY, 110 * u, new int[] {0x40D2E2FF, 0x14D2E2FF, 0x00D2E2FF}, new float[] {0, 0.35f, 1}, Shader.TileMode.CLAMP);
            Random r = new Random(1224);
            stars = new float[60][];
            for (int i = 0; i < stars.length; i++) stars[i] = new float[] {r.nextFloat() * fw, r.nextFloat() * hz * 0.85f, 0.5f + r.nextFloat() * 0.8f, 0.35f + r.nextFloat() * 0.5f};
            // three ridges: far (its top just above the horizon), middle and near, each lighter at its crest where the moon catches the snow
            float[][] at = {{hz - 10 * u, 14 * u, 0.9f}, {hz + below * 0.24f, 20 * u, 2.3f}, {hz + below * 0.56f, 26 * u, 4.1f}};
            int[][] cols = {{0xFF2A4166, 0xFF15233D}, {0xFF3A5884, 0xFF182A48}, {0xFF4D6D9A, 0xFF1A2C4A}};
            for (int i = 0; i < 3; i++) {
                float y0 = at[i][0], amp = at[i][1], ph = at[i][2];
                ridgeY[i] = new float[65];
                Path crest = new Path();
                for (int j = 0; j <= 64; j++) {
                    float x = fw * j / 64f;
                    double a = 2 * Math.PI * j / 64.0;
                    float y = y0 - (float) (amp * (0.6 * Math.sin(a * 1.3 + ph) + 0.3 * Math.sin(a * 2.9 + ph * 1.7) + 0.1 * Math.sin(a * 7.1 + ph * 0.3)));
                    ridgeY[i][j] = y;
                    if (j == 0) crest.moveTo(x, y); else crest.lineTo(x, y);
                }
                crests[i] = crest;
                Path fill = new Path(crest);
                fill.lineTo(fw, fh + 40);
                fill.lineTo(0, fh + 40);
                fill.close();
                ridges[i] = fill;
                ridgeFill[i] = new LinearGradient(0, y0 - amp, 0, y0 + below * 0.5f, cols[i][0], cols[i][1], Shader.TileMode.CLAMP);
                trees[i] = new Path();
                snowOnTrees[i] = new Path();
            }
            // firs: small and many far away, fewer and taller nearer; none where the cabin and the dressed fir stand
            cabinX = fw * 0.3f;
            cabinY = yOn(1, cabinX) + 3 * u;
            float dressedX = fw * 0.68f;   // inside a Thor's narrower bottom screen too
            Random tr = new Random(2024);
            int[] count = {22, 10, 4};
            float[][] height = {{9, 15}, {16, 26}, {34, 46}};
            for (int i = 0; i < 3; i++)
                for (int k = 0; k < count[i]; k++) {
                    float x = tr.nextFloat() * fw;
                    if (i == 1 && Math.abs(x - cabinX) < 30 * u) continue;
                    if (i == 2 && Math.abs(x - dressedX) < 50 * u) continue;
                    fir(trees[i], snowOnTrees[i], x, yOn(i, x) + 2 * u, (height[i][0] + tr.nextFloat() * (height[i][1] - height[i][0])) * u);
                }
            // the cabin's roof and its snow
            float w = 26 * u, h = 15 * u;
            roof.moveTo(cabinX - w / 2 - 4 * u, cabinY - h);
            roof.lineTo(cabinX, cabinY - h - 12 * u);
            roof.lineTo(cabinX + w / 2 + 4 * u, cabinY - h);
            roof.close();
            roofSnow.moveTo(cabinX - w / 2 - 5 * u, cabinY - h + 0.5f * u);
            roofSnow.lineTo(cabinX, cabinY - h - 13.5f * u);
            roofSnow.lineTo(cabinX + w / 2 + 5 * u, cabinY - h + 0.5f * u);
            roofSnow.quadTo(cabinX + w / 4, cabinY - h - 5 * u, cabinX, cabinY - h - 8 * u);
            roofSnow.quadTo(cabinX - w / 4, cabinY - h - 4 * u, cabinX - w / 2 - 5 * u, cabinY - h + 0.5f * u);
            roofSnow.close();
            windowGlow = new RadialGradient(cabinX + 6 * u, cabinY - h * 0.45f, 34 * u, new int[] {0x55FFC76B, 0x00FFC76B}, null, Shader.TileMode.CLAMP);
            // the dressed fir, its garland of lights and its star
            float base = yOn(2, dressedX) + 3 * u, fh2 = 58 * u;
            fir(trees[2], snowOnTrees[2], dressedX, base, fh2);
            lights = new float[16][];
            for (int k = 0; k < lights.length; k++) {
                float f = (k + 0.5f) / lights.length, y = base - fh2 * 0.9f + f * fh2 * 0.78f, half = fh2 * 0.36f * (0.25f + 0.75f * f);
                lights[k] = new float[] {dressedX + half * (float) Math.sin(k * 2.4), y};
            }
            starX = dressedX;
            starY = base - fh2 - 3 * u;
            for (int k = 0; k < 10; k++) {
                double a = -Math.PI / 2 + k * Math.PI / 5;
                float rr = (k % 2 == 0 ? 5.5f : 2.3f) * u;
                float x = starX + (float) (Math.cos(a) * rr), y = starY + (float) (Math.sin(a) * rr);
                if (k == 0) star.moveTo(x, y); else star.lineTo(x, y);
            }
            star.close();
            glints = new float[26][];
            Random gr = new Random(1225);
            for (int k = 0; k < glints.length; k++) {
                float x = gr.nextFloat() * fw;
                glints[k] = new float[] {x, yOn(2, x) + 4 * u + gr.nextFloat() * below * 0.35f};
            }
        }

        /** A ridge's crest at x */
        float yOn(int i, float x) {
            float j = Math.max(0, Math.min(64, x / fw * 64));
            int a = (int) j, b = Math.min(64, a + 1);
            return ridgeY[i][a] + (ridgeY[i][b] - ridgeY[i][a]) * (j - a);
        }

        /** A fir of three tiers on its trunk, standing at (x, base), h tall; snow on each tier's top */
        private void fir(Path tree, Path snow, float x, float base, float h) {
            float trunk = h * 0.12f;
            tree.addRect(x - h * 0.04f, base - trunk, x + h * 0.04f, base, Path.Direction.CW);
            for (int k = 0; k < 3; k++) {
                float top = base - h + k * h * 0.26f, bottom = base - trunk - (2 - k) * h * 0.2f, half = h * (0.18f + 0.08f * k);
                tree.moveTo(x, top);
                tree.lineTo(x + half, bottom);
                tree.lineTo(x - half, bottom);
                tree.close();
                float sh = (bottom - top) * 0.42f, sw = half * 0.55f;
                snow.moveTo(x, top);
                snow.lineTo(x + sw, top + sh);
                snow.quadTo(x + sw * 0.3f, top + sh * 0.7f, x, top + sh * 0.85f);
                snow.quadTo(x - sw * 0.4f, top + sh * 0.75f, x - sw, top + sh);
                snow.close();
            }
        }
    }

    // ---- The start ring: a wreath ----

    /**
     * ThemeRing: a wreath around the cover along the frame (corner: its corner radius at the ring's bounds), its band w dp wide inside the ring's
     * bounds; berries, lights and a bow at the bottom
     */
    static void ring(Canvas c, Paint p, float cx, float cy, float r, float d, int alpha, float corner) {
        float w = 7 * d, rr = r - w / 2 - 1 * d, k = ThemeRing.cornerAt(corner, rr - r);
        Path band = new Path();
        band.addRoundRect(cx - rr, cy - rr, cx + rr, cy + rr, k, k, Path.Direction.CW);
        PathMeasure along = new PathMeasure(band, true);
        float len = along.getLength();
        float[] at = new float[2], tan = new float[2];   // a place on the band and its direction; outward is (tan[1], -tan[0]) on a clockwise path
        p.setShader(null);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeCap(Paint.Cap.ROUND);
        p.setColor(0xFF174A30);
        p.setAlpha(alpha);
        p.setStrokeWidth(w);
        c.drawPath(band, p);
        p.setStrokeWidth(1.5f * d);   // the needles: short strokes across the band, slanted both ways, three greens
        int[] greens = {0xFF2F7D52, 0xFF3C9562, 0xFF24663F};
        for (int i = 0; i < 160; i++) {
            along.getPosTan(i * len / 160, at, tan);
            float tilt = (i % 2 == 0 ? 0.05f : -0.04f) * rr, in = w * (i % 2 == 0 ? 0.6f : 0.45f), out = w * (i % 2 == 0 ? 0.45f : 0.6f);
            p.setColor(greens[i % 3]);
            p.setAlpha(alpha);
            c.drawLine(at[0] - tan[1] * in, at[1] + tan[0] * in, at[0] + tan[1] * out + tan[0] * tilt, at[1] - tan[0] * out + tan[1] * tilt, p);
        }
        p.setStyle(Paint.Style.FILL);
        for (int i = 0; i < 16; i++) {
            along.getPosTan((i + 0.5f) * len / 16, at, tan);
            if (at[1] > cy + rr / 2 && Math.abs(at[0] - cx) < 0.4f * rr) continue;   // the bow's place
            boolean berry = i % 2 == 0;
            float off = (berry ? 1.5f : -1.5f) * d, x = at[0] + tan[1] * off, y = at[1] - tan[0] * off;
            if (berry) {
                p.setColor(0xFFD7263D);
                p.setAlpha(alpha);
                c.drawCircle(x, y, 2.2f * d, p);
                p.setColor(0xFFFF8A94);
                p.setAlpha(alpha);
                c.drawCircle(x - 0.6f * d, y - 0.6f * d, 0.6f * d, p);
            } else {
                p.setColor(0xFFFFD46B);
                p.setAlpha(alpha / 3);
                c.drawCircle(x, y, 3.6f * d, p);
                p.setAlpha(alpha);
                c.drawCircle(x, y, 1.6f * d, p);
            }
        }
        // the bow, on the band at the bottom (the cover hides what lies inside the band), its loops flat along the band, its tails below the frame
        float bx = cx, by = cy + rr;
        Path bow = new Path();
        bow.moveTo(bx, by);
        bow.cubicTo(bx - 13 * d, by - 7 * d, bx - 15 * d, by + 5 * d, bx, by);
        bow.moveTo(bx, by);
        bow.cubicTo(bx + 13 * d, by - 7 * d, bx + 15 * d, by + 5 * d, bx, by);
        bow.moveTo(bx - 1 * d, by);
        bow.lineTo(bx - 6 * d, by + 8 * d);
        bow.lineTo(bx - 3.5f * d, by + 7 * d);
        bow.lineTo(bx - 2.5f * d, by + 9 * d);
        bow.close();
        bow.moveTo(bx + 1 * d, by);
        bow.lineTo(bx + 6 * d, by + 8 * d);
        bow.lineTo(bx + 3.5f * d, by + 7 * d);
        bow.lineTo(bx + 2.5f * d, by + 9 * d);
        bow.close();
        p.setColor(0xFFD7263D);
        p.setAlpha(alpha);
        c.drawPath(bow, p);
        p.setColor(0xFFB01A2E);
        p.setAlpha(alpha);
        c.drawCircle(bx, by, 2.6f * d, p);
        p.setStyle(Paint.Style.STROKE);
    }

    // ---- The progress bar: a candy cane ----

    /** Strip's fill in Winter: red and cream stripes on a slant, moving slowly while the bar shows, a soft shine along its top and a light at its tip */
    static Drawable cane(Context c) { return new Cane(c.getResources().getDisplayMetrics().density, !Backdrop.reduced(c) && android.animation.ValueAnimator.areAnimatorsEnabled()); }

    private static final class Cane extends Drawable implements Runnable {
        private final float d;
        private final boolean moving;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG), shine = new Paint(Paint.ANTI_ALIAS_FLAG), tip = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final LinearGradient stripes;
        private final Matrix at = new Matrix();
        private final RectF r = new RectF();
        private final Path clip = new Path();
        private float shineH = -1;

        Cane(float d, boolean moving) {
            this.d = d;
            this.moving = moving;
            float period = 9 * d;
            stripes = new LinearGradient(0, 0, period, 0, new int[] {0xFFD8323F, 0xFFD8323F, 0xFFFFF4E6, 0xFFFFF4E6}, new float[] {0, 0.5f, 0.5f, 1}, Shader.TileMode.REPEAT);
            paint.setShader(stripes);
            tip.setColor(0xFFFFFFFF);
        }

        @Override protected boolean onLevelChange(int level) { invalidateSelf(); return true; }

        @Override public void draw(Canvas c) {
            Rect b = getBounds();
            float h = Math.min(6 * d, b.height()), top = b.exactCenterY() - h / 2, w = b.width() * getLevel() / 10000f;
            if (w <= 0) return;
            float rad = h / 2;
            r.set(b.left, top, b.left + Math.max(w, h), top + h);
            float shift = moving ? (SystemClock.uptimeMillis() % 100000) / 1000f * 8 * d : 0;
            at.setRotate(-35);
            at.postTranslate(shift, 0);
            stripes.setLocalMatrix(at);
            c.save();
            clip.reset();
            clip.addRoundRect(r, rad, rad, Path.Direction.CW);
            c.clipPath(clip);
            c.drawRect(r, paint);
            if (shineH != h) {
                shine.setShader(new LinearGradient(0, 0, 0, h, new int[] {0x66FFFFFF, 0x00FFFFFF, 0x00000000, 0x33000000}, new float[] {0, 0.5f, 0.6f, 1}, Shader.TileMode.CLAMP));
                shineH = h;
            }
            c.translate(0, top);
            c.drawRect(r.left, 0, r.right, h, shine);
            c.restore();
            if (w < b.width()) {   // the light at the tip while it grows
                tip.setAlpha(110);
                c.drawCircle(r.right - rad, top + rad, rad * 1.3f, tip);
            }
            if (moving) scheduleSelf(this, SystemClock.uptimeMillis() + 40);
        }

        @Override public void run() { invalidateSelf(); }
        @Override public void setAlpha(int a) { paint.setAlpha(a); invalidateSelf(); }
        @Override public void setColorFilter(ColorFilter f) { paint.setColorFilter(f); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
}
