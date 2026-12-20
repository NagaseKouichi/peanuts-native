package dev.peanuts.local;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Dialog;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.text.TextUtils;
import android.util.SparseArray;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import dev.nxnative.android.R;
import dev.peanuts.ui.BottomPanel;
import dev.peanuts.ui.BottomScreen;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.Icons;
import dev.peanuts.ui.PUi;
import dev.peanuts.ui.Pads;

/**
 * A full-window page of Play together (the canvas' P2 Host a room, P3 and P4 Join a room, P7 a room, P10 Play without Wi-Fi): a window of its own over
 * the game page in the launcher's look (PUi's header with its back button, cards, a card's big buttons), so going back is closing it and the page under
 * it shows again. The controller as the boards show it: the D-pad moves the focus and A presses what has it (PadFocus' frame), B goes back as the
 * system back and the arrow do, X and Y press the page's button that carries them. While a controller is connected the buttons show their face
 * button, as the bottom screen's do (dev.peanuts.ui.Pads, BottomPanel.KeyGlyph). On a wide landscape screen (the AYN Thor's) a page made with two panes
 * has them side by side, as T3 and T4 show: the list or the code on the left, a card with the details and the buttons on the right; else one column with
 * the buttons under it.
 */
public final class LocalPage {
    final Activity a;
    final Dialog d;
    public final boolean wide;   // two panes side by side
    public final LinearLayout main;   // the page's column; the left pane when wide
    public final LinearLayout side;   // the right pane's card when wide, else main
    public final LinearLayout keys;   // the buttons: in the right pane's card when wide, else under the column
    final boolean pad;           // a controller is connected: the buttons show their face button
    private final LinearLayout root;
    private final ScrollView mainScroll;
    private final SparseArray<View> faces = new SparseArray<>();   // X and Y: the button each presses
    private final java.util.List<View> buttons = new java.util.ArrayList<>();   // every button of the page, off while it works (busy)
    private final ProgressBar wait;
    private Runnable back;
    private boolean second;   // the second screen shows this page's own view (secondScreen)
    private int max;          // the column's widest, px (width)

    public LocalPage(Activity a, CharSequence title, CharSequence subtitle, boolean twoPanes) {
        this.a = a;
        Configuration cf = a.getResources().getConfiguration();
        wide = twoPanes && cf.screenWidthDp >= 600 && cf.screenWidthDp >= cf.screenHeightDp * 1.25f;   // StatsView's rule for a wide landscape screen
        pad = Pads.connected(a);
        d = new Dialog(a, R.style.Theme_Banana);   // not floating: the whole window, in the launcher's colours
        root = new LinearLayout(a);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(PUi.col(a, R.color.bn_bg));
        root.addView(PUi.header(a, PUi.back(a, Feel.button(v -> d.cancel())), title, subtitle, null), PUi.fill());
        main = column(a);
        mainScroll = scroll(a, main);
        keys = column(a);
        wait = PUi.progress(a);
        wait.setIndeterminate(true);
        wait.setVisibility(View.GONE);
        keys.addView(wait, PUi.fill());
        if (wide) {
            LinearLayout panes = PUi.row(a);
            panes.setGravity(Gravity.TOP);
            panes.setBaselineAligned(false);
            panes.addView(mainScroll, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1));
            LinearLayout card = PUi.card(a);
            side = column(a);
            card.addView(side, PUi.fill());
            PUi.add(card, keys, 14);
            ScrollView right = scroll(a, card);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
            lp.leftMargin = PUi.dp(a, 18);
            panes.addView(right, lp);
            root.addView(panes, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        } else {
            side = main;
            root.addView(mainScroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
            root.addView(keys, PUi.fill());
        }
        max = PUi.dp(a, wide ? 1100 : 640);
        root.setOnApplyWindowInsetsListener((v, in) -> {   // clear of the bars, a cutout and the keyboard; a readable width on a wide screen
            Insets i = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            int ime = in.getInsets(WindowInsets.Type.ime()).bottom;
            int gutter = PUi.dp(a, cf.screenWidthDp < 360 ? 16 : 20);
            int width = v.getWidth() > 0 ? v.getWidth() : a.getResources().getDisplayMetrics().widthPixels;
            int s = Math.max(gutter, (width - i.left - i.right - max) / 2);
            v.setPadding(s + i.left, i.top + PUi.dp(a, 8), s + i.right, Math.max(i.bottom, ime) + PUi.dp(a, 16));
            return WindowInsets.CONSUMED;
        });
        d.setContentView(root);
        Window w = d.getWindow();
        if (w != null) {
            w.setDecorFitsSystemWindows(false);   // edge to edge on every Android: the insets are the page's own (as PUi.page)
            w.setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);   // the code field's keyboard: the page's padding makes room
            dev.peanuts.ui.SystemBars.watch(w);   // a whole window of its own: the bars as on the page under it
        }
        d.setOnKeyListener((x, code, e) -> key(code, e));
        d.setOnCancelListener(x -> { if (back != null) back.run(); });
    }

    /** What going back does after the page closed (B, the system back, the arrow): the sheet or page it came from, built again; none by default */
    public LocalPage onBack(Runnable r) { back = r; return this; }

    /** The second screen shows this page's own view (Peanuts Online's account page): lit while the page has the focus, dimmed for a dialog over it */
    public LocalPage secondScreen() { second = true; return this; }

    /** The theme's backdrop behind the page (its drifting peanuts, as Settings, Update and Who's playing) instead of the plain page colour */
    public LocalPage themed() {
        if (root.getParent() instanceof ViewGroup) ((ViewGroup) root.getParent()).removeView(root);
        FrameLayout f = new FrameLayout(a);
        f.addView(new dev.nxnative.android.BananaBackgroundView(a), new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        root.setBackgroundColor(android.graphics.Color.TRANSPARENT);
        f.addView(root, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        d.setContentView(f);
        return this;
    }

    /** The column's widest on a wide screen, dp (a one-column page that lays out two parts itself: the account page's passport and list) */
    public LocalPage width(int dp) { max = PUi.dp(a, dp); root.requestApplyInsets(); return this; }

    /** X or Y presses target from anywhere on the page, as the page's own buttons (target may be on the second screen) */
    public void press(String key, View target) {
        if ("X".equals(key)) faces.put(KeyEvent.KEYCODE_BUTTON_X, target);
        if ("Y".equals(key)) faces.put(KeyEvent.KEYCODE_BUTTON_Y, target);
    }

    /** Shows the page: the focus frame in its window, the first focus on first (its main button) or the page's first stop, and the column enters */
    public void show(View first) {
        if (second) {
            BottomScreen.pageFocus(a, true);   // before the owner loses the focus to the page: no dimming between the two
            d.setOnDismissListener(x -> BottomScreen.pageClosed(a));
            d.getWindow().getDecorView().getViewTreeObserver().addOnWindowFocusChangeListener(f -> { if (d.isShowing()) BottomScreen.pageFocus(a, f); });
        }
        d.show();
        Window w = d.getWindow();
        if (w != null) padFocus(w);
        if (first != null) first.requestFocus();
        Feel.page(root, 0);
    }

    public void close() { d.dismiss(); }

    /**
     * One of the page's big buttons, added to into (keys for the page's own): key its face button ("A", "B", "X", "Y"; null for none), shown while a
     * controller is connected. X and Y press it from anywhere on the page; A presses what has the focus (give it the first focus), B is going back
     */
    public PUi.Action button(LinearLayout into, String key, CharSequence label, PUi.Kind kind, View.OnClickListener l) {
        PUi.Action b = PUi.action(a, 0, label, kind, l);
        b.setMinimumHeight(PUi.dp(a, 50));
        face(b, key);
        PUi.add(into, b, 10);
        buttons.add(b);
        if ("X".equals(key)) faces.put(KeyEvent.KEYCODE_BUTTON_X, b);
        if ("Y".equals(key)) faces.put(KeyEvent.KEYCODE_BUTTON_Y, b);
        return b;
    }

    /** The page's Back button (B): closes it as going back does */
    public PUi.Action backButton(LinearLayout into) { return button(into, "B", "Back", PUi.Kind.TONAL, Feel.button(v -> d.cancel())); }

    /** A key's face on an action, in the colours the bottom screen gives a card's buttons; nothing without a controller */
    private void face(PUi.Action b, String key) {
        if (key == null || !pad) return;
        boolean primary = b.kind == PUi.Kind.PRIMARY;
        b.icon.setImageDrawable(new BottomPanel.KeyGlyph(a, key, PUi.col(a, primary ? R.color.bn_on_banana : R.color.bn_text),
                PUi.col(a, primary ? R.color.bn_banana : R.color.bn_tint)));
        b.icon.setVisibility(View.VISIBLE);
    }

    private boolean key(int code, KeyEvent e) {
        if (code == KeyEvent.KEYCODE_BUTTON_B) {   // as Sheet: the press is taken, its release goes back
            if (e.getAction() == KeyEvent.ACTION_UP && !e.isCanceled()) d.cancel();
            return true;
        }
        View b = faces.get(code);
        if (b == null || !b.isShown()) return false;
        if (e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0 && b.isEnabled()) b.performClick();
        return true;
    }

    /** While the page works (a probe, the start being armed): its progress shows and its buttons are off */
    public void busy(boolean on) {
        wait.setVisibility(on ? View.VISIBLE : View.GONE);
        for (View b : buttons) b.setEnabled(!on);
    }

    /** Scrolls the page's column so v shows (a part that opened under the list) */
    void reveal(View v) { mainScroll.post(() -> mainScroll.requestChildFocus(v, v)); }

    // ---- AlertDialogs of the pages (P6's explanations) ----

    /**
     * The controller on one of the pages' AlertDialogs, as on the pages: B cancels, the positive and negative buttons show A and B while a controller is
     * connected, the positive one has the first focus (unless a text field has it). Call before show()
     */
    public static void keys(AlertDialog d) {
        Context c = d.getContext();
        boolean pad = Pads.connected(c);
        d.setOnKeyListener((x, code, e) -> {
            if (code != KeyEvent.KEYCODE_BUTTON_B) return false;
            if (e.getAction() == KeyEvent.ACTION_UP && !e.isCanceled()) x.cancel();
            return true;
        });
        d.setOnShowListener(x -> {
            Window w = d.getWindow();
            if (w != null) padFocus(w);
            String[] glyph = {"A", "B"};
            int[] which = {AlertDialog.BUTTON_POSITIVE, AlertDialog.BUTTON_NEGATIVE};
            for (int i = 0; i < 2; i++) {
                Button b = d.getButton(which[i]);
                if (b == null || b.getVisibility() != View.VISIBLE) continue;
                if (pad) {
                    BottomPanel.KeyGlyph g = new BottomPanel.KeyGlyph(c, glyph[i], b.getCurrentTextColor(), PUi.col(c, R.color.bn_card), 20);
                    b.setCompoundDrawablesRelativeWithIntrinsicBounds(g, null, null, null);
                    b.setCompoundDrawablePadding(PUi.dp(c, 8));
                }
                if (i == 0 && !(d.getCurrentFocus() instanceof android.widget.EditText)) b.requestFocus();   // a name field keeps its focus
            }
        });
    }

    /** P6's card: what stands in the way and what to do; Try again (A) when again is given and the reason allows it, Back (B) */
    static void explain(Activity a, LocalText.Why w, Runnable again) {
        if (w == null) return;
        AlertDialog.Builder b = new dev.peanuts.ui.Sheet(a).setTitle(w.title).setMessage(w.text).setNegativeButton(LocalText.BACK, null);
        if (w.again && again != null) b.setPositiveButton(LocalText.TRY_AGAIN, Feel.confirm((x, k) -> again.run()));
        AlertDialog d = b.create();
        Feel.dialog(d);
        keys(d);
        d.show();
    }

    /** The launcher's focus frame in a window of its own (PadFocus.watch, package-private: as SettingsPage and DriverActivity reach it) */
    private static void padFocus(Window w) {
        try {
            java.lang.reflect.Method m = Class.forName("dev.nxnative.android.PadFocus").getDeclaredMethod("watch", Window.class);
            m.setAccessible(true);
            m.invoke(null, w);
        } catch (ReflectiveOperationException ignored) { /* touch still works */ }
    }

    // ---- The pages' pieces (the boards' rows, checks, steps and notes) ----

    public static LinearLayout column(Context c) {
        LinearLayout l = new LinearLayout(c);
        l.setOrientation(LinearLayout.VERTICAL);
        return l;
    }

    private static ScrollView scroll(Context c, View content) {
        ScrollView s = new ScrollView(c);
        s.setFillViewport(true);
        s.setClipToPadding(false);
        s.setScrollBarStyle(View.SCROLLBARS_OUTSIDE_OVERLAY);
        s.addView(content, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return s;
    }

    /** A name and its value on one line, on the tint (P2's Your name, Game version, Mods, Players); trailing: a link after the value, or null */
    static LinearLayout value(Context c, CharSequence name, CharSequence value, View trailing) {
        LinearLayout r = PUi.row(c);
        r.setMinimumHeight(PUi.dp(c, 52));
        r.setPadding(PUi.dp(c, 16), 0, PUi.dp(c, trailing == null ? 16 : 6), 0);
        r.setBackground(PUi.round(PUi.col(c, R.color.bn_tint), PUi.dp(c, 18), 0, 0));
        r.addView(PUi.text(c, name, 15, R.color.bn_text, 600), PUi.weight());
        TextView v = PUi.text(c, value, 14, R.color.bn_text_2, 400);
        v.setSingleLine(true);
        v.setEllipsize(TextUtils.TruncateAt.END);
        r.addView(v, PUi.wrap());
        if (trailing != null) {
            LinearLayout.LayoutParams lp = PUi.wrap();
            lp.leftMargin = PUi.dp(c, 6);
            r.addView(trailing, lp);
        }
        return r;
    }

    /** A check that holds (P7's Same game, Same version, Same mods, Room reached): the check in a banana circle, the words, the value at the end */
    static LinearLayout check(Context c, CharSequence what, CharSequence value) {
        LinearLayout r = PUi.row(c);
        r.setMinimumHeight(PUi.dp(c, 30));
        r.addView(disc(c, null, 26), new LinearLayout.LayoutParams(PUi.dp(c, 26), PUi.dp(c, 26)));
        TextView t = PUi.text(c, what, 14.5f, R.color.bn_text, 400);
        t.setPadding(PUi.dp(c, 12), 0, PUi.dp(c, 8), 0);
        r.addView(t, PUi.weight());
        if (value != null) r.addView(PUi.text(c, value, 13, R.color.bn_text_2, 400), PUi.wrap());
        return r;
    }

    /** A numbered step on the tint (P7's three steps, P10's): its number, a title (or null) and its sentence */
    static LinearLayout step(Context c, int n, CharSequence title, CharSequence text, boolean card) {
        LinearLayout r = PUi.row(c);
        r.setGravity(Gravity.TOP);
        r.setPadding(PUi.dp(c, 14), PUi.dp(c, 14), PUi.dp(c, 14), PUi.dp(c, 14));
        r.setBackground(card ? PUi.round(PUi.col(c, R.color.bn_card), PUi.dp(c, 20), PUi.col(c, R.color.bn_card_stroke), PUi.dp(c, 1))
                : PUi.round(PUi.col(c, R.color.bn_tint), PUi.dp(c, 18), 0, 0));
        r.addView(disc(c, String.valueOf(n), card ? 32 : 26), new LinearLayout.LayoutParams(PUi.dp(c, card ? 32 : 26), PUi.dp(c, card ? 32 : 26)));
        LinearLayout col = column(c);
        col.setPadding(PUi.dp(c, 14), 0, 0, 0);
        if (title != null) col.addView(PUi.text(c, title, 15.5f, R.color.bn_text, 700));
        TextView t = PUi.text(c, text, 13.5f, title != null ? R.color.bn_text_2 : R.color.bn_text, 400);
        if (title != null) t.setPadding(0, PUi.dp(c, 4), 0, 0);
        col.addView(t);
        r.addView(col, PUi.weight());
        return r;
    }

    /** A note on the tint with an icon in the accent (P4's hotspot tip, P10's battery note); click: a page it opens, or null */
    static LinearLayout note(Context c, String icon, CharSequence text, View.OnClickListener click) {
        LinearLayout r = PUi.row(c);
        r.setGravity(Gravity.TOP);
        r.setPadding(PUi.dp(c, 14), PUi.dp(c, 14), PUi.dp(c, 14), PUi.dp(c, 14));
        r.setBackground(PUi.ripple(c, PUi.round(PUi.col(c, R.color.bn_tint), PUi.dp(c, 18), 0, 0)));
        ImageView i = new ImageView(c);
        i.setImageDrawable(Icons.get(c, icon, Icons.Ink.NORMAL));
        i.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        r.addView(i, new LinearLayout.LayoutParams(PUi.dp(c, 22), PUi.dp(c, 22)));
        TextView t = PUi.text(c, text, 13.5f, R.color.bn_text_2, 400);
        t.setPadding(PUi.dp(c, 12), 0, 0, 0);
        r.addView(t, PUi.weight());
        if (click != null) {
            r.setFocusable(true);
            r.setClickable(true);
            r.setOnClickListener(Feel.row(click));
            ImageView ch = new ImageView(c);
            ch.setImageDrawable(PUi.icon(c, R.drawable.ic_chevron, R.color.bn_text_2));
            ch.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            r.addView(ch, new LinearLayout.LayoutParams(PUi.dp(c, 20), PUi.dp(c, 20)));
        }
        return r;
    }

    /** A banana circle with a number, or with the check (text null) */
    static View disc(Context c, String text, int dp) {
        if (text == null) {
            ImageView v = new ImageView(c);
            v.setImageDrawable(Icons.get(c, "check", Icons.Ink.ON_BANANA));
            v.setScaleType(ImageView.ScaleType.CENTER_INSIDE);
            int p = PUi.dp(c, dp / 6f);
            v.setPadding(p, p, p, p);
            v.setBackground(PUi.round(PUi.col(c, R.color.bn_banana), PUi.dp(c, dp / 2f), 0, 0));
            v.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            return v;
        }
        TextView t = PUi.text(c, text, dp > 28 ? 15 : 13, R.color.bn_on_banana, 800);
        t.setGravity(Gravity.CENTER);
        t.setIncludeFontPadding(false);
        t.setBackground(PUi.round(PUi.col(c, R.color.bn_banana), PUi.dp(c, dp / 2f), 0, 0));
        t.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        return t;
    }

    /** A section's label in the accent (P2's ROOM CODE, P3's MARIO KART 8 DELUXE and OTHER GAMES, P4's ROOM CODE OR ADDRESS) */
    public static TextView label(Context c, CharSequence s) {
        TextView t = PUi.section(c, s);
        t.setTextColor(PUi.col(c, R.color.bn_accent));
        t.setPadding(0, 0, 0, 0);
        return t;
    }
}
