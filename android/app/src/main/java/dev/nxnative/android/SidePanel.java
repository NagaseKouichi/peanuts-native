package dev.nxnative.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.Color;
import android.graphics.Typeface;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.CompoundButton;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;

/**
 * The in-game panel: slides in from the right over the running game, which goes on behind it, in four tabs (TAB_NAMES: Performance, Display, Controls, General;
 * a tab bar at its top with a close button, switched by a tap or a controller's L / R) so that each fits the screen of a phone held in landscape. It holds the frame rate cap (Native.fpsCapSet), frame generation
 * (Lsfg.rows, Native.frameGenSet), the Upscaler and the dynamic resolution (GameUpscaler.rows, DrsSlider), Game resolution (resolutionRow, in Display: live for a game with graphics_scale rows), the picture (Fit / Stretch, its size and position: GameActivity.picture, TouchControls.positionRows),
 * the overlay's items (Overlay.rows), which gamepad is Player 1 (PadOrder), the on-screen controls' rows (TouchControls.controlRows), the panel's own size and text size (PanelLook), a shortcut to this
 * game's Button mapping (which applies at the next start) and Stop. Every other change applies at once, without going back to the launcher, and is
 * kept for the next start. Opened by Back (the phone's button or its edge swipe), a long press on the on-screen controls'
 * show / hide button, a swipe in from the right edge, or a controller (PadPanel: Home, or − and + held; Settings › Controller: in-game panel); closed the same
 * ways, by a tap beside it or its ✕, or by the controller's B. With a controller (padKey, padMotion) the D-pad and the left stick move the focus (held: repeated),
 * left / right also step a radio group or a slider, A presses, L / R switch tabs; A and B are the buttons that are the Switch's A and B in this game
 * (PadPanel.confirmBack, the game's Button mapping). The focused row has a yellow frame (focusMoved): the theme's own focus highlight is hard to see on the panel.
 */
final class SidePanel extends FrameLayout {
    private final Activity act;
    private final LinearLayout box, tabs;
    private final View sheet;
    private final ScrollView scroll;
    private final Rows rows;
    private TextView fpsNow, lsfgNow;
    private RadioGroup caps;
    private boolean open;
    private final Runnable tick = this::refresh;

    // The tabs: each a builder of its own (build); Performance's rows refresh twice a second while it shows
    static String[] TAB_NAMES = {"Performance", "Display", "Controls", "General"};   // PEANUTS: not final, ModsPanel.opening puts Mods between Controls and General
    static int TAB_PERF = 0, TAB_DISPLAY = 1, TAB_CONTROLS = 2, TAB_GENERAL = 3;   // PEANUTS: not final: ModsPanel puts Peanuts first, Cheats and Mods before Controls, General last
    private int tab = TAB_PERF;
    private static final int FOCUS = 0xFFFFD54F;   // the tab bar's selected tab and the focus frame: a banana yellow, dark text on it

    // A controller: its confirm and back keys (padButtons), the held direction and its repeat
    private int confirm = KeyEvent.KEYCODE_BUTTON_B, back = KeyEvent.KEYCODE_BUTTON_A;
    private int heldDir = PadPanel.NONE, stickHeld = PadPanel.NONE, repeats;
    private final Runnable repeat = this::repeatTick;
    private View lit;   // the view with the focus frame
    /** GameActivity: the game's held buttons released when the panel opens (releaseGameInput) */
    Runnable onOpen;

    /** The rows GameActivity adds from its on-screen controls (TouchControls) */
    interface Rows {
        void controls(LinearLayout box);   // TouchControls.controlRows
        void position(LinearLayout box);   // TouchControls.positionRows: the picture's position on this screen
    }

    // The ids of the choices a rebuild gives the focus back to (restyle)
    private static final int ID_SIZE = 5000, ID_TEXT = 5100, ID_FIT = 5200, ID_MAP = 5300, ID_ONE = 5400, ID_RES = 5500, ID_RES_PRESET = 5590, ID_CONSOLE = 5600 /* PEANUTS: the two buttons of Console mode */, ID_OPT_GROUP = 6000 /* PEANUTS: option groups, 16 ids each, 16 groups at most (6000-6255; 5700 is #715's ID_WORDS) */;

    SidePanel(Activity a, Rows rows) {
        super(a);
        act = a;
        this.rows = rows;
        float dp = getResources().getDisplayMetrics().density;
        View scrim = new View(a);
        scrim.setBackgroundColor(0x66000000);
        scrim.setOnClickListener(v -> close());
        addView(scrim, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        int p = Math.round(16 * dp);
        box.setPadding(p, p, p, p);
        scroll = new ScrollView(a);
        scroll.addView(box);
        LinearLayout sh = new LinearLayout(a);   // the tab bar fixed at the top, the tab's rows scrolling under it
        sh.setOrientation(LinearLayout.VERTICAL);
        sh.setBackgroundColor(0xF0202124);
        tabs = new LinearLayout(a);
        tabs.setOrientation(LinearLayout.HORIZONTAL);
        tabs.setBackgroundColor(0xFF2D2E31);
        sh.addView(tabs, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        sh.addView(scroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        addView(sh, new LayoutParams(PanelLook.widthPx(Prefs.panelSize(a), dp, a.getResources().getDisplayMetrics().widthPixels), LayoutParams.MATCH_PARENT, Gravity.END));
        sheet = sh;
        InGamePanel.frame(this, sh, tabs, scroll);   // PEANUTS: the quick menu, its tabs on a rail at the left with a header over the rows (dev.peanuts.ingame.Rail)
        dev.peanuts.ingame.Look.focusListener(this, this::focusMoved);   // PEANUTS: kept from window to window (the bottom screen's menu gets a new window at each opening)
        setVisibility(GONE);
    }

    /** The controller's confirm and back keys (PadPanel.confirmBack: the buttons that are the Switch's A and B in this game) */
    void padButtons(int[] cb) { confirm = cb[0]; back = cb[1]; }

    /** PEANUTS: each controller's own confirm and back keys (InGamePanel.keys: its own map over the game's, by device id); null: padButtons' for all */
    java.util.function.IntFunction<int[]> padKeysOf;

    /** The confirm and back keys of the controller a key came from */
    private int[] padButtons(KeyEvent e) { return padKeysOf != null ? padKeysOf.apply(e.getDeviceId()) : new int[] {confirm, back}; }

    boolean isOpen() { return open; }
    @Override public boolean isInTouchMode() { return super.isInTouchMode() && !InGamePanel.keyDriven(this); }   // PEANUTS: the bottom screen's menu driven by keys: Android keeps that display in touch mode (InGamePanel.keyDriven)
    Rows rows() { return rows; }   // PEANUTS: the bottom screen's menu builds the same rows (InGamePanel)
    void toggle() { if (open) close(); else open(); }
    /** Opened or closed by a controller (GameActivity: Home, or − and + held): opened, the focus on its first row, out of touch mode */
    void padToggle() { if (open) close(); else { open(); post(this::ensureFocus); } }

    void open() {
        if (open) return;
        if (InGamePanel.instead(this)) return;   // PEANUTS: with one menu at the right, the swipe and the controls' button open that menu instead
        open = true;
        if (onOpen != null) onOpen.run();
        box.removeAllViews();
        tab = ModsPanel.opening(this, act, game(), tab);   // PEANUTS: the tabs with Mods (dev.peanuts.mods.ModsTab) when it shows, and the tab shown last
        build();
        look();
        setVisibility(VISIBLE);
        InGamePanel.slideIn(this, sheet);   // PEANUTS: in from the right, decelerating, the scrim fading in (dev.peanuts.ingame.Look's motion)
        post(() -> { if (open && !isInTouchMode()) focusFirst(); });
        removeCallbacks(tick);
        refresh();
    }

    void close() {
        if (!open) return;
        open = false;
        heldDir = stickHeld = PadPanel.NONE;
        removeCallbacks(repeat);
        InGamePanel.slideOut(this, sheet, () -> { if (!open) setVisibility(GONE); });   // PEANUTS: out to the right, accelerating, the scrim fading
    }

    /**
     * A controller key while the panel is open (GameActivity.dispatchKeyEvent): back closes it, confirm presses what has the focus, the D-pad moves the focus (held:
     * repeated; left / right step a radio group or a slider), L / R switch tabs. Each acts on its press. Every key but Back is the panel's: false lets Back through
     */
    boolean padKey(KeyEvent e) {
        int k = e.getKeyCode();
        if (k == KeyEvent.KEYCODE_BACK) return false;   // the activity's Back closes the panel
        boolean press = e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0, up = e.getAction() == KeyEvent.ACTION_UP;
        int dir = PadPanel.ofKey(k);
        if (dir != PadPanel.NONE) { if (press) press(dir); else if (up) release(dir); return true; }
        if (!press) return true;
        int[] cb = padButtons(e);
        int confirm = cb[0], back = cb[1];   // PEANUTS: this controller's own
        if (ModsPanel.padKey(k, findFocus(), confirm)) return true;   // PEANUTS: Y (details) and X (All off) on the Mods tab
        boolean lost = findFocus() == null || isInTouchMode();
        if (k == back) InGamePanel.panelBack(this);   // PEANUTS: back to the game menu when that opened the quick menu, else to the game
        else if (k == KeyEvent.KEYCODE_BUTTON_L1 || k == KeyEvent.KEYCODE_BUTTON_R1) { if (lost) ensureFocus(); showTab(PadPanel.tab(tab, k == KeyEvent.KEYCODE_BUTTON_L1 ? -1 : 1, TAB_NAMES.length)); }
        else if (k == confirm || k == KeyEvent.KEYCODE_DPAD_CENTER || k == KeyEvent.KEYCODE_ENTER) { if (lost) ensureFocus(); else activate(); }   // the first press only shows where the focus is
        return true;
    }

    /** A controller's sticks and hat while the panel is open: the hat or the left stick as a direction (PadPanel.stick), held like a D-pad key. The game gets none */
    boolean padMotion(MotionEvent e) {
        if (e.getAction() != MotionEvent.ACTION_MOVE) return true;
        int d = PadPanel.stick(e.getAxisValue(MotionEvent.AXIS_HAT_X), e.getAxisValue(MotionEvent.AXIS_HAT_Y), stickHeld);
        if (d == PadPanel.NONE) d = PadPanel.stick(e.getAxisValue(MotionEvent.AXIS_X), e.getAxisValue(MotionEvent.AXIS_Y), stickHeld);
        if (d != stickHeld) {
            if (stickHeld != PadPanel.NONE) release(stickHeld);
            stickHeld = d;
            if (d != PadPanel.NONE) press(d);
        }
        return true;
    }

    private void press(int dir) {
        if (dir == heldDir) return;   // the same direction from the D-pad's keys and its hat
        heldDir = dir;
        repeats = 0;
        move(dir);
        removeCallbacks(repeat);
        postDelayed(repeat, PadPanel.repeatDelay(0));
    }
    private void release(int dir) { if (dir == heldDir) { heldDir = PadPanel.NONE; removeCallbacks(repeat); } }
    private void repeatTick() {
        if (!open || heldDir == PadPanel.NONE) return;
        move(heldDir);
        postDelayed(repeat, PadPanel.repeatDelay(++repeats));
    }

    /** One step: left / right on a slider or a radio group change it, otherwise the focus moves to the nearest row that way (the ScrollView keeps it in sight) */
    private void move(int dir) {
        View f = findFocus();
        if (f == null || isInTouchMode()) { ensureFocus(); return; }
        if (dir == PadPanel.LEFT || dir == PadPanel.RIGHT) {
            int code = dir == PadPanel.LEFT ? KeyEvent.KEYCODE_DPAD_LEFT : KeyEvent.KEYCODE_DPAD_RIGHT;
            if (f instanceof SeekBar) { f.onKeyDown(code, new KeyEvent(KeyEvent.ACTION_DOWN, code)); return; }   // its own step, as the user's change (keyProgressIncrement)
            if (f instanceof RadioButton && f.getParent() instanceof RadioGroup && stepRadio((RadioGroup) f.getParent(), f, dir == PadPanel.RIGHT ? 1 : -1)) return;
        }
        int fd = dir == PadPanel.UP ? View.FOCUS_UP : dir == PadPanel.DOWN ? View.FOCUS_DOWN : dir == PadPanel.LEFT ? View.FOCUS_LEFT : View.FOCUS_RIGHT;
        View n = f.focusSearch(fd);
        if (n != null && inside(n)) n.requestFocus();
        else if (fd == View.FOCUS_UP || fd == View.FOCUS_DOWN) scroll.smoothScrollBy(0, (fd == View.FOCUS_UP ? -1 : 1) * scroll.getHeight() / 3);   // the notes past the last row
    }

    /** Left / right on a radio group: the next choice that can be chosen, from the checked one in a list (vertical), from the focused one in a row */
    private boolean stepRadio(RadioGroup g, View f, int delta) {
        boolean[] can = new boolean[g.getChildCount()];
        for (int i = 0; i < can.length; i++) { View c = g.getChildAt(i); can[i] = c instanceof RadioButton && c.isEnabled() && c.getVisibility() == VISIBLE; }
        View checked = g.getCheckedRadioButtonId() != View.NO_ID ? g.findViewById(g.getCheckedRadioButtonId()) : null;
        int cur = g.getOrientation() == LinearLayout.VERTICAL && checked != null ? g.indexOfChild(checked) : g.indexOfChild(f);
        int t = PadPanel.step(can, cur, delta);
        if (t == cur) return g.getOrientation() == LinearLayout.VERTICAL;   // a list's ends: stay; a row's ends: on to what is beside it
        View c = g.getChildAt(t);
        c.requestFocus();
        c.performClick();
        return true;
    }

    /** Confirm: presses what has the focus (a slider takes left / right instead) */
    private void activate() {
        View f = findFocus();
        if (f != null && !(f instanceof SeekBar)) f.performClick();
    }

    private boolean inside(View v) {
        for (Object p = v; p instanceof View; p = ((View) p).getParent()) if (p == sheet) return true;
        return false;
    }

    /** Out of touch mode (a controller is in use: requestFocusFromTouch), the focus on the panel: kept where it is, else on the tab's first row */
    private void ensureFocus() {
        if (!open) return;
        View f = findFocus();
        if (f != null && !isInTouchMode()) return;
        View t = tabs.getChildAt(tab);
        if (t != null) t.requestFocusFromTouch();
        focusFirst();
    }
    private void focusFirst() {
        java.util.ArrayList<View> l = box.getFocusables(View.FOCUS_FORWARD);
        View f = l.isEmpty() ? tabs.getChildAt(tab) : l.get(0);
        if (f != null) f.requestFocus();
    }

    /** The focus frame: a yellow outline on the focused row of the panel (not in touch mode, where nothing has the focus) */
    private void focusMoved(View old, View now) {
        if (lit != null) { lit.setForeground(null); lit = null; }
        if (now == null || !inside(now) || isInTouchMode()) return;
        float dp = getResources().getDisplayMetrics().density;
        android.graphics.drawable.GradientDrawable d = new android.graphics.drawable.GradientDrawable();
        d.setColor(0x26FFD54F);
        d.setStroke(Math.round(2.5f * dp), FOCUS);
        d.setCornerRadius(6 * dp);
        now.setForeground(d);
        lit = now;
    }

    /**
     * A dialog opened from the panel with a controller's confirm and back keys (on their press), as in the panel: Android's own fallback would take the bottom
     * button as confirm and the right one as back. Its focus starts on the safe choice (negative), so a confirm press does nothing that cannot be undone
     */
    private AlertDialog padDialog(AlertDialog d) {
        d.setOnKeyListener((di, k, e) -> {
            int[] cb = padButtons(e);
            int confirm = cb[0], back = cb[1];   // PEANUTS: this controller's own
            if (k != confirm && k != back) return false;
            if (e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0) {
                if (k == back) di.cancel();
                else { d.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_CENTER)); d.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DPAD_CENTER)); }
            }
            return true;
        });
        Button no = d.getButton(AlertDialog.BUTTON_NEGATIVE);
        if (no != null && !isInTouchMode()) no.requestFocus();
        return d;
    }

    /** The tab bar: one button per tab (the selected one filled), then ✕; large enough to tap (the panel's row height, 48 dp at least), named for TalkBack */
    private void tabBar() {
        if (InGamePanel.rail(this, tab, this::showTab)) return;   // PEANUTS: the rail instead of the bar
        tabs.removeAllViews();
        float dp = getResources().getDisplayMetrics().density;
        int h = Math.max(Math.round(48 * dp), PanelLook.rowPx(Prefs.panelSize(act), dp)), pad = Math.round(4 * dp);
        for (int i = 0; i < TAB_NAMES.length; i++) {
            int k = i;
            boolean on = i == tab;
            TextView t = new TextView(act);
            t.setText(TAB_NAMES[i]);
            t.setGravity(Gravity.CENTER);
            t.setMaxLines(1);
            t.setIncludeFontPadding(false);
            t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);   // one size for every tab, set once the bar is laid out (tabTextSize)
            t.setPadding(pad, 0, pad, 0);
            t.setTypeface(on ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
            t.setTextColor(on ? 0xFF000000 : 0xFFE8EAED);
            t.setBackgroundColor(on ? FOCUS : 0);
            t.setSelected(on);
            t.setFocusable(true);
            t.setOnClickListener(v -> showTab(k));
            t.setContentDescription(TAB_NAMES[i] + " tab, " + (i + 1) + " of " + TAB_NAMES.length + (on ? ", selected" : ""));
            tabs.addView(t, new LinearLayout.LayoutParams(0, h, 1f));
        }
        TextView x = new TextView(act);
        x.setText("✕");
        x.setGravity(Gravity.CENTER);
        x.setTextSize(18);
        x.setTextColor(0xFFE8EAED);
        x.setFocusable(true);
        x.setOnClickListener(v -> close());
        x.setContentDescription("Close the panel, back to the game");
        tabs.addView(x, new LinearLayout.LayoutParams(h, h));
        ModsPanel.afterLayout(tabs, this::tabTextSize);   // PEANUTS: once the bar is laid out, also at the panel's first opening (a post ran before it: no fit, which five tabs need)
    }

    /** One text size for all tab labels: the largest (16 sp at most, 10 at least) at which the widest label, in bold as when selected, fits its tab.
     *  Auto-sizing each label on its own shrank "Performance" alone and set it lower than the others */
    private void tabTextSize() {
        if (tabs.getChildCount() <= TAB_NAMES.length) return;
        float sp = getResources().getDisplayMetrics().scaledDensity, fit = 16;
        android.graphics.Paint p = new android.graphics.Paint();
        p.setTypeface(Typeface.DEFAULT_BOLD);
        p.setTextSize(16 * sp);
        for (int i = 0; i < TAB_NAMES.length; i++) {
            TextView t = (TextView) tabs.getChildAt(i);
            int room = t.getWidth() - t.getPaddingLeft() - t.getPaddingRight();
            float w = p.measureText(TAB_NAMES[i]);
            if (room > 0 && w > room) fit = Math.min(fit, 16 * room / w);
        }
        float size = Math.max(10, (float) Math.floor(fit * 2) / 2);
        for (int i = 0; i < TAB_NAMES.length; i++) ((TextView) tabs.getChildAt(i)).setTextSize(TypedValue.COMPLEX_UNIT_SP, size);
    }

    /** Another tab: its rows built, scrolled to its top; with a controller the focus on its first row */
    private void showTab(int k) {
        if (!open || k == tab) return;
        tab = k;
        box.removeAllViews();
        build();
        look();
        scroll.scrollTo(0, 0);
        if (!isInTouchMode() && !InGamePanel.railFocused()) focusFirst();   // PEANUTS: a tab switched from the rail keeps the focus there
        refresh();
    }

    /** The panel's size and text size (Prefs.panelSize / panelText): its width, and every row's least height and text size, over what build() made */
    private void look() {
        float dp = getResources().getDisplayMetrics().density;
        int size = Prefs.panelSize(act), w = PanelLook.widthPx(size, dp, getResources().getDisplayMetrics().widthPixels);
        if (sheet.getLayoutParams().width != w) { sheet.getLayoutParams().width = w; sheet.requestLayout(); }
        look(box, PanelLook.textScale(Prefs.panelText(act)), PanelLook.rowPx(size, dp));
        dev.peanuts.ui.PanelPolish.apply(box);   // PEANUTS: the panel's segmented choices, headings, notes and buttons
        InGamePanel.laid(this, box, tab);   // PEANUTS: what moved to the game menu (Pause, Stop, Back to the game, Button mapping); a new tab fades in
    }
    private static void look(View v, float text, int row) {
        if (v instanceof TextView) {
            TextView t = (TextView) v;
            if (text != 1f) t.setTextSize(TypedValue.COMPLEX_UNIT_PX, t.getTextSize() * text);
            if (v instanceof Button || v instanceof CompoundButton) t.setMinHeight(row);
        } else if (v instanceof SeekBar) v.setMinimumHeight(row);
        if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) look(((ViewGroup) v).getChildAt(i), text, row);
    }

    /** Built again with the new look or labels, at once (from a choice's listener: after it returns), the focus back on the choice that was pressed */
    private void restyle(int focusId) {
        post(() -> {
            if (!open) return;
            int y = scroll.getScrollY();
            box.removeAllViews();
            build();
            look();
            scroll.post(() -> {
                scroll.scrollTo(0, y);
                View f = focusId != 0 ? box.findViewById(focusId) : null;
                if (f != null) f.requestFocus();
            });
            refresh();
        });
    }

    private TextView head(String t) {
        TextView h = new TextView(act);
        h.setText(t);
        h.setTypeface(Typeface.DEFAULT_BOLD);
        h.setTextSize(15);
        h.setPadding(0, Math.round(18 * getResources().getDisplayMetrics().density), 0, 0);
        box.addView(h);
        return h;
    }

    private TextView note(String t) {
        TextView n = new TextView(act);
        n.setText(t);
        n.setTextSize(12);
        n.setTextColor(Color.LTGRAY);
        box.addView(n);
        return n;
    }

    /** The running game's title ID (GameActivity's intent): the panel's settings are that game's own */
    private String game() { return String.valueOf(act.getIntent().getStringExtra("title_id")); }

    /** The tab's rows (TAB_NAMES); Performance's here: the frame rate cap, the Upscaler, the dynamic resolution and frame generation */
    private void build() {
        tabBar();
        fpsNow = lsfgNow = null;
        caps = null;
        if (ModsPanel.build(this, act, box, tab)) return;   // PEANUTS: the Mods tab (dev.peanuts.mods.ModsTab); keeps which tab shows
        if (tab == TAB_DISPLAY) { display(); return; }
        if (tab == TAB_CONTROLS) { controls(); return; }
        if (tab == TAB_GENERAL) { general(); return; }

        // PEANUTS begin: Console mode (Docked / Handheld) while the game runs, for a game whose Resolution does not set the mode (ScreenMode): the host changes the
        // operation mode and posts the console's change notifications, as when a Switch is taken out of its dock (Native.graphicsModeSet with the scale following the
        // mode, hle_oe.c nxhost_graphics_mode_set); the choice is kept for the game
        if (ScreenMode.fixed(game()) == null) {
            head("Console mode");
            RadioGroup cm = new RadioGroup(act);
            for (int k = 0; k < 2; k++) { RadioButton b = new RadioButton(act); b.setId(ID_CONSOLE + k); b.setText(ScreenMode.NAMES[k]); cm.addView(b); }
            cm.check(ID_CONSOLE + ScreenMode.mode(act, game()));
            cm.setOnCheckedChangeListener((gr, id) -> {
                int m = id - ID_CONSOLE;
                ScreenMode.set(act, game(), m);
                if (act instanceof GameActivity && !Native.graphicsModeSet(-1, 1 - m)) Native.note("Console mode: this host cannot change it while the game runs; it applies at the next start");
                restyle(id);
            });
            box.addView(cm);
            note("Changes now, as when a Switch leaves its dock, and is kept for this game. A game may take the new picture size only at its next scene, or at its next start.");
        }
        // PEANUTS end
        head("Frame rate cap");   // the game's own frame rate; frame generation (below, its own heading) adds frames on top
        caps = new RadioGroup(act);
        if (Prefs.limited(game())) {   // a frame limit, no locking (Prefs.PACE_CAPS)
            int[] choices = FrameRateCaps.menu(), allowed = Prefs.paceOffered(act, game());   // PEANUTS: not above the display's highest refresh rate (fps cap audit B5)
            int cur = Prefs.paceCap(act, game()), hz = Prefs.displayMaxHz(act);
            for (int i = 0; i < choices.length; i++) {
                RadioButton b = new RadioButton(act);
                b.setId(3000 + i); b.setText(Prefs.paceLabel(choices[i]));
                b.setEnabled(FrameRateCaps.contains(allowed, choices[i]));
                if (choices[i] == cur) b.setChecked(true);
                caps.addView(b);
            }
            caps.setOnCheckedChangeListener((g, id) -> {
                int v = choices[id - 3000];
                Prefs.fpsCap(act, game(), v);
                boolean startedOwned = act instanceof GameActivity && ((GameActivity)act).gameOwnedAtStart();
                boolean restart = act instanceof GameActivity && ((GameActivity)act).fpsRestartRequired(v);
                if (v != FrameRateCaps.GAME_OWNED && !startedOwned && !restart) {
                    Native.fpsLimitSet(FrameRateCaps.limitRate(v, hz));   // PEANUTS: at most the display's highest rate
                    Profile p = Profile.of(game());
                    if (p != null && p.usesFpsModeTarget()) Native.fpsCapSet(p.fpsModeTarget(FrameRateCaps.onScreen(v, hz)));   // PEANUTS: select the native engine mode with the live cap
                }
                refresh();
            });
        } else {
            int live = Integer.parseInt(Native.fpsCapStatus().split(" ")[0]), cur = live >= 0 ? live : Prefs.fpsCap(act, game());   // the cap in effect (env.txt or DM_CTL may have set another)
            if (Prefs.ownRate(act, game())) cur = 0;
            int[] choices = FrameRateCaps.targetMenu();
            for (int i = 0; i < choices.length; i++) {
                int v = choices[i];
                RadioButton b = new RadioButton(act);
                b.setId(2000 + i);
                b.setEnabled(FrameRateCaps.contains(Prefs.offeredCaps(act, game()), v));   // PEANUTS: until refresh has the host's answer, what Game settings enables
                b.setText(v == 0 ? "Game owned" : v + " fps");
                if (v == cur || v == 0 && cur < 0) b.setChecked(true);   // a cap the launcher does not offer (40, 45 from env.txt or DM_CTL): none checked, the line below says it
                caps.addView(b);
            }
            caps.setOnCheckedChangeListener((g, id) -> {
                int v = choices[id - 2000];
                Prefs.fpsCap(act, game(), v);   // the running game's own cap from now on (the main screen's stays the default of the others)
                Native.fpsCapSet(v);
                refresh();
            });
        }
        box.addView(caps);
        if (Prefs.limited(game())) {
            String why = Prefs.screenNote(act, game());   // PEANUTS: why 90 or 120 is greyed (fps cap audit B5)
            note((why != null ? why + " " : "") + "Switching to or from Game owned applies on the next start.");
        }
        if (Prefs.limited(game()) && Prefs.presentOnly(game())) note(Prefs.PRESENT_ONLY_NOTE);   // fps_limit_present: the limit paces the presents only
        if (Prefs.limited(game()) && Prefs.fpsVariant(game())) note(Prefs.FPS_VARIANT_NOTE);   // PEANUTS: the cap starts another version of the game (Profile.fpsVariant)
        if (Prefs.paced(game())) {   // Full game speed at low frame rates: sead's controller at the measured rate (Game settings has the same), live in the host
            android.widget.CheckBox full = new android.widget.CheckBox(act);
            full.setText("Full game speed at low frame rates");
            full.setChecked(Prefs.decouple(act, game()));
            full.setOnCheckedChangeListener((b, on) -> { Prefs.decouple(act, game(), on); Native.decoupleSet(on); });
            box.addView(full);
        }
        if (Prefs.steps(game())) {   // Hold 60 fps: one step a frame at the cap of 60 (Game settings has the same), live in the host
            android.widget.CheckBox hold = new android.widget.CheckBox(act);
            hold.setText("Hold 60 fps: never drop to 30, no frame holds");
            hold.setChecked(Prefs.hold60(act, game()));
            hold.setOnCheckedChangeListener((b, on) -> { Prefs.hold60(act, game(), on); Native.hold60Set(on); });
            box.addView(hold);
        }
        fpsNow = note("");
        boolean simple = Prefs.simpleRes(act, game());   // a game with Resolution presets, tester rows off: no Upscaler or Dynamic resolution here (Settings › Help › Tester settings)
        if (!simple && (Prefs.dlssGame(game()) || GameUpscaler.shown(act, game()))) {   // right under the frame rate cap: the Upscaler (the game's own upscaler and the window's scaling to the screen), for games whose network it replaces; for a game on the DLSS stand-in (no network to replace), the stand-in's modes with Motion clarity / sharpness
            GameUpscaler.rows(act, game(), box);
            note(dev.peanuts.smooth.DevView.panel(act, act instanceof GameActivity && ((GameActivity) act).live() ? "Applies from the next frame, kept for this game (the same setting as Game settings › Upscaler)."
                    : "Applies at the next start (this run takes no live changes: DM_CTL is off)."));   // PEANUTS: Developer view off: player words (DevView.panel)
        }
        if (Prefs.drsGame(game()) && !simple) {
            TextView drsHead = head("Dynamic resolution");   // the render size's range (Prefs.DRS), applied at each step; the heading shows it
            box.addView(DrsSlider.view(act, Prefs.drs(act, game()), drsHead::setText, i -> { Prefs.drs(act, game(), i); Native.drsSet(Prefs.DRS[i][0], Prefs.DRS[i][1]); }));
        }

        optionGroupRows();   // PEANUTS: option groups, above frame generation

        lsfgNow = Lsfg.rows(act, box, "", game(), () -> { Lsfg.push(act, game()); refresh(); });   // on / off: this game's own

        Profile prof = Profile.of(game());
        if (prof != null) {
            for (Profile.Option opt : prof.options) {
                if (!opt.live) continue;
                android.widget.CheckBox cb = new android.widget.CheckBox(act);
                cb.setText(opt.label);
                cb.setChecked(Prefs.gameOption(act, game(), opt.env));
                cb.setOnCheckedChangeListener((b, on) -> Prefs.gameOption(act, game(), opt.env, on));
                box.addView(cb);
            }
        }
    }

    /** Display: the picture (Fit / Stretch, size, position) and the overlay's items */
    private void display() {
        resolutionRow();

        picture();

        head("CRT filter");   // PEANUTS: CrtFilter, live
        CrtFilter.rows(act, box, game());

        head("Overlay");
        Overlay.rows(act, box, null);
        dev.peanuts.overlay.HudSettings.rows(act, box);   // PEANUTS: overlay style and preset
    }

    /** Controls: Player 1, the on-screen controls, rumble, the phone's Motion sensitivity and the Button mapping shortcut */
    private void controls() {
        playerOneRow();

        head("On-screen controls");
        rows.controls(box);
        // Rumble: the game's vibration on the controller or the phone, this game's setting (Game settings › Rumble), applied at once (GameActivity.rumble)
        android.widget.CheckBox rum = new android.widget.CheckBox(act);
        rum.setText("Rumble (the game's vibration)");
        rum.setChecked(Prefs.rumble(act, game()));
        rum.setOnCheckedChangeListener((b, on) -> { if (act instanceof GameActivity) ((GameActivity) act).rumble(on); else Prefs.rumble(act, game(), on); });
        box.addView(rum);

        TextView motionHead = head("Motion sensitivity");   // the phone's gyro scale (Prefs.MOTION_PCT), applied at each step and kept for the game (the same setting as Game settings › Controls)
        box.addView(StepSlider.view(act, "Motion sensitivity", Prefs.MOTION_NAMES, Prefs.motionSens(act, game()), "Slower", "Faster", motionHead::setText,
                i -> { Prefs.motionSens(act, game(), i); Native.motionSens(Prefs.MOTION_PCT[i] / 100f); }));

        nextStartRows();
    }

    /**
     * Cheats: the cheats this run started with (GameActivity.cheats: the profile's file and the player's imported ones, merged), one switch each, live in the host
     * (Native.cheatSet, hle_cheats.c nxhost_cheat_set) and kept per game (Prefs.cheatOn). Only when the game started with Game settings › Cheats on: otherwise the
     * list is empty and the section is not shown (Cheats.panel). Grouped by the file's sections
     */
    private void cheatRows() {
        if (!(act instanceof GameActivity)) return;
        java.util.List<Cheats.Entry> list = ((GameActivity) act).cheats();
        if (list.isEmpty()) return;
        head(act.getString(R.string.cheats_title));
        note(act.getString(R.string.cheats_caution));
        java.util.Set<String> on = Prefs.cheatsOn(act, game());
        String sec = null;
        for (Cheats.Entry e : list) {
            if (!e.section.equals(sec)) {
                sec = e.section;
                if (!sec.isEmpty()) { TextView s = note(sec); s.setTypeface(Typeface.DEFAULT_BOLD); }
            }
            android.widget.CheckBox b = new android.widget.CheckBox(act);
            b.setText(e.name);
            b.setChecked(on.contains(e.key));
            b.setOnCheckedChangeListener((v, x) -> {
                Prefs.cheatOn(act, game(), e.key, x);
                int r = Native.cheatSet(e.key, x);
                if (r != 1) Native.note("[RED] [nxlaunch] cheat \"" + e.key + "\" " + (x ? "on" : "off") + ": the host did not take it (" + r + (r == 0 ? ": no plain cheat, see the cheats lines above" : r == -1 ? ": no such cheat" : ": not in this host") + ")");
            });
            box.addView(b);
        }
    }

    /** General: the panel's own look, Pause, Stop and Back to the game */
    private void general() {
        note("The game runs on behind this panel; every change applies now and is kept, except those marked for the next start.");
        panelRows();
        if (!ModsPanel.shows()) cheatRows();   // PEANUTS: the cheat switches are in the Mods tab when it shows

        Button pause = new Button(act);   // the game suspended (clock, graphics, threads, audio) until a tap on the screen, or A / Start: GameActivity.pause
        pause.setText("Pause the game");
        pause.setOnClickListener(v -> { close(); if (act instanceof GameActivity) ((GameActivity) act).pause(); });
        LinearLayout.LayoutParams pl = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        pl.topMargin = Math.round(24 * getResources().getDisplayMetrics().density);
        box.addView(pause, pl);
        android.widget.CheckBox ret = new android.widget.CheckBox(act);
        ret.setText("Pause when the game comes back from the background");
        ret.setChecked(Prefs.pauseOnReturn(act, game()));
        ret.setOnCheckedChangeListener((b, on) -> Prefs.pauseOnReturn(act, game(), on));
        box.addView(ret);
        Button stop = new Button(act);
        stop.setText("Stop the game");
        stop.setOnClickListener(v -> padDialog(new dev.peanuts.ui.Sheet(act).setTitle("Stop the game?").setMessage("The game ends; unsaved progress is lost. The log stays for Share log.")
                .setPositiveButton("Stop", (d, w) -> { Native.note("stopped by the user"); ExitWatch.stopped(); dev.peanuts.online.OnlineBeat.end(act); /* PEANUTS: the online start's end to Nextendo */ dev.peanuts.launch.PlayTime.stopped(act); /* PEANUTS: the kill skips onDestroy, so the play time and Last run are written here */ if (act instanceof GameActivity) ((GameActivity) act).backToFrontend(); android.os.Process.killProcess(android.os.Process.myPid()); })
                .setNegativeButton("Keep running", null).show()));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = Math.round(24 * getResources().getDisplayMetrics().density);
        box.addView(stop, lp);
        Button done = new Button(act);
        done.setText("Back to the game");
        done.setOnClickListener(v -> close());
        box.addView(done, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
    }

    /**
     * Resolution: this game's Game resolution (the same choices and the same setting as Game settings › Game resolution), only for a game whose profile has a lever
     * (Profile.hasResolution). A game with graphics_scale rows changes now: the host takes the choice's graphics scale and operation mode and posts the console's change
     * notifications, which the game answers by querying them again and resizing its scenes (Native.graphicsModeSet, hle_oe.c nxhost_graphics_mode_set). A window_fn
     * game takes it at the next start. A game with one docked and one handheld row gets those two as radio buttons instead (Profile.modes).
     * A game with Resolution presets (ResPresets) gets them instead: the preset's window changes now, its 3D scene at the next start (the RomFS overlay is read at boot);
     * under Advanced the window row follows as before.
     */
    private void resolutionRow() {
        Profile p = Profile.of(game());
        if (p == null || !p.hasResolution()) return;
        head("Resolution");
        boolean now = p.resolutionLive() && act instanceof GameActivity;
        java.util.List<ResPresets.Preset> ps = ResPresets.presets(p);
        if (!ps.isEmpty()) {
            String rc = Prefs.resolutionChoice(act, game());
            boolean simple = Prefs.simpleRes(act, game());   // the tester rows are off (Settings › Help): the profile's choices alone
            Button pr = row(ID_RES_PRESET, "Resolution", ResPresets.ADVANCED.equals(rc) && simple ? "Custom setup" : ResPresets.label(ps, rc));
            pr.setOnClickListener(v -> {
                String recPreset = Prefs.rec(act, game(), Recommend.RES_PRESET);
                String[] labels = new String[simple ? ps.size() : ps.size() + 1];   // the same choices and words as Game settings › Resolution
                for (int k = 0; k < ps.size(); k++) labels[k] = ResPresets.itemText(ps.get(k), k == 0, ps.get(k).id.equals(recPreset));
                if (!simple) labels[ps.size()] = "Advanced (for testers)\nwindow and 3D scene set apart";
                ResPresets.Preset cur0 = ResPresets.of(ps, Prefs.resolutionChoice(act, game()));
                new dev.peanuts.ui.Sheet(act).setTitle("Resolution").setSingleChoiceItems(labels, cur0 != null ? ps.indexOf(cur0) : simple ? -1 : ps.size(), (d, w) -> {
                    Prefs.resPreset(act, game(), w < ps.size() ? ps.get(w).id : ResPresets.ADVANCED);   // the game's own setting: the next start takes it too
                    if (now) {
                        int[] m = p.resolutionLive(Prefs.startWindow(act, game()));
                        if (m != null && !Native.graphicsModeSet(m[0], m[1])) Native.note("Resolution: this host cannot change the window live; it applies at the next start");
                    }
                    d.dismiss();
                    restyle(ID_RES_PRESET);
                }).setNegativeButton("Cancel", null).show();
            });
            note(ResPresets.NOTE + " Kept for this game (the same setting as Game settings › Resolution).");
            if (!ResPresets.ADVANCED.equals(rc) || simple) return;
        }
        String winTitle = ps.isEmpty() ? "Game resolution" : "Advanced \u00b7 Window";
        String cur = Prefs.gameWindow(act, game());
        String[] modes = p.modes();
        if (modes != null) {   // a game with one docked and one handheld row (Profile.modes): those two radio buttons only, drawn as the Frame rate cap's
            RadioGroup g = new RadioGroup(act);
            for (int k = 0; k < 2; k++) { RadioButton b = new RadioButton(act); b.setId(ID_RES + 1 + k); b.setText(p.modeLabel(k)); g.addView(b); }
            if (p.modeOf(cur) >= 0) g.check(ID_RES + 1 + p.modeOf(cur));   // Original shows as Docked (Profile.modeOf)
            g.setOnCheckedChangeListener((gr, id) -> {
                Prefs.gameWindow(act, game(), modes[id - ID_RES - 1]);   // the game's own setting: the next start takes it too
                if (!ps.isEmpty()) Prefs.resPreset(act, game(), ResPresets.ADVANCED);   // a window chosen under Advanced keeps Advanced
                if (now) {
                    int[] m = p.resolutionLive(Prefs.gameWindow(act, game()));
                    if (m != null && !Native.graphicsModeSet(m[0], m[1])) Native.note("Game resolution: this host cannot change it live; it applies at the next start");
                }
                restyle(id);
            });
            box.addView(g);
            return;
        }
        Button r = row(ID_RES, winTitle, (Prefs.ownWindow(act, game()) ? "" : "Default · ") + Prefs.windowName(cur, false));
        r.setOnClickListener(v -> {
            String[] labels = new String[Prefs.WINDOWS.length + 1];
            labels[0] = "Default (" + Prefs.windowName(Prefs.defaultWindow(act, game()), false) + ")";
            { Profile lp = Profile.of(game()); for (int li = 0; li < Prefs.WINDOWS.length; li++) labels[li + 1] = lp != null ? lp.windowLabel(Prefs.WINDOWS[li], Prefs.WINDOW_NAMES[li]) : Prefs.WINDOW_NAMES[li]; }   // a choice the game draws at another size says so (Profile.windowLabel)
            int checked = Prefs.ownWindow(act, game()) ? 1 + Math.max(0, java.util.Arrays.asList(Prefs.WINDOWS).indexOf(cur)) : 0;
            new dev.peanuts.ui.Sheet(act).setTitle(winTitle).setSingleChoiceItems(labels, checked, (d, w) -> {
                Prefs.gameWindow(act, game(), w == 0 ? null : Prefs.WINDOWS[w - 1]);   // the game's own setting: the next start takes it too
                if (!ps.isEmpty()) Prefs.resPreset(act, game(), ResPresets.ADVANCED);   // a window chosen under Advanced keeps Advanced
                if (now) {
                    int[] m = p.resolutionLive(Prefs.gameWindow(act, game()));
                    if (m != null && !Native.graphicsModeSet(m[0], m[1])) Native.note("Game resolution: this host cannot change it live; it applies at the next start");
                }
                d.dismiss();
                restyle(ID_RES);
            }).setNegativeButton("Cancel", null).show();
        });
        note(now ? "Applies now: the game resizes its picture within a few frames. Kept for this game (the same setting as Game settings › Game resolution)."
                + (p.resolution.contains("/console") ? " The larger sizes run the game as on a docked console." : "")
                : "Applies at the next start (the same setting as Game settings › Game resolution).");
    }

    /** Picture: Fit / Stretch and the size (GameActivity.picture: live through DM_CTL, kept for this game), then the position on this screen (TouchControls) */
    private void picture() {
        head("Picture");
        GameActivity ga = act instanceof GameActivity ? (GameActivity) act : null;
        boolean live = ga != null && ga.live();
        boolean st = live ? ga.runStretch() : Prefs.stretch(act, game());   // what the game shows now (an env.txt line may have set it), else what the next start uses
        int sz = live ? ga.runPictureSize() : Prefs.pictureSize(act, game());
        RadioGroup fit = new RadioGroup(act);
        fit.setOrientation(RadioGroup.HORIZONTAL);
        String noFill = GameSettings.noFill(act, game());   // null for a game that can fill, else the line that says why Fill is not offered
        boolean canFill = noFill == null;   // PEANUTS: Display > Fill for a game whose view follows the screen's shape (GameSettings.fillable)
        boolean fillRun = ga != null && ga.runFill();   // PEANUTS: whether this run started with Fill
        String[] names = canFill ? new String[] {"Fit", "Stretch", "Fill"} : new String[] {"Fit", "Stretch"};   // PEANUTS: Fill
        for (int i = 0; i < names.length; i++) { RadioButton b = new RadioButton(act); b.setId(ID_FIT + i); b.setText(names[i]); fit.addView(b); }
        fit.check(ID_FIT + (canFill && GameSettings.filling(act, game()) ? 2 : st ? 1 : 0));   // PEANUTS: Fill
        box.addView(fit);
        TextView sl = new TextView(act);
        SeekBar ss = new SeekBar(act);
        ss.setMax(PictureFit.steps());
        ss.setProgress(PictureFit.stepOfSize(sz));
        ss.setKeyProgressIncrement(1);   // the D-pad's left / right: 5 % a press
        Runnable label = () -> sl.setText("Size " + PictureFit.sizeOfStep(ss.getProgress()) + " %" + (ss.getProgress() == PictureFit.steps() ? " (full)" : ""));
        label.run();
        Runnable send = () -> { if (ga != null) ga.picture(fit.getCheckedRadioButtonId() == ID_FIT + 1, PictureFit.sizeOfStep(ss.getProgress())); };
        // PEANUTS begin: Fill is kept at once and applies at the next start (the game's own shape number is set before its code is sealed: aspect_plan.h);
        // Fit and Stretch after Fill clear it. One line says when this run and the stored choice differ
        TextView fillNow = new TextView(act);
        Runnable fillNote = () -> {
            boolean want = canFill && GameSettings.filling(act, game());
            fillNow.setVisibility(canFill && want != fillRun ? VISIBLE : GONE);
            fillNow.setText(want ? "Restart the game to apply Fill." : "Restart the game to leave Fill.");
        };
        fit.setOnCheckedChangeListener((g, id) -> {
            if (canFill) {
                if (id == ID_FIT + 2) Prefs.aspect(act, game(), ScreenShape.CHOICE);
                else if (GameSettings.filling(act, game())) Prefs.aspect(act, game(), null);
                fillNote.run();
            }
            send.run();
        });
        // PEANUTS end
        ss.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar b, int v, boolean user) { label.run(); send.run(); }
            @Override public void onStartTrackingTouch(SeekBar b) {}
            @Override public void onStopTrackingTouch(SeekBar b) {}
        });
        if (canFill) { box.addView(fillNow); fillNote.run(); }   // PEANUTS: Fill's restart line, under the three choices
        else note(noFill);   // where Fill is not offered, one line under Fit and Stretch says so (#362)
        box.addView(sl);
        box.addView(ss);
        if (canFill) note("Fill makes the game draw for this screen's shape, so nothing is stretched and there are no bars: from the next start."
                + (Profile.of(game()).aspectUntested ? " Untested on this game: it may look wrong or not start; pick Fit to go back." : ""));   // PEANUTS
        note(dev.peanuts.smooth.DevView.panel(act, live ? "Fit keeps the game's shape, Stretch fills the screen; below 100 % the picture is smaller, with black around it. Applies now, kept for this game."
                : "Applies at the next start (this run takes no live changes: DM_CTL is off)."));   // PEANUTS: Developer view off: player words (DevView.panel)
        rows.position(box);
    }

    /** The game's restart options in a group (game.tsv option_group), each one radio choice like the Frame rate cap: Default, then each member; applies at the next start */
    // PEANUTS begin: option groups in Performance
    private void optionGroupRows() {
        if (!(act instanceof GameActivity)) return;
        Profile prof = Profile.of(game());
        if (prof == null || prof.optionGroups.isEmpty()) return;
        int n = 0;
        for (Profile.OptionGroup grp : prof.optionGroups) {
            java.util.List<Profile.Option> members = Profile.groupMembers(prof.options, grp.name);
            if (members.isEmpty() || n == 16) continue;   // 16 groups at most: their ids stay in ID_OPT_GROUP's range
            Profile.Option cur = Profile.groupChoice(prof.options, grp.name, env -> Prefs.gameOption(act, game(), env));
            int base = ID_OPT_GROUP + 16 * n++;
            head(grp.label);
            RadioGroup rg = new RadioGroup(act);
            for (int k = 0; k <= members.size() && k < 16; k++) {
                RadioButton b = new RadioButton(act); b.setId(base + k); b.setText(k == 0 ? "Default" : members.get(k - 1).label); rg.addView(b);
                if (k > 0 && members.get(k - 1) == cur) rg.check(base + k);
            }
            if (cur == null) rg.check(base);
            rg.setOnCheckedChangeListener((gr, id) -> {
                int k = id - base;
                Prefs.gameOptionGroup(act, game(), grp.name, k == 0 ? null : members.get(k - 1).env);
                restyle(id);
            });
            box.addView(rg);
            note("Applies at the next start.");
        }
    }
    // PEANUTS end

    /** The panel itself: its size (width, row height) and its text size, for every game, applied at once */
    private void panelRows() {
        head("Panel");
        String[] what = {"Size", "Text size"};
        int[] ids = {ID_SIZE, ID_TEXT}, cur = {Prefs.panelSize(act), Prefs.panelText(act)};
        for (int k = 0; k < 2; k++) {
            TextView l = new TextView(act); l.setText(what[k]); box.addView(l);
            RadioGroup g = new RadioGroup(act);
            g.setOrientation(RadioGroup.HORIZONTAL);
            for (int i = 0; i < PanelLook.NAMES.length; i++) { RadioButton b = new RadioButton(act); b.setId(ids[k] + i); b.setText(PanelLook.NAMES[i]); g.addView(b); }
            g.check(ids[k] + cur[k]);
            int base = ids[k];
            g.setOnCheckedChangeListener((gr, id) -> {
                if (base == ID_SIZE) Prefs.panelSize(act, id - base); else Prefs.panelText(act, id - base);
                restyle(id);
            });
            box.addView(g);
        }
    }

    /**
     * A shortcut to this game's Button mapping (DM_PAD_MAP), which the host reads only at its start: one compact row under the "Next start" heading, "Button mapping"
     * then the mapping's summary in grey and a chevron. A borderless Button, so that look() gives it the panel's row height and text size and the D-pad can focus it.
     * Game language is set in the launcher only (Game settings › Game language).
     */
    private void nextStartRows() {
        if (!(act instanceof GameActivity)) return;
        GameActivity ga = (GameActivity) act;
        head("Next start");
        Profile prof = Profile.of(game());
        if (prof != null && !prof.options.isEmpty()) {
            for (Profile.Option opt : prof.options) {
                if (opt.live) continue;
                if (!opt.group.isEmpty()) continue;   // PEANUTS: option groups show in Performance (optionGroupRows)
                android.widget.CheckBox cb = new android.widget.CheckBox(act);
                cb.setText(opt.label);
                Profile.Option source = Profile.findImpliedBy(prof.options, opt, env -> Prefs.gameOption(act, game(), env));
                if (source != null) {
                    cb.setChecked(true);
                    cb.setEnabled(false);
                } else {
                    cb.setChecked(Prefs.gameOption(act, game(), opt.env));
                    cb.setOnCheckedChangeListener((b, on) -> {
                        Prefs.gameOption(act, game(), opt.env, on);
                        if (opt.hasImplies()) build();
                    });
                }
                box.addView(cb);
            }
        }
        String sum = PadMapUi.label(act, game());
        Button map = row(ID_MAP, "Button mapping", sum);
        map.setContentDescription("Button mapping: " + sum + ", applies at the next start");
        map.setOnClickListener(v -> PadMapUi.forGame(act, ga.game(), () -> restyle(ID_MAP)));
    }

    /**
     * One compact row: the label, then the value in grey and a chevron. A borderless Button, so that look() gives it the panel's row height and text size and the
     * D-pad can focus it.
     */
    private Button row(int id, String label, String value) {
        Button map = new Button(act);
        map.setId(id);
        map.setAllCaps(false);
        TypedValue bg = new TypedValue();
        act.getTheme().resolveAttribute(android.R.attr.selectableItemBackground, bg, true);
        map.setBackgroundResource(bg.resourceId);   // a list row with the focus and press highlight, not a raised default Button
        map.setStateListAnimator(null);
        map.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        map.setTextColor(new TextView(act).getTextColors());   // the colour of the panel's other rows
        map.setTextSize(14);
        map.setSingleLine(true);
        map.setEllipsize(android.text.TextUtils.TruncateAt.END);
        map.setMinWidth(0);
        map.setMinimumWidth(0);
        int pv = Math.round(4 * getResources().getDisplayMetrics().density);
        map.setPadding(0, pv, 0, pv);
        android.text.SpannableStringBuilder t = new android.text.SpannableStringBuilder(label + "  ");
        int from = t.length();
        t.append(value).append("  ›");
        t.setSpan(new android.text.style.ForegroundColorSpan(Color.LTGRAY), from, t.length(), android.text.Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        map.setText(t);
        box.addView(map, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        return map;
    }

    /**
     * Player 1 (PadOrder): the gamepad on player 1, and a choice of the gamepads connected or Automatic (an external controller before a phone's own gamepad-like
     * device). Applies at once and is kept for every game, by the device's descriptor.
     */
    private void playerOneRow() {
        if (!(act instanceof GameActivity)) return;
        GameActivity ga = (GameActivity) act;
        java.util.List<PadOrder.Pad> pads = ga.gamepads();
        if (pads.isEmpty()) return;
        head("Controllers");
        PadOrder.Pad one = ga.playerOne();
        String chosen = Prefs.padFirst(act);
        Button b = row(ID_ONE, "Player 1", (one != null ? one.name : "none") + (chosen.isEmpty() ? " (automatic)" : ""));
        b.setOnClickListener(v -> {
            String[] names = new String[pads.size() + 1];
            names[0] = "Automatic";
            int checked = 0;
            for (int i = 0; i < pads.size(); i++) { names[i + 1] = pads.get(i).name; if (!chosen.isEmpty() && chosen.equals(pads.get(i).key)) checked = i + 1; }
            padDialog(new dev.peanuts.ui.Sheet(act).setTitle("Player 1").setSingleChoiceItems(names, checked, (d, w) -> {
                ga.choosePlayerOne(w == 0 ? "" : pads.get(w - 1).key);
                d.dismiss();
                restyle(ID_ONE);
            }).setNegativeButton("Cancel", null).show());
        });
    }

    /** Twice a second while open: what the game runs at, which caps it can hold, and the frame generation's state */
    private void refresh() {
        if (!open || tab != TAB_PERF) return;   // only Performance has live lines (showTab calls it again)
        String[] f = Native.fpsCapStatus().split(" ");
        int cap = Integer.parseInt(f[0]), rates = Integer.parseInt(f[1]), now = Integer.parseInt(f[2]);
        if (Prefs.limited(game())) {   // the frame limiter's caps are always available
            // The overlay shows the frame rate, the cap is checked above; one line only when the limit holds another rate: a game whose frame step moves in whole
            // vsyncs (hle_fpslock.c dm_fps_limit_step) runs 45 and 40 at 30, at full speed
            int chosen = Prefs.paceCap(act, game()), held = f.length > 3 ? Integer.parseInt(f[3]) : 0;
            boolean other = now > 0 && chosen > 0 && held > 0 && 60 % chosen != 0 && held < chosen;
            boolean startedOwned = act instanceof GameActivity && ((GameActivity)act).gameOwnedAtStart();
            boolean restart = act instanceof GameActivity ? ((GameActivity)act).fpsRestartRequired(chosen) : (chosen == FrameRateCaps.GAME_OWNED) != startedOwned;
            String runs = Prefs.screenRunsNote(act, game());   // PEANUTS: a stored 90 or 120 above the display's highest rate runs at that rate
            boolean heat = f.length > 4 && f[4].equals("1");   // PEANUTS: held for heat (the thermal cap; a profile's thermal_cap)
            fpsNow.setVisibility(heat || restart || other || runs != null ? VISIBLE : GONE);   // PEANUTS: heat
            if (heat) fpsNow.setText(Prefs.HEAT_TEXT);   // PEANUTS
            else if (restart) fpsNow.setText("Restart the game to apply " + Prefs.paceLabel(chosen) + ".");
            else if (other) fpsNow.setText("This game moves in whole frames: " + chosen + " fps runs at " + held + " fps, at full game speed.");
            else if (runs != null) fpsNow.setText(runs);
        } else {
            // PEANUTS: the caps the host holds now, 40 and 45 too (Prefs.offeredCaps, the stats page and adb take the same); its answer counts once the game presents
            int[] choices = FrameRateCaps.targetMenu(), offered = Prefs.offeredCaps(act, game(), cap >= 0 && now > 0 ? rates : -1);
            for (int i = 0; i < choices.length; i++) {
                int v = choices[i];
                caps.getChildAt(i).setEnabled(v == 0 || cap >= 0 && FrameRateCaps.contains(offered, v));
            }
            // No cap in this build, or a game that picks its own frame rate: no choices (they would do nothing), one line instead
            // (rates is 0 too until the game's main is loaded: only a game that presents, now > 0, is known to pick its own)
            boolean own = cap >= 0 && rates == 0 && now > 0;
            caps.setVisibility(VISIBLE);
            if (cap >= 0 && now > 0) { Prefs.ownRate(act, game(), own); Prefs.hostRates(act, game(), rates); }   // remember native-rate-only titles for Game settings; PEANUTS: and the rates it holds
            String s = cap < 0 ? "This build has no frame rate cap."
                    : now <= 0 ? "Starting…"
                    : own ? "This game picks its own frame rate."
                    : "Now " + now + " fps" + (cap > 0 ? ", capped at " + cap : ", the game's own") + "." + (f.length > 4 && f[4].equals("1") ? " " + Prefs.HEAT_TEXT : "");   // PEANUTS: held for heat
            fpsNow.setText(dev.peanuts.smooth.DevView.panel(act, s));   // PEANUTS: Developer view off: player words
        }
        if (lsfgNow != null) { String st = Native.frameGenStatus(); int sp = st.indexOf(' '); lsfgNow.setText(dev.peanuts.smooth.DevView.frameGen(act, st, "Now: " + (sp > 0 ? st.substring(sp + 1) : st))); }   // PEANUTS: Developer view off: the state in player words
        removeCallbacks(tick);   // a change calls refresh too: one loop, not one more per change
        postDelayed(tick, 500);
    }
}
