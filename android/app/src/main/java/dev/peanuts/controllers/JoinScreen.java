package dev.peanuts.controllers;

import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

import dev.peanuts.PeanutsPrefs;
import dev.peanuts.ingame.Look;

/**
 * The Players window: what a game's controller applet shows (JoinState). A card per player the game asks for, in the in-game menus' look: a joined
 * card has its controller's picture (PadKind), name and Ready; an open one shows L and R, breathing, and whether the game needs it. On a device without
 * controls of its own player 1's card offers Play with touch, also over a controller that holds it only as taken over. Cancel and Continue under the cards,
 * with the Switch's B and A; above them, when a game in Handheld asked again, the one-tap switch to Docked (again()). The host takes every controller key while it shows, so nothing here takes the focus: the buttons are for
 * touch. dev.nxnative.android.CtrlScreen shows it and feeds it the host's state.
 */
public final class JoinScreen extends FrameLayout {
    /** Its buttons */
    public interface Actions { void cancel(); void ok(); void touch(); }

    private static final int MAX_DP = 760, SCRIM = 0x9E000000, EMPTY_LINE = 0xFF4A4B50, LIGHT_OFF = 0xFF4A4B50;

    private final String game;
    private final Actions actions;
    private boolean touchOffered;
    private final LinearLayout sheet, cards, againRow;
    private final TextView sub, how, cont, againText;
    private final List<View> breathing = new ArrayList<>();
    private ValueAnimator breathe;
    private String shown = "";
    private int columns;

    /** game: its name for the title line */
    public JoinScreen(Context c, String game, Actions actions) {
        super(c);
        this.game = game;
        this.actions = actions;
        setBackgroundColor(SCRIM);
        setClickable(true);   // touches stop here: the game's controls are held while it shows
        setFocusable(false);

        sheet = new LinearLayout(c);
        sheet.setOrientation(LinearLayout.VERTICAL);
        sheet.setBackground(Look.round(Look.SHEET, Look.dp(c, 22)));
        sheet.setPadding(Look.dp(c, 18), Look.dp(c, 16), Look.dp(c, 18), Look.dp(c, 14));
        int m = Look.dp(c, phone() ? 12 : 24);
        LayoutParams lp = new LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT, Gravity.CENTER);
        lp.setMargins(m, m, m, m);
        addView(sheet, lp);

        LinearLayout head = new LinearLayout(c);
        head.setOrientation(LinearLayout.VERTICAL);
        TextView title = text(c, "Players", 20, Look.TEXT, true);
        head.addView(title);
        sub = text(c, "", 12, Look.QUIET, false);
        head.addView(sub);
        sheet.addView(head);

        ScrollView scroll = new ScrollView(c);
        scroll.setFillViewport(true);
        scroll.setFocusable(false);
        scroll.setVerticalScrollBarEnabled(false);
        cards = new LinearLayout(c);
        cards.setOrientation(LinearLayout.VERTICAL);
        cards.setGravity(Gravity.CENTER_VERTICAL);
        scroll.addView(cards, new ScrollView.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        LinearLayout.LayoutParams sp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1);
        sp.topMargin = sp.bottomMargin = Look.dp(c, 10);
        sheet.addView(scroll, sp);

        againRow = new LinearLayout(c);
        againRow.setGravity(Gravity.CENTER_VERTICAL);
        againRow.setVisibility(GONE);
        againText = text(c, "Asked again: in Handheld this game may take only one player.", 12, Look.TEXT, false);
        againText.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        againRow.addView(againText, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        LinearLayout.LayoutParams ap = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        ap.bottomMargin = Look.dp(c, 10);
        sheet.addView(againRow, ap);

        LinearLayout foot = new LinearLayout(c);
        foot.setGravity(Gravity.CENTER_VERTICAL);
        how = text(c, "", 12, Look.QUIET, false);
        foot.addView(how, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        foot.addView(pill(c, "B", "Cancel", false, v -> actions.cancel()));
        cont = pill(c, "A", "Continue", true, v -> actions.ok());
        cont.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);   // TalkBack hears when enough have joined
        LinearLayout.LayoutParams cp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        cp.leftMargin = Look.dp(c, 10);
        foot.addView(cont, cp);
        sheet.addView(foot);
    }

    /** The game asked for players again right after two or more joined, in Handheld: the line above the buttons and Switch to Docked, which runs docked */
    public void again(Runnable docked) {
        Context c = getContext();
        if (againRow.getChildCount() > 1) againRow.removeViewAt(1);
        againRow.addView(pill(c, null, "Switch to Docked", true, v -> {
            docked.run();
            againText.setText("Docked now.");
            againRow.removeView(v);
        }));
        againRow.setVisibility(VISIBLE);
    }

    /** The host's state (raw: its text) and whether the on-screen controls may take player 1 (the device has no controls of its own); nothing when neither changed */
    public void update(JoinState s, String raw, boolean touchOffered) {
        if (s == null || (raw + touchOffered).equals(shown)) return;
        shown = raw + touchOffered;
        this.touchOffered = touchOffered;
        Context c = getContext();
        sub.setText(s.wants(game));
        how.setText(s.how());
        boolean can = s.canEnd;
        String missing = s.missing();
        cont.setEnabled(can);
        cont.setText(can || missing == null ? "Continue" : missing);
        cont.setBackground(Look.round(can ? Look.YELLOW : Look.CHIP, Look.dp(c, 999)));
        cont.setTextColor(can ? Look.ON_YELLOW : Look.QUIET);
        cont.setCompoundDrawablesRelative(can ? glyph(c, "A", true) : null, null, null, null);

        int cols = Math.min(s.slots.size(), phone() && portrait() ? 2 : 4);
        if (cols != columns || cards.getChildCount() == 0 || count() != s.slots.size()) build(c, s.slots.size(), cols);
        breathing.clear();
        for (int i = 0; i < s.slots.size(); i++) fill(c, (LinearLayout) card(i), s, i);
        animate(c);
    }

    @Override protected void onMeasure(int w, int h) {
        int max = Look.dp(getContext(), MAX_DP), avail = MeasureSpec.getSize(w);
        LayoutParams lp = (LayoutParams) sheet.getLayoutParams();
        int side = Math.max(lp.topMargin, (avail - max) / 2);   // no wider than MAX_DP on a tablet
        if (lp.leftMargin != side) { lp.leftMargin = lp.rightMargin = side; sheet.setLayoutParams(lp); }
        super.onMeasure(w, h);
    }

    @Override protected void onDetachedFromWindow() {
        if (breathe != null) breathe.cancel();
        super.onDetachedFromWindow();
    }

    private boolean phone() { return getResources().getConfiguration().smallestScreenWidthDp < 600; }
    private boolean portrait() { return getResources().getConfiguration().orientation == android.content.res.Configuration.ORIENTATION_PORTRAIT; }

    private int count() { int n = 0; for (int r = 0; r < cards.getChildCount(); r++) n += ((ViewGroup) cards.getChildAt(r)).getChildCount(); return n; }

    private View card(int i) { return ((ViewGroup) cards.getChildAt(i / columns)).getChildAt(i % columns); }

    private void build(Context c, int n, int cols) {
        columns = cols;
        cards.removeAllViews();
        for (int i = 0; i < n; i += cols) {
            LinearLayout row = new LinearLayout(c);
            for (int j = i; j < Math.min(n, i + cols); j++) {
                LinearLayout card = new LinearLayout(c);
                card.setOrientation(LinearLayout.VERTICAL);
                card.setGravity(Gravity.CENTER_HORIZONTAL);
                card.setPadding(Look.dp(c, 10), Look.dp(c, 10), Look.dp(c, 10), Look.dp(c, 10));
                card.setFocusable(false);
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
                lp.setMargins(Look.dp(c, 5), Look.dp(c, 5), Look.dp(c, 5), Look.dp(c, 5));
                row.addView(card, lp);
            }
            for (int j = n; j < i + cols; j++) row.addView(new View(c), new LinearLayout.LayoutParams(0, 1, 1));   // a short last row keeps the card width
            cards.addView(row, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        }
    }

    private void fill(Context c, LinearLayout card, JoinState s, int i) {
        JoinState.Slot slot = s.slots.get(i);
        card.removeAllViews();
        boolean joined = slot.joined();
        GradientDrawable bg = new GradientDrawable();
        bg.setCornerRadius(Look.dp(c, 16));
        int line = slot.colour != 0 ? slot.colour : joined ? Look.TAN : EMPTY_LINE;
        bg.setColor(joined ? Look.ROW : 0);
        if (joined) bg.setStroke(Look.dp(c, 2), line);
        else bg.setStroke(Look.dp(c, 2), line, Look.dp(c, 6), Look.dp(c, 4));
        card.setBackground(bg);

        LinearLayout top = new LinearLayout(c);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.addView(text(c, "Player " + slot.player, 13, joined ? Look.TEXT : Look.QUIET, true), new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        boolean[] on = JoinState.lights(slot.player);
        for (int k = 0; k < 4; k++) {
            View l = new View(c);
            l.setBackground(Look.round(joined && on[k] ? Look.YELLOW : LIGHT_OFF, Look.dp(c, 2)));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(Look.dp(c, 9), Look.dp(c, 4));
            lp.leftMargin = Look.dp(c, 3);
            top.addView(l, lp);
        }
        card.addView(top, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        String name;
        boolean touch = slot.player == 1 && s.touchFree && touchOffered;   // Play with touch: player 1 open, or held by a taken-over controller
        if (joined) {
            PadKind k = slot.onScreen() ? PadKind.TOUCH : kind(slot.device, slot.name);
            card.addView(picture(c, k.art, Look.TEXT), pictureParams(c));
            name = slot.onScreen() ? "On-screen controls" : k == PadKind.HANDHELD ? deviceName() : slot.name.isEmpty() ? "Controller" : slot.name;
        } else if (touch) {
            card.addView(picture(c, PadKind.TOUCH.art, Look.QUIET), pictureParams(c));
            name = "On-screen controls";
        } else {
            LinearLayout keys = new LinearLayout(c);
            keys.setGravity(Gravity.CENTER);
            keys.addView(picture(c, "key_l", Look.YELLOW), new LinearLayout.LayoutParams(Look.dp(c, 44), Look.dp(c, 44)));
            keys.addView(picture(c, "key_r", Look.YELLOW), new LinearLayout.LayoutParams(Look.dp(c, 44), Look.dp(c, 44)));
            card.addView(keys, pictureParams(c));
            breathing.add(keys);
            name = JoinState.status(slot);
        }
        TextView n = text(c, name, 13, Look.TEXT, joined);
        n.setGravity(Gravity.CENTER);
        n.setSingleLine(true);
        n.setEllipsize(TextUtils.TruncateAt.END);
        card.addView(n, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        String tag = s.tag(i);
        if (joined) {
            TextView ready = text(c, JoinState.status(slot), 12, Look.TAN, false);
            ready.setCompoundDrawablesRelative(check(c), null, null, null);
            ready.setCompoundDrawablePadding(Look.dp(c, 6));
            card.addView(ready);
        }
        if (touch) {
            TextView t = pill(c, null, "Play with touch", !joined, v -> actions.touch());
            t.setGravity(Gravity.CENTER);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.topMargin = Look.dp(c, 4);
            card.addView(t, lp);
        } else if (tag != null) {
            card.addView(text(c, tag, 12, tag.equals("Needed") ? Look.YELLOW : Look.QUIET, false));
        }
        if (!slot.text.isEmpty()) {
            TextView g = text(c, slot.text, 12, Look.QUIET, false);
            g.setGravity(Gravity.CENTER);
            card.addView(g);
        }
        card.setContentDescription("Player " + slot.player + ", " + (joined ? name + ", ready" : (tag == null ? "" : tag.toLowerCase(java.util.Locale.ROOT) + ", ")
                + "open. Press L and R together on a controller to join") + (touch ? ", or play with touch" : "") + (slot.text.isEmpty() ? "" : ", " + slot.text));
    }

    private LinearLayout.LayoutParams pictureParams(Context c) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Look.dp(c, phone() ? 64 : 72));
        lp.topMargin = lp.bottomMargin = Look.dp(c, 4);
        return lp;
    }

    /** The calm breathing of the open places' L and R; still with Motion: Reduced */
    private void animate(Context c) {
        boolean move = !breathing.isEmpty() && !PeanutsPrefs.motionReduced(c);
        if (!move) {
            if (breathe != null) breathe.cancel();
            for (View v : breathing) v.setAlpha(1f);
            return;
        }
        if (breathe != null && breathe.isRunning()) return;
        breathe = ValueAnimator.ofFloat(0.5f, 1f);
        breathe.setDuration(1200);
        breathe.setRepeatMode(ValueAnimator.REVERSE);
        breathe.setRepeatCount(ValueAnimator.INFINITE);
        breathe.addUpdateListener(a -> { float f = (float) a.getAnimatedValue(); for (View v : breathing) v.setAlpha(f); });
        breathe.start();
    }

    private static PadKind kind(int device, String name) {
        InputDevice d = device >= 0 ? InputDevice.getDevice(device) : null;
        return d == null ? PadKind.GENERIC : PadKind.of(d.getVendorId(), d.getProductId(), d.getName(), d.isExternal());
    }

    /** This handheld's name for its own controls ("AYN Thor") */
    private static String deviceName() {
        String maker = Build.MANUFACTURER == null ? "" : Build.MANUFACTURER.trim(), model = Build.MODEL == null ? "" : Build.MODEL.trim();
        if (model.isEmpty()) return "This device";
        return maker.isEmpty() || model.toLowerCase(java.util.Locale.ROOT).startsWith(maker.toLowerCase(java.util.Locale.ROOT)) ? model : maker + " " + model;
    }

    private static ImageView picture(Context c, String art, int tint) {
        ImageView v = new ImageView(c);
        v.setScaleType(ImageView.ScaleType.FIT_CENTER);
        v.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        int id = c.getResources().getIdentifier("pad_" + art, "drawable", c.getPackageName());
        if (id != 0) {
            Drawable d = c.getDrawable(id).mutate();
            d.setTint(tint);
            v.setImageDrawable(d);
        }
        return v;
    }

    private static TextView text(Context c, String s, float sp, int colour, boolean bold) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(sp);
        t.setTextColor(colour);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }

    /** A pill button for touch (the controller's keys belong to the host while the window shows); glyph: the Switch button it stands for, or none */
    private static TextView pill(Context c, String glyph, String label, boolean primary, View.OnClickListener l) {
        TextView b = text(c, label, 13, primary ? Look.ON_YELLOW : Look.TEXT, primary);
        b.setGravity(Gravity.CENTER_VERTICAL);
        b.setMinHeight(Look.dp(c, 40));
        b.setPadding(Look.dp(c, glyph == null ? 16 : 8), 0, Look.dp(c, 16), 0);
        b.setBackground(Look.round(primary ? Look.YELLOW : Look.CHIP, Look.dp(c, 999)));
        if (glyph != null) {
            b.setCompoundDrawablesRelative(glyph(c, glyph, primary), null, null, null);
            b.setCompoundDrawablePadding(Look.dp(c, 8));
        }
        b.setFocusable(false);
        b.setClickable(true);
        b.setOnClickListener(l);
        return b;
    }

    /** A round key mark with the Switch button's letter */
    private static Drawable glyph(Context c, String letter, boolean onYellow) {
        int size = Look.dp(c, 22);
        android.graphics.Bitmap bm = android.graphics.Bitmap.createBitmap(size, size, android.graphics.Bitmap.Config.ARGB_8888);
        android.graphics.Canvas cv = new android.graphics.Canvas(bm);
        android.graphics.Paint p = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        p.setColor(onYellow ? Look.ON_YELLOW : Look.TEXT);
        cv.drawCircle(size / 2f, size / 2f, size / 2f, p);
        p.setColor(onYellow ? Look.YELLOW : Look.SHEET);
        p.setTypeface(Typeface.DEFAULT_BOLD);
        p.setTextSize(size * 0.55f);
        p.setTextAlign(android.graphics.Paint.Align.CENTER);
        android.graphics.Paint.FontMetrics fm = p.getFontMetrics();
        cv.drawText(letter, size / 2f, size / 2f - (fm.ascent + fm.descent) / 2f, p);
        Drawable d = new android.graphics.drawable.BitmapDrawable(c.getResources(), bm);
        d.setBounds(0, 0, size, size);
        return d;
    }

    /** The app's ready mark: a check in a round circle */
    private static Drawable check(Context c) {
        int size = Look.dp(c, 16);
        android.graphics.Bitmap bm = android.graphics.Bitmap.createBitmap(size, size, android.graphics.Bitmap.Config.ARGB_8888);
        android.graphics.Canvas cv = new android.graphics.Canvas(bm);
        android.graphics.Paint p = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        p.setColor(Look.TAN);
        cv.drawCircle(size / 2f, size / 2f, size / 2f, p);
        p.setColor(Look.ON_YELLOW);
        p.setStyle(android.graphics.Paint.Style.STROKE);
        p.setStrokeWidth(size * 0.12f);
        p.setStrokeCap(android.graphics.Paint.Cap.ROUND);
        p.setStrokeJoin(android.graphics.Paint.Join.ROUND);
        android.graphics.Path path = new android.graphics.Path();
        path.moveTo(size * 0.30f, size * 0.52f);
        path.lineTo(size * 0.44f, size * 0.66f);
        path.lineTo(size * 0.71f, size * 0.38f);
        cv.drawPath(path, p);
        Drawable d = new android.graphics.drawable.BitmapDrawable(c.getResources(), bm);
        d.setBounds(0, 0, size, size);
        return d;
    }
}
