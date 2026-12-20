package dev.peanuts.ui;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.res.TypedArray;
import android.database.Cursor;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.AbsListView;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ListAdapter;
import android.widget.ListView;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;

import dev.nxnative.android.R;

import java.util.Map;
import java.util.WeakHashMap;
import java.util.function.IntConsumer;

/**
 * Every dialog of the app: one panel with the same spacing everywhere. A dialog is built as with Android's AlertDialog.Builder (title, message, a view, a list,
 * up to three buttons) and keeps every behaviour of it; this builder lays it out by fixed rules and makes it work with a controller.
 * <ul>
 * <li>One edge: the title, the text, the rows, a list's items and the buttons' words all start {@link #SIDE} in from the panel's edge.</li>
 * <li>The title at the top ({@link #TOP}), 20 sp, the theme's text colour, {@link #TITLE_GAP} above what follows.</li>
 * <li>The message and the dialog's own view are one column that scrolls (a short screen, the folded phone, landscape). A {@link Body} spaces its parts: a
 *     group of controls {@link #GROUP} from the next, a control {@link #LABEL} under its heading, a helper text {@link #NOTE} under what it explains.</li>
 * <li>The blocks a dialog is built from: {@link #tabs} (a segmented choice), {@link #slider} (its name with the value beside it, the track, the words under
 *     its two ends), {@link Body#note} (helper text), {@link #heading}, and rows (a check box or a switch, 48 dp high, added as one group).</li>
 * <li>The buttons in a row at the bottom right, {@link #BOTTOM} under the column, their words on the same edge as the title.</li>
 * </ul>
 * The panel itself is the theme's (Theme.Banana.Dialog: the card colour, round corners; a look of glass, PeanutsParts.Dialog); over the game the game's own
 * dialog theme, so only the spacing is this builder's there. The colours of the title and the text are the dialog theme's own text colours.
 * <p>
 * With a controller (the launcher's PadFocus): B cancels, the focus frame shows, a choice list shows its selection, a picked choice and a confirm button click
 * (Feel).
 */
public class Sheet extends AlertDialog.Builder {
    /** The spacing, in dp */
    public static final int SIDE = 24, TOP = 24, TITLE_GAP = 12, GROUP = 20, LABEL = 6, NOTE = 6, BOTTOM = 8, BOTTOM_ALONE = 24;

    private static final Map<AlertDialog, TextView[]> PARTS = new WeakHashMap<>();   // a dialog's title and message, for title() and message()

    private CharSequence title, message;
    private View view, content;
    private TextView[] laid;   // the title and the message as laid out, once create() ran
    private boolean list, buttons;
    private DialogInterface.OnKeyListener keys;

    public Sheet(Context c) { super(c); }

    public Sheet(Context c, int theme) { super(c, theme); }

    // ---- What the builder keeps for its own layout

    @Override public Sheet setTitle(CharSequence t) { title = t; return this; }
    @Override public Sheet setTitle(int res) { return setTitle(getContext().getText(res)); }
    @Override public Sheet setMessage(CharSequence m) { message = m; return this; }
    @Override public Sheet setMessage(int res) { return setMessage(getContext().getText(res)); }
    @Override public Sheet setView(View v) { view = v; return this; }
    @Override public Sheet setOnKeyListener(DialogInterface.OnKeyListener l) { keys = l; return this; }

    @Override public Sheet setPositiveButton(CharSequence s, DialogInterface.OnClickListener l) { buttons = true; super.setPositiveButton(s, Feel.confirm(l)); return this; }
    @Override public Sheet setPositiveButton(int res, DialogInterface.OnClickListener l) { return setPositiveButton(getContext().getText(res), l); }
    @Override public Sheet setNegativeButton(CharSequence s, DialogInterface.OnClickListener l) { buttons = true; super.setNegativeButton(s, l); return this; }
    @Override public Sheet setNegativeButton(int res, DialogInterface.OnClickListener l) { return setNegativeButton(getContext().getText(res), l); }
    @Override public Sheet setNeutralButton(CharSequence s, DialogInterface.OnClickListener l) { buttons = true; super.setNeutralButton(s, l); return this; }
    @Override public Sheet setNeutralButton(int res, DialogInterface.OnClickListener l) { return setNeutralButton(getContext().getText(res), l); }

    @Override public Sheet setItems(CharSequence[] items, DialogInterface.OnClickListener l) { list = true; super.setItems(items, l); return this; }
    @Override public Sheet setItems(int res, DialogInterface.OnClickListener l) { list = true; super.setItems(res, l); return this; }
    @Override public Sheet setAdapter(ListAdapter a, DialogInterface.OnClickListener l) { list = true; super.setAdapter(a, l); return this; }
    @Override public Sheet setCursor(Cursor c, DialogInterface.OnClickListener l, String label) { list = true; super.setCursor(c, l, label); return this; }
    @Override public Sheet setSingleChoiceItems(CharSequence[] items, int checked, DialogInterface.OnClickListener l) { list = true; super.setSingleChoiceItems(items, checked, l); return this; }
    @Override public Sheet setSingleChoiceItems(int res, int checked, DialogInterface.OnClickListener l) { list = true; super.setSingleChoiceItems(res, checked, l); return this; }
    @Override public Sheet setSingleChoiceItems(ListAdapter a, int checked, DialogInterface.OnClickListener l) { list = true; super.setSingleChoiceItems(a, checked, l); return this; }
    @Override public Sheet setSingleChoiceItems(Cursor c, int checked, String label, DialogInterface.OnClickListener l) { list = true; super.setSingleChoiceItems(c, checked, label, l); return this; }
    @Override public Sheet setMultiChoiceItems(CharSequence[] items, boolean[] checked, DialogInterface.OnMultiChoiceClickListener l) { list = true; super.setMultiChoiceItems(items, checked, l); return this; }
    @Override public Sheet setMultiChoiceItems(int res, boolean[] checked, DialogInterface.OnMultiChoiceClickListener l) { list = true; super.setMultiChoiceItems(res, checked, l); return this; }
    @Override public Sheet setMultiChoiceItems(Cursor c, String checked, String label, DialogInterface.OnMultiChoiceClickListener l) { list = true; super.setMultiChoiceItems(c, checked, label, l); return this; }

    // the rest returns this builder too, so a chain keeps going as a Sheet
    @Override public Sheet setCancelable(boolean on) { super.setCancelable(on); return this; }
    @Override public Sheet setOnCancelListener(DialogInterface.OnCancelListener l) { super.setOnCancelListener(l); return this; }
    @Override public Sheet setOnDismissListener(DialogInterface.OnDismissListener l) { super.setOnDismissListener(l); return this; }

    /**
     * The dialog, laid out: the title as the panel's own heading, the message and the view as one scrolling column, the buttons' row. Made at once (its
     * views exist), so getButton and getListView work before show
     */
    @Override public AlertDialog create() {
        Context c = getContext();
        boolean hasTitle = title != null && title.length() > 0;
        if (laid == null) {   // once: a builder made into a dialog again keeps the same views
            laid = new TextView[2];
            if (hasTitle) super.setCustomTitle(laid[0] = titleView(c, title, list));
            boolean scrolls = view instanceof ScrollView || view instanceof AbsListView;   // a view that scrolls itself is not put in a second scroll
            if (message != null && (list || scrolls)) super.setMessage(message);   // with a list Android shows the message alone, as it always did
            else if (message != null || view != null) {
                Body body = view instanceof Body && message == null ? (Body) view : new Body(c);
                if (message != null) laid[1] = body.text(message);
                if (view != null && view != body) body.group(view);
                view = body;
            }
            if (view != null) super.setView(content = scrolls ? padded(view, hasTitle) : scroll(c, (Body) view, hasTitle));
        }
        for (View v : new View[] {laid[0], content}) if (v != null && v.getParent() instanceof ViewGroup) ((ViewGroup) v.getParent()).removeView(v);
        AlertDialog d = super.create();
        if (hasTitle) d.setTitle(title);   // the window's title, for TalkBack; Android's own title view stays hidden under the custom one
        PARTS.put(d, laid);
        d.create();
        buttonRow(d);
        Feel.dialog(d);   // a choice picked in the list clicks
        DialogInterface.OnKeyListener own = keys;
        d.setOnKeyListener((di, k, e) -> {
            if (own != null && own.onKey(di, k, e)) return true;
            if (k != KeyEvent.KEYCODE_BUTTON_B) return false;
            if (e.getAction() == KeyEvent.ACTION_UP) d.onBackPressed();   // as Back: a dialog that is not cancelable stays
            return true;
        });
        return d;
    }

    @Override public AlertDialog show() {
        AlertDialog d = create();
        d.show();
        Window w = d.getWindow();
        if (w != null) dev.nxnative.android.PadFocus.watch(w);
        ListView l = d.getListView();
        if (l != null) l.setSelector(dev.nxnative.android.PadFocus.frame(d.getContext()));
        View f = d.getCurrentFocus();
        if (f != null && !f.isInTouchMode()) f.requestFocus();   // the frame shows on what the dialog focused first
        return d;
    }

    /** A dialog's title changes while it shows (a slider's value in it, a download that starts) */
    public static void title(AlertDialog d, CharSequence t) {
        TextView[] p = PARTS.get(d);
        if (p != null && p[0] != null) p[0].setText(t);
        d.setTitle(t);
    }

    /** A dialog's message changes while it shows */
    public static void message(AlertDialog d, CharSequence m) {
        TextView[] p = PARTS.get(d);
        if (p != null && p[1] != null) p[1].setText(m);
        else d.setMessage(m);
    }

    // ---- The panel's parts

    private static TextView titleView(Context c, CharSequence s, boolean list) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(20);
        t.setTypeface(PUi.face(700));
        t.setTextColor(attr(c, android.R.attr.textColorPrimary));
        t.setLineSpacing(0, 1.1f);
        t.setMaxLines(3);
        t.setEllipsize(TextUtils.TruncateAt.END);
        t.setAccessibilityHeading(true);
        t.setPadding(dp(c, SIDE), dp(c, TOP), dp(c, SIDE), dp(c, list ? TITLE_GAP / 2 : TITLE_GAP));   // a list's items bring their own room
        return t;
    }

    /** The column in a scroll: the panel's side edge on both sides, room under it for the buttons (or the panel's bottom when there are none) */
    private ScrollView scroll(Context c, Body body, boolean hasTitle) {
        ScrollView sv = new ScrollView(c);
        sv.setFillViewport(true);
        sv.setClipToPadding(false);
        body.setPadding(dp(c, SIDE), dp(c, hasTitle ? 4 : TOP), dp(c, SIDE), dp(c, buttons ? BOTTOM : BOTTOM_ALONE));
        sv.addView(body, new ScrollView.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return sv;
    }

    /** A view that scrolls itself: the same edges, inside it */
    private View padded(View v, boolean hasTitle) {
        Context c = v.getContext();
        v.setPadding(dp(c, SIDE), dp(c, hasTitle ? 4 : TOP), dp(c, SIDE), dp(c, buttons ? BOTTOM : BOTTOM_ALONE));
        if (v instanceof ViewGroup) ((ViewGroup) v).setClipToPadding(false);
        return v;
    }

    /** The buttons' row: their words on the title's edge, a little room above, the panel's room under them */
    private static void buttonRow(AlertDialog d) {
        Context c = d.getContext();
        Button any = null;
        for (int w : new int[] {AlertDialog.BUTTON_POSITIVE, AlertDialog.BUTTON_NEGATIVE, AlertDialog.BUTTON_NEUTRAL}) {
            Button b = d.getButton(w);
            if (b == null) continue;
            b.setMinHeight(dp(c, 48));
            b.setMinimumHeight(dp(c, 48));
            b.setPadding(dp(c, 8), 0, dp(c, 8), 0);
            if (b.getVisibility() == View.VISIBLE) any = b;
        }
        if (any != null && any.getParent() instanceof ViewGroup) ((ViewGroup) any.getParent()).setPadding(dp(c, SIDE - 8), dp(c, 4), dp(c, SIDE - 8), dp(c, 12));
        ListView l = d.getListView();
        if (l != null && any == null) { l.setPadding(0, 0, 0, dp(c, 12)); l.setClipToPadding(false); }
    }

    // ---- The blocks

    /**
     * A dialog's column: its parts top to bottom, each group of controls {@link #GROUP} from the next. A Body given to setView is the column itself (a message
     * goes first in it)
     */
    public static class Body extends LinearLayout {
        private View lastRow;

        public Body(Context c) {
            super(c);
            setOrientation(VERTICAL);
            setClipChildren(false);   // a slider's thumb reaches into the panel's side room
        }

        /** A group (a text, the tabs, a slider, a list of rows), {@link #GROUP} under the one before */
        public <V extends View> V group(V v) { return add(v, GROUP); }

        /** A control under its heading, {@link #LABEL} under it */
        public <V extends View> V under(V v) { return add(v, LABEL); }

        /** A paragraph of the dialog's text, as a group */
        public TextView text(CharSequence s) {
            TextView t = PUi.text(getContext(), s, 15, R.color.bn_text, 400);
            t.setTextColor(attr(getContext(), android.R.attr.textColorPrimary));
            return group(t);
        }

        /** A helper text: quieter and smaller, {@link #NOTE} under what it explains */
        public TextView note(CharSequence s) {
            TextView t = PUi.text(getContext(), s, 13, R.color.bn_text_2, 400);
            t.setTextColor(attr(getContext(), android.R.attr.textColorSecondary));
            return add(t, NOTE);
        }

        /**
         * A row of a list (a Setting row, a pressable line with an icon): rows follow each other without a gap, as one group. A row keeps its own inner room,
         * so it reaches that far into the panel's side room: its press covers the line, its icon and words stay on the panel's edge
         */
        public <V extends View> V row(V v) {
            boolean list = lastRow != null && getChildCount() > 0 && getChildAt(getChildCount() - 1) == lastRow;
            LinearLayout.LayoutParams lp = params(v);
            lp.leftMargin = -v.getPaddingLeft();
            lp.rightMargin = -v.getPaddingRight();
            lastRow = v;
            return add(v, list ? 0 : GROUP);
        }

        /** v with this gap (dp) above it, none for the first part */
        public <V extends View> V add(V v, int gapDp) {
            LinearLayout.LayoutParams lp = params(v);
            lp.topMargin = getChildCount() > 0 ? dp(getContext(), gapDp) : 0;
            addView(v, lp);
            return v;
        }

        private static LinearLayout.LayoutParams params(View v) {
            if (!(v.getLayoutParams() instanceof LinearLayout.LayoutParams)) v.setLayoutParams(PUi.fill());
            return (LinearLayout.LayoutParams) v.getLayoutParams();
        }
    }

    /** A heading inside a dialog, over the control it names */
    public static TextView heading(Context c, CharSequence s) {
        TextView t = PUi.text(c, s, 15, R.color.bn_text, 600);
        t.setTextColor(attr(c, android.R.attr.textColorPrimary));
        t.setAccessibilityHeading(true);
        return t;
    }

    /** A segmented choice (Landscape / Portrait), the app's own; pick(index) on a change */
    public static PUi.Segmented tabs(Context c, String[] labels, int selected, IntConsumer pick) { return new PUi.Segmented(c, labels, selected, pick); }

    /**
     * A slider over named steps: its name at the start and the step's name at the end of one line, the track under them, the words for its two ends (or null)
     * under the track's ends. label null: no line over the track (a dialog whose title says the step). onChange(index) at each step the user makes
     */
    public static Slider slider(Context c, CharSequence label, String[] names, int index, String left, String right, IntConsumer onChange) {
        return new Slider(c, label, names, index, left, right, onChange);
    }

    public static final class Slider extends LinearLayout {
        public final TextView name, value;
        public final SeekBar bar;
        private final String[] names;

        Slider(Context c, CharSequence label, String[] names, int index, String left, String right, IntConsumer onChange) {
            super(c);
            this.names = names;
            setOrientation(VERTICAL);
            setClipChildren(false);   // the thumb reaches past the track's ends
            LinearLayout top = PUi.row(c);
            name = heading(c, label == null ? "" : label);
            value = PUi.text(c, names[index], 15, R.color.bn_accent, 700);
            value.setTextColor(attr(c, android.R.attr.colorAccent));
            value.setGravity(Gravity.END);
            top.addView(name, PUi.weight());
            top.addView(value, PUi.wrap());
            top.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);   // the bar says its name and its step
            if (label != null) addView(top, PUi.fill());
            bar = new SeekBar(c);
            bar.setMax(names.length - 1);
            bar.setProgress(index);
            if (label != null) bar.setContentDescription(label);
            bar.setStateDescription(names[index]);
            bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                @Override public void onProgressChanged(SeekBar b, int v, boolean user) { set(v); if (user) onChange.accept(v); }
                @Override public void onStartTrackingTouch(SeekBar b) {}
                @Override public void onStopTrackingTouch(SeekBar b) {}
            });
            // the track's ends on the text's edges: the thumb's room, which the bar keeps as padding, goes outside them
            LinearLayout.LayoutParams lp = PUi.fill();
            lp.leftMargin = -bar.getPaddingLeft();
            lp.rightMargin = -bar.getPaddingRight();
            lp.topMargin = label == null ? 0 : dp(c, LABEL);
            addView(bar, lp);
            if (left != null || right != null) {
                LinearLayout ends = PUi.row(c);
                TextView l = PUi.text(c, left == null ? "" : left, 13, R.color.bn_text_2, 400), r = PUi.text(c, right == null ? "" : right, 13, R.color.bn_text_2, 400);
                l.setTextColor(attr(c, android.R.attr.textColorSecondary));
                r.setTextColor(attr(c, android.R.attr.textColorSecondary));
                r.setGravity(Gravity.END);
                ends.addView(l, PUi.weight());
                ends.addView(r, PUi.weight());
                ends.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);   // the bar says its step
                LinearLayout.LayoutParams el = PUi.fill();
                el.topMargin = dp(c, 2);
                addView(ends, el);
            }
        }

        /** Shows this step (the bar and the value), without telling onChange */
        public void set(int index) {
            if (bar.getProgress() != index) bar.setProgress(index);
            value.setText(names[index]);
            bar.setStateDescription(names[index]);
        }
    }

    // ---- Helpers

    static int dp(Context c, float v) { return PUi.dp(c, v); }

    /** A colour of the dialog's theme (its text colours, its accent) */
    static int attr(Context c, int attr) {
        TypedArray a = c.obtainStyledAttributes(new int[] {attr});
        try { return a.getColor(0, 0xFF808080); } finally { a.recycle(); }
    }
}
