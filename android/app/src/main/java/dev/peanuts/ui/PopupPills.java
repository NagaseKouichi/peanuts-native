package dev.peanuts.ui;

import android.animation.Animator;
import android.animation.LayoutTransition;
import android.animation.ObjectAnimator;
import android.animation.PropertyValuesHolder;
import android.app.Activity;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import dev.nxnative.android.R;

import java.util.HashMap;
import java.util.Map;

/**
 * Pop-ups in the launcher (Home, Settings, a game's page): Peanuts' own look instead of the in-game grey. One pill like the dock's bar (bn_card, a
 * bn_card_stroke hairline, a 6 dp shadow): the kind's mark (information pi_info in bn_accent, done the covers' Ready mark, a warning pi_warning in
 * bn_danger) and the text at 15 sp in bn_text, a second line under it at 13 sp in bn_text_2. A second pop-up does not stack: it joins the same shape
 * as a row above the first, the shape grows into a card with the same 24 dp corners and a hairline between the rows, and it shrinks back into the pill
 * as rows go. Always at the top center under the status bar, as wide as its widest row (on a phone at most the window less 16 dp each side, else at
 * most 520 dp). At most as many rows as fit in 28 % of the window's height and as Pop-ups at once allows; the others wait. Pop-up size scales it all
 * (Normal is 15 sp). A row comes in with a fade and 12 dp from above (Motion ENTER) and goes with a fade and 8 dp up (EXIT), the shape easing to its new
 * size meanwhile; under reduced motion only the fades. No vibration; the sound, the times and TalkBack as over the game ({@link Popups}). A held one
 * stays until it is ended, with the warning's mark; the weak connection mark is the game's only.
 */
final class PopupPills {
    private static PopupPills now;   // the launcher screen pop-ups show on: one activity at a time

    final Activity a;
    private final FrameLayout layer;
    private final PopupQueue q = new PopupQueue();
    private final Map<PopupQueue.Item, View> rows = new HashMap<>();
    private final Handler h = new Handler(Looper.getMainLooper());
    private final Runnable pump = this::pump;
    final int max;   // the rows that show at once here: Pop-ups at once, and what fits
    private final float s;   // Pop-up size against Normal
    private LinearLayout pill;   // the shape, null while no pop-up shows

    private PopupPills(Activity a, ViewGroup content, int atOnce, float scale) {
        this.a = a;
        s = scale;
        layer = new FrameLayout(a);
        layer.setLayoutTransition(transition(true));
        content.addView(layer, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        int tall = content.getHeight() > 0 ? content.getHeight() : a.getResources().getDisplayMetrics().heightPixels;
        max = Math.max(1, Math.min(atOnce, (int) (tall * 0.28f / dp(48))));
    }

    /** The pills of this activity, made when there are none yet; null when the activity is going */
    static PopupPills at(Activity a, int atOnce, float scale) {
        if (a.isFinishing() || a.isDestroyed()) return null;
        if (now != null && (now.a != a || now.layer.getParent() == null)) now.clear();   // another screen, or the activity set another content view
        if (now == null) {
            ViewGroup content = a.findViewById(android.R.id.content);
            if (content == null) return null;
            Motion.refresh(a);
            now = new PopupPills(a, content, atOnce, scale);
        }
        return now;
    }

    /** The launcher's pills go (the game's pop-ups or the Settings sample take the screen) */
    static void clearAll() { if (now != null) now.clear(); }

    /** The pop-up with this key on this activity goes now, or does not come if it waits */
    static void end(Activity a, String key) {
        if (now != null && now.a == a && now.q.end(key, SystemClock.uptimeMillis())) now.pump();
    }

    void push(PopupQueue.Kind kind, String text, String line, String key, int ms, boolean held) {
        PopupQueue.Item same = q.push(kind, text, line, key, ms, held, SystemClock.uptimeMillis());
        View r = same == null ? null : rows.get(same);
        if (r != null) fill(r, same);   // the same key on screen: its row shows the new text, the shape eases to the new size
        pump();
    }

    /** The next move, as Popups' in-game screen does, but nothing is big: every pop-up joins the shape */
    private void pump() {
        if (now != this) return;
        h.removeCallbacks(pump);
        if (a.isDestroyed() || layer.getParent() == null) { clear(); return; }
        PopupQueue.Step st = q.next(SystemClock.uptimeMillis(), max, i -> false);
        if (st != null) { if (st.in) enter(st.item); else leave(st.item); return; }
        if (q.moving()) return;
        if (q.idle()) { clear(); return; }
        long w = q.wake();
        if (w != Long.MAX_VALUE) h.postAtTime(pump, w);
    }

    private void settle() { q.still(); pump(); }

    private void enter(PopupQueue.Item it) {
        View r = row(it);
        rows.put(it, r);
        if (pill == null) {   // the first one: the pill itself comes in
            pill = new LinearLayout(a);
            pill.setOrientation(LinearLayout.VERTICAL);
            GradientDrawable line = PUi.round(PUi.col(a, R.color.bn_card_stroke), 0, 0, 0);
            line.setSize(0, Math.max(1, dp(1)));
            pill.setDividerDrawable(line);
            pill.setShowDividers(LinearLayout.SHOW_DIVIDER_MIDDLE);
            pill.setBackground(PUi.round(PUi.col(a, R.color.bn_card), dp(24), PUi.col(a, R.color.bn_card_stroke), Math.max(1, PUi.dp(a, 1))));
            pill.setElevation(PUi.dp(a, 6));
            pill.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
            pill.addView(r);
            pill.setLayoutTransition(transition(false));
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                    Gravity.TOP | Gravity.CENTER_HORIZONTAL);
            WindowInsets wi = ((View) layer.getParent()).getRootWindowInsets();
            lp.topMargin = (wi == null ? 0 : wi.getInsets(WindowInsets.Type.statusBars() | WindowInsets.Type.displayCutout()).top) + PUi.dp(a, 12);
            layer.addView(pill, lp);
            layer.bringToFront();
        } else pill.addView(r, 0);   // the newest on top, the shape grows down
        h.postDelayed(this::settle, Motion.ENTER);
        Popups.sound(a);
    }

    private void leave(PopupQueue.Item it) {
        View r = rows.remove(it);
        if (pill != null && r != null) {
            if (pill.getChildCount() > 1) pill.removeView(r);   // the row fades up and out, the shape shrinks
            else { layer.removeView(pill); pill = null; }   // the last one: the pill goes
        }
        h.postDelayed(() -> { q.gone(it); settle(); }, Motion.EXIT);
    }

    /** A row: the kind's mark, the text, a quieter second line under it; one line each, two for a long text */
    private View row(PopupQueue.Item it) {
        LinearLayout r = new LinearLayout(a);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setMinimumHeight(dp(48));
        r.setPadding(dp(12), dp(6), dp(18), dp(6));
        r.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
        LinearLayout words = new LinearLayout(a);
        words.setOrientation(LinearLayout.VERTICAL);
        words.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
        int room = room();
        TextView title = PUi.text(a, "", 15 * s, R.color.bn_text, 500);
        title.setMaxWidth(room);
        title.setMaxLines(2);
        title.setEllipsize(TextUtils.TruncateAt.END);
        TextView line = PUi.text(a, "", 13 * s, R.color.bn_text_2, 400);
        line.setMaxWidth(room);
        line.setSingleLine(true);
        line.setEllipsize(TextUtils.TruncateAt.END);
        words.addView(title);
        words.addView(line);
        r.addView(new FrameLayout(a), new LinearLayout.LayoutParams(dp(24), dp(24)));   // the mark's place, filled by fill()
        LinearLayout.LayoutParams wl = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        wl.leftMargin = dp(10);
        r.addView(words, wl);
        fill(r, it);
        return r;
    }

    /** A row shows this pop-up: its mark, its text and line, what TalkBack says */
    private void fill(View row, PopupQueue.Item it) {
        LinearLayout r = (LinearLayout) row;
        FrameLayout box = (FrameLayout) r.getChildAt(0);
        box.removeAllViews();
        View mark;
        boolean done = it.kind == PopupQueue.Kind.SUCCESS;
        if (done) {   // the covers' Ready mark
            mark = CoverMarks.round(a, Math.round(22 * s), PUi.col(a, R.color.bn_leaf), 0, "check", PUi.col(a, R.color.bn_on_leaf));
            mark.setElevation(0);
        } else {
            ImageView i = new ImageView(a);
            i.setImageDrawable(CoverMarks.icon(a, it.kind == PopupQueue.Kind.INFO ? "info" : "warning",
                    PUi.col(a, it.kind == PopupQueue.Kind.INFO ? R.color.bn_accent : R.color.bn_danger)));
            mark = i;
        }
        mark.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        box.addView(mark, new FrameLayout.LayoutParams(dp(done ? 22 : 24), dp(done ? 22 : 24), Gravity.CENTER));
        LinearLayout words = (LinearLayout) r.getChildAt(1);
        ((TextView) words.getChildAt(0)).setText(it.text);
        TextView line = (TextView) words.getChildAt(1);
        line.setText(it.line == null ? "" : it.line);
        line.setVisibility(it.line == null ? View.GONE : View.VISIBLE);
        r.setContentDescription(it.line == null ? it.text : it.text + ". " + it.line);
    }

    /** The room for a row's text: the widest pill less the mark and the row's sides */
    private int room() {
        View p = (View) layer.getParent();
        int w = p != null && p.getWidth() > 0 ? p.getWidth() : a.getResources().getDisplayMetrics().widthPixels;
        boolean phone = w / a.getResources().getDisplayMetrics().density < 600;
        int widest = phone ? w - PUi.dp(a, 32) : Math.min(PUi.dp(a, 520), w - PUi.dp(a, 32));
        return Math.max(dp(80), widest - dp(12 + 24 + 10 + 18) - 2 * Math.max(1, PUi.dp(a, 1)));
    }

    /**
     * The shape's moves: a row (or the pill, on the layer) comes in with a fade and 12 dp from above (ENTER) and goes with a fade and 8 dp up (EXIT);
     * the others and the shape ease to their new places and size (ENTER). Under reduced motion only the fades; with Android's animations off nothing
     * moves
     */
    private LayoutTransition transition(boolean layer) {
        LayoutTransition t = new LayoutTransition();
        boolean move = Motion.on();
        float up = move ? PUi.dp(a, 12) : 0, out = move ? PUi.dp(a, 8) : 0;
        Animator in = ObjectAnimator.ofPropertyValuesHolder((Object) null, PropertyValuesHolder.ofFloat(View.ALPHA, 0f, 1f),
                PropertyValuesHolder.ofFloat(View.TRANSLATION_Y, -up, 0f));
        Animator gone = ObjectAnimator.ofPropertyValuesHolder((Object) null, PropertyValuesHolder.ofFloat(View.ALPHA, 1f, 0f),
                PropertyValuesHolder.ofFloat(View.TRANSLATION_Y, 0f, -out));
        t.setAnimator(LayoutTransition.APPEARING, in);
        t.setAnimator(LayoutTransition.DISAPPEARING, gone);
        if (layer) t.enableTransitionType(LayoutTransition.CHANGING);   // the pill's size follows its rows
        t.setDuration(LayoutTransition.APPEARING, Motion.ENTER);
        t.setDuration(LayoutTransition.DISAPPEARING, Motion.EXIT);
        t.setDuration(LayoutTransition.CHANGE_APPEARING, Motion.ENTER);
        t.setDuration(LayoutTransition.CHANGE_DISAPPEARING, Motion.ENTER);
        t.setDuration(LayoutTransition.CHANGING, Motion.ENTER);
        for (int type : new int[] {LayoutTransition.APPEARING, LayoutTransition.DISAPPEARING, LayoutTransition.CHANGE_APPEARING,
                LayoutTransition.CHANGE_DISAPPEARING, LayoutTransition.CHANGING}) {
            t.setStartDelay(type, 0);
            t.setInterpolator(type, Motion.OUT);
        }
        return t;
    }

    private int dp(float v) { return PUi.dp(a, v * s); }

    void clear() {
        h.removeCallbacksAndMessages(null);
        ViewGroup p = (ViewGroup) layer.getParent();
        if (p != null) { layer.setLayoutTransition(null); p.removeView(layer); }
        if (now == this) now = null;
    }
}
