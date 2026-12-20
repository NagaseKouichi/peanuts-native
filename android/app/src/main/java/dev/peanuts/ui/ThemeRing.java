package dev.peanuts.ui;

import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.SweepGradient;
import android.graphics.drawable.Drawable;
import android.view.View;

/**
 * The ring around a starting game's cover (StartView, the bottom screen and the game's own start page) in the chosen theme: a frame of the theme's own
 * (Aurora's light from green to violet, Contours' two map lines around it, Horizon's sunset, Paper's ink line) in the cover's rounded square, its
 * corners round the cover's in every look, Glass's too. Classic keeps its frame in banana yellow, as before.
 */
final class ThemeRing {
    private ThemeRing() {}

    /** StartView: the ring view round the cover's tile; corner: the corner radius at the ring's bounds (the cover's plus the gap between them) */
    static void apply(View ring, float corner) {
        String k = Themes.current(ring.getContext());
        if (Themes.CLASSIC.equals(k)) return;
        float d = ring.getResources().getDisplayMetrics().density;
        ring.setBackground(new Ring(k, d, ring.getContext().getColor(dev.nxnative.android.R.color.bn_accent), corner));
        // its fade without a layer: a layer is cut at the view's bounds, and the lines outside them (Contours' map lines, Monochrome's outer line, the glass
        // glow, Winter's bow) showed only where they cross the corners
        ring.forceHasOverlappingRendering(false);
    }

    /** The corner radius of a line offset px outside the ring's bounds (negative: inside), concentric with the frame's corner at its bounds */
    static float cornerAt(float corner, float offset) { return Math.max(0f, corner + offset); }

    private static final class Ring extends Drawable {
        private final String key;
        private final float d, corner;
        private final int accent;
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF at = new RectF();
        private int alpha = 255;

        Ring(String key, float d, int accent, float corner) {
            this.key = key;
            this.d = d;
            this.accent = accent;
            this.corner = corner;
            p.setStyle(Paint.Style.STROKE);
        }

        @Override public void draw(Canvas c) {
            Rect b = getBounds();
            float cx = b.exactCenterX(), cy = b.exactCenterY(), r = Math.min(b.width(), b.height()) / 2f;
            p.setShader(null);
            p.setAlpha(alpha);
            switch (key) {
                case Themes.AURORA:
                    p.setShader(new SweepGradient(cx, cy, new int[] {0xFF74E0AE, 0xFF19B5C2, 0xFFB9A4FF, 0xFF74E0AE}, null));
                    stroke(c, cx, cy, r, 3.5f);
                    break;
                case Themes.HORIZON:
                    p.setShader(new LinearGradient(0, cy - r, 0, cy + r, new int[] {0xFFFFE0AE, 0xFFFFB36B, 0xFF6A2E5C}, new float[] {0, 0.5f, 1}, Shader.TileMode.CLAMP));
                    stroke(c, cx, cy, r, 3.5f);
                    break;
                case Themes.CONTOURS:
                    p.setColor(0xFFFF9F5A);
                    p.setAlpha(alpha);
                    stroke(c, cx, cy, r, 3);
                    p.setAlpha(alpha / 2);
                    stroke(c, cx, cy, r + 8 * d, 1.2f);
                    p.setAlpha(alpha / 4);
                    stroke(c, cx, cy, r + 15 * d, 1);
                    break;
                case Themes.PAPER:
                    p.setColor(0xFF1E2226);
                    p.setAlpha(alpha * 46 / 255);
                    c.save();
                    c.translate(3 * d, 3 * d);
                    stroke(c, cx, cy, r, 2.5f);
                    c.restore();
                    p.setColor(0xFF2D5BA8);
                    p.setAlpha(alpha);
                    stroke(c, cx, cy, r, 2.5f);
                    break;
                case Themes.MONO:   // white, thin, and a grey one outside it
                    p.setColor(0xFFF2F2F2);
                    p.setAlpha(alpha);
                    stroke(c, cx, cy, r, 2);
                    p.setColor(0xFF6A6A6A);
                    p.setAlpha(alpha);
                    stroke(c, cx, cy, r + 6 * d, 1);
                    break;
                case Themes.FROST:   // ice: white at the top into ice blue
                    p.setShader(new LinearGradient(0, cy - r, 0, cy + r, 0xFFFFFFFF, 0xFF2C6CAA, Shader.TileMode.CLAMP));
                    stroke(c, cx, cy, r, 3.5f);
                    break;
                case Themes.IRIDESCENT:   // the sheen's colours around it
                    p.setShader(new SweepGradient(cx, cy, new int[] {0xFFF0A8E8, 0xFFB9A4FF, 0xFF8FE3E0, 0xFFC6F0A8, 0xFFF0A8E8}, null));
                    stroke(c, cx, cy, r, 3.5f);
                    break;
                case Themes.GLASS:   // a ring of glass: a soft glow of the pools' blue and magenta outside, a tube lit white on top into sky blue
                    p.setShader(new SweepGradient(cx, cy, new int[] {0x592F6BFF, 0x59FF4FA3, 0x5900B8C8, 0x592F6BFF}, null));
                    stroke(c, cx, cy, r + 3 * d, 6);
                    p.setShader(new LinearGradient(0, cy - r, 0, cy + r, new int[] {0xFFFFFFFF, 0xFF8FC8FF, 0xFF5A78C8}, new float[] {0, 0.5f, 1}, Shader.TileMode.CLAMP));
                    stroke(c, cx, cy, r, 3.5f);
                    p.setShader(null);
                    p.setColor(0xCC0B0F1A);
                    p.setAlpha(alpha * 0xCC / 255);
                    stroke(c, cx, cy, r - 3.5f * d, 1.2f);
                    break;
                case Themes.WINTER:   // a wreath, with a bow at the bottom
                    Winter.ring(c, p, cx, cy, r, d, alpha, corner);
                    break;
                case Themes.CUSTOM:   // the player's accent
                    p.setColor(accent);
                    p.setAlpha(alpha);
                    stroke(c, cx, cy, r, 3);
                    break;
                default:   // Black and Game art
                    p.setColor(0xFFFFD43B);
                    p.setAlpha(alpha);
                    stroke(c, cx, cy, r, 2);
                    break;
            }
        }

        /** A line widthDp wide whose outer edge is a square r from the middle (half the bounds: on them), its corners round the cover's */
        private void stroke(Canvas c, float cx, float cy, float r, float widthDp) {
            float w = widthDp * d, h = r - w / 2, k = cornerAt(corner, r - Math.min(getBounds().width(), getBounds().height()) / 2f - w / 2);
            p.setStrokeWidth(w);
            at.set(cx - h, cy - h, cx + h, cy + h);
            c.drawRoundRect(at, k, k, p);
        }

        @Override public void setAlpha(int a) { alpha = a; invalidateSelf(); }
        @Override public void setColorFilter(ColorFilter f) { p.setColorFilter(f); }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
}
