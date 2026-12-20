package dev.peanuts.ui;

import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import dev.nxnative.android.R;

/**
 * Home's top right: one bar for all of its buttons (Find, Sort, View, Build all, the app's update, FAQ, Settings and the user playing now), a capsule in the
 * tint the separate squares had. Every button is an icon in a cell of one size, a thin line between two; a button with nothing to do is gone and leaves
 * neither a gap nor a line, as the bar draws its lines only between buttons that show (lines() gives the phone's dock the same). Each button is a focus stop of its own: a controller moves along the bar one
 * button at a time, and the one it reaches says its name under the bar for a moment (a finger's long press does the same). A button can carry a word beside
 * its icon: Find's words while it filters, the update's state.
 */
public final class HomeBar extends LinearLayout {
    /** A button's cell, the box its icon or face sits in, the line between two buttons and how far it stays from the bar's top and bottom, the bar's edge (dp) */
    public static final int CELL = 44, ICON = 32, LINE = 1, LINE_INSET = 12, EDGE = 4;

    public HomeBar(Context c) {
        super(c);
        setOrientation(HORIZONTAL);
        setGravity(Gravity.CENTER_VERTICAL);
        int e = PUi.dp(c, EDGE);
        setPadding(e, e, e, e);
        setBackground(ThemeParts.surface(c, ThemeParts.Part.PILL, PUi.col(c, R.color.bn_tint), PUi.dp(c, 999), 0, 0));
        lines(this, LINE_INSET - EDGE);
    }

    /** A thin line between every two buttons of row that show, inset from its top and bottom (dp); LinearLayout draws none at a gone child */
    static void lines(LinearLayout row, int insetDp) {
        Context c = row.getContext();
        GradientDrawable line = new GradientDrawable();   // the text's colour, faint: seen on the dark themes and on Paper alike
        line.setColor((PUi.col(c, R.color.bn_text) & 0x00FFFFFF) | 0x33000000);
        line.setSize(Math.max(1, PUi.dp(c, LINE)), 1);
        row.setDividerDrawable(line);
        row.setDividerPadding(PUi.dp(c, insetDp));
        row.setShowDividers(SHOW_DIVIDER_MIDDLE);
    }

    /** Every button's keys, also of one added later (Library: the D-pad's tick and edge, L and R for the tabs) */
    View.OnKeyListener keys;

    @Override public void onViewAdded(View child) {
        super.onViewAdded(child);
        if (keys != null) child.setOnKeyListener(keys);
    }

    /**
     * Left and right stay in the bar, one button at a time (a hidden one is skipped); at its ends the focus stays, as at Home's other ends (Haptics.focusKey's
     * edge). Up and down leave it as anywhere else
     */
    @Override public View focusSearch(View focused, int direction) {
        if ((direction == FOCUS_LEFT || direction == FOCUS_RIGHT) && focused != null && focused.getParent() == this) {
            int step = (direction == FOCUS_LEFT) == (getLayoutDirection() == LAYOUT_DIRECTION_LTR) ? -1 : 1;
            for (int i = indexOfChild(focused) + step; i >= 0 && i < getChildCount(); i += step) {
                View b = getChildAt(i);
                if (b.getVisibility() == VISIBLE && b.isFocusable()) return b;
            }
            return focused;
        }
        return super.focusSearch(focused, direction);
    }

    /** One of the bar's buttons: its icon or face (child 0) and a word beside it (child 1, gone until it has one) */
    public static final class Item extends LinearLayout {
        public final TextView word;
        /** What it is called, said under it for a moment when a controller reaches it or a finger holds it */
        public CharSequence name;

        Item(Context c, View content, CharSequence name, CharSequence description, View.OnClickListener l) {
            super(c);
            this.name = name;
            setOrientation(HORIZONTAL);
            setGravity(Gravity.CENTER);
            int side = PUi.dp(c, (CELL - ICON) / 2f);
            setPadding(side, 0, side, 0);
            setMinimumWidth(PUi.dp(c, CELL));
            setMinimumHeight(PUi.dp(c, CELL));
            setBackground(ThemeParts.pressable(c, ThemeParts.Part.BUTTON, Color.TRANSPARENT, PUi.dp(c, 14), 0, 0));
            setFocusable(true);
            setClickable(true);
            setContentDescription(description);
            setOnClickListener(l);
            setOnLongClickListener(v -> { say(v); return true; });   // View's own long press (choose a view) replaces this
            setOnFocusChangeListener((v, has) -> { if (has && !v.isInTouchMode()) say(v); });
            put(content);
            word = PUi.text(c, "", 13, R.color.bn_accent, 700);
            word.setSingleLine(true);
            word.setEllipsize(TextUtils.TruncateAt.END);
            word.setMaxWidth(PUi.dp(c, 120));
            word.setIncludeFontPadding(false);
            word.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
            word.setVisibility(GONE);
            LayoutParams wl = new LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            wl.setMarginStart(PUi.dp(c, 2));
            wl.setMarginEnd(PUi.dp(c, 6));
            addView(word, wl);
        }

        /** Its icon or face: v takes the place of the one before */
        public void content(View v) {
            removeViewAt(0);
            put(v);
        }

        private void put(View v) {
            v.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
            addView(v, 0, new LayoutParams(PUi.dp(getContext(), ICON), PUi.dp(getContext(), ICON)));
        }
    }

    /** An icon's button; key: a controller key's glyph on the icon's corner (Settings' X), or null */
    public static Item item(Context c, int iconRes, CharSequence name, CharSequence description, Drawable key, View.OnClickListener l) {
        ImageView i = new ImageView(c);
        i.setScaleType(ImageView.ScaleType.CENTER);
        i.setImageDrawable(keyed(c, PUi.icon(c, iconRes, R.color.bn_text), key));
        return new Item(c, i, name, description, l);
    }

    /** A button around content of its own (the user's face) */
    public static Item item(Context c, View content, CharSequence name, CharSequence description, View.OnClickListener l) {
        return new Item(c, content, name, description, l);
    }

    /** The icon in the middle of the icon's box, the key's glyph on its lower corner */
    private static Drawable keyed(Context c, Drawable icon, Drawable key) {
        if (key == null) return icon;
        int box = PUi.dp(c, ICON), w = icon.getIntrinsicWidth(), h = icon.getIntrinsicHeight();
        LayerDrawable d = new LayerDrawable(new Drawable[] {icon, key});
        d.setLayerInset(0, (box - w) / 2, (box - h) / 2, box - w - (box - w) / 2, box - h - (box - h) / 2);
        d.setLayerGravity(1, Gravity.BOTTOM | Gravity.END);
        return d;
    }

    /** The button's name under it for a moment, over Home's page (HomeDock.toast, which the View button's view name uses too) */
    private static void say(View v) {
        if (!(v instanceof Item)) return;
        for (ViewParent p = v.getParent(); p != null; p = p.getParent()) {
            if (!(p instanceof ScrollView)) continue;
            ViewParent f = p.getParent();
            if (f instanceof FrameLayout) HomeDock.toast((FrameLayout) f, v, ((Item) v).name, false);   // TalkBack reads the button's own description
            return;
        }
    }
}
