package dev.peanuts.ui;

import android.app.Activity;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Outline;
import android.net.Uri;
import android.os.SystemClock;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.View;
import android.view.ViewOutlineProvider;
import android.view.ViewTreeObserver;
import android.view.animation.PathInterpolator;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;

import dev.nxnative.android.BananaBackgroundView;
import dev.nxnative.android.R;
import dev.peanuts.smooth.Smooth;
import dev.peanuts.smooth.SmoothItems;

/**
 * Smooth Experience's start screen (SmoothItems.START_LOG): over the game until its first frame, in place of the log's last lines (GameActivity.tail). The
 * home screen's drifting background, the game's cover and the peanut of PrepareCover on its round card, breathing slowly on the clock of the bottom screen's
 * start page (StartView: the same period and easing on SystemClock.uptimeMillis, the same in every process), so the two screens breathe together. Still under
 * reduced motion. At the first frame it fades out and is GONE and taken out of the window: a view over the SurfaceView costs a GPU-bound game frames (Overlay,
 * issue #34). The bottom screen keeps its start page until then (GameScreen.apply, {@link #waiting}). When the start fails ("CRASH sig=" or "FATAL" in the
 * log), the peanut stops and a calm card says so, with Share log and Close.
 * <p>
 * The same screen is Home's layer while a game starts from its cover (LaunchLift): the cover comes out of Home's grid into its place here, by LaunchPose
 * from the time the game was started, and the game's own start screen follows the same pose from the same time (the intent's LaunchLift extras), so the
 * switch between the two windows shows no step.
 */
public final class StartCover extends FrameLayout implements Choreographer.FrameCallback {
    private static final PathInterpolator EASE = new PathInterpolator(0.45f, 0f, 0.55f, 1f);   // StartView's
    private static final long BREATH_MS = 1300;   // StartView's ring
    private static final float BREATH = 0.03f;    // the peanut's size swings by 3 %
    private static final int FADE_MS = 400, FAST_POLL_MS = 250;
    private static final int COVER_DP = 176, RADIUS_DP = 18, ELEVATION_DP = 6;

    private static StartCover shown;   // this process's (one game screen at a time)
    private static FrameLayout root;
    private static int rootAt;
    private static Runnable close;
    private static boolean leaving;

    private final Activity a;
    private final View ground;   // the screen's colour and the drifting background (Home's layer fades it in over Home)
    private final BananaBackgroundView back;
    private final View peanut;
    private final LinearLayout col;
    private final ImageView img;   // the cover, null without one
    private final TextView title, letter;   // the name (null without one); the letter tile a game without a cover lifts out of Home with (null otherwise)
    private final Round round;
    private final boolean home, marks;   // Home's layer; the peanut and the name show (not on Home's layer while Smooth Experience is off)
    private Lift lift;
    private LinearLayout card;
    private View first;   // the card's Share log
    private boolean posted;

    /** Where the start's cover came from and when (LaunchLift), and where it rests here, measured once laid out */
    static final class Lift {
        final long at;
        final LaunchPose.From from;
        final int screenW, screenH;
        float restX, restY, restSize, restRadius;
        boolean measured;

        Lift(long at, LaunchPose.From from, int screenW, int screenH) { this.at = at; this.from = from; this.screenW = screenW; this.screenH = screenH; }
    }

    /**
     * GameActivity.start: the cover over the game, at index at of root (under the paused view and the in-game menu, which stay reachable), with the log's
     * view gone; nothing while Smooth Experience's start screen is off, for a preparation boot (ShaderCapture has its own cover), or when it is up already
     * (start again after the readiness check). close: the game's own Stop (GameActivity.end)
     */
    public static void add(Activity act, FrameLayout into, int at, View log, Runnable end) {
        if (shown != null && shown.a == act) return;
        if (!Smooth.hides(act, SmoothItems.START_LOG) || dev.peanuts.build.ShaderCapture.active(act)) return;
        root = into; rootAt = at; close = end; leaving = false;
        Motion.refresh(act);
        shown = new StartCover(act, act.getIntent().getStringExtra("title_id"), act.getIntent().getStringExtra("name"), Motion.on() ? LaunchLift.from(act.getIntent()) : null, false, true);
        into.addView(shown, Math.min(at, into.getChildCount()), new FrameLayout.LayoutParams(-1, -1));
        log.setVisibility(View.GONE);
        GameScreen.refresh();   // the bottom screen opened before this (Companion.start): its start page from now on, until the first frame
    }

    /** LaunchLift: the start screen as Home's layer, the cover coming out of Home's grid by LaunchPose from the time at; marks: Smooth Experience's start screen comes after it (else only the cover moves) */
    static StartCover layer(Activity home, String titleId, String name, Lift lift, boolean marks) {
        return new StartCover(home, titleId, name, lift, true, marks);
    }

    /**
     * GameActivity.tail, once a second with what the log says: the log's view stays gone (unless the player turned Show the log over the game on); the first
     * frame takes the cover away; a failure shows the card (again over the game when it came after the first frame)
     */
    public static void tail(Activity act, View log, boolean drawing, boolean failed, boolean showLog) {
        if (root == null || !Smooth.hides(act, SmoothItems.START_LOG)) return;
        if (!showLog) log.setVisibility(View.GONE);
        if (failed) {
            if (shown == null || shown.a != act) {   // after the first frame: the card over the game's last picture
                shown = new StartCover(act, act.getIntent().getStringExtra("title_id"), act.getIntent().getStringExtra("name"), null, false, true);
                root.addView(shown, Math.min(rootAt, root.getChildCount()), new FrameLayout.LayoutParams(-1, -1));
            }
            shown.animate().cancel();
            shown.setAlpha(1f);
            leaving = false;
            shown.failed(drawing);
        } else if (drawing && shown != null && !leaving) {
            leaving = true;
            StartCover s = shown;
            s.setAnimating(false);
            s.animate().alpha(0f).setDuration(Motion.on() ? FADE_MS : 0).setInterpolator(Motion.IN).withEndAction(() -> {
                s.setVisibility(View.GONE);
                if (s.getParent() == root) root.removeView(s);
                if (shown == s) shown = null;
                GameScreen.refresh();   // the bottom screen leaves its start page with it
            }).start();
        }
    }

    /** The log's next look (GameActivity.tail): every 250 ms while the cover waits for the first frame, so it goes with it; else the caller's */
    public static int next(int ms) { return shown != null && !leaving && shown.card == null ? FAST_POLL_MS : ms; }

    /** The cover waits for the game's first frame (the bottom screen shows its start page meanwhile) */
    static boolean waiting() { return shown != null && !leaving && shown.card == null; }

    /**
     * A controller moves over the card's buttons (GameActivity.dispatchKeyEvent): the game behind it has stopped. A key that finds the focus outside the card
     * (the card came while the screen was in touch mode) puts it on Share log first
     */
    public static boolean takesPad() {
        if (shown == null || shown.card == null) return false;
        if (shown.first != null && !shown.card.hasFocus()) shown.first.requestFocus();
        return true;
    }

    private StartCover(Activity act, String titleId, String name, Lift lift, boolean home, boolean marks) {
        super(act);
        a = act;
        this.lift = lift;
        this.home = home;
        this.marks = marks;
        Motion.refresh(act);
        setClickable(true);   // nothing under it takes a touch while it shows
        setFocusable(NOT_FOCUSABLE);   // but no focus stop of its own: the focus highlight would grey the whole screen, and the card's buttons take the pad
        setDefaultFocusHighlightEnabled(false);
        FrameLayout g = new FrameLayout(act);
        g.setBackgroundColor(PUi.col(act, R.color.bn_bg));
        back = new BananaBackgroundView(act);
        BackgroundFlow.clock(back);   // on the clock: Home's layer and the game's start screen drift as one
        g.addView(back, new LayoutParams(-1, -1));
        back.setRunning(Motion.on());
        ground = g;
        addView(ground, new LayoutParams(-1, -1));

        col = new LinearLayout(act);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setGravity(Gravity.CENTER_HORIZONTAL);
        int pad = PUi.dp(act, 24);
        col.setPadding(pad, pad, pad, pad);
        col.setClipChildren(false);   // the start's cover comes from Home's grid, far outside this column
        col.setClipToPadding(false);

        // PrepareCover's art: the cover, the peanut over its lower right corner (alone and larger when the game has no cover yet)
        Bitmap icon = cover(act, titleId);
        int side = PUi.dp(act, COVER_DP), nut = PUi.dp(act, icon != null ? 104 : 140), out = PUi.dp(act, 44);
        round = new Round(PUi.dp(act, RADIUS_DP));
        FrameLayout art = new FrameLayout(act);
        art.setClipChildren(false);
        if (icon != null) {
            img = new ImageView(act);
            img.setImageBitmap(icon);
            img.setScaleType(ImageView.ScaleType.CENTER_CROP);
            img.setOutlineProvider(round);
            img.setClipToOutline(true);
            img.setElevation(PUi.dp(act, ELEVATION_DP));
            LayoutParams ip = new LayoutParams(side, side);
            ip.rightMargin = out; ip.bottomMargin = out * 2 / 3;
            art.addView(img, ip);
        } else img = null;
        peanut = new Shell(act);
        peanut.setBackground(PUi.round(PUi.col(act, R.color.bn_card), nut / 2f, PUi.col(act, R.color.bn_banana_deep), PUi.dp(act, 3)));
        peanut.setElevation(PUi.dp(act, 10));
        peanut.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        art.addView(peanut, new LayoutParams(nut, nut, icon != null ? Gravity.BOTTOM | Gravity.END : Gravity.CENTER));
        if (icon == null && lift != null) {   // Home's letter tile comes out and turns into the peanut
            letter = PUi.tile(act, name, 140);
            letter.setElevation(PUi.dp(act, ELEVATION_DP));
            art.addView(letter, new LayoutParams(nut, nut, Gravity.CENTER));
        } else letter = null;
        col.addView(art, new LinearLayout.LayoutParams(-2, -2));
        if (name != null && !name.isEmpty() && !"null".equals(name)) {
            title = PUi.text(act, name, 22, R.color.bn_text, 700);
            title.setGravity(Gravity.CENTER);
            title.setMaxLines(2);
            LinearLayout.LayoutParams tp = new LinearLayout.LayoutParams(PUi.dp(act, 420), -2);
            tp.topMargin = PUi.dp(act, 18);
            col.addView(title, tp);
        } else title = null;
        setContentDescription((name != null ? name + ": " : "") + "starting");
        if (home) setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);   // Home's layer is only the picture; the game's start screen says it
        addView(col, new LayoutParams(-2, -2, Gravity.CENTER));
        if (!marks) { peanut.setAlpha(0f); if (title != null) title.setAlpha(0f); }
        if (lift != null) {   // nothing of the start screen before its first pose (Home's layer: only the cover, over its tile)
            if (home) ground.setAlpha(0f);
            peanut.setAlpha(0f);
            if (title != null) title.setAlpha(0f);
        }
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        if (lift != null) getViewTreeObserver().addOnPreDrawListener(posing);
        if (card == null && !leaving) setAnimating(true);
    }

    @Override protected void onDetachedFromWindow() {
        getViewTreeObserver().removeOnPreDrawListener(posing);
        setAnimating(false);
        back.setRunning(false);
        super.onDetachedFromWindow();
    }

    // ---- The start's motion (LaunchLift, LaunchPose) ----

    /** Before every frame while the start's cover moves: the pose for now, then the next frame */
    private final ViewTreeObserver.OnPreDrawListener posing = () -> { pose(); return true; };

    /** The view that travels: the cover, or the letter tile of a game without one */
    private View mover() { return img != null ? img : letter; }

    private void pose() {
        Lift l = lift;
        View m = mover();
        if (l == null || m == null) { endLift(); return; }
        if (!l.measured && !measure(l, m)) { endLift(); return; }
        float d = getResources().getDisplayMetrics().density;
        LaunchPose p = LaunchPose.at(SystemClock.uptimeMillis() - l.at, l.from, l.restX, l.restY, l.restSize, l.restRadius, d, !Motion.on());
        float s = p.size / l.restSize;
        m.setPivotX(0f);
        m.setPivotY(0f);
        m.setScaleX(s);
        m.setScaleY(s);
        m.setTranslationX(p.x - l.restX);
        m.setTranslationY(p.y - l.restY);
        m.setTranslationZ(p.z - PUi.dp(a, ELEVATION_DP));
        if (m == img) { round.r = p.radius / s; img.invalidateOutline(); }
        m.setAlpha(m == letter ? p.letter * p.cover : p.cover);
        if (home) ground.setAlpha(p.ground);
        float mark = letter != null ? 1f - p.letter : p.mark;
        if (marks) {
            peanut.setAlpha(mark);
            peanut.setTranslationY(letter != null ? 0f : p.rise);
            if (title != null) { title.setAlpha(p.mark); title.setTranslationY(p.rise); }
        }
        if (p.done) endLift();
        else postInvalidateOnAnimation();
    }

    /**
     * Where the cover rests here, from the layout; false when this window is not the size the start was measured on (the screen turned between Home and the
     * game: a phone held upright), and the start screen simply rests
     */
    private boolean measure(Lift l, View m) {
        if (getWidth() <= 0 || m.getWidth() <= 0) return false;
        if (Math.abs(getWidth() - l.screenW) > 2 || Math.abs(getHeight() - l.screenH) > 2) return false;
        int[] at = new int[2];
        ((View) m.getParent()).getLocationOnScreen(at);
        l.restX = at[0] + m.getLeft();
        l.restY = at[1] + m.getTop();
        l.restSize = m.getWidth();
        l.restRadius = m == img ? PUi.dp(a, RADIUS_DP) : PUi.dp(a, 16);
        l.measured = true;
        return true;
    }

    /** Everything at its place (the pose's end, or no pose to follow) */
    private void endLift() {
        if (rested) return;
        lift = null;
        rested = true;
        getViewTreeObserver().removeOnPreDrawListener(posing);
        View m = mover();
        if (m != null) {
            m.setScaleX(1f); m.setScaleY(1f); m.setTranslationX(0f); m.setTranslationY(0f); m.setTranslationZ(0f);
            m.setAlpha(m == letter ? 0f : 1f);
        }
        if (img != null) { round.r = PUi.dp(a, RADIUS_DP); img.invalidateOutline(); }
        ground.setAlpha(1f);
        peanut.setTranslationY(0f);
        peanut.setAlpha(marks ? 1f : 0f);
        if (title != null) { title.setTranslationY(0f); title.setAlpha(marks ? 1f : 0f); }
    }

    private boolean rested;   // the start's motion is over here (endLift ran)

    /** The cover's rounded corners, which the start's motion changes as the cover grows */
    private static final class Round extends ViewOutlineProvider {
        float r;
        Round(float r) { this.r = r; }
        @Override public void getOutline(View v, Outline o) { o.setRoundRect(0, 0, v.getWidth(), v.getHeight(), r); }
    }

    // ---- The breath ----

    private void setAnimating(boolean on) {
        boolean run = on && Motion.on() && isAttachedToWindow();
        if (run && !posted) { posted = true; Choreographer.getInstance().postFrameCallback(this); }
        else if (!run && posted) { posted = false; Choreographer.getInstance().removeFrameCallback(this); }
        if (!run) { peanut.setScaleX(1f); peanut.setScaleY(1f); }
    }

    /** The breath: in step with StartView's ring, which follows the same clock */
    @Override public void doFrame(long nowNs) {
        posted = false;
        if (card != null || leaving) return;
        long now = SystemClock.uptimeMillis();
        float p = now % (2 * BREATH_MS) / (float) BREATH_MS, s = 1f + BREATH * EASE.getInterpolation(p <= 1f ? p : 2f - p);
        peanut.setScaleX(s);
        peanut.setScaleY(s);
        posted = true;
        Choreographer.getInstance().postFrameCallback(this);
    }

    /** The start stopped: the peanut still, a card with what happened, Share log and Close; the controller's focus on Share log */
    private void failed(boolean afterFirstFrame) {
        setAnimating(false);
        back.setRunning(false);
        if (card != null) return;
        card = PUi.card(a);
        card.setGravity(Gravity.CENTER_HORIZONTAL);
        TextView t = PUi.text(a, afterFirstFrame ? "The game stopped" : "The game stopped while starting", 18, R.color.bn_text, 700);
        t.setGravity(Gravity.CENTER);
        card.addView(t, PUi.wrap());
        TextView l = PUi.small(a, "Share log sends what happened, so it can be looked into.");
        l.setGravity(Gravity.CENTER);
        PUi.add(card, l, 6, PUi.wrap());
        View share = PUi.button(a, "Share log", PUi.Kind.PRIMARY, Feel.button(v -> share(a)));
        View shut = PUi.button(a, "Close", PUi.Kind.TONAL, Feel.button(v -> { if (close != null) close.run(); }));
        focusLook(share);
        focusLook(shut);
        LinearLayout row = PUi.pair(a, share, shut);
        PUi.add(card, row, 14);   // the card's width: pair's two halves
        card.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        LinearLayout.LayoutParams cp = new LinearLayout.LayoutParams(PUi.dp(a, 420), -2);
        cp.topMargin = PUi.dp(a, 18);
        col.addView(card, cp);
        first = share;
        share.requestFocus();   // takes only outside touch mode; takesPad puts it there at the first key otherwise
    }

    /** The controller's focus frame on a button while it has the focus: the look of upstream's PadFocus.frame (whose watch does not reach the game's window), drawn where the button shows (FocusFrame) */
    private static void focusLook(View b) {
        Context c = b.getContext();
        android.graphics.drawable.GradientDrawable outer = new android.graphics.drawable.GradientDrawable();
        outer.setColor((c.getColor(R.color.bn_accent) & 0x00FFFFFF) | 0x26000000);
        outer.setStroke(PUi.dp(c, 3), 0xFFFFFFFF);
        outer.setCornerRadius(PUi.dp(c, 14));
        android.graphics.drawable.GradientDrawable inner = new android.graphics.drawable.GradientDrawable();
        inner.setStroke(PUi.dp(c, 2), 0xFF1B1208);
        inner.setCornerRadius(PUi.dp(c, 12));
        android.graphics.drawable.LayerDrawable frame = new android.graphics.drawable.LayerDrawable(new android.graphics.drawable.Drawable[] {outer, inner});
        frame.setLayerInset(1, PUi.dp(c, 3), PUi.dp(c, 3), PUi.dp(c, 3), PUi.dp(c, 3));
        b.setDefaultFocusHighlightEnabled(false);
        b.setOnFocusChangeListener((v, has) -> v.setForeground(has ? FocusFrame.at(v, frame) : null));
    }

    /** This run's log (the game's newest, which is this run's while it runs) and the digest beside it when there is one, as Settings › Share log sends it */
    private static void share(Activity a) {
        File log = BuildLogUi.newestRunLog(a, a.getIntent().getStringExtra("title_id"));
        if (log == null) { android.widget.Toast.makeText(a, "No log of this game yet.", android.widget.Toast.LENGTH_SHORT).show(); return; }
        Uri uri = Uri.parse("content://" + a.getPackageName() + ".logs/" + Uri.encode(log.getName()));   // LogProvider's
        Intent send = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_STREAM, uri).putExtra(Intent.EXTRA_SUBJECT, "nxnative log " + log.getName());
        send.setClipData(ClipData.newRawUri(log.getName(), uri));
        send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        try { a.startActivity(Intent.createChooser(send, "Share " + log.getName())); }
        catch (RuntimeException e) { android.widget.Toast.makeText(a, "The log could not be shared from here. Settings › Help › Share log sends it.", android.widget.Toast.LENGTH_LONG).show(); }
    }

    private static Bitmap cover(Context c, String titleId) {
        if (titleId == null || titleId.isEmpty() || "null".equals(titleId)) return null;
        File f = new File(c.getFilesDir(), "icons/" + titleId + ".png");
        if (!f.isFile()) return null;
        int target = Math.round(352 * c.getResources().getDisplayMetrics().density);   // about twice the 176 dp it is shown at, as PrepareCover
        BitmapFactory.Options b = new BitmapFactory.Options(); b.inJustDecodeBounds = true;
        BitmapFactory.decodeFile(f.getPath(), b);
        BitmapFactory.Options o = new BitmapFactory.Options(); o.inSampleSize = 1;
        while (o.inSampleSize < 16 && b.outWidth / (o.inSampleSize * 2) >= target && b.outHeight / (o.inSampleSize * 2) >= target) o.inSampleSize *= 2;
        return BitmapFactory.decodeFile(f.getPath(), o);
    }

    /** The app's peanut, closed (PeanutArt, as PrepareCover draws it before its count goes up) */
    private static final class Shell extends View {
        private final PeanutArt art = new PeanutArt();
        Shell(Context c) { super(c); setLayerType(LAYER_TYPE_SOFTWARE, null); }
        @Override protected void onDraw(Canvas c) {
            float s = Math.min(getWidth(), getHeight()) / 108f * 1.16f;
            c.save();
            c.translate(getWidth() / 2f - 54 * s, getHeight() / 2f - 55 * s);
            c.scale(s, s);
            art.draw(c, 0f, 0f, 0f, 255);
            c.restore();
        }
    }
}
