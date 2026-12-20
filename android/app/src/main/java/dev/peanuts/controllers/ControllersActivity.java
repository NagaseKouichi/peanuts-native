package dev.peanuts.controllers;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.hardware.BatteryState;
import android.hardware.display.DisplayManager;
import android.hardware.input.InputManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

import dev.nxnative.android.BananaBackgroundView;
import dev.nxnative.android.ControllersBridge;
import dev.nxnative.android.R;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.PUi;
import dev.peanuts.users.Bottom;

/**
 * Settings › Controls › Controllers, and the game menu's Controllers: the players as tabs (1 to 8), and for each the controller on it, drawn live (PadView:
 * what you press lights up, the sticks move), its type, buttons, set-up, sticks and rumble, and Test every button (where a press only lights up). On a device with a second screen (the Thor's bottom one) the
 * drawing shows there, big, while the page stays on the top screen; on one screen it heads the player's card. The set-up ("press the button that lights up",
 * SetupSteps) runs on the same page, one input at a time; its Back, Skip and Cancel are touch only, because every press of the controller is an answer.
 * Settings are kept per controller model (PadPrefs); a running game takes them when it comes back to the screen (GameActivity). Outside a game the players
 * follow the order a game gives them: the chosen player 1, the handheld's own controls in the hands, external controllers, the handheld's at a TV; over a
 * game, the game's own players (open's players).
 */
public final class ControllersActivity extends Activity implements InputManager.InputDeviceListener, DisplayManager.DisplayListener {
    private static final long SETTLE_MS = 700;   // after a step, the next waits this long: one press never fills two steps
    private static final long HELD_MS = 1000;    // a press held longer is no answer in the set-up
    private static final long QUIT_MS = 2000;    // B held this long leaves the set-up (or its end), + and − held together Test every button, with the controller alone
    private static final int PAGE = 0, BUTTONS = 1, STICKS = 2, WIZARD = 3, DONE = 4, TEST = 5;

    private static final class DeviceCaps {
        final String descriptor;
        volatile boolean batteryDone, vibratorDone, gyroDone;
        volatile boolean batteryProbing, vibratorProbing, gyroProbing;
        volatile int batteryPct = -1;
        volatile Vibrator vibrator;
        volatile boolean gyro;

        DeviceCaps(String descriptor) { this.descriptor = descriptor; }
    }

    private static final java.util.concurrent.ConcurrentHashMap<Integer, DeviceCaps> CAPS = new java.util.concurrent.ConcurrentHashMap<>();
    private static final java.util.concurrent.ExecutorService PROBE = new java.util.concurrent.ThreadPoolExecutor(
            0, 12, 30L, java.util.concurrent.TimeUnit.SECONDS,
            new java.util.concurrent.SynchronousQueue<>(),
            r -> { Thread t = new Thread(r, "pad-probe"); t.setDaemon(true); return t; },
            new java.util.concurrent.ThreadPoolExecutor.AbortPolicy());
    private static volatile java.lang.ref.WeakReference<ControllersActivity> activeUi;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private FrameLayout frame;
    private BananaBackgroundView bananas;   // the theme's background, moving as on the other pages
    private LinearLayout content;
    private Bottom bottom;
    private InputManager im;
    private DisplayManager dm;
    private final InputDevice[] slots = new InputDevice[8];   // each player's controller, null for none
    private final List<InputDevice> spare = new ArrayList<>();   // connected, not a player (over a game)
    private int[] gamePlayers;     // over a game: each player's device id (-1 none), else null
    private int player;            // 0..7
    private int mode = PAGE;
    private final List<PadView> views = new ArrayList<>();   // the drawings of the shown controller (top and bottom screen)
    private final List<TextView> hints = new ArrayList<>();
    private StickView[] stickViews;
    private TextView[] stickNotes;

    // the Buttons list
    private String capture;        // the Switch button waiting for a press, null for none
    private String focusedRow;

    // the set-up
    private SetupSteps wizard;
    private String wizardKey;      // the controller being set up (its descriptor): it keeps the set-up even if it moves to another player
    private String wizardName, wizardDrawing;   // its name and drawing, still shown while it is away
    private TextView wizardPrompt, wizardCount, wizardNote;
    private View wizardBar;
    private Button wizardBack, wizardSkip, wizardSymbols;
    private LinearLayout stepList;
    private long settleUntil;
    private final Map<Integer, Long> downAt = new HashMap<>();
    private long quitDown;
    private final Set<Integer> pageDown = new HashSet<>();   // keys that went down on the page: only their release acts (not one held over from the set-up); in Test every button, the keys held
    private TextView testLine;     // Test every button: what was pressed last
    private TextView statusText;
    private PUi.Setting rumbleRow, motionRow;
    private boolean rumbleActive;
    private final List<TextView> doneCapValues = new ArrayList<>();

    public static void open(Context c) { open(c, null, null); }

    /** Over a game: players, each player's device id (-1 for none), so the tabs are the game's players; titleId, whose own Button mapping is the base */
    public static void open(Context c, int[] players, String titleId) {
        Intent i = new Intent(c, ControllersActivity.class);
        if (players != null) i.putExtra("players", players);
        if (titleId != null) i.putExtra("title", titleId);
        c.startActivity(i);
    }

    /**
     * The Button mapping a controller's own goes over here: Settings' (for every game), also over a game. A controller's own map is kept for every game, so it
     * is kept as what differs from Settings', not from the one game's; in a game with its own mapping it goes over that one (gameOwnMap)
     */
    private String base() { return ControllersBridge.padMap(this, null); }

    /** Over a game with a Button mapping of its own (Game settings): the controller's own buttons go over that one in it */
    private boolean gameOwnMap() { String t = getIntent().getStringExtra("title"); return t != null && !ControllersBridge.padMap(this, t).equals(base()); }

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        gamePlayers = getIntent().getIntArrayExtra("players");
        if (saved != null) { player = saved.getInt("player"); int m = saved.getInt("mode"); mode = m == BUTTONS || m == STICKS || m == TEST ? m : PAGE; }
        LinearLayout root = new LinearLayout(this);
        root.setBackgroundColor(PUi.col(this, R.color.bn_bg));
        frame = new FrameLayout(this);
        bananas = new BananaBackgroundView(this);
        frame.addView(bananas, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        root.addView(frame, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1));
        FrameLayout inline = new FrameLayout(this);   // Bottom's place on one screen: never used, the drawing heads the page there
        root.addView(inline, new LinearLayout.LayoutParams(0, 0));
        setContentView(root);
        bottom = new Bottom(this, inline);
        ControllersBridge.watch(getWindow());
        im = getSystemService(InputManager.class);
        dm = getSystemService(DisplayManager.class);
    }

    @Override protected void onSaveInstanceState(Bundle out) { super.onSaveInstanceState(out); out.putInt("player", player); out.putInt("mode", mode); }

    @Override protected void onStart() {
        super.onStart();
        activeUi = new java.lang.ref.WeakReference<>(this);
        im.registerInputDeviceListener(this, ui);
        dm.registerDisplayListener(this, ui);
        bottom.start();
        bananas.setRunning(true);
        scan();
        for (InputDevice d : slots) if (d != null) probeBattery(d);
        render();
    }

    @Override protected void onStop() {
        if (!isFinishing() && !isChangingConfigurations()) PadPrefs.pageLeft(this);   // to the background (Home, another app): the game it was opened over pauses on its return as usual
        java.lang.ref.WeakReference<ControllersActivity> ref = activeUi;
        if (ref != null && ref.get() == this) activeUi = null;
        im.unregisterInputDeviceListener(this);
        dm.unregisterDisplayListener(this);
        bottom.stop();
        bananas.setRunning(false);
        ui.removeCallbacksAndMessages(null);
        super.onStop();
    }

    @Override public void onConfigurationChanged(Configuration c) { super.onConfigurationChanged(c); render(); }   // turned, or a controller came: the set-up goes on

    @Override public void onInputDeviceAdded(int id) { scan(); render(); }
    @Override public void onInputDeviceRemoved(int id) { CAPS.remove(id); scan(); render(); }
    @Override public void onInputDeviceChanged(int id) {
        InputDevice d = InputDevice.getDevice(id);
        if (d != null && (CAPS.containsKey(id) || PadPrefs.gamepad(d))) probe(d, true);
    }
    @Override public void onDisplayAdded(int id) { render(); }
    @Override public void onDisplayRemoved(int id) { render(); }
    @Override public void onDisplayChanged(int id) { }

    // ---- Who is which player ----

    /** The connected controllers, as the game gives them players (or as the game that opened the page has them) */
    private void scan() {
        InputDevice was = shown();
        Set<Integer> connectedIds = new HashSet<>();
        List<InputDevice> all = new ArrayList<>();
        for (int id : im.getInputDeviceIds()) {
            connectedIds.add(id);
            InputDevice d = InputDevice.getDevice(id);
            if (PadPrefs.gamepad(d)) all.add(d);
        }
        CAPS.keySet().retainAll(connectedIds);
        java.util.Arrays.fill(slots, null);
        spare.clear();
        if (gamePlayers != null) {
            for (int p = 0; p < slots.length && p < gamePlayers.length; p++)
                for (InputDevice d : all) if (d.getId() == gamePlayers[p]) { slots[p] = d; all.remove(d); break; }
            spare.addAll(all);
        } else {
            order(this, all);
            for (int i = 0; i < all.size(); i++) { if (i < slots.length) slots[i] = all.get(i); else spare.add(all.get(i)); }
        }
        String wasDesc = was == null ? null : was.getDescriptor();
        if (wasDesc != null) for (int p = 0; p < slots.length; p++) if (slots[p] != null && wasDesc.equals(slots[p].getDescriptor())) player = p;   // the same controller stays shown
    }

    /** Settings' picture for the page: player 1's controller as it looks (the generic pad with none) */
    public static View picture(Activity a) {
        List<InputDevice> all = new ArrayList<>();
        for (int id : a.getSystemService(InputManager.class).getInputDeviceIds()) { InputDevice d = InputDevice.getDevice(id); if (PadPrefs.gamepad(d)) all.add(d); }
        order(a, all);
        PadView v = layered(new PadView(a));
        if (all.isEmpty()) { v.kind("generic").layout(PadSetup.UNKNOWN); }
        else { InputDevice d = all.get(0); String kind = PadView.kind(PadPrefs.kind(d)); v.kind(kind).layout(PadPrefs.get(a, d).layout).parts(keys(PadSetup.parts(kind, d.getVendorId(), d.getProductId(), PadPrefs.parts(a, d)))); }
        return v.tilt(PadView.PAGE_TILT);
    }

    /** Settings' Controllers row follows controllers that come and go while it shows: its picture (at index 0 of the row) and its line */
    public static void follow(Activity a, LinearLayout row, TextView line) {
        InputManager im = a.getSystemService(InputManager.class);
        InputManager.InputDeviceListener l = new InputManager.InputDeviceListener() {
            @Override public void onInputDeviceAdded(int id) { again(); }
            @Override public void onInputDeviceRemoved(int id) { again(); }
            @Override public void onInputDeviceChanged(int id) { }
            private void again() {
                ViewGroup.LayoutParams lp = row.getChildAt(0).getLayoutParams();
                row.removeViewAt(0);
                row.addView(picture(a), 0, lp);
                line.setText(summary(a));
            }
        };
        row.addOnAttachStateChangeListener(new View.OnAttachStateChangeListener() {
            @Override public void onViewAttachedToWindow(View v) { im.registerInputDeviceListener(l, new Handler(Looper.getMainLooper())); }
            @Override public void onViewDetachedFromWindow(View v) { im.unregisterInputDeviceListener(l); }
        });
    }

    /** The controllers connected now (Android's input devices that are gamepads), as Settings' line and the phone's Controls card count them */
    private static List<InputDevice> gamepads(Activity a) {
        List<InputDevice> all = new ArrayList<>();
        for (int id : a.getSystemService(InputManager.class).getInputDeviceIds()) { InputDevice d = InputDevice.getDevice(id); if (PadPrefs.gamepad(d)) all.add(d); }
        return all;
    }

    /** How many controllers are connected now (the phone's Controls card) */
    public static int connected(Activity a) { return gamepads(a).size(); }

    /** The count in a card's few words: "None connected", "1 connected", "2 connected" (Settings' own line names them, longer than a card shows) */
    public static String connectedShort(int n) { return n <= 0 ? "None connected" : n + " connected"; }

    /** Settings' line for the page: who is connected, and which player each one is */
    public static String summary(Activity a) {
        List<InputDevice> all = gamepads(a);
        if (all.isEmpty()) return "No controller connected. Buttons, set-up, sticks and rumble for each one";
        order(a, all);
        if (all.size() == 1) return "1 connected: " + name(all.get(0));
        if (all.size() > 3) return all.size() + " connected";
        StringBuilder b = new StringBuilder(all.size() + " connected: ");
        for (int i = 0; i < all.size(); i++) b.append(i == 0 ? "" : ", ").append(name(all.get(i))).append(" is player ").append(i + 1);
        return b.toString();
    }

    /** In the order a game gives them players: the chosen player 1; in the hands the handheld's own controls; external controllers; at a TV the handheld's own last */
    private static void order(Activity a, List<InputDevice> all) {
        String first = ControllersBridge.padFirst(a);
        boolean tv = dev.peanuts.Screens.onTv(a) || dev.peanuts.Screens.tvConnected(a);
        Map<Integer, Integer> ranks = new HashMap<>();
        for (InputDevice d : all) ranks.put(d.getId(), rank(d, first, tv));
        all.sort((x, y) -> {
            int rx = ranks.get(x.getId()), ry = ranks.get(y.getId());
            return rx != ry ? Integer.compare(rx, ry) : Integer.compare(x.getId(), y.getId());
        });
    }

    /** Gamepad buttons plus a left stick (as GameActivity.pad) */
    private static boolean full(InputDevice d) {
        try {
            if (d.getMotionRange(MotionEvent.AXIS_X, InputDevice.SOURCE_JOYSTICK) == null
                    || d.getMotionRange(MotionEvent.AXIS_Y, InputDevice.SOURCE_JOYSTICK) == null) return false;
            boolean[] keys = d.hasKeys(KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B);
            return keys != null && keys.length >= 2 && keys[0] && keys[1];
        } catch (Throwable e) {
            android.util.Log.w("ControllersActivity", "full", e);
            return false;
        }
    }

    /** The chosen player 1; in the hands the handheld's own controls; external controllers; at a TV the handheld's own controls; internal phone devices last (as PadOrder.rank) */
    private static int rank(InputDevice d, String first, boolean tv) {
        if (first != null && !first.isEmpty() && first.equals(d.getDescriptor())) return 0;
        boolean ext = d.isExternal();
        boolean ownCandidate = d.getVendorId() != 0 && (!ext || d.getVendorId() == PadKind.AYN && PadKind.aynOwn(d.getName()));
        if (!ownCandidate && !ext) return 5;
        boolean isFull = full(d);
        if (ownCandidate && isFull) return tv ? 4 : 1;
        if (ext) return isFull ? 2 : 3;
        return 5;
    }

    private InputDevice shown() { return slots[player]; }

    /** The controller the set-up runs for, null while it is away */
    private InputDevice wizardDevice() {
        if (wizardKey == null) return null;
        for (int id : im.getInputDeviceIds()) { InputDevice d = InputDevice.getDevice(id); if (d != null && wizardKey.equals(d.getDescriptor())) return d; }
        return null;
    }

    /** The controller whose drawing shows and whose presses count */
    private InputDevice active() { return mode == WIZARD || mode == DONE ? wizardDevice() : shown(); }

    // ---- Building ----

    private boolean land() { Configuration c = getResources().getConfiguration(); return c.screenWidthDp > c.screenHeightDp; }

    /** The page column's width in dp (PUi.page: 20 dp gutters, at most 960 or 760) */
    private int column() { return Math.min(getResources().getConfiguration().screenWidthDp - 40, land() ? 960 : 760); }

    /** The set-up's tilt: the shoulder steps tip the controller until its shoulders show whole, the triggers at their real height (PadArt sinks them fully at 30) */
    private static final float SHOULDER_STEPS_TILT = 30;

    /**
     * A drawing's size: as wide as it may be (at most maxW, and no higher than maxH), and 0.77 of that high, so a tilt has room above the controller for its
     * shoulders: the drawing draws into a layer of its own size, which cuts what leaves it (PadArt's view is 520 by 360, 0.69)
     */
    private LinearLayout.LayoutParams padSize(int maxW, int maxH) {
        int w = Math.max(80, Math.min(maxW, Math.round(maxH / 0.77f)));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(PUi.dp(this, w), PUi.dp(this, Math.round(w * 0.77f)));
        lp.gravity = Gravity.CENTER_HORIZONTAL;
        return lp;
    }

    private void render() {
        if ((mode == BUTTONS || mode == STICKS || mode == TEST) && shown() == null || mode == DONE && wizardDevice() == null) mode = PAGE;
        if (mode != WIZARD && mode != DONE) { wizard = null; wizardKey = null; }
        views.clear();
        hints.clear();
        doneCapValues.clear();
        stickViews = null;
        wizardPrompt = null;
        testLine = null;
        statusText = null;
        rumbleRow = null;
        motionRow = null;
        rumbleActive = false;
        pageDown.clear();
        frame.removeViews(1, frame.getChildCount() - 1);
        content = PUi.page(this, frame, land() ? 960 : 760);
        ((View) content.getParent()).setFocusable(false);   // the scroll view: with nothing to focus (the set-up's buttons are touch only) a press framed the whole screen
        switch (mode) {
            case BUTTONS: renderButtons(); break;
            case STICKS: renderSticks(); break;
            case TEST: renderTest(); break;
            case WIZARD: renderWizard(); break;
            case DONE: renderDone(); break;
            default: renderPage(); break;
        }
        Feel.page(content, 1);
    }

    /** The drawing of a controller, fed by its own input */
    private PadView padView(Context c, InputDevice d) {
        PadView v = layered(new PadView(c));
        if (c != this) { views.removeIf(o -> o.getContext() != this); hints.removeIf(o -> o.getContext() != this); }   // the second screen built again: its old half is gone
        if (d == null) { v.kind("generic").layout(PadSetup.UNKNOWN); return v; }
        String kind = PadView.kind(PadPrefs.kind(d));
        v.kind(kind).layout(PadPrefs.get(this, d).layout).parts(keys(PadSetup.parts(kind, d.getVendorId(), d.getProductId(), PadPrefs.parts(this, d)))).tilt(PadView.PAGE_TILT).shoulderTilt(true);
        views.add(v);
        return v;
    }

    /**
     * Drawn once into its own layer and reused while nothing on it changes: the page's drifting background redraws the window every frame, and the drawing's
     * planes in perspective cost far more to draw again than a layer
     */
    private static PadView layered(PadView v) { v.setLayerType(View.LAYER_TYPE_HARDWARE, null); return v; }

    private static Map<Integer, String> keys(Map<String, String> parts) {
        Map<Integer, String> m = new HashMap<>();
        for (Map.Entry<String, String> e : parts.entrySet()) { int k = KeyEvent.keyCodeFromString("KEYCODE_" + e.getKey()); if (k != KeyEvent.KEYCODE_UNKNOWN) m.put(k, e.getValue()); }
        return m;
    }

    private TextView hint(Context c, String s) {
        TextView t = PUi.small(c, s);
        t.setGravity(Gravity.CENTER);
        t.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        hints.add(t);
        return t;
    }

    private void say(String s) { for (TextView t : hints) t.setText(s); }

    /** The second screen's half: built for its own context (density, theme), or nothing on one screen */
    private void second(Bottom.Builder b) { bottom.set(bottom.dual() ? b : null); }

    /** The big live drawing on the second screen: the player, the controller, what to do */
    private View testHalf(Context c, InputDevice d, String line) {
        LinearLayout col = new LinearLayout(c);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setGravity(Gravity.CENTER_HORIZONTAL);
        int p = PUi.dp(c, 16);
        col.setPadding(p, p, p, p);
        col.addView(PUi.text(c, "Player " + (player + 1) + (d == null ? "" : ": " + name(d)), 13, R.color.bn_text_2, 700), PUi.fill());
        col.addView(padView(c, d), new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        col.addView(hint(c, line), PUi.fill());
        return col;
    }

    // ---- The page ----

    private void renderPage() {
        InputDevice d = shown();
        boolean dual = bottom.dual(), land = land();
        View tabs = tabs(land);
        content.addView(PUi.header(this, PUi.back(this, v -> finish()), "Controllers", land ? tabs : null));   // wide: the tabs beside the title
        if (!land) PUi.add(content, tabs, 8);
        LinearLayout body = content;
        if (land) { body = PUi.row(this); body.setGravity(Gravity.TOP); PUi.add(content, body, 12); }

        LinearLayout card = PUi.card(this);
        card.setPadding(PUi.dp(this, 16), PUi.dp(this, 12), PUi.dp(this, 16), PUi.dp(this, 14));
        card.addView(PUi.small(this, "Player " + (player + 1)));
        int cardW = land ? (dual ? 300 : 340) : column();
        card.addView(padView(this, d), padSize(cardW - 32, 280));   // as wide as the card
        if (land) body.addView(card, new LinearLayout.LayoutParams(PUi.dp(this, cardW), ViewGroup.LayoutParams.WRAP_CONTENT));
        else PUi.add(body, card, 12);

        LinearLayout right = body;
        if (land) { right = new LinearLayout(this); right.setOrientation(LinearLayout.VERTICAL); right.setPadding(PUi.dp(this, 14), 0, 0, 0); body.addView(right, PUi.weight()); }
        if (d == null) {
            TextView none = PUi.text(this, "No controller", 17, R.color.bn_text, 700);
            none.setGravity(Gravity.CENTER);
            card.addView(none);
            card.addView(hint(this, "Connect a controller by Bluetooth or USB, then press any button on it."));
            if (!spare.isEmpty()) {
                PUi.add(right, PUi.section(this, "Connected, not playing"), land ? 0 : 16);
                LinearLayout list = PUi.add(right, PUi.listCard(this), 6);
                for (InputDevice s : spare) list.addView(item(name(s), PadPrefs.get(this, s).setUp ? "Set up" : "Not set up yet", null));
            }
            PUi.add(right, PUi.small(this, "Games that ask for players open the Players window at their start. What it decides there counts for that game."), 12);
        } else {
            PadSetup s = PadPrefs.get(this, d);
            PadKind k = PadPrefs.kind(d);
            TextView name = PUi.text(this, name(d), 17, R.color.bn_text, 700);
            name.setGravity(Gravity.CENTER);
            card.addView(name);
            String state = status(d);
            statusText = PUi.small(this, state);
            statusText.setGravity(Gravity.CENTER);
            statusText.setVisibility(state.isEmpty() ? View.GONE : View.VISIBLE);
            card.addView(statusText);
            if (!dual) card.addView(hint(this, "Press anything to test it. What you press lights up."));
            LinearLayout row = PUi.row(this);
            row.setGravity(Gravity.CENTER);
            row.addView(PUi.button(this, "Rumble to find", PUi.Kind.TONAL, v -> find(d)), PUi.weight());
            if (player == 0 && others() > 0 && gamePlayers == null) {
                row.addView(PUi.spacer(this), new LinearLayout.LayoutParams(PUi.dp(this, 8), 1));
                row.addView(PUi.button(this, "Change", PUi.Kind.TONAL, v -> change()), PUi.weight());
            }
            PUi.add(card, row, 10);

            LinearLayout list = PUi.add(right, PUi.listCard(this), land ? 0 : 12);
            list.addView(item("Test every button", "Every press only lights up, also B, L and R", v -> { mode = TEST; render(); }));
            list.addView(item("Controller type", type(d, k), null));
            View buttons = item("Buttons", buttonsLine(s), v -> { mode = BUTTONS; render(); });
            list.addView(buttons);
            list.addView(item(s.setUp ? "Set up again" : "Set up", s.setUp ? "Press each button once" : "Not set up yet. Press each button once, about a minute", v -> startWizard(d)));
            list.addView(item("Sticks", "Dead zone " + PadSetup.percent(s.dzLeft) + " and " + PadSetup.percent(s.dzRight), v -> { mode = STICKS; render(); }));
            rumbleActive = vibrator(d) != null;
            rumbleRow = setting("Rumble", rumbleActive ? PadSetup.RUMBLE_NAMES[s.rumble] : sentOnByAyn(d) ? "Not while the AYN Thor's mapping service passes it on" : "Not on this controller", rumbleActive ? v -> rumble(d) : null);
            list.addView(rumbleRow.view);
            motionRow = setting("Motion", motionLine(d), null);
            list.addView(motionRow.view);
            buttons.setFocusedByDefault(true);   // a controller's first press after a touch lands here, not on Back
            if (!buttons.isInTouchMode()) buttons.requestFocus();   // at once: a press right after this must not be undone by a late focus
        }
        LinearLayout all = PUi.add(right, PUi.listCard(this), 12);
        PUi.Setting r = new PUi.Setting(this, "", "Rumble in games", null);
        r.view.removeViewAt(0);
        r.toggle(this, ControllersBridge.rumble(this), (b, on) -> { ControllersBridge.rumble(this, on); Feel.toggled(b, on); }).value("For every controller, and the phone without one. A game can turn it off for itself.");
        all.addView(r.view);
        // the mapping every game starts from (DM_PAD_MAP), under each controller's own buttons: one saved before stays visible and can be reset
        all.addView(item("Button mapping for every game", ControllersBridge.ownPadMap(this) ? "Custom. Each controller's own buttons go over it" : "Default. Each controller's own buttons go over it",
                v -> ControllersBridge.editPadMap(this, this::render)));
        second(c -> testHalf(c, d, d == null ? "No controller. Connect one, then press any button on it." : "Press anything to test it. What you press lights up."));
    }

    /** Tabs 1 to 8, a bar under each player that has a controller; L and R move between them */
    private View tabs(boolean compact) {
        String[] n = {"1", "2", "3", "4", "5", "6", "7", "8"};
        PUi.Segmented seg = new PUi.Segmented(this, n, player, i -> { player = i; mode = PAGE; render(); });
        for (int i = 0; i < n.length; i++) {
            TextView t = (TextView) seg.getChildAt(i);
            if (compact) { t.setLayoutParams(new LinearLayout.LayoutParams(PUi.dp(this, 44), ViewGroup.LayoutParams.WRAP_CONTENT)); t.setPadding(0, 0, 0, 0); }
            t.setContentDescription("Player " + (i + 1) + (slots[i] != null ? ", " + name(slots[i]) : ", no controller"));
            if (slots[i] == null) continue;
            android.graphics.drawable.GradientDrawable bar = PUi.round(i == player ? PUi.col(this, R.color.bn_on_banana) : PUi.col(this, R.color.bn_text_2), PUi.dp(this, 2), 0, 0);
            bar.setSize(PUi.dp(this, 14), PUi.dp(this, 3));
            t.setCompoundDrawablesWithIntrinsicBounds(null, null, null, bar);
            t.setCompoundDrawablePadding(PUi.dp(this, 2));
            t.setPadding(t.getPaddingLeft(), PUi.dp(this, 4), t.getPaddingRight(), PUi.dp(this, 4));
        }
        return seg;
    }

    /** A button's place in a row of buttons: 8 dp from the one before it */
    private LinearLayout.LayoutParams spaced(LinearLayout row) {
        LinearLayout.LayoutParams lp = PUi.wrap();
        if (row.getChildCount() > 0) lp.leftMargin = PUi.dp(this, 8);
        return lp;
    }

    private void step(int delta) { player = ((player + delta) % slots.length + slots.length) % slots.length; mode = PAGE; render(); }

    private PUi.Setting setting(String title, String value, View.OnClickListener l) {
        PUi.Setting r = new PUi.Setting(this, "", title, l == null ? null : Feel.row(l));
        r.view.removeViewAt(0);   // no emoji tile
        r.value(value);
        if (l != null) r.chevron(this); else { r.view.setClickable(false); r.view.setFocusable(false); }
        return r;
    }

    private View item(String title, String value, View.OnClickListener l) { return setting(title, value, l).view; }

    private int others() { int n = 0; for (InputDevice s : slots) if (s != null) n++; return n - 1; }

    private String type(InputDevice d, PadKind k) {
        if (k == PadKind.HANDHELD) return "Handheld, the console's own controls";
        if (k == PadKind.JOYCON && d.getProductId() != 0x2008) return "Pro Controller. One Joy-Con alone has half the buttons: skip the others in the set-up.";
        return "Pro Controller";
    }

    /** Cached device capabilities probed off the UI thread so slow/stalled InputDevice IPC never ANRs */
    private static DeviceCaps caps(InputDevice d) { return probe(d, false); }

    private static void probeBattery(InputDevice d) {
        int devId = d.getId();
        String desc = d.getDescriptor();
        DeviceCaps c = CAPS.get(devId);
        if (c == null || !java.util.Objects.equals(c.descriptor, desc)) return;
        synchronized (c) {
            if (c.batteryProbing) return;
            c.batteryProbing = true;
        }
        startBatteryProbe(devId, d, c);
    }

    private static void startBatteryProbe(int devId, InputDevice d, DeviceCaps c) {
        try {
            PROBE.execute(() -> {
                int oldPct = c.batteryPct;
                int newPct = oldPct;
                try {
                    BatteryState b = d.getBatteryState();
                    if (b != null && b.isPresent() && !Float.isNaN(b.getCapacity())) {
                        int pct = Math.round(b.getCapacity() * 100);
                        newPct = pct >= 0 ? pct : -1;
                    } else {
                        newPct = -1;
                    }
                    c.batteryPct = newPct;
                } catch (Throwable e) {
                    android.util.Log.w("ControllersActivity", "battery", e);
                } finally {
                    synchronized (c) { c.batteryProbing = false; c.batteryDone = true; }
                }
                if (newPct != oldPct) notifyCaps(devId, c);
            });
        } catch (java.util.concurrent.RejectedExecutionException e) {
            synchronized (c) { c.batteryProbing = false; }
        }
    }

    private static DeviceCaps probe(InputDevice d, boolean force) {
        int devId = d.getId();
        String desc = d.getDescriptor();
        DeviceCaps c = CAPS.compute(devId, (k, v) -> v != null && java.util.Objects.equals(v.descriptor, desc) ? v : new DeviceCaps(desc));
        boolean startBat = false, startVib = false, startGyro = false;
        synchronized (c) {
            if ((force || !c.batteryDone) && !c.batteryProbing) { c.batteryProbing = true; startBat = true; }
            if ((force || !c.vibratorDone) && !c.vibratorProbing) { c.vibratorProbing = true; startVib = true; }
            if ((force || !c.gyroDone) && !c.gyroProbing) { c.gyroProbing = true; startGyro = true; }
        }
        if (startBat) startBatteryProbe(devId, d, c);
        if (startVib) {
            try {
                PROBE.execute(() -> {
                    Vibrator oldVib = c.vibrator;
                    Vibrator newVib = oldVib;
                    try {
                        android.os.VibratorManager vm = d.getVibratorManager();
                        Vibrator found = null;
                        if (vm != null) {
                            int[] ids = vm.getVibratorIds();
                            if (ids != null && ids.length > 0) found = vm.getDefaultVibrator();
                        }
                        newVib = found;
                        c.vibrator = newVib;
                    } catch (Throwable e) {
                        android.util.Log.w("ControllersActivity", "vibrator", e);
                    } finally {
                        synchronized (c) { c.vibratorProbing = false; c.vibratorDone = true; }
                    }
                    if ((newVib != null) != (oldVib != null)) notifyCaps(devId, c);
                });
            } catch (java.util.concurrent.RejectedExecutionException e) {
                synchronized (c) { c.vibratorProbing = false; }
            }
        }
        if (startGyro) {
            try {
                PROBE.execute(() -> {
                    boolean oldGyro = c.gyro;
                    boolean newGyro = oldGyro;
                    try {
                        android.hardware.SensorManager sm = d.getSensorManager();
                        newGyro = sm != null && sm.getDefaultSensor(android.hardware.Sensor.TYPE_GYROSCOPE) != null;
                        c.gyro = newGyro;
                    } catch (Throwable e) {
                        android.util.Log.w("ControllersActivity", "sensor", e);
                    } finally {
                        synchronized (c) { c.gyroProbing = false; c.gyroDone = true; }
                    }
                    if (newGyro != oldGyro) notifyCaps(devId, c);
                });
            } catch (java.util.concurrent.RejectedExecutionException e) {
                synchronized (c) { c.gyroProbing = false; }
            }
        }
        return c;
    }

    private static void notifyCaps(int devId, DeviceCaps c) {
        java.lang.ref.WeakReference<ControllersActivity> ref = activeUi;
        ControllersActivity a = ref == null ? null : ref.get();
        if (a != null) a.ui.post(() -> a.refreshCaps(devId, c));
    }

    private void refreshCaps(int devId, DeviceCaps c) {
        java.lang.ref.WeakReference<ControllersActivity> ref = activeUi;
        if (isFinishing() || isDestroyed() || ref == null || ref.get() != this || CAPS.get(devId) != c) return;
        if (mode == PAGE) {
            InputDevice d = shown();
            if (d == null || d.getId() != devId) return;
            if (statusText != null) {
                String state = status(d);
                statusText.setText(state);
                statusText.setVisibility(state.isEmpty() ? View.GONE : View.VISIBLE);
            }
            if (rumbleRow != null) {
                boolean hasRumble = vibrator(d) != null;
                if (hasRumble != rumbleActive) {
                    rumbleActive = hasRumble;
                    if (hasRumble) {
                        PadSetup s = PadPrefs.get(this, d);
                        rumbleRow.value(PadSetup.RUMBLE_NAMES[s.rumble]);
                        rumbleRow.view.setOnClickListener(Feel.row(v -> rumble(d)));
                        rumbleRow.view.setClickable(true);
                        rumbleRow.view.setFocusable(true);
                        if (rumbleRow.view.getChildCount() == 1) rumbleRow.chevron(this);
                    } else {
                        rumbleRow.value(sentOnByAyn(d) ? "Not while the AYN Thor's mapping service passes it on" : "Not on this controller");
                        rumbleRow.view.setOnClickListener(null);
                        rumbleRow.view.setClickable(false);
                        rumbleRow.view.setFocusable(false);
                        if (rumbleRow.view.getChildCount() > 1) rumbleRow.view.removeViewAt(rumbleRow.view.getChildCount() - 1);
                    }
                }
            }
            if (motionRow != null) motionRow.value(motionLine(d));
        } else if (mode == DONE && !doneCapValues.isEmpty()) {
            InputDevice d = wizardDevice();
            if (d == null || d.getId() != devId) return;
            String text = (vibrator(d) != null ? "Rumble yes" : "Rumble no") + ", " + (motionLine(d).equals("From the controller") ? "motion yes" : "motion no");
            for (TextView tv : doneCapValues) tv.setText(text);
        }
    }

    /** Its battery, and whether another connected one of the same model shares its settings */
    private String status(InputDevice d) {
        List<String> s = new ArrayList<>();
        DeviceCaps c = caps(d);
        if (c.batteryPct >= 0) s.add("Battery " + c.batteryPct + " %");
        int same = 0;
        for (int id : im.getInputDeviceIds()) { InputDevice o = InputDevice.getDevice(id); if (o != null && o.getId() != d.getId() && PadPrefs.gamepad(o) && PadPrefs.key(o).equals(PadPrefs.key(d))) same++; }
        if (same > 0) s.add(same == 1 ? "The other one connected shares these settings." : "The others connected share these settings.");
        return String.join(". ", s);
    }

    private String buttonsLine(PadSetup s) {
        String l = s.layout == PadSetup.NINTENDO ? "Nintendo layout" : s.layout == PadSetup.PLAYSTATION ? "PlayStation layout" : s.layout == PadSetup.XBOX ? "Xbox layout" : "Layout not known yet";
        if (s.layout != PadSetup.XBOX && s.layout != PadSetup.PLAYSTATION) return l + (s.setUp ? ", found by the set-up" : ", as labelled");
        return l + (s.aByLabel ? (s.layout == PadSetup.XBOX ? ", A is the button labelled A" : ", A is the bottom button") : ", A is the right button, as on a Switch");
    }

    private String motionLine(InputDevice d) {
        boolean gyro = caps(d).gyro;
        return gyro ? "From the controller" : player == 0 ? "From this device" : "Not on this controller";
    }

    private static String name(InputDevice d) {
        if (d == null) return "Controller";
        if (PadPrefs.kind(d) == PadKind.HANDHELD) return deviceName();
        String n = d.getName();
        return n == null || n.isEmpty() ? "Controller" : n;
    }

    // ---- Rumble, Find, Change ----

    /** The controller's vibrator; the handheld's own controls use the device's */
    private Vibrator vibrator(InputDevice d) {
        DeviceCaps c = caps(d);
        if (c.vibrator != null) return c.vibrator;
        if (PadPrefs.kind(d) != PadKind.HANDHELD) return null;
        android.os.VibratorManager sys = getSystemService(android.os.VibratorManager.class);
        Vibrator v = sys == null ? null : sys.getDefaultVibrator();
        return v != null && v.hasVibrator() ? v : null;
    }

    private void find(InputDevice d) {
        Vibrator v = vibrator(d);
        if (v != null) v.vibrate(VibrationEffect.createOneShot(400, VibrationEffect.DEFAULT_AMPLITUDE));
        say(v != null ? "It rumbles now." : sentOnByAyn(d) ? "No rumble: the AYN Thor's mapping service passes this controller on without it." : "This controller cannot rumble.");
    }

    /** Sent on by the AYN Thor's mapping service: AYN's IDs with the controller's own name. Its copy carries no rumble (peanuts-docs/reference/services.md) */
    private static boolean sentOnByAyn(InputDevice d) { return d.getVendorId() == PadKind.AYN && PadPrefs.kind(d) != PadKind.HANDHELD; }

    private void change() {
        List<InputDevice> ds = new ArrayList<>();
        for (InputDevice s : slots) if (s != null) ds.add(s);
        String[] names = new String[ds.size()];
        for (int i = 0; i < names.length; i++) names[i] = name(ds.get(i));
        new dev.peanuts.ui.Sheet(this).setTitle("Player 1").setItems(names, (x, w) -> {
            String desc = ds.get(w).getDescriptor();
            ControllersBridge.padFirst(this, desc == null ? "" : desc);   // as the in-game panel's Player 1
            scan(); player = 0; render();
        }).setNegativeButton("Cancel", null).show();
    }

    private void rumble(InputDevice d) {
        PadSetup s = PadPrefs.get(this, d);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.addView(PUi.small(this, "How strongly this controller rumbles in games. Pick one to feel it."));
        PUi.add(box, new PUi.Segmented(this, PadSetup.RUMBLE_NAMES, s.rumble, i -> { PadSetup t = PadPrefs.get(this, d); t.rumble = i; PadPrefs.put(this, d, t); test(d, i); }), 10);
        PUi.sheet(this, "Rumble", box).setPositiveButton("Done", (x, w) -> render()).setOnCancelListener(x -> render()).show();
    }

    private void test(InputDevice d, int level) {
        Vibrator v = vibrator(d);
        if (v != null && level > 0) v.vibrate(VibrationEffect.createOneShot(250, Math.min(255, Math.round(170 * PadSetup.RUMBLE[level]))));
    }

    // ---- Buttons: which button of the controller presses which Switch button ----

    private static final String[] WHAT = {"Confirm in most games", "Back", "", "", "", "", "", "", "Left stick press", "Right stick press", "", ""};

    private void renderButtons() {
        InputDevice d = shown();
        PadSetup s = PadPrefs.get(this, d);
        String kind = PadView.kind(PadPrefs.kind(d));
        Map<String, String> parts = PadSetup.parts(kind, d.getVendorId(), d.getProductId(), PadPrefs.parts(this, d));
        Map<String, String> eff = PadSetup.effective(base(), s.map);
        boolean dual = bottom.dual(), land = land();
        LinearLayout acts = PUi.row(this);
        acts.addView(PUi.button(this, "Reset", PUi.Kind.QUIET, v -> { resetButtons(d); render(); }), spaced(acts));
        acts.addView(PUi.button(this, "Set up", PUi.Kind.TONAL, v -> startWizard(d)), spaced(acts));
        content.addView(PUi.header(this, PUi.back(this, v -> { capture = null; mode = PAGE; render(); }), "Buttons", "Player " + (player + 1) + ": " + name(d) + ", for every game", land ? acts : null));
        if (!land) { acts.setGravity(Gravity.END); content.addView(acts); }   // a narrow phone: the title keeps its room
        LinearLayout body = content;
        if (!dual) {   // one screen: the drawing heads the page (beside the list when it is wide)
            if (land) { body = PUi.row(this); body.setGravity(Gravity.TOP); PUi.add(content, body, 8); }
            LinearLayout pic = PUi.card(this);
            pic.addView(padView(this, d), padSize((land ? 300 : column()) - 36, 240));
            pic.addView(hint(this, rowLine(focusedRow, eff, parts, s.layout, kind)));
            if (land) body.addView(pic, new LinearLayout.LayoutParams(PUi.dp(this, 300), ViewGroup.LayoutParams.WRAP_CONTENT));
            else PUi.add(body, pic, 8);
        }
        LinearLayout col = body;
        if (land && !dual) { col = new LinearLayout(this); col.setOrientation(LinearLayout.VERTICAL); col.setPadding(PUi.dp(this, 14), 0, 0, 0); body.addView(col, PUi.weight()); }
        LinearLayout lay = PUi.add(col, PUi.inner(this, R.color.bn_tint), land && !dual ? 0 : 8);
        lay.addView(PUi.text(this, "Layout", 14, R.color.bn_text, 700));
        lay.addView(PUi.small(this, layoutLine(s)));
        if (s.layout == PadSetup.XBOX || s.layout == PadSetup.PLAYSTATION) {
            PUi.add(lay, PUi.small(this, "In games, A is"), 8);
            String[] opts = {s.layout == PadSetup.XBOX ? "The button labelled A" : "The bottom one", "The right one, like a Switch"};
            PUi.add(lay, new PUi.Segmented(this, opts, s.aByLabel ? 0 : 1, i -> aChoice(d, i == 0)), 4);
        }
        LinearLayout list = PUi.add(col, PUi.listCard(this), 8);
        View first = null;
        for (int i = 0; i < PadSetup.SWITCH_ROWS.length; i++) {
            String sw = PadSetup.SWITCH_ROWS[i], src = PadSetup.sourceOf(eff, sw);
            String own = src == null ? "None" : PadSetup.partName(parts.get(src), s.layout, kind);
            View r = item(PadSetup.switchName(sw) + (WHAT[i].isEmpty() ? "" : "   " + WHAT[i]), sw.equals(capture) ? "Press the button you want" : own, v -> { capture = sw.equals(capture) ? null : sw; render(); });
            r.setOnFocusChangeListener((v, has) -> { if (has) { focusedRow = sw; showRow(eff, parts, s.layout, kind); } });
            if (sw.equals(focusedRow) || first == null && focusedRow == null) first = r;
            list.addView(r);
        }
        list.addView(item("D-pad", "D-pad", null));
        list.addView(item("Home", "Opens the game menu", null));
        if (gameOwnMap()) PUi.add(col, PUi.small(this, "This game has a Button mapping of its own. Here you change the controller's buttons for every game; in this game they go over the game's."), 8);
        PUi.add(col, PUi.small(this, capture != null ? "Press the button you want for " + PadSetup.switchName(capture) + ". The one it had moves to the button that is free. "
                + "To keep it, press the button it has now or touch the row again."
                : "A to change it, then press the button you want. The button it replaces takes the old one."), 8);
        if (first != null) { first.setFocusedByDefault(true); if (!first.isInTouchMode()) first.requestFocus(); }
        second(c -> testHalf(c, d, rowLine(focusedRow, eff, parts, s.layout, kind)));
        showRow(eff, parts, s.layout, kind);
    }

    private String layoutLine(PadSetup s) {
        String how = s.setUp ? ", found by the set-up" : ", as labelled";
        switch (s.layout) {
            case PadSetup.NINTENDO: return "Nintendo: A on the right" + how;
            case PadSetup.XBOX: return "Xbox: A at the bottom" + how;
            case PadSetup.PLAYSTATION: return "PlayStation: symbols" + how;
            default: return "Not known yet. Set up finds it.";
        }
    }

    /** The focused row lit on the drawing, and its line */
    private void showRow(Map<String, String> eff, Map<String, String> parts, int layout, String kind) {
        String src = focusedRow == null ? null : PadSetup.sourceOf(eff, focusedRow);
        String part = src == null ? null : parts.get(src);
        for (PadView v : views) v.pulse(part);
        say(rowLine(focusedRow, eff, parts, layout, kind));
    }

    private static String rowLine(String sw, Map<String, String> eff, Map<String, String> parts, int layout, String kind) {
        if (sw == null) return "A to change it, then press the button you want.";
        String src = PadSetup.sourceOf(eff, sw);
        if (src == null) return PadSetup.switchName(sw) + " is on no button";
        String part = parts.get(src), place = "north".equals(part) ? "the top button" : "east".equals(part) ? "the right button" : "south".equals(part) ? "the bottom button"
                : "west".equals(part) ? "the left button" : null;   // a face button by its place: "A is A" says nothing
        return PadSetup.switchName(sw) + " is " + (place != null ? place : PadSetup.partName(part, layout, kind));
    }

    /** A press while a row waits for one: that key now presses the row's Switch button */
    private void captured(InputDevice d, String src) {
        if (!SetupSteps.mappable(src)) { say("Peanuts cannot use this button yet. Pick another."); Feel.refused(this); return; }
        PadSetup s = PadPrefs.get(this, d);
        s.map = PadSetup.change(base(), s.map, capture, src);
        PadPrefs.put(this, d, s);
        Feel.accepted(this);
        capture = null;
        render();
    }

    private void aChoice(InputDevice d, boolean byLabel) {
        PadSetup t = PadPrefs.get(this, d);
        if (t.aByLabel == byLabel) return;
        t.aByLabel = byLabel;
        t.map = PadSetup.swapFaces(base(), t.map);
        PadPrefs.put(this, d, t);
    }

    private void resetButtons(InputDevice d) {
        PadSetup t = PadPrefs.get(this, d), fresh = PadPrefs.fresh(d);
        t.layout = fresh.layout; t.aByLabel = true; t.map = ""; t.setUp = false;
        PadPrefs.put(this, d, t);
        PadPrefs.parts(this, d, "");
    }

    // ---- Test every button: nothing reacts but the drawing ----

    /** The controller big; every press of it only lights up (B, L and R too), so every button can be tried. The arrow by touch, or + and − held, leave */
    private void renderTest() {
        InputDevice d = shown();
        String leave = leave(d);
        View back = PUi.back(this, v -> { mode = PAGE; render(); });
        back.setFocusable(false);   // touch: every press of the controller is being tried
        content.addView(PUi.header(this, back, "Test every button", "Player " + (player + 1) + ": " + name(d), null));
        PUi.add(content, padView(this, d), 8, padSize(column(), Math.max(160, getResources().getConfiguration().screenHeightDp - 190)));
        testLine = PUi.text(this, "Press anything.", 19, R.color.bn_text, 700);
        testLine.setGravity(Gravity.CENTER);
        testLine.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        PUi.add(content, testLine, 8);
        PUi.add(content, hint(this, "Here every press only lights up. To leave, tap the arrow or hold " + leave + " together."), 4);
        second(c -> testHalf(c, d, "Every press only lights up. Hold " + leave + " to leave."));
    }

    /** + and − in the controller's own words (Menu and View on an Xbox layout) */
    private String leave(InputDevice d) {
        int layout = PadPrefs.get(this, d).layout;
        String kind = PadView.kind(PadPrefs.kind(d));
        return PadSetup.partName("plus", layout, kind) + " and " + PadSetup.partName("minus", layout, kind);
    }

    /** What the press is called on this controller; a key the drawing has no place for still answers */
    private String pressed(InputDevice d, int code) {
        String kind = PadView.kind(PadPrefs.kind(d));
        String part = keys(PadSetup.parts(kind, d.getVendorId(), d.getProductId(), PadPrefs.parts(this, d))).get(code);
        return part == null ? "A button the drawing does not have" : PadSetup.partName(part, PadPrefs.get(this, d).layout, kind);
    }

    // ---- Sticks: each stick's dead zone and range, the stick shown live ----

    private void renderSticks() {
        InputDevice d = shown();
        PadSetup s = PadPrefs.get(this, d);
        content.addView(PUi.header(this, PUi.back(this, v -> { mode = PAGE; render(); }), "Sticks", "Player " + (player + 1) + ": " + name(d),
                PUi.button(this, "Reset", PUi.Kind.QUIET, v -> { PadSetup t = PadPrefs.get(this, d); t.dzLeft = t.dzRight = -1; t.rangeLeft = t.rangeRight = 1; PadPrefs.put(this, d, t); render(); })));
        boolean land = land();
        LinearLayout row = land ? PUi.row(this) : content;
        if (land) { row.setGravity(Gravity.TOP); PUi.add(content, row, 8); }
        stickViews = new StickView[2];
        stickNotes = new TextView[2];
        for (int i = 0; i < 2; i++) {
            int st = i;
            LinearLayout card = PUi.card(this);
            card.addView(PUi.text(this, i == 0 ? "Left stick" : "Right stick", 15, R.color.bn_text, 700));
            stickNotes[i] = PUi.small(this, "Rests in the centre.");
            card.addView(stickNotes[i]);
            stickViews[i] = new StickView(this);
            stickViews[i].dz = (i == 0 ? s.dzLeft : s.dzRight) < 0 ? 0.1f : (i == 0 ? s.dzLeft : s.dzRight);
            stickViews[i].range = i == 0 ? s.rangeLeft : s.rangeRight;
            PUi.add(card, stickViews[i], 8, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(this, 130)));
            card.addView(slider("Dead zone", Math.round(stickViews[i].dz * 100), 0, 40, v -> {
                PadSetup t = PadPrefs.get(this, d); if (st == 0) t.dzLeft = v / 100f; else t.dzRight = v / 100f; PadPrefs.put(this, d, t);
                stickViews[st].dz = v / 100f; stickViews[st].invalidate();
            }));
            card.addView(slider("Range", Math.round(stickViews[i].range * 100), 70, 130, v -> {
                PadSetup t = PadPrefs.get(this, d); if (st == 0) t.rangeLeft = v / 100f; else t.rangeRight = v / 100f; PadPrefs.put(this, d, t);
                stickViews[st].range = v / 100f; stickViews[st].invalidate();
            }));
            if (land) {
                LinearLayout.LayoutParams lp = PUi.weight();
                if (i == 1) lp.leftMargin = PUi.dp(this, 12);
                row.addView(card, lp);
            } else PUi.add(content, card, 12);
        }
        PUi.add(content, PUi.small(this, "The dot is your stick right now. Let go of it: the yellow circle should just hold the dot. A bigger circle stops drift, a smaller one reacts "
                + "sooner. Range: a stick that never reaches its edge gets full tilt sooner with less."), 12);
        second(c -> testHalf(c, d, "Press anything to test it. What you press lights up."));
    }

    private View slider(String label, int value, int min, int max, java.util.function.IntConsumer set) {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(0, PUi.dp(this, 8), 0, 0);
        LinearLayout top = PUi.row(this);
        top.addView(PUi.body(this, label), PUi.weight());
        TextView v = PUi.small(this, value + " %");
        top.addView(v);
        col.addView(top);
        SeekBar b = new SeekBar(this);
        if (label.equals("Dead zone") && stickNotes != null && stickNotes[1] == null) b.setFocusedByDefault(true);   // the left stick's first slider
        b.setMax(max - min);
        b.setProgress(value - min);
        b.setContentDescription(label);
        b.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar s, int p, boolean user) { v.setText((p + min) + " %"); if (user) set.accept(p + min); }
            @Override public void onStartTrackingTouch(SeekBar s) { }
            @Override public void onStopTrackingTouch(SeekBar s) { }
        });
        col.addView(b);
        return col;
    }

    /** One stick: its circle, the dead zone in yellow, the stick as a dot (where it is now) */
    private static final class StickView extends View {
        float x, y, dz = 0.1f, range = 1;
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final int ring, zone, dot;

        StickView(Context c) {
            super(c);
            ring = PUi.col(c, R.color.bn_card_stroke);
            zone = PUi.col(c, R.color.bn_banana);
            dot = PUi.col(c, R.color.bn_text);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        boolean set(float nx, float ny) {
            if (Math.abs(nx - x) < 0.005f && Math.abs(ny - y) < 0.005f) return false;
            x = nx; y = ny; invalidate(); return true;
        }

        float magnitude() { return (float) Math.hypot(x, y); }

        @Override protected void onDraw(Canvas c) {
            float r = Math.min(getWidth(), getHeight()) / 2f - PUi.dp(getContext(), 4), cx = getWidth() / 2f, cy = getHeight() / 2f;
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(PUi.dp(getContext(), 2));
            p.setColor(ring);
            c.drawCircle(cx, cy, r, p);
            c.drawCircle(cx, cy, r * Math.min(1, range), p);   // full tilt from here
            p.setStyle(Paint.Style.FILL);
            p.setColor((zone & 0x00FFFFFF) | 0x55000000);
            c.drawCircle(cx, cy, r * dz, p);
            p.setStyle(Paint.Style.STROKE);
            p.setColor(zone);
            c.drawCircle(cx, cy, r * dz, p);
            p.setStyle(Paint.Style.FILL);
            p.setColor(dot);
            c.drawCircle(cx + r * Math.max(-1, Math.min(1, x)), cy + r * Math.max(-1, Math.min(1, y)), PUi.dp(getContext(), 6), p);
        }
    }

    private void sticksMoved(MotionEvent e) {
        if (stickViews == null) return;
        InputDevice dev = e.getDevice();
        boolean z = dev != null && dev.getMotionRange(MotionEvent.AXIS_Z) != null;
        float[][] v = {{e.getAxisValue(MotionEvent.AXIS_X), e.getAxisValue(MotionEvent.AXIS_Y)},
                {e.getAxisValue(z ? MotionEvent.AXIS_Z : MotionEvent.AXIS_RX), e.getAxisValue(z ? MotionEvent.AXIS_RZ : MotionEvent.AXIS_RY)}};
        for (int i = 0; i < 2; i++) {
            if (!stickViews[i].set(v[i][0], v[i][1])) continue;
            float m = stickViews[i].magnitude();
            stickNotes[i].setText(m <= 0.02f ? "Rests in the centre." : m <= stickViews[i].dz ? "Rests a little off centre: caught by the dead zone." : "Pushed.");
        }
    }

    // ---- The set-up ----

    private void startWizard(InputDevice d) {
        wizard = new SetupSteps();
        wizardDrawing = PadView.kind(PadPrefs.kind(d));
        wizard.thor = wizardDrawing.equals("thor");
        wizardKey = d.getDescriptor();
        wizardName = name(d);
        capture = null;
        mode = WIZARD;
        render();
    }

    private void renderWizard() {
        InputDevice d = wizardDevice();
        LinearLayout head = PUi.row(this);
        head.setMinimumHeight(PUi.dp(this, 48));
        TextView title = PUi.title(this, "Set up " + (d == null ? wizardName : name(d)));
        title.setAccessibilityHeading(true);
        head.addView(title, PUi.weight());
        wizardCount = PUi.small(this, "");
        head.addView(wizardCount);
        content.addView(head);
        LinearLayout track = new LinearLayout(this);   // the bar: a share of the track, as many steps as are behind
        track.setBackground(PUi.round(PUi.col(this, R.color.bn_tint), PUi.dp(this, 3), 0, 0));
        track.setWeightSum(wizard.count());
        wizardBar = new View(this);
        wizardBar.setBackground(PUi.round(PUi.col(this, R.color.bn_banana), PUi.dp(this, 3), 0, 0));
        track.addView(wizardBar, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1));
        PUi.add(content, track, 6, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(this, 6)));

        boolean land = land();
        LinearLayout body = land ? PUi.row(this) : content;
        if (land) PUi.add(content, body, 8);
        PadView v = padView(this, d);
        if (d == null) v.kind(wizardDrawing);   // away: still its own drawing, not a plain one
        addPad(body, v, land);
        LinearLayout side = body;
        if (land) { side = new LinearLayout(this); side.setOrientation(LinearLayout.VERTICAL); side.setGravity(Gravity.CENTER_VERTICAL); body.addView(side, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1)); }
        wizardPrompt = PUi.text(this, "", 21, R.color.bn_text, 700);
        wizardPrompt.setGravity(Gravity.CENTER);
        wizardPrompt.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        PUi.add(side, wizardPrompt, 8);
        wizardNote = PUi.small(this, "");
        wizardNote.setGravity(Gravity.CENTER);
        PUi.add(side, wizardNote, 4);
        LinearLayout row = PUi.row(this);
        row.setGravity(Gravity.CENTER);
        // touch only: every controller press is an answer here
        wizardBack = PUi.button(this, "Back", PUi.Kind.TONAL, x -> { if (wizard.at() == 0) quitWizard(); else { wizard.back(); step(); } });
        wizardSkip = PUi.button(this, "Skip", PUi.Kind.TONAL, x -> { wizard.skip(); step(); });
        wizardSymbols = PUi.button(this, "It has symbols, no letters", PUi.Kind.TONAL, x -> { wizard.symbols(); step(); });
        Button cancel = PUi.button(this, "Cancel", PUi.Kind.QUIET, x -> quitWizard());
        for (Button b : new Button[] {wizardBack, wizardSkip, cancel}) { b.setFocusable(false); row.addView(b, spaced(row)); }
        PUi.add(side, row, 12);
        wizardSymbols.setFocusable(false);   // its own line: beside the three it pushed Cancel off a phone's screen and the Thor's
        LinearLayout.LayoutParams sp = PUi.wrap();
        sp.gravity = Gravity.CENTER_HORIZONTAL;
        PUi.add(side, wizardSymbols, 8, sp);
        second(this::stepsHalf);
        step();
    }

    /** The set-up's drawing: beside the words when the screen is wide (as high as the screen leaves room for), above them when it is narrow */
    private void addPad(LinearLayout body, PadView v, boolean land) {
        int h = getResources().getConfiguration().screenHeightDp;
        if (land) body.addView(v, padSize(Math.round((column() - 14) * 0.55f), Math.max(160, h - 150)));
        else PUi.add(body, v, 8, padSize(column(), Math.max(200, h / 2 - 60)));
    }

    /** The second screen during the set-up: the steps in groups, the one now marked */
    private View stepsHalf(Context c) {
        LinearLayout col = new LinearLayout(c);
        col.setOrientation(LinearLayout.VERTICAL);
        int p = PUi.dp(c, 16);
        col.setPadding(p, p, p, p);
        col.addView(PUi.text(c, "Steps", 13, R.color.bn_text_2, 700));
        stepList = new LinearLayout(c);
        stepList.setOrientation(LinearLayout.VERTICAL);
        PUi.add(col, stepList, 8);
        fillSteps();
        return col;
    }

    private void fillSteps() {
        if (stepList == null || wizard == null) return;
        Context c = stepList.getContext();
        stepList.removeAllViews();
        int now = wizard.done() ? -1 : wizard.group();
        for (int g = 0; g < SetupSteps.GROUP_START.length; g++) {
            int n = SetupSteps.groupEnd(g) - SetupSteps.GROUP_START[g], done = wizard.doneIn(g);
            LinearLayout r = PUi.row(c);
            int h = PUi.dp(c, 10);
            r.setPadding(h, PUi.dp(c, 6), h, PUi.dp(c, 6));
            if (g == now) r.setBackground(PUi.round((PUi.col(c, R.color.bn_banana) & 0x00FFFFFF) | 0x1A000000, PUi.dp(c, 12), PUi.col(c, R.color.bn_banana), PUi.dp(c, 2)));
            TextView mark = PUi.text(c, done >= n ? "✓" : "", 14, R.color.bn_accent, 700);
            mark.setGravity(Gravity.CENTER);
            mark.setBackground(PUi.round(g == now ? PUi.col(c, R.color.bn_banana) : PUi.col(c, R.color.bn_tint), PUi.dp(c, 11), 0, 0));
            r.addView(mark, new LinearLayout.LayoutParams(PUi.dp(c, 22), PUi.dp(c, 22)));
            TextView t = PUi.text(c, wizard.groupName(g), 14, g == now ? R.color.bn_text : R.color.bn_text_2, g == now ? 700 : 400);
            t.setPadding(PUi.dp(c, 10), 0, 0, 0);
            r.addView(t, PUi.weight());
            r.addView(PUi.small(c, g == 1 ? "Press A" : g == now ? done + " of " + n : String.valueOf(n)));
            stepList.addView(r);
        }
    }

    /** Shows the current step (or the end) */
    private void step() {
        if (wizard == null || wizardPrompt == null) return;
        if (wizard.done()) { finishWizard(); return; }
        InputDevice d = wizardDevice();
        settleUntil = SystemClock.uptimeMillis() + SETTLE_MS;
        wizardCount.setText(Math.min(wizard.at() + 1, wizard.count()) + " of " + wizard.count());
        ((LinearLayout.LayoutParams) wizardBar.getLayoutParams()).weight = wizard.at() + 1;
        wizardBar.requestLayout();
        fillSteps();
        boolean layoutStep = wizard.at() == SetupSteps.LAYOUT_STEP;
        wizardSymbols.setVisibility(layoutStep && d != null ? View.VISIBLE : View.GONE);
        wizardSkip.setVisibility(d == null ? View.GONE : View.VISIBLE);   // the layout step too: its A may be a face button that was skipped
        wizardBack.setVisibility(d == null ? View.GONE : View.VISIBLE);
        if (d == null) {   // it went away: the set-up waits where it was
            wizardPrompt.setText("The controller went away");
            wizardNote.setText("Connect it again to go on where you were.");
            return;
        }
        Map<Integer, String> parts = keys(PadSetup.parts(PadView.kind(PadPrefs.kind(d)), d.getVendorId(), d.getProductId(), wizard.parts()));   // the drawing's own places, then what the set-up found so far
        boolean shoulders = wizard.at() >= SetupSteps.GROUP_START[2] && wizard.at() < SetupSteps.groupEnd(2);   // L, R, ZL, ZR: tipped until they show whole
        for (PadView v : views) {
            v.layout(wizard.at() > SetupSteps.LAYOUT_STEP ? wizard.layout() : PadSetup.UNKNOWN).parts(parts).tilt(shoulders ? SHOULDER_STEPS_TILT : PadView.PAGE_TILT);
            v.pulse(wizard.step().part.isEmpty() ? null : wizard.step().part);
        }
        wizardPrompt.setText(wizard.prompt());
        wizardNote.setText(note());
    }

    private String note() {
        int at = wizard.at();
        if (at < SetupSteps.LAYOUT_STEP) return "The one that lights up. Any letter is fine.";
        if (at == SetupSteps.LAYOUT_STEP) return "So Peanuts knows where your controller has its A.";
        if (at >= 9 && at <= 12) return "All the way, then let go.";
        return "Hold B for two seconds to stop.";
    }

    private void quitWizard() { wizard = null; wizardKey = null; mode = PAGE; render(); }

    private void finishWizard() {
        InputDevice d = wizardDevice();
        if (d != null) {   // kept at once, whatever comes after
            PadSetup s = PadPrefs.get(this, d);
            String before = s.setUp ? PadSetup.setupMap(PadPrefs.parts(this, d), s.layout, s.aByLabel) : null;   // what the last set-up gave: the Buttons list's moves on top of it stay
            if (wizard.layout() != PadSetup.UNKNOWN) s.layout = wizard.layout();
            s.map = PadSetup.afterSetup(base(), ControllersBridge.appPadMap(), s.map, before, wizard.map(s.aByLabel, s.layout));   // only what differs from the app's default: Settings', a game's own and a profile's still apply elsewhere
            s.setUp = true;
            PadPrefs.put(this, d, s);
            PadPrefs.parts(this, d, wizard.parts());
        }
        Feel.done(this);
        mode = DONE;
        render();
    }

    /** The end: the controller live to try, what is kept for it; Done and Set up again by touch, B held to finish */
    private void renderDone() {
        InputDevice d = wizardDevice();
        PadSetup s = PadPrefs.get(this, d);
        LinearLayout head = PUi.row(this);
        head.setMinimumHeight(PUi.dp(this, 48));
        head.addView(PUi.title(this, "Set up " + name(d)), PUi.weight());
        head.addView(PUi.small(this, wizard.count() + " of " + wizard.count()));
        content.addView(head);
        boolean land = land(), dual = bottom.dual();
        LinearLayout body = land ? PUi.row(this) : content;
        if (land) PUi.add(content, body, 8);
        PadView v = padView(this, d);
        addPad(body, v, land);
        LinearLayout side = body;
        if (land) { side = new LinearLayout(this); side.setOrientation(LinearLayout.VERTICAL); side.setGravity(Gravity.CENTER_VERTICAL); body.addView(side, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1)); }
        TextView t = PUi.text(this, "All set. Try it.", 21, R.color.bn_text, 700);
        t.setGravity(Gravity.CENTER);
        PUi.add(side, t, 8);
        PUi.add(side, hint(this, "Everything you press lights up. Hold B to finish."), 4);
        LinearLayout row = PUi.row(this);
        row.setGravity(Gravity.CENTER);
        Button again = PUi.button(this, "Set up again", PUi.Kind.TONAL, x -> startWizard(d));
        Button done = PUi.button(this, "Done", PUi.Kind.PRIMARY, x -> quitWizard());
        for (Button b : new Button[] {again, done}) { b.setFocusable(false); row.addView(b, spaced(row)); }
        PUi.add(side, row, 12);
        if (!dual) PUi.add(content, kept(this, d, s), 16);
        second(c -> kept(c, d, s));
    }

    /** What the set-up keeps for this controller model */
    private View kept(Context c, InputDevice d, PadSetup s) {
        if (c != this) doneCapValues.removeIf(o -> o.getContext() != this);
        LinearLayout col = new LinearLayout(c);
        col.setOrientation(LinearLayout.VERTICAL);
        if (c != this) { int p = PUi.dp(c, 16); col.setPadding(p, p, p, p); }
        col.addView(PUi.text(c, "What Peanuts keeps for this controller", 13, R.color.bn_text_2, 700));
        LinearLayout list = PUi.add(col, PUi.listCard(c), 8);
        int bf = wizard.buttonsFound(), bs = wizard.buttons() - bf, l = wizard.foundIn(9, 11), r = wizard.foundIn(11, 13);
        String[][] rows = {
            {"Layout", layoutLine(s)},
            {"Buttons", bf + " found, " + bs + " skipped"},
            {"Sticks", l == 2 && r == 2 ? "Both found" : l == 0 && r == 0 ? "Both skipped" : l == 2 ? "Left found, right skipped" : r == 2 ? "Right found, left skipped" : "Partly found"},
            {"D-pad", wizard.foundIn(15, 17) == 2 ? "Found" : "Skipped"},
            {"Rumble and motion", (vibrator(d) != null ? "Rumble yes" : "Rumble no") + ", " + (motionLine(d).equals("From the controller") ? "motion yes" : "motion no")},
        };
        for (String[] x : rows) {
            LinearLayout r2 = PUi.row(c);
            int h = PUi.dp(c, 12);
            r2.setPadding(h, PUi.dp(c, 8), h, PUi.dp(c, 8));
            r2.addView(PUi.text(c, x[0], 14, R.color.bn_text, 600), PUi.weight());
            TextView val = PUi.small(c, x[1]);
            if ("Rumble and motion".equals(x[0])) doneCapValues.add(val);
            r2.addView(val);
            list.addView(r2);
        }
        if (s.layout == PadSetup.XBOX || s.layout == PadSetup.PLAYSTATION) {
            PUi.add(col, PUi.small(c, "In games, A is"), 10);
            String[] opts = {s.layout == PadSetup.XBOX ? "The button labelled A" : "The bottom one", "The right one, like a Switch"};
            PUi.Segmented seg = new PUi.Segmented(c, opts, s.aByLabel ? 0 : 1, i -> aChoice(d, i == 0));
            for (int i = 0; i < seg.getChildCount(); i++) seg.getChildAt(i).setFocusable(false);   // touch: the controller is being tried
            PUi.add(col, seg, 4);
        }
        PUi.add(col, PUi.small(c, "The next " + name(d) + " you connect is known at once, on any player."), 10);
        return col;
    }

    // ---- Input: the shown controller lights its drawing; during the set-up every press is an answer ----

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        InputDevice d = active();
        boolean mine = d != null && e.getDeviceId() == d.getId();
        int code = e.getKeyCode();
        boolean down = e.getAction() == KeyEvent.ACTION_DOWN, first = down && e.getRepeatCount() == 0;
        if (mine) for (PadView v : views) v.key(e);
        if (mode == TEST) {   // every press of the shown controller only lights up; + and − held together leave
            if (!mine) return code == KeyEvent.KEYCODE_BACK ? super.dispatchKeyEvent(e) : true;   // the system's Back (a gesture) still leaves
            if ((e.getFlags() & KeyEvent.FLAG_FALLBACK) != 0) return true;
            if (first) { pageDown.add(code); if (testLine != null) testLine.setText(pressed(d, code)); } else if (!down) pageDown.remove(code);
            boolean both = pageDown.contains(KeyEvent.KEYCODE_BUTTON_START) && pageDown.contains(KeyEvent.KEYCODE_BUTTON_SELECT);
            if (!both) quitDown = 0;
            else if (quitDown == 0) { long at = quitDown = SystemClock.uptimeMillis(); ui.postDelayed(() -> { if (quitDown == at && mode == TEST) { quitDown = 0; mode = PAGE; render(); } }, QUIT_MS); }
            return true;
        }
        if (mode == WIZARD || mode == DONE) {
            if (!mine) return code == KeyEvent.KEYCODE_BACK ? super.dispatchKeyEvent(e) : true;   // the system's Back (a gesture) still leaves
            if ((e.getFlags() & KeyEvent.FLAG_FALLBACK) != 0) return true;
            long now = SystemClock.uptimeMillis();
            boolean quit = code == KeyEvent.KEYCODE_BUTTON_B || code == KeyEvent.KEYCODE_BACK;
            if (first) {
                downAt.put(code, now);
                if (quit) { long at = quitDown = now; ui.postDelayed(() -> { if (quitDown == at) { quitDown = 0; quitWizard(); } }, QUIT_MS); }
            } else if (!down) {
                Long at = downAt.remove(code);
                if (quit) quitDown = 0;
                if (mode == WIZARD && at != null && at >= settleUntil && now - at < HELD_MS) answer(KeyEvent.keyCodeToString(code).replace("KEYCODE_", ""));   // held or repeated: no answer
            }
            return true;
        }
        if (mode == BUTTONS && capture != null && mine && first && code != KeyEvent.KEYCODE_BACK && (e.getFlags() & KeyEvent.FLAG_FALLBACK) == 0) { captured(d, KeyEvent.keyCodeToString(code).replace("KEYCODE_", "")); return true; }
        if (first) pageDown.add(code);
        if (mode == PAGE && (code == KeyEvent.KEYCODE_BUTTON_L1 || code == KeyEvent.KEYCODE_BUTTON_R1)) {   // tabs, as everywhere in Peanuts
            if (first) step(code == KeyEvent.KEYCODE_BUTTON_L1 ? -1 : 1);
            return true;
        }
        if (code == KeyEvent.KEYCODE_BUTTON_B) {   // B is Back, as on Settings; a sub-page goes back to the page
            if (!down && pageDown.remove(code)) { if (mode == PAGE) finish(); else { capture = null; mode = PAGE; render(); } }
            return true;
        }
        return super.dispatchKeyEvent(e);
    }

    @Override public void onBackPressed() {
        if (mode == PAGE) { super.onBackPressed(); return; }
        if (mode == WIZARD || mode == DONE) { quitWizard(); return; }
        capture = null; mode = PAGE; render();
    }

    private final float[] lastAxis = new float[64];
    private float hatX, hatY;

    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        InputDevice d = active();
        if (d == null || e.getDeviceId() != d.getId() || (e.getSource() & InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return super.dispatchGenericMotionEvent(e);
        for (PadView v : views) v.motion(e);
        if (mode == WIZARD) { String a = axisPushed(e); if (a != null) answer(a); }
        else if (mode == BUTTONS && capture != null) { String a = axisPushed(e); if (a != null && !a.startsWith("AXIS_")) captured(d, a); }   // a trigger or a D-pad sent as axes
        else if (mode != DONE && mode != TEST) { sticksMoved(e); hatNav(e); }
        return true;   // this controller's stick is being tried: it does not walk the page (Android would make D-pad keys of it)
    }

    /** The shown controller's hat (a D-pad sent as axes) still moves the focus */
    private void hatNav(MotionEvent e) {
        float x = e.getAxisValue(MotionEvent.AXIS_HAT_X), y = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        int key = 0;
        if (Math.abs(x) > 0.5f && Math.abs(hatX) <= 0.5f) key = x < 0 ? KeyEvent.KEYCODE_DPAD_LEFT : KeyEvent.KEYCODE_DPAD_RIGHT;
        else if (Math.abs(y) > 0.5f && Math.abs(hatY) <= 0.5f) key = y < 0 ? KeyEvent.KEYCODE_DPAD_UP : KeyEvent.KEYCODE_DPAD_DOWN;
        hatX = x; hatY = y;
        if (key == 0) return;
        long t = e.getEventTime();
        View f = getCurrentFocus();
        KeyEvent dn = new KeyEvent(t, t, KeyEvent.ACTION_DOWN, key, 0, 0, e.getDeviceId(), 0, 0, InputDevice.SOURCE_DPAD);
        if (f != null && !f.isInTouchMode() && f.dispatchKeyEvent(dn)) { f.dispatchKeyEvent(KeyEvent.changeAction(dn, KeyEvent.ACTION_UP)); return; }   // a slider takes left and right
        int dir = key == KeyEvent.KEYCODE_DPAD_LEFT ? View.FOCUS_LEFT : key == KeyEvent.KEYCODE_DPAD_RIGHT ? View.FOCUS_RIGHT : key == KeyEvent.KEYCODE_DPAD_UP ? View.FOCUS_UP : View.FOCUS_DOWN;
        View next = f == null || f.isInTouchMode() ? f : f.focusSearch(dir);
        if (next == null) { ArrayList<View> all = content.getFocusables(View.FOCUS_FORWARD); next = all.isEmpty() ? null : all.get(0); }
        if (next != null) next.requestFocusFromTouch();   // as a D-pad key does: out of touch mode, the frame on it
    }

    /** The axis pushed past half that was not before (a stick, a trigger as BUTTON_L2 / R2, the hat as DPAD_*), else null */
    private String axisPushed(MotionEvent e) {
        int[] ax = {MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ, MotionEvent.AXIS_RX, MotionEvent.AXIS_RY,
                MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_BRAKE, MotionEvent.AXIS_GAS, MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y};
        String out = null;
        float best = 0.6f;
        for (int a : ax) {
            float v = e.getAxisValue(a), was = lastAxis[a];
            lastAxis[a] = v;
            if (Math.abs(v) <= best || Math.abs(was) > 0.6f) continue;   // the biggest new push wins (a diagonal counts once)
            best = Math.abs(v);
            if (a == MotionEvent.AXIS_LTRIGGER || a == MotionEvent.AXIS_BRAKE) out = "BUTTON_L2";
            else if (a == MotionEvent.AXIS_RTRIGGER || a == MotionEvent.AXIS_GAS) out = "BUTTON_R2";
            else if (a == MotionEvent.AXIS_HAT_X) out = v < 0 ? "DPAD_LEFT" : "DPAD_RIGHT";
            else if (a == MotionEvent.AXIS_HAT_Y) out = v < 0 ? "DPAD_UP" : "DPAD_DOWN";
            else out = MotionEvent.axisToString(a) + (v > 0 ? "+" : "-");
        }
        return out;
    }

    private void answer(String src) {
        if (wizard == null || wizardDevice() == null || SystemClock.uptimeMillis() < settleUntil) return;
        String why = wizard.take(src);
        if (why == null) { Feel.accepted(this); step(); }
        else if (!why.isEmpty()) { Feel.refused(this); wizardNote.setText(why); }
    }

    // ---- Small helpers ----

    private static String deviceName() {
        String maker = android.os.Build.MANUFACTURER == null ? "" : android.os.Build.MANUFACTURER.trim(), model = android.os.Build.MODEL == null ? "" : android.os.Build.MODEL.trim();
        if (model.isEmpty()) return "This device";
        return maker.isEmpty() || model.toLowerCase(java.util.Locale.ROOT).startsWith(maker.toLowerCase(java.util.Locale.ROOT)) ? model : maker + " " + model;
    }
}
