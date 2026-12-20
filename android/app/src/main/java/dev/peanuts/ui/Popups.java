package dev.peanuts.ui;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.TextUtils;
import android.text.style.CharacterStyle;
import android.text.style.RelativeSizeSpan;
import android.util.TypedValue;
import android.view.DisplayCutout;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.accessibility.AccessibilityManager;
import android.view.animation.DecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.LinearLayout;

import dev.peanuts.ingame.Look;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Pop-ups: short messages over the game, and in the launcher in Peanuts' own look ({@link PopupPills}: pills that join into one shape, always at the
 * top center; Settings' sample shows them). Over the game: a card in the in-game menus' grey with softly rounded corners, a fine line in its kind's color
 * along the edge it comes from, a round symbol in the same color (information yellow, done green, a warning orange with its symbol
 * upside down so the i reads as !) and one line of text, two when it is long. Each place has its edge: at the top a pop-up comes down from the top edge,
 * at the bottom left and bottom right it slides in from that side, at the bottom center it comes up from the bottom. Pop-ups of one line stack, all as
 * wide as the widest, and while one comes in the others make room; one with two lines shows alone: it comes in over the ones on screen, which fade under
 * it, and the next one comes in over it. When its time is up a pop-up slips back toward its edge and fades. Every move takes 330 ms and eases out; with
 * Android's animations off a pop-up simply appears and goes. Touches go through to the game and the controller stays with it; TalkBack reads a pop-up
 * out politely and keeps it as long as Android's accessibility timeout asks. The queue's rules are {@link PopupQueue}'s.
 * <p>
 * A pop-up can carry a quieter second line under its text. A warning stays half as long again as the setting says. {@link #hold} keeps one up (its
 * symbol a slowly turning ring) until {@link #end}, or until a timed one with its key takes its place; covered by another, it comes back once that one
 * went. {@link #weak} puts the weak connection mark in the pop-ups' place while none shows, and in the corner of their edge while some do; it never
 * stacks with them. On a TV the pop-ups keep inside a 5 % safe edge of the picture.
 * <p>
 * Settings › App › Pop-ups ({@link #rows}): on or off, the place, the time, the size, how many at once and the sound (the menus' soft open sound, only
 * while Sounds is on). Kept in the app's prefs file, read again from the file in the game's process. Main thread; a call from another thread is posted
 * to it.
 */
public final class Popups {
    private Popups() {}

    /** A pop-up for the player; key: a later pop-up with the same key takes its place (null for none) */
    public static void info(Activity a, String text, String key) { show(a, PopupQueue.Kind.INFO, text, null, key, false, game(a)); }

    /** The same with a quieter second line under the text ("Kai joined", "4 of 8 players in your room"); line null: none */
    public static void info(Activity a, String text, String line, String key) { show(a, PopupQueue.Kind.INFO, text, line, key, false, game(a)); }

    /** Something worked (an amiibo was set) */
    public static void success(Activity a, String text, String key) { show(a, PopupQueue.Kind.SUCCESS, text, null, key, false, game(a)); }

    public static void success(Activity a, String text, String line, String key) { show(a, PopupQueue.Kind.SUCCESS, text, line, key, false, game(a)); }

    /** Something the player should look at; it stays half as long again */
    public static void warning(Activity a, String text, String key) { show(a, PopupQueue.Kind.WARNING, text, null, key, false, game(a)); }

    public static void warning(Activity a, String text, String line, String key) { show(a, PopupQueue.Kind.WARNING, text, line, key, false, game(a)); }

    /**
     * A warning that stays ("Connection lost", "Getting back into Lena's room"), its symbol a slowly turning ring: until {@link #end} with its key, or
     * until success, warning or info with the same key take its place and go after their own time. It goes by itself after a minute at the latest
     */
    public static void hold(Activity a, String text, String line, String key) { show(a, PopupQueue.Kind.WARNING, text, line, key, true, game(a)); }

    /** The pop-up with this key goes now, or does not come if it still waits */
    public static void end(Activity a, String key) {
        if (a == null || key == null) return;
        if (Looper.myLooper() != Looper.getMainLooper()) { a.runOnUiThread(() -> end(a, key)); return; }
        if (now != null && now.a == a && now.q.end(key, SystemClock.uptimeMillis())) now.pump();
        PopupPills.end(a, key);
    }

    /** Over the game the in-game look; anywhere else Peanuts' own */
    private static boolean game(Activity a) { return a instanceof dev.nxnative.android.GameActivity; }

    /**
     * The weak connection mark (Peanuts Online: this device's own connection is weak): a small card with the signal bars, one lit in the warning color,
     * while on. It stays longer than any pop-up, so it has their place while none shows (Top center: centered at the top); while pop-ups show it moves
     * into the corner of their edge (right, or left when they are on the right) and comes back once they went. It never stacks with them, and it goes
     * when the caller says off. No sound; TalkBack says it once when it comes. Over the game only.
     * Nothing while pop-ups are off
     */
    public static void weak(Activity a, boolean on) {
        if (a == null) return;
        if (Looper.myLooper() != Looper.getMainLooper()) { a.runOnUiThread(() -> weak(a, on)); return; }
        if (!on) { if (now != null && now.a == a) now.weak(false); return; }
        if (!game(a)) return;
        Screen s = screen(a);
        if (s != null) s.weak(true);
    }

    // ---- Settings › App › Pop-ups

    static final String[] PLACES = {"Top center", "Top left", "Top right", "Bottom left", "Bottom center", "Bottom right"};
    private static final int[] GRAVITY = {Gravity.TOP | Gravity.CENTER_HORIZONTAL, Gravity.TOP | Gravity.LEFT, Gravity.TOP | Gravity.RIGHT,
            Gravity.BOTTOM | Gravity.LEFT, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL, Gravity.BOTTOM | Gravity.RIGHT};

    /** The edge a pop-up comes from, and where its line is */
    private enum Edge { TOP, LEFT, BOTTOM, RIGHT }

    private static final Edge[] EDGE = {Edge.TOP, Edge.TOP, Edge.TOP, Edge.LEFT, Edge.BOTTOM, Edge.RIGHT};
    static final String[] TIMES = {"2 seconds", "3 seconds", "5 seconds", "8 seconds"};
    private static final int[] SECONDS = {2, 3, 5, 8};
    static final String[] SIZES = {"Small", "Normal", "Large"};
    private static final float[] SP = {13, 15.5f, 18};
    static final String[] AT_ONCE = {"Up to four", "Up to two", "One at a time"};
    private static final int[] MAX = {PopupQueue.ON_SCREEN, 2, 1};

    @SuppressWarnings("deprecation")
    private static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences("peanuts", Context.MODE_MULTI_PROCESS);   // read again from the file: Settings writes it, the game's process reads it
    }

    private static int pick(Context c, String key, int n, int deflt) {
        int i = prefs(c).getInt(key, deflt);
        return i >= 0 && i < n ? i : deflt;
    }

    /** The rows of Settings › App › Pop-ups, added to the card Settings builds its rows in (SettingsSections puts them in their group) */
    public static void rows(Activity a, LinearLayout card) {
        toggle(a, card, "Pop-ups", "popups_on", "Short messages over the game and in the app, like when the second screen hides or comes back.");
        choice(a, card, "Place in games", "popups_place", PLACES, 0);
        choice(a, card, "Pop-up time", "popups_time", TIMES, 1);
        choice(a, card, "Pop-up size", "popups_size", SIZES, 1);
        choice(a, card, "Pop-ups at once", "popups_at_once", AT_ONCE, 0);
        toggle(a, card, "Pop-up sound", "popups_sound", "The menus' soft open sound when a pop-up comes, while Sounds is on.");
    }

    private static void toggle(Activity a, LinearLayout card, String title, String key, String line) {
        PUi.Setting r = new PUi.Setting(a, "", title, null).value(line)
                .toggle(a, prefs(a).getBoolean(key, true), (b, on) -> { Feel.toggled(b, on); prefs(a).edit().putBoolean(key, on).apply(); if (on) sample(a); });
        r.view.setOnClickListener(v -> r.toggle.toggle());
        card.addView(r.view);
    }

    private static void choice(Activity a, LinearLayout card, String title, String key, String[] words, int deflt) {
        PUi.Setting r = new PUi.Setting(a, "", title, null).chevron(a).value(words[pick(a, key, words.length, deflt)]);
        r.view.setOnClickListener(Haptics.on(Haptics.Word.TICK, v -> new Sheet(a).setTitle(title)
                .setSingleChoiceItems(words, pick(a, key, words.length, deflt), (d, w) -> {
                    prefs(a).edit().putInt(key, w).apply();
                    r.value(words[w]);
                    d.dismiss();
                    sample(a);
                })
                .setNegativeButton("Cancel", null)
                .show()));
        card.addView(r.view);
    }

    // the samples: each kind once, one with a second line, and the one that waits its turn
    private static final PopupQueue.Kind[] SAMPLE_KIND = {PopupQueue.Kind.INFO, PopupQueue.Kind.SUCCESS, PopupQueue.Kind.WARNING, PopupQueue.Kind.INFO};
    private static final String[] SAMPLE_TEXT = {"Pop-ups look like this", "Something worked", "A warning stays longer", "A pop-up can have a second line"};
    private static final String[] SAMPLE_LINE = {null, null, null, "Quieter, under it"};

    /**
     * Pop-ups as the settings make them now, after one changed: the launcher's own, as every screen of the app shows them. One at a time shows one; more
     * at once shows as many as come at once on this screen and one more that waits its turn (PopupQueue.samples)
     */
    private static void sample(Activity a) {
        PopupPills.clearAll();
        PopupPills p = PopupPills.at(a, MAX[pick(a, "popups_at_once", MAX.length, 0)], SP[pick(a, "popups_size", SP.length, 1)] / SP[1]);
        int n = PopupQueue.samples(p == null ? 1 : p.max, SAMPLE_TEXT.length);
        for (int i = 0; i < n; i++) {
            boolean waits = n > 1 && i == n - 1;
            show(a, waits ? PopupQueue.Kind.INFO : SAMPLE_KIND[i], waits ? "This one waited its turn" : SAMPLE_TEXT[i], waits ? null : SAMPLE_LINE[i],
                    "sample" + i, false, false);
        }
    }

    // ---- on screen

    private static final int[] TINT = {Look.YELLOW, 0xFF81C995, Look.BAD};   // information, done, warning
    private static final float LINE = 0.86f;   // the second line's size, of the text's
    /** The second line's color, keeping the alpha a text that fades in or out is drawn with */
    private static final CharacterStyle QUIET = new CharacterStyle() {
        @Override public void updateDrawState(TextPaint p) { int al = p.getAlpha(); p.setColor(Look.QUIET); p.setAlpha(al); }
    };
    private static final DecelerateInterpolator OUT = new DecelerateInterpolator(1f);   // ease out, 1 - (1 - t)^2
    private static final Path RING = new Path();   // the info symbol's ring, 64 units square (radius 16, 2.91 wide)
    static {
        RING.setFillType(Path.FillType.EVEN_ODD);
        RING.addCircle(32, 32, 16, Path.Direction.CW);
        RING.addCircle(32, 32, 13.09f, Path.Direction.CW);
    }

    private static Screen now;   // the screen pop-ups show on: one activity at a time

    /** game: the in-game look (over the game), else the launcher's pills */
    private static void show(Activity a, PopupQueue.Kind kind, String text, String line, String key, boolean held, boolean game) {
        if (a == null || text == null || text.isEmpty()) return;
        if (Looper.myLooper() != Looper.getMainLooper()) { a.runOnUiThread(() -> show(a, kind, text, line, key, held, game)); return; }
        Screen s = game ? screen(a) : null;
        if (game && s == null) return;
        int ms = SECONDS[pick(a, "popups_time", SECONDS.length, 1)] * 1000;
        if (kind == PopupQueue.Kind.WARNING) ms = ms * 3 / 2;   // 3 s: 4.5 s
        AccessibilityManager am = a.getSystemService(AccessibilityManager.class);
        if (am != null) ms = am.getRecommendedTimeoutMillis(ms, AccessibilityManager.FLAG_CONTENT_TEXT);
        if (!game) {
            if (a.isFinishing() || a.isDestroyed() || !prefs(a).getBoolean("popups_on", true)) return;
            if (now != null) now.clear();
            PopupPills p = PopupPills.at(a, MAX[pick(a, "popups_at_once", MAX.length, 0)], SP[pick(a, "popups_size", SP.length, 1)] / SP[1]);
            if (p != null) p.push(kind, text, line == null || line.isEmpty() ? null : line, key, ms, held);
            return;
        }
        PopupQueue.Item same = s.q.push(kind, text, line == null || line.isEmpty() ? null : line, key, ms, held, SystemClock.uptimeMillis());
        Card c = same == null ? null : s.cards.get(same);
        if (c != null) c.retext();
        s.pump();
    }

    /** The pop-ups of this activity, made when there are none yet; null when pop-ups are off or the activity is going */
    private static Screen screen(Activity a) {
        if (a.isFinishing() || a.isDestroyed() || !prefs(a).getBoolean("popups_on", true)) return null;
        if (now != null && (now.a != a || now.layer.getParent() == null)) now.clear();   // another screen, or the activity set another content view
        if (now == null) {
            ViewGroup content = a.findViewById(android.R.id.content);
            if (content == null) return null;
            PopupPills.clearAll();
            now = new Screen(a, content);
        }
        return now;
    }

    /** The menus' soft open sound for a pop-up that comes, while Pop-up sound is on (Sounds decides whether sounds play at all) */
    static void sound(Activity a) { if (prefs(a).getBoolean("popups_sound", true)) { Sounds.refresh(a); Sounds.play(a, UiTones.OPEN); } }

    /** What TalkBack says: the text and its second line */
    private static String said(PopupQueue.Item i) { return i.line == null ? i.text : i.text + ". " + i.line; }

    /** A card in the pop-ups' grey with the line in tint along the edge it comes from: the card's own rounded shape, cut to a strip at that edge */
    private static void frame(Canvas c, Screen s, int w, int h, int tint, Paint fill) {
        float r = s.radius, ln = s.line;
        fill.setColor(Look.SHEET);
        c.drawRoundRect(0, 0, w, h, r, r, fill);
        c.save();
        switch (s.edge) {
            case TOP: c.clipRect(0, 0, w, ln); break;
            case BOTTOM: c.clipRect(0, h - ln, w, h); break;
            case LEFT: c.clipRect(0, 0, ln, h); break;
            case RIGHT: c.clipRect(w - ln, 0, w, h); break;
        }
        fill.setColor(tint);
        c.drawRoundRect(0, 0, w, h, r, r, fill);
        c.restore();
    }

    /** A Runnable that runs r at its n-th call: the end of moves that run side by side */
    private static Runnable after(int n, Runnable r) {
        int[] left = {n};
        return () -> { if (--left[0] == 0) r.run(); };
    }

    /** The pop-ups of one activity: a layer over its content, the queue, a card for each pop-up on screen */
    private static final class Screen {
        final Activity a;
        final FrameLayout layer;
        final PopupQueue q = new PopupQueue();
        final Map<PopupQueue.Item, Card> cards = new HashMap<>();
        final Handler h = new Handler(Looper.getMainLooper());
        final Runnable pump = this::pump;
        final List<Runnable> afterMove = new ArrayList<>();
        ValueAnimator move;
        final int gravity, max, dir;   // dir: 1 when the pop-ups stack down from the top edge, -1 up from the bottom
        final Edge edge;
        final boolean across;   // the line runs across the card (top, bottom), not along a side
        final boolean tv;   // on a TV: inside the picture's 5 % safe edge
        Mark mark;   // the weak connection mark: in the pop-ups' place, in the corner while pop-ups show
        final TextPaint paint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        // the card's measures, all from the text's line height L
        final float L, one, two, line, lead, gap, margin, side, drop, radius;

        Screen(Activity a, ViewGroup content) {
            this.a = a;
            int place = pick(a, "popups_place", PLACES.length, 0);
            gravity = GRAVITY[place];
            edge = EDGE[place];
            across = edge == Edge.TOP || edge == Edge.BOTTOM;
            dir = place < 3 ? 1 : -1;
            max = MAX[pick(a, "popups_at_once", MAX.length, 0)];
            paint.setTextSize(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, SP[pick(a, "popups_size", SP.length, 1)], a.getResources().getDisplayMetrics()));
            paint.setTypeface(Typeface.create(Typeface.DEFAULT, 500, false));
            paint.setColor(Look.TEXT);
            L = paint.getFontSpacing();
            one = Math.round(L * 1.92f);   // the card with one line, without its line
            two = Math.round(L * 3.84f);   // with two
            line = Math.max(1, Math.round(L * 0.12f));
            lead = edge == Edge.LEFT ? L * 0.384f : L * 0.3f;   // from the card's start to the symbol's square
            gap = Math.max(1, Math.round(a.getResources().getDisplayMetrics().density * 2));
            side = L * 0.56f;
            margin = side;   // from the screen's top or bottom edge to the first pop-up: as near as from the sides
            drop = L * 0.96f;   // how far a pop-up slips back toward its edge as it goes
            radius = L * 0.4f;
            tv = dev.peanuts.Screens.onTv(a);
            layer = new FrameLayout(a);
            content.addView(layer, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }

        /** The room for a line of text: the screen's width less the card's sides (text at the start of one line or of two) */
        float room(boolean twoLines) {
            View p = (View) layer.getParent();
            int w = p != null && p.getWidth() > 0 ? p.getWidth() : a.getResources().getDisplayMetrics().widthPixels;
            return w - 2 * Math.max(side, tv ? w * 0.05f : 0) - start(twoLines) - end(twoLines);
        }

        /** A big pop-up: two lines, a second line or a text wider than the room; it shows alone */
        boolean big(PopupQueue.Item i) {
            if (i.line != null) return true;
            String w = PopupQueue.wrap(i.text, room(false), x -> paint.measureText(x));
            return w.indexOf('\n') >= 0 || paint.measureText(w) > room(false);
        }

        /** Where the text starts in a card, and the room after it to the card's end (the line's too, on the right) */
        float start(boolean twoLines) { return lead + L * (twoLines ? 3.886f : 2.066f); }

        float end(boolean twoLines) { return L * (twoLines ? 1.17f : 1.07f) + (edge == Edge.RIGHT ? line : 0); }

        /** The next move: a pop-up comes in or goes; when nothing moves, a wake-up for the next one whose time is up */
        void pump() {
            if (now != this) return;
            h.removeCallbacks(pump);
            if (a.isDestroyed() || layer.getParent() == null) { clear(); return; }
            PopupQueue.Step s = q.next(SystemClock.uptimeMillis(), max, this::big);
            if (s != null) { if (s.in) enter(s.item, s.covers); else leave(s.item); return; }
            if (q.moving()) return;   // the move's end pumps again
            if (q.idle() && mark == null) { clear(); return; }
            long w = q.wake();
            if (w != Long.MAX_VALUE) h.postAtTime(pump, w);
        }

        void settle() { q.still(); pump(); }

        void enter(PopupQueue.Item it, List<PopupQueue.Item> covers) {
            Card c = new Card(this, it);
            cards.put(it, c);
            c.span = wide(c);   // a small one in a stack comes in as wide as the others
            FrameLayout.LayoutParams lp = place();
            Runnable done = after(2 + covers.size(), this::settle);   // its own slide, the others making room, the covered ones fading under it
            switch (edge) {   // past its edge: it slides in from there
                case TOP: c.setTranslationY(-(lp.topMargin + c.h)); done.run(); break;
                case BOTTOM: c.setTranslationY(lp.bottomMargin + c.h); done.run(); break;
                case LEFT: c.setTranslationX(-(lp.leftMargin + c.w)); break;
                case RIGHT: c.setTranslationX(lp.rightMargin + c.w); break;
            }
            layer.addView(c, lp);
            layer.bringToFront();
            if (!across) c.animate().translationX(0).setDuration(PopupQueue.MOVE_MS).setInterpolator(OUT).withEndAction(done);
            c.post(() -> c.setContentDescription(said(it)));   // a change TalkBack reads out (the card is a polite live region)
            relayout(done);
            for (PopupQueue.Item o : covers) cover(o, done);
            sound(a);
        }

        /** A pop-up the new one comes in over: it stays in its place and fades under it */
        void cover(PopupQueue.Item it, Runnable done) {
            Card c = cards.get(it);
            Runnable gone = () -> { if (c != null) layer.removeView(c); cards.remove(it); q.gone(it); done.run(); };
            if (c == null) { gone.run(); return; }
            c.animate().alpha(0f).setDuration(PopupQueue.MOVE_MS).setInterpolator(OUT).withEndAction(gone);
        }

        /** The width each card on screen takes: the widest one's, so small ones stack as one column; alone, its own */
        int wide(Card c) {
            int w = 0, n = 0;
            for (PopupQueue.Item i : q.shown()) { Card o = cards.get(i); if (o != null && !i.leaving()) { w = Math.max(w, o.tw); n++; } }
            return n > 1 ? w : c.tw;
        }

        /**
         * A pop-up's place on the layer: its gravity, and the room from the edges (past a camera cutout and the system bars that show; on a TV inside
         * the 5 % safe edge)
         */
        FrameLayout.LayoutParams place() {
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, gravity);
            View p = (View) layer.getParent();
            WindowInsets wi = p.getRootWindowInsets();   // the content's: the new layer may not be attached yet
            DisplayCutout cut = wi == null ? null : wi.getDisplayCutout();
            float my = Math.max(margin, tv ? p.getHeight() * 0.05f : 0), mx = Math.max(side, tv ? p.getWidth() * 0.05f : 0);
            android.graphics.Insets bars = wi == null ? android.graphics.Insets.NONE : wi.getInsets(WindowInsets.Type.systemBars());   // 0 for hidden bars
            lp.topMargin = Math.round(Math.max(my, Math.max(cut == null ? 0 : cut.getSafeInsetTop(), bars.top) + side));
            lp.bottomMargin = Math.round(Math.max(my, Math.max(cut == null ? 0 : cut.getSafeInsetBottom(), bars.bottom) + side));
            lp.leftMargin = Math.round(Math.max(mx, Math.max(cut == null ? 0 : cut.getSafeInsetLeft(), bars.left) + side));
            lp.rightMargin = Math.round(Math.max(mx, Math.max(cut == null ? 0 : cut.getSafeInsetRight(), bars.right) + side));
            return lp;
        }

        /**
         * The weak connection mark comes down from the top edge (up from the bottom at the bottom places) into the pop-ups' place, or into the corner
         * when pop-ups show; off, it goes back toward that edge and fades
         */
        void weak(boolean on) {
            if (on == (mark != null)) return;
            if (on) {
                Mark m = mark = new Mark(this);
                FrameLayout.LayoutParams lp = place();
                m.setTranslationX(m.x = aside(m, lp));
                m.setTranslationY(dir == 1 ? -(lp.topMargin + m.h) : lp.bottomMargin + m.h);
                layer.addView(m, lp);
                layer.bringToFront();
                m.animate().translationY(0).setDuration(PopupQueue.MOVE_MS).setInterpolator(OUT);
                m.post(() -> m.setContentDescription("Weak connection"));
            } else {
                Mark m = mark;
                mark = null;
                m.animate().translationYBy(-dir * drop).alpha(0f).setDuration(PopupQueue.MOVE_MS).setInterpolator(OUT)
                        .withEndAction(() -> { layer.removeView(m); pump(); });   // nothing else on screen: the layer goes
            }
        }

        /**
         * How far the mark moves from the pop-ups' place: 0 while no pop-up shows, else to the corner of their edge (right, or left when they are on the
         * right), at the place's height
         */
        float aside(Mark m, FrameLayout.LayoutParams lp) {
            boolean some = false;
            for (PopupQueue.Item i : q.shown()) some |= !i.leaving() && cards.containsKey(i);
            if (!some) return 0;
            View p = (View) layer.getParent();
            int w = p != null && p.getWidth() > 0 ? p.getWidth() : a.getResources().getDisplayMetrics().widthPixels;
            int hg = gravity & Gravity.HORIZONTAL_GRAVITY_MASK;
            float here = hg == Gravity.LEFT ? lp.leftMargin   // where FrameLayout puts it for each gravity
                    : hg == Gravity.RIGHT ? w - lp.rightMargin - m.w : (w - m.w) / 2f + lp.leftMargin - lp.rightMargin;
            return (hg == Gravity.RIGHT ? lp.leftMargin : w - lp.rightMargin - m.w) - here;
        }

        void leave(PopupQueue.Item it) {
            Card c = cards.get(it);
            Runnable gone = () -> {
                if (c != null) layer.removeView(c);
                cards.remove(it);
                q.gone(it);
                relayout(this::settle);   // the others close up
            };
            if (c == null) { gone.run(); return; }
            float dx = edge == Edge.LEFT ? -drop : edge == Edge.RIGHT ? drop : 0, dy = edge == Edge.TOP ? -drop : edge == Edge.BOTTOM ? drop : 0;
            c.animate().translationXBy(dx).translationYBy(dy).alpha(0f).setDuration(PopupQueue.MOVE_MS).setInterpolator(OUT).withEndAction(gone);
        }

        /**
         * Every card that stays to its place, in one move; a move still under way is taken over from where its cards are, and what waited for its end
         * waits for this one's
         */
        void relayout(Runnable done) {
            if (done != null) afterMove.add(done);
            if (move != null) { move.removeAllListeners(); move.cancel(); move = null; }
            if (mark != null) {   // the first pop-up comes: the mark moves aside; the last one went: it comes back
                float x = aside(mark, (FrameLayout.LayoutParams) mark.getLayoutParams());
                if (x != mark.x) mark.animate().translationX(mark.x = x).setDuration(PopupQueue.MOVE_MS).setInterpolator(OUT);
            }
            List<Card> cs = new ArrayList<>();
            List<float[]> ys = new ArrayList<>();   // from and to: its place, then its width
            boolean moves = false;
            for (PopupQueue.Item i : q.shown()) {
                Card c = cards.get(i);
                if (c == null || i.leaving()) continue;
                float to = dir * q.offset(i, x -> cards.containsKey(x) ? cards.get(x).th : one, gap), span = wide(c);
                cs.add(c);
                ys.add(new float[] {c.getTranslationY(), to, c.span, span});
                moves |= c.getTranslationY() != to || c.span != span;
            }
            if (!moves) { h.post(this::moved); return; }
            move = ValueAnimator.ofFloat(0f, 1f).setDuration(PopupQueue.MOVE_MS);
            move.setInterpolator(OUT);
            move.addUpdateListener(v -> {
                float f = (float) v.getAnimatedValue();
                for (int k = 0; k < cs.size(); k++) {
                    float[] y = ys.get(k);
                    Card c = cs.get(k);
                    c.setTranslationY(y[0] + (y[1] - y[0]) * f);
                    if (y[2] != y[3]) { c.span = y[2] + (y[3] - y[2]) * f; c.requestLayout(); }
                }
            });
            move.addListener(new AnimatorListenerAdapter() {
                @Override public void onAnimationEnd(Animator x) { move = null; moved(); }
            });
            move.start();
        }

        void moved() {
            if (move != null) return;
            List<Runnable> run = new ArrayList<>(afterMove);
            afterMove.clear();
            for (Runnable r : run) r.run();
        }

        void clear() {
            h.removeCallbacksAndMessages(null);
            if (move != null) { move.removeAllListeners(); move.cancel(); move = null; }
            for (Card c : cards.values()) c.animate().cancel();
            if (mark != null) mark.animate().cancel();
            ViewGroup p = (ViewGroup) layer.getParent();
            if (p != null) p.removeView(layer);
            if (now == this) now = null;
        }
    }

    /** One pop-up, drawn as its measures say (the card, its line, the symbol, the text); its text and size eased over on a new text */
    private static final class Card extends View {
        final Screen s;
        final PopupQueue.Item item;
        final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), ring = new Paint(Paint.ANTI_ALIAS_FLAG);
        StaticLayout text, old;
        int w, h, tw, th;   // its size now, and the size it goes to
        float span;   // the width the stack gives it (Screen.wide), never less than its own
        float swap = 1;   // 0 to 1 while a new text comes in from above and the old one slides out below
        ValueAnimator grow;

        Card(Screen s, PopupQueue.Item item) {
            super(s.a);
            this.s = s;
            this.item = item;
            text = lay();
            w = tw = width(text);
            h = th = height(text);
            span = w;
            ring.setStyle(Paint.Style.STROKE);
            ring.setStrokeWidth(2.91f);
            ring.setStrokeCap(Paint.Cap.ROUND);
            setFocusable(false);
            setClickable(false);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
            setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        }

        /** Its text on one line or two; with a second line, the text on the first and the quieter line under it, each cut short when wider than the room */
        StaticLayout lay() {
            CharSequence all;
            boolean twoLines = item.line != null;
            if (!twoLines) {
                String wrapped = PopupQueue.wrap(item.text, s.room(false), x -> s.paint.measureText(x));
                twoLines = wrapped.indexOf('\n') >= 0 || s.paint.measureText(wrapped) > s.room(false);
                all = wrapped;
            } else {
                float room = s.room(true);
                CharSequence first = TextUtils.ellipsize(item.text, s.paint, room, TextUtils.TruncateAt.END);
                CharSequence second = TextUtils.ellipsize(item.line, s.paint, room / LINE, TextUtils.TruncateAt.END);   // measured at the full size
                SpannableString x = new SpannableString(first + "\n" + second);
                x.setSpan(new RelativeSizeSpan(LINE), first.length() + 1, x.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                x.setSpan(QUIET, first.length() + 1, x.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                all = x;
            }
            int room = (int) Math.max(1, s.room(twoLines));
            return StaticLayout.Builder.obtain(all, 0, all.length(), s.paint, room)
                    .setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END).setIncludePad(false).build();
        }

        static boolean twoLines(StaticLayout l) { return l.getLineCount() > 1; }

        int width(StaticLayout l) {
            float most = 0;
            for (int i = 0; i < l.getLineCount(); i++) most = Math.max(most, l.getLineWidth(i));
            return (int) Math.ceil(s.start(twoLines(l)) + most + s.end(twoLines(l)));
        }

        int height(StaticLayout l) { return (int) ((twoLines(l) ? s.two : s.one) + (s.across ? s.line : 0)); }

        /** The same key brought a new text: the old text slides out below, the new one comes in from above, the card eases to its new size */
        void retext() {
            if (grow != null) { grow.removeAllListeners(); grow.cancel(); }
            old = text;
            text = lay();
            int fw = w, fh = h;
            tw = width(text);
            th = height(text);
            grow = ValueAnimator.ofFloat(0f, 1f).setDuration(PopupQueue.MOVE_MS);
            grow.setInterpolator(OUT);
            grow.addUpdateListener(v -> {
                swap = (float) v.getAnimatedValue();
                w = Math.round(fw + (tw - fw) * swap);
                h = Math.round(fh + (th - fh) * swap);
                requestLayout();
                invalidate();
            });
            grow.addListener(new AnimatorListenerAdapter() {
                @Override public void onAnimationEnd(Animator x) { old = null; swap = 1; grow = null; invalidate(); }
            });
            grow.start();
            setContentDescription(said(item));
            s.relayout(null);
        }

        @Override protected void onMeasure(int wSpec, int hSpec) { setMeasuredDimension(Math.round(Math.max(this.w, span)), h); }

        @Override protected void onDraw(Canvas c) {
            int tint = TINT[item.kind.ordinal()], w = getWidth();
            float ln = s.line;
            float top = s.edge == Edge.TOP ? ln : 0, base = h - (s.across ? ln : 0);   // the part of the card under or beside its line
            frame(c, s, w, h, tint, fill);
            // the info symbol (a ring with a stem and a dot, 64 units square) in a square as tall as the card's text part
            c.save();
            c.translate(s.lead, top);
            c.scale(base / 64f, base / 64f);
            if (item.held()) {   // held: three quarters of the ring, turning once in 1.6 s while Android's animations are on
                ring.setColor(tint);
                if (ValueAnimator.areAnimatorsEnabled()) { c.rotate(SystemClock.uptimeMillis() % 1600 * 0.225f, 32, 32); postInvalidateOnAnimation(); }
                c.drawArc(17.45f, 17.45f, 46.55f, 46.55f, 0, 270, false, ring);
            } else {
                if (item.kind == PopupQueue.Kind.WARNING) c.rotate(180, 32, 32);
                c.drawPath(RING, fill);
                c.drawRect(30, 30, 34, 40, fill);
                c.drawRect(30, 24, 34, 28, fill);
            }
            c.restore();
            // the text, clipped to the card: the old one slides down and out as the new one comes down into its place
            c.save();
            c.clipRect(s.edge == Edge.LEFT ? ln : 0, top, w - (s.edge == Edge.RIGHT ? ln : 0), top + base);
            if (old != null) drawText(c, old, top, base, swap * base / 2f, 1 - swap);
            drawText(c, text, top, base, (swap - 1) * base / 2f, swap);
            c.restore();
        }

        private void drawText(Canvas c, StaticLayout l, float top, float base, float dy, float alpha) {
            c.save();
            c.translate(s.start(twoLines(l)), top + (base - l.getHeight()) / 2f + dy);
            s.paint.setAlpha(Math.round(255 * alpha));
            l.draw(c);
            s.paint.setAlpha(255);
            c.restore();
        }
    }

    /** The weak connection mark: a small card in the pop-ups' grey without a line, and the signal bars with the first one lit; x: where it moves to */
    private static final class Mark extends View {
        final Screen s;
        final int w, h;
        float x;
        final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);

        Mark(Screen s) {
            super(s.a);
            this.s = s;
            w = Math.round(s.one * 1.25f);
            h = Math.round(s.one);
            setFocusable(false);
            setClickable(false);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
            setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        }

        @Override protected void onMeasure(int wSpec, int hSpec) { setMeasuredDimension(w, h); }

        @Override protected void onDraw(Canvas c) {
            float u = h / 64f, mid = w / 2f, bottom = 46 * u;
            fill.setColor(Look.SHEET);
            c.drawRoundRect(0, 0, w, h, s.radius, s.radius, fill);
            for (int i = 0; i < 3; i++) {   // 8 units wide, 12 apart, 10, 20 and 30 high
                float x = mid + (i - 1) * 12 * u - 4 * u;
                fill.setColor(i == 0 ? Look.BAD : (Look.QUIET & 0x00FFFFFF) | 0x59000000);
                c.drawRoundRect(x, bottom - (10 + 10 * i) * u, x + 8 * u, bottom, 2 * u, 2 * u, fill);
            }
        }
    }
}
