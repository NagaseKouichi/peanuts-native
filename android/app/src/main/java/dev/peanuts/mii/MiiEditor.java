package dev.peanuts.mii;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Rect;
import android.os.Bundle;
import android.text.InputFilter;
import android.util.LruCache;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.GridLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;
import android.widget.Toast;

import java.io.IOException;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Random;

import dev.nxnative.android.R;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.PUi;
import dev.peanuts.ui.UiPort;
import dev.peanuts.users.Bottom;

/**
 * The Mii editor, a part any page opens for a result: {@link #edit} with a Mii's create ID (or null for a new one), and {@link #result} gives the create ID of
 * the Mii that was saved, or null when the player went back without saving. The profile picture opens it ("New Mii", "Edit this Mii"), the Mii list does, and
 * later a game asking for a Mii can. Every screen gets the same panel, all of it on the screen with the D-pad: the parts' tabs, a switch between the part's
 * Style, Colour and Size and place, and that view. The live Mii (MiiView) sits above the panel on a screen held upright, beside it on a wide one, and on the
 * device's second screen when it has one (the Thor's bottom screen: big, turned by touch, the part dragged into place there). Random and Undo are in the
 * header, Done saves.
 */
public final class MiiEditor extends Activity {
    public static final String EXTRA_MII = "dev.peanuts.mii";

    /** Opens the editor on Mii id (its create ID, 32 hex digits), or on a new Mii when id is null; not for a new one while there are 100 already */
    public static void edit(Activity a, int request, String id) {
        if (id == null && MiiStore.load(a.getFilesDir()).size() >= MiiStore.MAX_MIIS) {   // Done could not save it: say so before the player makes one
            dev.peanuts.ui.Toasts.makeText(a, "There are already " + MiiStore.MAX_MIIS + " Miis. Delete one first.", Toast.LENGTH_LONG).show();
            return;
        }
        a.startActivityForResult(new Intent(a, MiiEditor.class).putExtra(EXTRA_MII, id), request);
    }

    /** The saved Mii's create ID from the editor's result, or null when it was left without saving */
    public static String result(int resultCode, Intent data) { return resultCode == RESULT_OK && data != null ? data.getStringExtra(EXTRA_MII) : null; }

    // ---- What each tab edits ----

    /** A group of tiles: the field it picks, its count, its label (null when the tab has one group) and how big the face is in its pictures */
    static final class Group {
        final String field, label; final int count; final float zoom;
        Group(String field, int count, String label, float zoom) { this.field = field; this.count = count; this.label = label; this.zoom = zoom; }
    }

    /** A tab: its groups; its colour (a field of the common colours, the skin colours or the favourite colours); the fields placed across and down, and the
     *  ones changed by steps (size, shape, turn) */
    static final class Tab {
        final String name; final Group[] groups; final String color; final int palette; final String across, down; final String[][] steps;
        Tab(String name, Group[] groups, String color, int palette, String across, String down, String[][] steps) {
            this.name = name; this.groups = groups; this.color = color; this.palette = palette; this.across = across; this.down = down; this.steps = steps;
        }
    }

    static final int COMMON = 0, SKIN = 1, FAVORITE = 2;
    static final Tab[] TABS = {
        new Tab("Hair", new Group[] {new Group("hair_type", 132, null, 0.95f)}, "hair_color", COMMON, null, null, new String[0][]),
        new Tab("Eyes", new Group[] {new Group("eye_type", 60, null, 2.1f)}, "eye_color", COMMON, "eye_x", "eye_y",
                new String[][] {{"eye_scale", "Size", "Smaller", "Bigger"}, {"eye_aspect", "Shape", "Rounder", "Taller"}, {"eye_rotate", "Turn", "Less", "More"}}),
        new Tab("Mouth", new Group[] {new Group("mouth_type", 36, null, 2.1f)}, "mouth_color", COMMON, null, "mouth_y",
                new String[][] {{"mouth_scale", "Size", "Smaller", "Bigger"}, {"mouth_aspect", "Shape", "Flatter", "Taller"}}),
        new Tab("Brows", new Group[] {new Group("eyebrow_type", 24, null, 2.1f)}, "eyebrow_color", COMMON, "eyebrow_x", "eyebrow_y",
                new String[][] {{"eyebrow_scale", "Size", "Smaller", "Bigger"}, {"eyebrow_aspect", "Shape", "Flatter", "Taller"}, {"eyebrow_rotate", "Turn", "Less", "More"}}),
        new Tab("Nose", new Group[] {new Group("nose_type", 18, null, 2.1f)}, null, COMMON, null, "nose_y", new String[][] {{"nose_scale", "Size", "Smaller", "Bigger"}}),
        new Tab("Face", new Group[] {new Group("faceline_type", 12, "Shape", 1.35f), new Group("faceline_wrinkle", 12, "Wrinkles", 1.6f), new Group("faceline_make", 12, "Make-up", 1.6f)},
                "faceline_color", SKIN, null, null, new String[0][]),
        new Tab("Extras", new Group[] {new Group("glass_type", 20, "Glasses", 1.6f), new Group("beard_type", 6, "Beard", 1.4f), new Group("mustache_type", 6, "Mustache", 1.8f),
                new Group("mole_type", 2, "Mole", 1.8f)}, null, COMMON, null, null, new String[0][]),
        new Tab("Body", new Group[0], "favorite_color", FAVORITE, null, null, new String[0][]),
    };
    /** In Extras, what the chosen group's colour, placement and steps are */
    private static final Map<String, String[]> EXTRA_FIELDS = new LinkedHashMap<>();
    static {
        EXTRA_FIELDS.put("glass_type", new String[] {"glass_color", null, "glass_y", "glass_scale"});
        EXTRA_FIELDS.put("beard_type", new String[] {"beard_color", null, null, null});
        EXTRA_FIELDS.put("mustache_type", new String[] {"beard_color", null, "mustache_y", "mustache_scale"});
        EXTRA_FIELDS.put("mole_type", new String[] {null, "mole_x", "mole_y", "mole_scale"});
    }
    /** The views of a part, under the tabs */
    static final String STYLE = "Style", COLOUR = "Colour", PLACE = "Size and place";

    // ---- State ----
    private List<MiiStore.Mii> all;
    private MiiStore.Mii m;
    private int index = -1;
    private byte[] original;
    private final ArrayDeque<Map<String, Integer>> undo = new ArrayDeque<>();
    private int tab, view;   // the part, and its view (views())
    private String group;   // Face and Extras: the group last picked from
    private boolean more;   // all 100 colours shown, not only the classic ones
    private final Random rng = new Random();
    private final LruCache<String, Bitmap> tiles = new LruCache<>(48 * 1024 * 1024) { @Override protected int sizeOf(String k, Bitmap b) { return b.getByteCount(); } };

    private static final int UPRIGHT = 0, WIDE = 1, TWO = 2;   // the Mii above the panel, beside it, or on the second screen
    private int mode;
    private boolean oneScreen;   // the second screen could not take the Mii: one screen's layout from then on
    private boolean started;     // between onStart and onStop: Bottom draws on this screen before it starts
    private FrameLayout frame, content;
    private Bottom bottom;
    private MiiView preview;
    private LinearLayout panel, switches;
    private View tabRow, chooser, undoButton;
    private TextView countLine;
    private PUi.Setting nameRow;
    private boolean parts;
    /** What marks itself picked after a change: a tile's ring, or a colour (its rgb) */
    private static final class Pick {
        final View v; final String field; final int value, rgb;
        Pick(View v, String field, int value, int rgb) { this.v = v; this.field = field; this.value = value; this.rgb = rgb; }
    }
    private final List<Pick> picks = new ArrayList<>();
    private final List<Runnable> values = new ArrayList<>();   // the steps' "5 of 8", shown again after a change

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        parts = MiiGl.available(this);
        all = MiiStore.load(getFilesDir());
        String id = getIntent().getStringExtra(EXTRA_MII);
        for (int i = 0; id != null && i < all.size(); i++) if (MiiStore.hex(all.get(i).createId).equals(id)) index = i;
        m = index >= 0 ? all.get(index).copy(all.get(index).name) : MiiStore.fromDefault(0, "Mii " + (all.size() + 1));
        if (index >= 0) keepId(m, all.get(index));
        original = MiiStore.charInfo(m);
        restore(saved);
        dev.nxnative.android.PadFocus.watch(getWindow());   // a controller's focus frame, as on Home and in Settings
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(PUi.col(this, R.color.bn_bg));
        frame = new FrameLayout(this);
        root.addView(frame, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        FrameLayout inline = new FrameLayout(this);   // Bottom's place on one screen, kept empty: the Mii is in the page there
        root.addView(inline, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        setContentView(root);
        bottom = new Bottom(this, inline);
        build();
    }

    /** A copy keeps its create ID: the edited Mii stays the same Mii for games and pictures */
    private static void keepId(MiiStore.Mii copy, MiiStore.Mii from) { System.arraycopy(from.createId, 0, copy.createId, 0, 16); }

    // ---- Built again by Android ----
    // The device turned, dark mode switched or the app's process ended in the background: the edits, Undo, the part and its view come back as they were

    @Override protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        out.putByteArray("mii", MiiEditState.mii(m));
        out.putByteArray("original", original);
        out.putByteArray("undo", MiiEditState.undo(undo));
        out.putInt("tab", tab);
        out.putInt("view", view);
        out.putString("group", group);
        out.putBoolean("more", more);
    }

    private void restore(Bundle saved) {
        MiiStore.Mii kept = saved != null ? MiiEditState.mii(saved.getByteArray("mii")) : null;
        if (kept == null) return;
        m = kept;
        byte[] o = saved.getByteArray("original");
        if (o != null && o.length == MiiStore.CHARINFO) original = o;
        undo.clear();
        undo.addAll(MiiEditState.undo(saved.getByteArray("undo")));   // newest first, as push keeps them
        tab = Math.max(0, Math.min(TABS.length - 1, saved.getInt("tab")));
        view = saved.getInt("view");
        group = saved.getString("group");
        more = saved.getBoolean("more");
    }

    @Override protected void onStart() { super.onStart(); started = true; bottom.start(); }
    @Override protected void onStop() { started = false; bottom.stop(); super.onStop(); }

    // ---- The page ----

    private int dp(float v) { return PUi.dp(this, v); }

    /** The stage's width beside the panel on a wide screen */
    private int stageDp() { return Math.max(220, Math.min(420, getResources().getConfiguration().screenWidthDp * 38 / 100)); }

    private void build() {
        Configuration cf = getResources().getConfiguration();
        mode = !oneScreen && Bottom.onSecondScreen(this) ? TWO : cf.screenHeightDp >= cf.screenWidthDp ? UPRIGHT : WIDE;
        frame.removeAllViews();
        preview = null;
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setPadding(dp(16), dp(12), dp(16), dp(8));
        frame.addView(page, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        LinearLayout head = PUi.header(this, PUi.back(this, v -> leave()), index >= 0 ? "Edit " + m.name : "New Mii", null);
        // Random, Undo and Done as icons (a die, an arrow turning back, a check), so the title keeps its room on a phone; the controller's Y and X do the same
        head.addView(headIcon("random", "Random", PUi.Kind.TONAL, Feel.button(v -> random())), square(8));
        undoButton = headIcon("undo", "Undo", PUi.Kind.TONAL, Feel.button(v -> undo()));
        undoState();
        head.addView(undoButton, square(8));
        if (index >= 0) head.addView(headIcon("more", "Save as a copy or delete", PUi.Kind.TONAL, Feel.button(v -> more())), square(8));   // a saved Mii: its copy and Delete, which the Miis list does not show any more
        head.addView(headIcon("check", "Done", PUi.Kind.PRIMARY, Feel.heavy(v -> done())), square(8));
        page.addView(head);
        LinearLayout body = new LinearLayout(this);
        body.setOrientation(mode == WIDE ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        page.addView(body, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        if (mode == UPRIGHT) body.addView(stage(this), new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(Math.max(150, Math.min(320, cf.screenHeightDp * 26 / 100)))));
        if (mode == WIDE) body.addView(stage(this), new LinearLayout.LayoutParams(dp(stageDp()), ViewGroup.LayoutParams.MATCH_PARENT));
        panel = new LinearLayout(this) {
            /**
             * Up from the views' switch goes to the current tab, down from the tabs to the chosen view (Android's search took the nearest, another tab or a
             * colour); left and right stay in their row (the tabs, the switch, the view): at a row's end the search took Done or Back, and A saved
             */
            @Override public View focusSearch(View focused, int direction) {
                View seg = switches.getChildCount() > 0 ? switches.getChildAt(0) : null;
                if (direction == View.FOCUS_UP && seg != null && within(focused, seg)) return tabAt(tab);
                if (direction == View.FOCUS_DOWN && seg != null && within(focused, tabRow)) {
                    ArrayList<View> items = items(seg);
                    if (!items.isEmpty()) return items.get(Math.min(view, items.size() - 1));
                }
                View next = super.focusSearch(focused, direction);
                if (direction != View.FOCUS_LEFT && direction != View.FOCUS_RIGHT) return next;
                for (View row : new View[] {tabRow, switches, content}) if (within(focused, row)) return next != null && within(next, row) ? next : focused;
                return next;
            }
        };
        panel.setOrientation(LinearLayout.VERTICAL);
        LinearLayout.LayoutParams lp = mode == WIDE ? new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1) : new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1);
        if (mode == WIDE) lp.leftMargin = dp(14); else if (mode == UPRIGHT) lp.topMargin = dp(8);
        body.addView(panel, lp);
        tabRow = tabs();
        panel.addView(tabRow);
        switches = null;
        switches(false);
        content = new FrameLayout(this);
        panel.addView(content, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        countLine = PUi.small(this, "");
        panel.addView(countLine);
        content(true);
        bottom.set(mode == TWO ? this::secondScreen : null);
        showTab();
        Feel.page(page, 1);
    }

    /** The live Mii on its rounded tint, turned by touch or the right stick; a note in its place while the firmware's parts are missing */
    private View stage(Context c) {
        FrameLayout stage = new FrameLayout(c);
        stage.setBackground(PUi.round(PUi.col(c, R.color.bn_tint), PUi.dp(c, 18), 0, 0));
        stage.setClipToOutline(true);
        if (parts) {
            preview = new MiiView(c);
            stage.addView(preview, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
            preview.show(m);
        } else {
            TextView t = PUi.small(c, "Your firmware's Mii parts are missing, so there is no picture. Add your firmware under Console in Settings to see your Mii here.");
            t.setGravity(Gravity.CENTER);
            int p = PUi.dp(c, 16);
            t.setPadding(p, p, p, p);
            stage.addView(t, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }
        return stage;
    }

    /** The second screen (the Thor's bottom one): the Mii big, and in Size and place the pad that drags the part under it */
    private View secondScreen(Context c) {
        if (c == this) {   // on this screen: before the start, or the second screen went away or refused its window
            if (started) { oneScreen = true; frame.post(this::build); }
            return new View(c);
        }
        LinearLayout col = new LinearLayout(c);
        col.setOrientation(LinearLayout.VERTICAL);
        int p = PUi.dp(c, 16);
        col.setPadding(p, p, p, p);
        col.addView(stage(c), new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        String[] f = current().equals(PLACE) ? placed() : null;
        if (f != null && (f[0] != null || f[1] != null))
            PUi.add(col, pad(c, f[0], f[1]), 12, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(c, 130)));
        TextView hint = PUi.small(c, f != null ? "Drag on the pad to move the part. The steps are on the top screen." : "Drag the Mii to turn it.");
        hint.setGravity(Gravity.CENTER);
        PUi.add(col, hint, 10);
        return col;
    }

    /** A square icon button of the page's header with a Peanuts icon (dark on the yellow of Done) */
    private View headIcon(String icon, String label, PUi.Kind kind, View.OnClickListener l) {
        ImageView b = PUi.iconButton(this, R.drawable.ic_more, label, kind, l);
        android.graphics.drawable.Drawable d = dev.peanuts.ui.Icons.get(this, icon, kind == PUi.Kind.PRIMARY ? dev.peanuts.ui.Icons.Ink.ON_BANANA : dev.peanuts.ui.Icons.Ink.NORMAL);
        if (d != null) b.setImageDrawable(d);
        b.setTooltipText(label);
        return b;
    }

    /** Undo shows faded and does nothing while there is nothing to take back */
    private void undoState() {
        if (undoButton == null) return;
        undoButton.setEnabled(!undo.isEmpty());
        undoButton.setAlpha(undo.isEmpty() ? 0.4f : 1f);
    }

    private LinearLayout.LayoutParams square(int gapDp) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(44), dp(44));
        lp.leftMargin = dp(gapDp);
        return lp;
    }

    // ---- Tabs, views, and the focus between them ----

    /** The parts' tabs, the current one marked */
    private View tabs() {
        String[] names = new String[TABS.length];
        for (int i = 0; i < names.length; i++) names[i] = TABS[i].name;
        return UiPort.tabs(this, names, tab, this::pickTab);
    }

    private View tabAt(int k) {
        ArrayList<View> f = items(tabRow);
        return k < f.size() ? f.get(k) : tabRow;
    }

    /** A row's focusable items in order, in touch mode too (Android's list in touch mode holds only those focusable by touch: none here) */
    private static ArrayList<View> items(View row) {
        ArrayList<View> f = new ArrayList<>();
        row.addFocusables(f, View.FOCUS_FORWARD, View.FOCUSABLES_ALL);
        return f;
    }

    /** The current tab scrolled into the row's view with a bit of its neighbours (the row scrolls sideways on a phone), once the new row is laid out */
    private void showTab() {
        View t = tabAt(tab);
        t.getViewTreeObserver().addOnGlobalLayoutListener(new android.view.ViewTreeObserver.OnGlobalLayoutListener() {
            @Override public void onGlobalLayout() {
                t.getViewTreeObserver().removeOnGlobalLayoutListener(this);
                t.requestRectangleOnScreen(new Rect(-dp(40), 0, t.getWidth() + dp(40), t.getHeight()), true);
            }
        });
    }

    private static boolean within(View v, View parent) {
        for (View p = v; p != null; p = p.getParent() instanceof View ? (View) p.getParent() : null) if (p == parent) return true;
        return false;
    }

    /**
     * Another part (a tab, or L1 and R1 from anywhere): its tabs, its views and the first view. The focus stays in the row it was in: on the tab, the views'
     * switch, or the picked style. Each new row is in place before the old one goes, so the focus never falls back to the top of the page
     */
    private void pickTab(int k) {
        View f = getCurrentFocus();
        boolean onTabs = within(f, tabRow), onSwitch = within(f, switches), inContent = within(f, content);
        tab = k; group = null; more = false; view = 0;
        View old = tabRow;
        tabRow = tabs();
        panel.addView(tabRow, 0);
        if (onTabs) tabAt(k).requestFocus();
        panel.removeView(old);
        switches(onSwitch);
        content(inContent || onSwitch && switches.getChildCount() == 0);   // Body has no switch: its first colour then
        if (mode == TWO) bottom.refresh();
        showTab();
    }

    /** The views of the current part (Body has one, without a switch) */
    private String[] views() {
        Tab t = TABS[tab];
        if (t.groups.length == 0) return new String[0];
        boolean extras = t.name.equals("Extras");
        List<String> v = new ArrayList<>();
        v.add(STYLE);
        if (extras || t.color != null) v.add(COLOUR);
        if (extras || t.across != null || t.down != null || t.steps.length > 0) v.add(PLACE);
        return v.toArray(new String[0]);
    }

    private String current() {
        String[] v = views();
        return v.length == 0 ? "Body" : v[Math.max(0, Math.min(v.length - 1, view))];
    }

    /** The band under the tabs: the switch between the part's views, then in Extras' Colour and Size and place which part of it they are for */
    private void switches(boolean focus) {
        LinearLayout s = new LinearLayout(this);
        s.setOrientation(LinearLayout.VERTICAL);
        String[] v = views();
        View seg = v.length > 1 ? UiPort.segmented(this, v, Math.min(view, v.length - 1), k -> {
            view = k;
            chooser();
            content(false);
            if (mode == TWO) bottom.refresh();
        }) : null;
        if (seg != null) PUi.add(s, seg, 8);
        LinearLayout old = switches;
        switches = s;
        panel.addView(s, panel.indexOfChild(tabRow) + 1);
        chooser();
        if (focus && seg != null) {
            ArrayList<View> f = items(seg);
            if (!f.isEmpty()) f.get(Math.min(view, f.size() - 1)).requestFocus();
        }
        if (old != null) panel.removeView(old);
    }

    /** Extras: which of its parts Colour (the glasses, or beard and mustache, which share one) and Size and place (glasses, mustache, mole) are for */
    private void chooser() {
        if (chooser != null) { switches.removeView(chooser); chooser = null; }
        String v = current();
        if (!TABS[tab].name.equals("Extras") || v.equals(STYLE)) return;
        boolean colour = v.equals(COLOUR);
        String[] labels = colour ? new String[] {"Glasses", "Beard and mustache"} : new String[] {"Glasses", "Mustache", "Mole"};
        String[] fields = colour ? new String[] {"glass_type", "beard_type"} : new String[] {"glass_type", "mustache_type", "mole_type"};
        String g = currentGroup().field;
        int sel = g.equals("glass_type") ? 0 : colour ? (g.equals("mole_type") ? 0 : 1) : g.equals("mole_type") ? 2 : 1;   // a part without this view: the nearest that has it
        group = fields[sel];
        chooser = UiPort.segmented(this, labels, sel, k -> {
            group = fields[k];
            content(false);
            if (mode == TWO) bottom.refresh();
        });
        PUi.add(switches, chooser, 8);
    }

    private Group currentGroup() {
        Tab t = TABS[tab];
        if (group != null) for (Group g : t.groups) if (g.field.equals(group)) return g;
        return t.groups[0];
    }

    /** What Size and place moves: the field across, the one down, and the steps (Extras: those of its chosen part) */
    private String[] placed() {
        Tab t = TABS[tab];
        if (!t.name.equals("Extras")) return new String[] {t.across, t.down};
        String[] x = EXTRA_FIELDS.get(currentGroup().field);
        return new String[] {x[1], x[2]};
    }

    private String[][] steps() {
        Tab t = TABS[tab];
        if (!t.name.equals("Extras")) return t.steps;
        String[] x = EXTRA_FIELDS.get(currentGroup().field);
        return x[3] != null ? new String[][] {{x[3], "Size", "Smaller", "Bigger"}} : new String[0][];
    }

    /**
     * The current view, made anew (another view, part, Undo, Random). When the focus was in the old one (or focus asks for it) the picked item takes it,
     * before the old view goes
     */
    private void content(boolean focus) {
        boolean had = focus || content.hasFocus();
        picks.clear();
        values.clear();
        ScrollView sv = new ScrollView(this);
        sv.setFillViewport(true);
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(0, dp(8), 0, dp(8));
        sv.addView(col);
        String v = current();
        View first = v.equals("Body") ? body(col) : v.equals(STYLE) ? style(col) : v.equals(COLOUR) ? colours(col) : place(col);
        View old = content.getChildCount() > 0 ? content.getChildAt(0) : null;
        content.addView(sv, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        if (first != null) first.setFocusedByDefault(true);   // the first D-pad press after touch lands on the picked item
        if (had && first != null) first.requestFocus();
        if (old != null) content.removeView(old);
        count();
    }

    private void count() {
        if (countLine == null) return;
        boolean style = current().equals(STYLE);
        countLine.setVisibility(style ? View.VISIBLE : View.GONE);
        if (!style) return;
        Group g = currentGroup();
        countLine.setText((g.label != null ? g.label : TABS[tab].name) + " " + (m.get(g.field) + 1) + " of " + g.count);
    }

    // ---- Style ----

    /** The part's styles as pictures of this Mii with each (Hair: the parting first); returns the picked one */
    private View style(LinearLayout col) {
        Tab t = TABS[tab];
        if (t.name.equals("Hair")) {
            LinearLayout card = PUi.add(col, PUi.listCard(this), 0);
            PUi.Setting flip = new PUi.Setting(this, "", "Part on the other side", null).toggle(this, m.get("hair_flip") != 0, (b, on) -> { Feel.toggled(b, on); change("hair_flip", on ? 1 : 0, true); });
            flip.view.setOnClickListener(v -> flip.toggle.toggle());
            dev.peanuts.users.UserFace.rowIcon(this, flip.view, "flip");
            card.addView(flip.view);
        }
        View first = null;
        int cols = columns();
        for (Group g : t.groups) {
            if (g.label != null) col.addView(PUi.section(this, g.label), sectionLp());
            GridLayout grid = grid(cols);
            for (int k = 0; k < g.count; k++) {
                View tile = tile(g, k);
                grid.addView(tile, cell());
                if (m.get(g.field) == k && (group == null ? g == t.groups[0] : g.field.equals(group))) first = tile;
            }
            PUi.add(col, grid, t.name.equals("Hair") && g == t.groups[0] ? 10 : 0);
        }
        return first;
    }

    /** As many tiles a row as the panel has room for */
    private int columns() {
        int w = getResources().getConfiguration().screenWidthDp - 32 - (mode == WIDE ? stageDp() + 14 : 0);
        return Math.max(3, Math.min(8, w / 92));
    }

    private LinearLayout.LayoutParams sectionLp() { LinearLayout.LayoutParams lp = PUi.fill(); lp.topMargin = dp(8); return lp; }

    private GridLayout grid(int cols) {
        GridLayout g = new GridLayout(this);
        g.setColumnCount(cols);
        g.setUseDefaultMargins(false);
        return g;
    }

    private GridLayout.LayoutParams cell() {
        GridLayout.LayoutParams lp = new GridLayout.LayoutParams(GridLayout.spec(GridLayout.UNDEFINED), GridLayout.spec(GridLayout.UNDEFINED, 1f));
        lp.width = 0;
        lp.height = dp(72);   // fixed: the ring's full size would stretch a tile to the view's height when a part has few styles
        int h = dp(4);
        lp.setMargins(h, h, h, h);
        return lp;
    }

    /**
     * A part's tile: this Mii with that part, close on the face for small parts; its number while the firmware's parts are missing. The picked ring is a view
     * of its own over the picture (a hair or a shirt that reaches the edge does not cover it), so the controller's focus frame, the tile's foreground, never
     * takes its place
     */
    private View tile(Group g, int k) {
        FrameLayout f = new FrameLayout(this);
        f.setBackground(PUi.round(PUi.col(this, R.color.bn_card), dp(14), PUi.col(this, R.color.bn_card_stroke), dp(1)));
        f.setClipToOutline(true);
        f.setFocusable(true);
        f.setClickable(true);
        f.setContentDescription((g.label != null ? g.label : TABS[tab].name) + " " + (k + 1));
        f.setOnClickListener(Feel.row(v -> { group = g.field; change(g.field, k, true); count(); }));
        if (!parts) {
            TextView n = PUi.text(this, String.valueOf(k + 1), 15, R.color.bn_text_2, 600);
            n.setGravity(Gravity.CENTER);
            f.addView(n, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        } else {
            ImageView img = new ImageView(this);
            img.setScaleType(ImageView.ScaleType.CENTER_CROP);
            f.addView(img, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
            MiiStore.Mii v = m.copy(m.name);
            v.set(g.field, k);
            if (g.field.equals("mole_type") && k == 1) v.set("mole_scale", Math.max(4, v.get("mole_scale")));
            String key = g.field + ":" + k + ":" + java.util.Arrays.hashCode(MiiStore.charInfo(v));
            Bitmap b = tiles.get(key);
            if (b != null) img.setImageBitmap(b);
            else MiiGl.get(this).picture(v, dp(96), 0, g.zoom, bmp -> {
                if (bmp == null) return;
                tiles.put(key, bmp);
                img.setImageBitmap(bmp);
                Feel.appeared(img);
            });
        }
        View ring = new View(this);
        ring.setBackground(PUi.round(0, dp(14), PUi.col(this, R.color.bn_banana), dp(2)));
        ring.setVisibility(m.get(g.field) == k ? View.VISIBLE : View.INVISIBLE);
        f.addView(ring, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        picks.add(new Pick(ring, g.field, k, 0));
        return f;
    }

    /** Marks the picked tiles and colours again after a change, without making them anew (the focus stays where it is) */
    private void mark() {
        for (Pick p : picks) {
            boolean on = m.get(p.field) == p.value;
            if (p.rgb == 0) p.v.setVisibility(on ? View.VISIBLE : View.INVISIBLE);
            else p.v.setBackground(swatchBg(p.v.getContext(), p.rgb, on));
        }
    }

    // ---- Changes, Undo, Random ----

    private Map<String, Integer> snapshot() { return new LinkedHashMap<>(m.v); }

    /** One change: kept for Undo (a drag keeps one for its whole move: record false after its first step) */
    private void change(String field, int value, boolean record) {
        if (m.get(field) == value) return;
        if (record) undo.push(snapshot());
        m.set(field, value);
        refresh();
    }

    private void refresh() {
        if (preview != null) preview.show(m);
        undoState();
        mark();
        for (Runnable r : values) r.run();
        count();
    }

    private void undo() {
        if (undo.isEmpty()) return;
        m.v.clear();
        m.v.putAll(undo.pop());
        content(false);   // the styles' pictures show the whole Mii
        refresh();
    }

    private void random() {
        undo.push(snapshot());
        MiiStore.Mii r = MiiStore.random(m.name, rng);
        m.v.clear();
        m.v.putAll(r.v);
        content(false);
        refresh();
    }

    // ---- Done and Back ----

    private boolean changed() { return !java.util.Arrays.equals(original, MiiStore.charInfo(m)) || index < 0; }

    private void done() {
        if (index < 0 && all.size() >= MiiStore.MAX_MIIS) { dev.peanuts.ui.Toasts.makeText(this, "There are already " + MiiStore.MAX_MIIS + " Miis. Delete one first.", Toast.LENGTH_LONG).show(); return; }
        if (index >= 0) all.set(index, m); else all.add(m);
        try { MiiStore.save(getFilesDir(), all); }
        catch (IOException e) { dev.peanuts.ui.Toasts.makeText(this, "The Mii was not saved: the app could not write its files. Try again.", Toast.LENGTH_LONG).show(); return; }
        Feel.done(this);
        if (index < 0) dev.peanuts.ui.Cracked.mii(this);   // Peanuts cracked: the first Mii of the player's own
        if (index >= 0) dev.peanuts.users.UserImages.miiChanged(this, MiiStore.hex(m.createId));   // a user whose picture it is gets the new face, in games too
        setResult(RESULT_OK, new Intent().putExtra(EXTRA_MII, MiiStore.hex(m.createId)));
        finish();
    }

    /** The header's menu for a saved Mii: Save as a copy (the Mii as it is now, as a new Mii; this one stays as it was) and Delete */
    private void more() {
        AlertDialog d = new dev.peanuts.ui.Sheet(this).setTitle(m.name)
                .setItems(new String[] {"Save as a copy", "Delete " + m.name}, (x, w) -> { Feel.picked(x); if (w == 0) saveCopy(); else delete(); })
                .setNegativeButton("Cancel", null).create();
        Feel.dialog(d);
        d.show();
        if (d.getWindow() != null) dev.nxnative.android.PadFocus.watch(d.getWindow());
    }

    private void saveCopy() {
        if (all.size() >= MiiStore.MAX_MIIS) { dev.peanuts.ui.Toasts.makeText(this, "There are already " + MiiStore.MAX_MIIS + " Miis. Delete one first.", Toast.LENGTH_LONG).show(); return; }
        MiiStore.Mii copy = m.copy(MiiStore.copyName(m.name));   // a create ID of its own: another Mii for games and pictures
        all.add(copy);
        try { MiiStore.save(getFilesDir(), all); }
        catch (IOException e) { all.remove(copy); dev.peanuts.ui.Toasts.makeText(this, "The copy was not saved: the app could not write its files. Try again.", Toast.LENGTH_LONG).show(); return; }
        Feel.done(this);
        setResult(RESULT_OK, new Intent().putExtra(EXTRA_MII, MiiStore.hex(copy.createId)));
        finish();
    }

    private void delete() {
        PUi.confirmDanger(this, "Delete " + m.name + "?", "Games no longer list this Mii. A game that saved it keeps its own copy. A user whose picture it was keeps their background.", "Delete", () -> {
            MiiStore.Mii gone = all.remove(index);
            try { MiiStore.save(getFilesDir(), all); }
            catch (IOException e) { all.add(index, gone); dev.peanuts.ui.Toasts.makeText(this, "The Mii was not deleted: the app could not write its files. Try again.", Toast.LENGTH_LONG).show(); return; }
            MiiActivity.forget(this, MiiStore.hex(gone.createId));
            setResult(RESULT_OK);   // no Mii to pick: result() gives null
            finish();
        });
    }

    private void leave() {
        if (!changed() || index < 0 && undo.isEmpty()) { setResult(RESULT_CANCELED); finish(); return; }
        AlertDialog d = new dev.peanuts.ui.Sheet(this).setTitle("Leave without saving?").setMessage("The changes to this Mii are not kept.")
                .setPositiveButton("Leave", (x, w) -> { setResult(RESULT_CANCELED); finish(); }).setNegativeButton("Keep editing", null).create();
        Feel.dialog(d);
        d.show();
        if (d.getWindow() != null) dev.nxnative.android.PadFocus.watch(d.getWindow());   // its buttons show the controller's frame too
    }

    @SuppressWarnings("deprecation")   // onBackPressed: the editor asks before its changes go
    @Override public void onBackPressed() { leave(); }

    // ---- Controller ----

    @Override public boolean onKeyDown(int code, KeyEvent e) {
        if (code == KeyEvent.KEYCODE_BUTTON_L1 || code == KeyEvent.KEYCODE_BUTTON_R1) {   // the shoulder buttons move between the parts
            pickTab((tab + (code == KeyEvent.KEYCODE_BUTTON_R1 ? 1 : TABS.length - 1)) % TABS.length);
            return true;
        }
        if (code == KeyEvent.KEYCODE_BUTTON_Y) { random(); return true; }
        if (code == KeyEvent.KEYCODE_BUTTON_X) { undo(); return true; }
        return super.onKeyDown(code, e);
    }

    @Override public boolean onGenericMotionEvent(MotionEvent e) {
        if (preview != null && preview.stick(e)) return true;
        return super.onGenericMotionEvent(e);
    }

    // ---- Colour ----

    /** The part's colours (Extras: of its chosen part); returns the picked one */
    private View colours(LinearLayout col) {
        Tab t = TABS[tab];
        String field = t.name.equals("Extras") ? EXTRA_FIELDS.get(currentGroup().field)[0] : t.color;
        return field == null ? null : palette(col, field, t.palette);
    }

    /** The classic colours of a common-colour field, the ones the console's editor shows first (hair, eyebrows and beard; eyes; mouth; glasses) */
    static int[] classic(String field) {
        switch (field) {
            case "eye_color": return new int[] {8, 9, 10, 11, 12, 13};
            case "mouth_color": return new int[] {19, 20, 21, 22, 23};
            case "glass_color": return new int[] {8, 14, 15, 16, 17, 18};
            default: return new int[] {8, 1, 2, 3, 4, 5, 6, 7};
        }
    }

    /** The colours: for the common colours the classic few and More colours for all 100; else the 10 skin colours or the 12 favourite colours. Returns the picked one */
    private View palette(LinearLayout col, String field, int palette) {
        if (palette == COMMON) {
            int[] cl = classic(field);
            boolean inClassic = false;
            for (int k : cl) inClassic |= m.get(field) == k;
            View first = swatches(col, field, palette, cl, cl.length, 46);
            if (more || !inClassic) {
                int[] every = new int[100];
                for (int k = 0; k < 100; k++) every[k] = k;
                View f = swatches(col, field, palette, every, 10, 30);
                if (!inClassic) first = f;
            } else {
                View b = PUi.button(this, "More colours", PUi.Kind.QUIET, Feel.button(v -> { more = true; content(false); }));
                col.addView(b, PUi.wrap());
            }
            return first;
        }
        int[] every = new int[palette == SKIN ? 10 : 12];
        for (int k = 0; k < every.length; k++) every[k] = k;
        return swatches(col, field, palette, every, palette == SKIN ? 5 : 6, 46);
    }

    /** A grid of colours of a field; returns the picked one, else the first */
    private View swatches(LinearLayout col, String field, int palette, int[] which, int cols, int heightDp) {
        GridLayout g = new GridLayout(this);
        g.setColumnCount(cols);
        View first = null;
        for (int k : which) {
            int kk = k, rgb = 0xff000000 | (palette == COMMON ? MiiLook.common(k) : palette == SKIN ? MiiLook.skin(k) : MiiLook.favorite(k));
            View s = new View(this);
            s.setMinimumHeight(dp(heightDp));
            s.setBackground(swatchBg(this, rgb, m.get(field) == k));
            s.setFocusable(true);
            s.setClickable(true);
            s.setOnClickListener(Feel.row(v -> change(field, kk, true)));
            GridLayout.LayoutParams lp = new GridLayout.LayoutParams(GridLayout.spec(GridLayout.UNDEFINED), GridLayout.spec(GridLayout.UNDEFINED, 1f));
            lp.width = 0;
            lp.height = dp(heightDp);   // a plain view would take all the height it is offered
            int h = dp(3);
            lp.setMargins(h, h, h, h);
            g.addView(s, lp);
            picks.add(new Pick(s, field, k, rgb));
            if (first == null || m.get(field) == k) first = s;
        }
        PUi.add(col, g, 4);
        return first;
    }

    private static android.graphics.drawable.Drawable swatchBg(Context c, int rgb, boolean on) {
        return PUi.ripple(c, PUi.round(rgb, PUi.dp(c, 11), PUi.col(c, on ? R.color.bn_banana : R.color.bn_card_stroke), PUi.dp(c, on ? 3 : 1)));
    }

    // ---- Size and place ----

    /**
     * Steps for everything Size and place changes, the same on every screen and with the D-pad: up and down, the spacing (the mole: across), then size, shape
     * and turn; and on one screen the pad to drag it with (two screens: on the second one, under the Mii). Returns the first step
     */
    private View place(LinearLayout col) {
        String[] f = placed();
        String across = f[0], down = f[1];
        String[][] steps = steps();
        if (mode != TWO && (across != null || down != null)) PUi.add(col, pad(this, across, down), 0, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(110)));
        View first = null;
        if (down != null) first = stepper(col, down, "Height", "Up", "Down");
        if (across != null) {
            boolean mole = across.equals("mole_x");
            View s = stepper(col, across, mole ? "Across" : "Spacing", mole ? "Left" : "Closer", mole ? "Right" : "Wider");
            if (first == null) first = s;
        }
        for (String[] s : steps) {
            View b = stepper(col, s[0], s[1], s[2], s[3]);
            if (first == null) first = b;
        }
        String[] resetFields = fields(across, down, steps);
        if (resetFields.length > 0) {
            LinearLayout r = PUi.row(this);
            r.setGravity(Gravity.END);
            r.addView(PUi.button(this, "Reset", PUi.Kind.QUIET, Feel.button(v -> reset(resetFields))));
            PUi.add(col, r, 6);
        }
        return first;
    }

    private static String[] fields(String across, String down, String[][] steps) {
        List<String> f = new ArrayList<>();
        if (across != null) f.add(across);
        if (down != null) f.add(down);
        for (String[] s : steps) f.add(s[0]);
        return f.toArray(new String[0]);
    }

    /** The fields back to a default Mii's values (the first default's) */
    private void reset(String[] fields) {
        MiiStore.Mii d = MiiStore.fromDefault(0, "x");
        undo.push(snapshot());
        for (String f : fields) m.set(f, d.get(f));
        refresh();
    }

    /** A row: label, the lower step, the value, the higher step (the console's range keeps it in bounds); the value is shown again after any change. Returns the lower step */
    private View stepper(LinearLayout col, String field, String label, String less, String more) {
        MiiStore.Field fd = MiiStore.field(field);
        LinearLayout r = PUi.row(this);
        r.setPadding(0, dp(8), 0, 0);
        r.addView(PUi.text(this, label, 14, R.color.bn_text, 600), new LinearLayout.LayoutParams(dp(72), ViewGroup.LayoutParams.WRAP_CONTENT));
        TextView value = PUi.text(this, "", 14, R.color.bn_text_2, 700);
        value.setGravity(Gravity.CENTER);
        Runnable show = () -> value.setText((m.get(field) - fd.min + 1) + " of " + (fd.max - fd.min + 1));
        show.run();
        values.add(show);
        View lower = PUi.button(this, less, PUi.Kind.TONAL, Feel.button(v -> change(field, m.get(field) - 1, true)));
        r.addView(lower, PUi.weight());
        r.addView(value, new LinearLayout.LayoutParams(dp(64), ViewGroup.LayoutParams.WRAP_CONTENT));
        r.addView(PUi.button(this, more, PUi.Kind.TONAL, Feel.button(v -> change(field, m.get(field) + 1, true))), PUi.weight());
        col.addView(r);
        return lower;
    }

    /**
     * The placing pad: dragging moves the part across (spacing or across the face) and down, a step for every 10 dp, as the live Mii shows. A whole drag
     * is one Undo.
     */
    @SuppressLint("ClickableViewAccessibility")
    private View pad(Context c, String across, String down) {
        FrameLayout f = new FrameLayout(c);
        f.setBackground(PUi.round(PUi.col(c, R.color.bn_tint), PUi.dp(c, 16), PUi.col(c, R.color.bn_card_stroke), PUi.dp(c, 1)));
        TextView t = PUi.small(c, across != null && down != null ? "Drag up and down to move it, sideways to space it" : across != null ? "Drag sideways to move it" : "Drag up and down to move it");
        t.setGravity(Gravity.CENTER);
        f.addView(t, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        float step = PUi.dp(c, 10);
        final float[] start = new float[4];
        f.setOnTouchListener((v, e) -> {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    start[0] = e.getX(); start[1] = e.getY();
                    start[2] = across != null ? m.get(across) : 0; start[3] = down != null ? m.get(down) : 0;
                    undo.push(snapshot());
                    v.getParent().requestDisallowInterceptTouchEvent(true);
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (across != null) { int k = Math.round(start[2] + (e.getX() - start[0]) / step); if (k != m.get(across)) { m.set(across, k); refresh(); } }
                    if (down != null) { int k = Math.round(start[3] + (e.getY() - start[1]) / step); if (k != m.get(down)) { m.set(down, k); refresh(); } }
                    return true;
                case MotionEvent.ACTION_UP: case MotionEvent.ACTION_CANCEL:
                    if (!undo.isEmpty() && undo.peek().equals(m.v)) undo.pop();   // a touch that moved nothing keeps no Undo
                    refresh();
                    return true;
                default: return false;
            }
        });
        return f;
    }

    // ---- Body ----

    /** Body: the favourite colour, name, gender, height and build. Returns the picked colour */
    private View body(LinearLayout col) {
        col.addView(PUi.section(this, "Favourite colour"));
        View first = palette(col, "favorite_color", FAVORITE);
        LinearLayout card = PUi.add(col, PUi.listCard(this), 12);
        nameRow = new PUi.Setting(this, "", "Name", Feel.row(v -> rename())).value(m.name).chevron(this);
        dev.peanuts.users.UserFace.rowIcon(this, nameRow.view, "mii");
        card.addView(nameRow.view);
        PUi.add(col, UiPort.segmented(this, new String[] {"Male", "Female"}, m.get("gender"), k -> change("gender", k, true)), 10);
        for (String[] s : new String[][] {{"height", "Height"}, {"build", "Build"}}) {
            PUi.add(col, PUi.section(this, s[1]), 10);
            SeekBar bar = new SeekBar(this);
            bar.setMax(127);
            bar.setProgress(m.get(s[0]));
            bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                @Override public void onProgressChanged(SeekBar b, int v, boolean user) { if (user) { m.set(s[0], v); refresh(); } }
                @Override public void onStartTrackingTouch(SeekBar b) { undo.push(snapshot()); }
                @Override public void onStopTrackingTouch(SeekBar b) { refresh(); }
            });
            col.addView(bar);
        }
        return first;
    }

    private void rename() {
        EditText e = new EditText(this);
        e.setText(m.name);
        e.setSingleLine(true);
        e.setFilters(new InputFilter[] {new InputFilter.LengthFilter(MiiStore.NAME_MAX)});
        dev.peanuts.ui.Sheet.Body box = new dev.peanuts.ui.Sheet.Body(this);   // the field in a column: PUi.sheet clears the padding of the view it gets, the field keeps its own
        box.group(e);
        AlertDialog d = PUi.sheet(this, "Name (up to " + MiiStore.NAME_MAX + " characters)", box)
                .setPositiveButton("OK", Feel.confirm((x, w) -> { m.name = MiiStore.cleanName(e.getText().toString()); if (nameRow != null) nameRow.value(m.name); }))
                .setNegativeButton("Cancel", null).create();
        Feel.dialog(d);
        d.show();
        if (d.getWindow() != null) dev.nxnative.android.PadFocus.watch(d.getWindow());
    }
}
