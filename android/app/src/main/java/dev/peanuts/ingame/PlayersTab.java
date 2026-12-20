package dev.peanuts.ingame;

import android.app.AlertDialog;
import android.content.Context;
import android.graphics.Typeface;
import android.os.SystemClock;
import android.text.InputType;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.function.Consumer;
import java.util.function.IntFunction;

import dev.peanuts.Bridge;
import dev.peanuts.local.LanAddress;
import dev.peanuts.local.LocalGame;
import dev.peanuts.local.LocalStart;
import dev.peanuts.local.LocalText;
import dev.peanuts.local.RoomBrowser;
import dev.peanuts.local.RoomCode;
import dev.peanuts.local.RoomCompat;
import dev.peanuts.local.RoomState;

/**
 * Peanuts Local: the quick menu's Players tab (DESIGN 6.4, CONTRACT C7). Who is in the room: the host first and marked Host, this device's own row
 * marked, the names as the game set them. The host also sees the room code, when each other player joined (PlayersList.joined, T1), and Remove on every
 * other row, asked once inline (Bridge.localKick), with the
 * result under the list. While there is no room, a line in the list's place: waiting for the game's local play, or why the room was left (PlayersList).
 * dev.nxnative.android.ModsPanel adds the tab while the run has Peanuts Local (LocalStart.on, or a co-op node: Bridge.localRoomSafe().present) and hands it the panel's box. The room is
 * read at most twice a second and only while the tab is in sight; in a run started without choosing (LocalGame), before a room, the tab shows in the same
 * look a card (ready, or no Wi-Fi, or why the last room ended), the rooms nearby as rows with a mark whether each shows up in the game, and a row for a room
 * code the list does not find, in the same words for every game; the list is built again only when what it shows changed, the controller's focus
 * staying on its row. No view of its own on the bottom screen (decided 2026-11-29): the tab is in the quick menu wherever the player put that menu.
 */
public final class PlayersTab extends LinearLayout {
    static final long POLL_MS = 500;   // CONTRACT C2: readers poll at most twice a second

    /** The card above Local's part: the quick menu's Online card (OnlineCard.CARD, which ModsPanel hands in, so this tab compiles without Nextendo's classes) */
    public interface Card {
        /** What the card shows now, for the rebuild key; null: no card */
        String key();
        View view(Context c);
        /** Whether the game is in its online play right now (its online menus or an online session): then the tab shows the Online part alone */
        default boolean playing() { return false; }
        /** The players the game met online now, their in-game names (in "In your room"'s place while it plays online) */
        default List<String> players() { return new ArrayList<>(); }
    }

    /** The online players' heading (the card's own words would need Nextendo's classes here) */
    static final String PLAYING_WITH = "Playing with you";

    private final Consumer<View> style;
    private final Card card;
    private final IntFunction<int[]> keys;   // a controller's keys in the panel by device id (its own A and B over the game's, InGamePanel.keys), for the room code's dialog
    private final Runnable tick = this::tick;
    private RoomState room = RoomState.NONE;
    private String shownKey;
    private boolean styled;          // false only while SidePanel.look still styles the first build itself
    private boolean visible;
    private long readAt;
    private RoomState.Node asking;   // the player Remove asks about, null when it does not ask
    private String result;           // what the last Remove did, under the list; null none
    private boolean resultBad;
    private String codeLine;         // before a room: what the last typed room code did (LocalGame.join); null none
    private boolean codeBad;

    /**
     * The tab into the panel's box; style: the panel's look over views added after the build (ModsPanel.style); keys: a controller's confirm and back keys by device id;
     * card: the card above Local's part (null: none)
     */
    public static void fill(Context c, LinearLayout box, Consumer<View> style, IntFunction<int[]> keys, Card card) {
        box.addView(new PlayersTab(c, style, keys, card), new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
    }

    private PlayersTab(Context c, Consumer<View> style, IntFunction<int[]> keys, Card card) {
        super(c);
        this.style = style;
        this.card = card;
        this.keys = keys;
        setOrientation(VERTICAL);
        read();
        styled = true;
    }

    /**
     * The room code on the host's card and in the game's notification (CONTRACT C4: this device's LAN IPv4 and the room's control port); null: no card
     * (a station, no LAN address)
     */
    public static String roomCode(Context c, RoomState r) {
        if (!r.host || r.port < 1) return null;
        dev.peanuts.local.RoomCode.Endpoint at = dev.peanuts.local.LanAddress.of(c);
        return at == null ? null : dev.peanuts.local.RoomCode.encode(at.ip, r.port);
    }

    // ---- Reading the room: twice a second at most, only while the tab is in sight ----

    @Override public void onVisibilityAggregated(boolean isVisible) {
        super.onVisibilityAggregated(isVisible);
        visible = isVisible;
        if (LocalStart.ready()) LocalGame.tab(isVisible);   // the rooms nearby are browsed while the tab shows
        removeCallbacks(tick);
        if (isVisible) post(tick);
    }

    @Override protected void onDetachedFromWindow() {
        if (LocalStart.ready()) LocalGame.tab(false);   // the panel closed or another tab shows: no browsing for a tab out of sight
        super.onDetachedFromWindow();
    }

    private void tick() {
        removeCallbacks(tick);
        if (!visible) return;
        long wait = readAt + POLL_MS - SystemClock.uptimeMillis();
        if (wait <= 0) { read(); wait = POLL_MS; }
        postDelayed(tick, wait);
    }

    private void read() {
        readAt = SystemClock.uptimeMillis();
        show(Bridge.localRoomSafe());
    }

    // ---- The tab's views, built again when what they show changed ----

    private void show(RoomState r) {
        room = r;
        long now = SystemClock.elapsedRealtime();
        PlayersList.seen(r, now);
        List<PlayersList.Row> rows = PlayersList.rows(r);
        List<String> joined = new ArrayList<>();   // "Joined 4 min ago" per row: it changes once a minute, and the tab is built again then
        for (PlayersList.Row w : rows) joined.add(PlayersList.joined(r, w, now));
        if (!r.inRoom()) result = null;
        if (asking != null) {   // the question goes once its player left, or once that node is someone else's
            boolean still = false;
            for (PlayersList.Row w : rows) still |= w.removable && PlayersList.same(w.node, asking);
            if (!still) asking = null;
        }
        boolean before = LocalStart.ready() && !r.inRoom();   // a run started without choosing, no room yet: the game's own local play makes or finds it
        boolean wifi = !before || LanAddress.of(getContext()) != null;
        String top = card == null ? null : card.key();
        boolean playing = top != null && card.playing();   // the game is in its online play (menus or a session): the Online part alone
        boolean together = !playing && r.inRoom() && rows.size() > 1;   // a Local room with someone else in it: Local's part alone
        boolean online = top != null && !together, local = (LocalStart.on() || r.present) && !playing;   // a game Nextendo knows: its Online card; Local's part only with Local
        List<String> met = playing ? card.players() : new ArrayList<>();
        String key = (online ? top + "\n" + met + "\n" : "") + (before ? nearbyKey() + "\n" + wifi + "\n" : "") + PlayersList.key(r) + "\n" + (asking != null ? asking.index : -1) + "\n" + result + "\n" + resultBad + "\n" + joined;
        if (key.equals(shownKey)) return;
        shownKey = key;

        View f = findFocus();
        Object at = f != null ? f.getTag() : null;   // the controller's place (a row's or a button's tag), to put it back after the rebuild
        removeAllViews();
        Context c = getContext();
        if (online) {
            View v = card.view(c);   // its fresh check changes the card's key: the next read builds the tab again
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.topMargin = Look.dp(c, 6);
            lp.bottomMargin = Look.dp(c, local ? 10 : 0);
            addView(v, lp);
            if (styled && style != null) style.accept(v);
            if (!met.isEmpty()) {   // whom the game met online: as "In your room" lists a Local room
                add(heading(c, PLAYING_WITH, String.valueOf(met.size()), "players"));
                for (int i = 0; i < met.size(); i++) {
                    LinearLayout row = entry(c, initial(met.get(i)), met.get(i), false, null);
                    row.setFocusable(true);   // the controller steps through the list
                    row.setTag("online:" + i);
                    row.setContentDescription(met.get(i));
                    add(row);
                }
            }
        }
        String code = local && r.host && r.inRoom() ? roomCode(c, r) : null;
        if (code != null) add(codeCard(c, code));
        String state = PlayersList.state(r);
        if (!local) {
            // a start of a game without Local: the Online card alone
        } else if (before) {
            nearby(c, r, wifi);
        } else if (state != null) {
            TextView t = text(c, state, 15, Look.TEXT, true);
            t.setPadding(0, Look.dp(c, 14), 0, Look.dp(c, 6));
            t.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
            add(t);
        } else {
            add(heading(c, PlayersList.heading(r), PlayersList.count(r), "players"));
            for (int i = 0; i < rows.size(); i++) {
                PlayersList.Row w = rows.get(i);
                add(row(c, w, joined.get(i)));
                if (asking != null && w.node.index == asking.index) add(ask(c, w));
            }
            if (result != null) {
                TextView t = text(c, result, 13, resultBad ? Look.BAD : Look.TAN, false);
                t.setPadding(0, Look.dp(c, 10), 0, 0);
                t.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
                add(t);
            }
            TextView n = new TextView(c);   // a note as SidePanel.note makes it (PanelPolish gives it the panel's note look)
            n.setText(PlayersList.note(r));
            n.setTextSize(12);
            n.setTextColor(android.graphics.Color.LTGRAY);
            n.setPadding(0, Look.dp(c, 12), 0, 0);
            add(n);
        }
        if (f != null) {
            View back = at != null ? findViewWithTag(at) : null;
            if (back == null) back = first();
            if (back != null) back.requestFocus();
        }
    }

    /** A view of the tab; after the first build with the panel's look (SidePanel.look styles the first build itself: once, or text sizes grow twice) */
    private void add(View v) {
        addView(v);
        if (styled && style != null) style.accept(v);
    }

    private View first() {
        ArrayList<View> all = getFocusables(FOCUS_DOWN);
        return all.isEmpty() ? null : all.get(0);
    }

    // ---- Before a room, in a run started without choosing (LocalGame): what to do in the game, the rooms nearby, a room code ----

    /** What the nearby list shows, for the rebuild check */
    private String nearbyKey() {
        StringBuilder k = new StringBuilder(codeLine + "\n" + codeBad);
        for (RoomBrowser.Found f : LocalGame.rooms()) k.append('\n').append(f.service).append(f.txt.name).append(f.txt.count).append('/').append(f.txt.max).append(LocalGame.compat(f));
        return k.toString();
    }

    private void nearby(Context c, RoomState r, boolean wifi) {
        String why = RoomState.LEFT.equals(r.phase) ? PlayersList.state(r) : null;   // why the last room ended
        add(card(c, !wifi ? LocalText.NO_WIFI_TITLE_SHORT : why != null ? why : LocalText.READY_TITLE, !wifi ? LocalStart.NO_WIFI : LocalText.READY_LINE, !wifi));
        List<RoomBrowser.Found> rooms = LocalGame.rooms();
        add(heading(c, LocalText.ROOMS_NEARBY, rooms.isEmpty() ? null : String.valueOf(rooms.size()), rooms.size() == 1 ? "room" : "rooms"));
        if (rooms.isEmpty()) {
            add(entry(c, null, LocalText.NO_ROOMS, true, null));   // the list's place; the controller's focus goes to what it can press
        }
        for (RoomBrowser.Found f : rooms) add(nearbyRow(c, f));
        LinearLayout code = entry(c, "#", LocalText.CODE_BUTTON, false, LocalText.CODE_SUB);   // a room the list does not find (some Wi-Fi networks hide them)
        code.setFocusable(true);
        code.setClickable(true);
        code.setTag("code");
        code.setOnClickListener(v -> askCode(c));
        code.setContentDescription(LocalText.CODE_BUTTON + ". " + LocalText.CODE_SUB);
        add(code);
        if (codeLine != null) {
            TextView l = text(c, codeLine, 13, codeBad ? Look.BAD : Look.TAN, false);
            l.setPadding(0, Look.dp(c, 10), 0, 0);
            l.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
            add(l);
        }
        TextView n = text(c, LocalText.SAME_WIFI, 12, android.graphics.Color.LTGRAY, false);
        n.setPadding(0, Look.dp(c, 12), 0, 0);
        add(n);
    }

    /** The card on top before a room, in the room code card's look: where things stand, and what to do */
    private View card(Context c, String title, String line, boolean bad) {
        LinearLayout card = new LinearLayout(c);
        card.setOrientation(VERTICAL);
        card.setPadding(Look.dp(c, 14), Look.dp(c, 12), Look.dp(c, 14), Look.dp(c, 12));
        card.setBackground(Look.round(Look.PEANUT, Look.dp(c, 14)));
        card.addView(text(c, title, 17, bad ? Look.BAD : Look.TEXT, true));
        TextView l = text(c, line, 12, Look.TAN, false);
        l.setPadding(0, Look.dp(c, 3), 0, 0);
        card.addView(l);
        card.setContentDescription(title + ". " + line);
        card.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
        card.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = Look.dp(c, 6);
        card.setLayoutParams(lp);
        return card;
    }

    /** A room nearby, as a player's row: the host's initial, the room, its players, and a mark whether it shows up in the game */
    private View nearbyRow(Context c, RoomBrowser.Found f) {
        String name = f.txt.name, room = LocalText.room(name), players = LocalText.players(f.txt.count, f.txt.max);
        LinearLayout r = entry(c, initial(name), room, false, f.txt.max > 0 ? players : null);
        RoomCompat k = LocalGame.compat(f);
        boolean open = f.txt.max > 0, full = open && f.txt.count >= f.txt.max;
        String mark = k == null ? null : k != RoomCompat.OK ? LocalText.mark(k) : !open ? LocalText.MARK_NOT_OPEN : full ? LocalText.MARK_FULL : LocalText.MARK_OPEN;
        boolean go = k == RoomCompat.OK && open && !full;
        if (mark != null) r.addView(pill(c, mark, go ? Look.YELLOW : Look.CHIP, go ? Look.ON_YELLOW : k == RoomCompat.OK ? Look.QUIET : Look.BAD));
        r.setFocusable(true);   // the controller steps through the list
        r.setTag("room:" + f.service);
        r.setContentDescription(room + ", " + players + (mark != null ? ", " + mark : ""));
        return r;
    }

    /**
     * A room code or address typed: the game's room list shows that room from now on (LocalGame.join). The panel's keys work in the dialog as in the panel:
     * confirm presses what has the focus (on the field: the keyboard), back cancels; the keyboard's Go is Join
     */
    private void askCode(Context c) {
        EditText in = new EditText(c);
        in.setHint(LocalText.CODE_FIELD);
        in.setSingleLine(true);
        in.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);   // a room code: no names or passwords offered over it
        in.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        in.setImeOptions(EditorInfo.IME_ACTION_GO);   // in landscape the keyboard's own full-screen field: a dialog squeezed above the keyboard hides its field
        FrameLayout pad = new FrameLayout(c);
        pad.setPadding(Look.dp(c, 20), Look.dp(c, 4), Look.dp(c, 20), 0);
        pad.addView(in);
        AlertDialog d = new AlertDialog.Builder(c)
                .setTitle(LocalText.CODE_BUTTON)
                .setView(pad)
                .setPositiveButton(LocalText.JOIN_BUTTON, (x, w) -> typed(in.getText().toString()))
                .setNegativeButton("Cancel", null)
                .create();
        in.setOnEditorActionListener((v, action, e) -> {
            if (action != EditorInfo.IME_ACTION_GO) return false;
            d.dismiss();
            typed(in.getText().toString());
            return true;
        });
        d.setOnKeyListener((x, k, e) -> {
            int[] cb = keys.apply(e.getDeviceId());   // this controller's own A and B
            int confirm = cb[0], back = cb[1];
            if (k != confirm && k != back) return false;
            if (e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0) {
                if (k == back) x.cancel();
                else { d.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_CENTER)); d.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DPAD_CENTER)); }
            }
            return true;
        });
        Window w = d.getWindow();
        if (w != null) w.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
        d.setOnShowListener(x -> {   // one field: the keyboard comes with it, the dialog stays above it
            in.requestFocus();
            InputMethodManager im = c.getSystemService(InputMethodManager.class);
            if (im != null) in.post(() -> im.showSoftInput(in, 0));
        });
        d.show();
    }

    private void typed(String text) {
        String error = RoomCode.joinError(text);
        RoomCode.Endpoint at = error == null ? RoomCode.join(text) : null;
        if (at != null) LocalGame.join(at);
        codeLine = at != null ? LocalText.codeAdded(RoomCode.encode(at.ip, at.port)) : error;
        codeBad = at == null;
        show(room);   // nearbyKey holds codeLine: the tab is built again
        View again = findViewWithTag("code");
        if (again != null && !isInTouchMode()) again.requestFocus();
    }

    // ---- Remove, asked once inline: Cancel (the safe choice, the controller's first) or Remove ----

    private void ask(PlayersList.Row w) {
        asking = w.node;
        result = null;
        show(room);
        View cancel = findViewWithTag("cancel");
        if (cancel != null && !isInTouchMode()) cancel.requestFocus();
    }

    private void cancel() {
        int i = asking != null ? asking.index : -1;
        asking = null;
        show(room);
        focusRow(i);
    }

    private void remove(PlayersList.Row w) {
        asking = null;
        RoomState now = Bridge.localRoomSafe();   // the player may have left since the list was read; the node index could be someone else's now
        readAt = SystemClock.uptimeMillis();
        if (!PlayersList.same(now.node(w.node.index), w.node)) {
            result = PlayersList.gone(w);
            resultBad = false;
        } else {
            int r;
            try { r = Bridge.localKick(w.node.index); } catch (UnsatisfiedLinkError e) { r = -1; }
            android.util.Log.i("peanuts", "local: remove node " + w.node.index + ": " + (r == 0 ? "done" : "result " + r));
            result = r == 0 ? PlayersList.removed(w) : PlayersList.notRemoved(w);
            resultBad = r != 0;
        }
        show(now);
        focusRow(w.node.index);
    }

    private void focusRow(int index) {
        if (isInTouchMode()) return;
        View r = findViewWithTag("node:" + index);
        if (r == null) r = first();
        if (r != null) r.requestFocus();
    }

    // ---- Views in the panel's look (Look; ModsTab's rows) ----

    private TextView text(Context c, String s, float sp, int color, boolean medium) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        if (medium) t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        return t;
    }

    /** The host's room code, large, with what it is for */
    private View codeCard(Context c, String code) {
        LinearLayout card = new LinearLayout(c);
        card.setOrientation(HORIZONTAL);
        card.setGravity(Gravity.CENTER_VERTICAL);
        card.setPadding(Look.dp(c, 14), Look.dp(c, 12), Look.dp(c, 14), Look.dp(c, 12));
        card.setBackground(Look.round(Look.PEANUT, Look.dp(c, 14)));
        TextView t = text(c, code, 22, Look.TEXT, false);
        t.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        t.setLetterSpacing(0.05f);
        t.setSingleLine(true);
        card.addView(t);
        TextView hint = text(c, LocalText.CODE_FOR, 12, Look.TAN, false);
        hint.setGravity(Gravity.END);
        LinearLayout.LayoutParams hl = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        hl.leftMargin = Look.dp(c, 12);
        card.addView(hint, hl);
        StringBuilder spelled = new StringBuilder("Room code");
        for (char ch : code.toCharArray()) spelled.append(' ').append(ch);   // read out one character at a time
        card.setContentDescription(spelled + ". " + LocalText.CODE_FOR);
        card.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = Look.dp(c, 6);
        card.setLayoutParams(lp);
        return card;
    }

    /** A heading in the panel's section look (peanut tan, capitals) with the count at its right (unit: what it counts, for TalkBack) */
    private View heading(Context c, String title, String count, String unit) {
        LinearLayout h = new LinearLayout(c);
        h.setOrientation(HORIZONTAL);
        h.setGravity(Gravity.CENTER_VERTICAL);
        h.setPadding(0, Look.dp(c, 18), 0, Look.dp(c, 2));
        TextView t = text(c, title, 12, Look.TAN, false);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setAllCaps(true);
        t.setLetterSpacing(0.08f);
        t.setSingleLine(true);
        t.setEllipsize(TextUtils.TruncateAt.END);
        h.addView(t, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        if (count != null) h.addView(text(c, count, 12, Look.QUIET, true));
        h.setContentDescription(count != null ? title + ", " + count + " " + unit : title);
        h.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
        h.setAccessibilityHeading(true);
        return h;
    }

    /** One player: the initial, the name (and This device, or when they joined), the Host mark, and for the host a Remove that asks first */
    private View row(Context c, PlayersList.Row w, String joined) {
        String name = w.node.name;
        LinearLayout r = entry(c, initial(name), w.name(), name.isEmpty(), w.self ? "This device" : joined);
        if (w.node.isHost()) r.addView(pill(c, "Host", Look.YELLOW, Look.ON_YELLOW));
        StringBuilder desc = new StringBuilder(w.name());
        if (w.node.isHost()) desc.append(", host");
        if (w.self) desc.append(", this device");
        else if (joined != null) desc.append(", ").append(joined.toLowerCase(Locale.ROOT));
        if (w.removable) {
            TextView rm = text(c, "Remove", 13, Look.TEXT, true);   // the row itself is the button (a tap, or the controller's A on the row)
            rm.setGravity(Gravity.CENTER);
            rm.setPadding(Look.dp(c, 12), 0, Look.dp(c, 12), 0);
            rm.setMinHeight(Look.dp(c, 34));
            rm.setBackground(Look.round(Look.CHIP, Look.dp(c, 999)));
            r.addView(rm);
            r.setClickable(true);
            r.setOnClickListener(v -> ask(w));
            desc.append(". Remove from the room");
        }
        r.setFocusable(true);   // every row: the controller steps through the list
        r.setTag("node:" + w.node.index);
        r.setContentDescription(desc);
        return r;
    }

    /** A row of the list (a player, a room, the room code): the initial in its circle, a title and a line under it; marks and buttons go after */
    private LinearLayout entry(Context c, String initial, String title, boolean quiet, String sub) {
        LinearLayout r = new LinearLayout(c);
        r.setOrientation(HORIZONTAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(Look.dp(c, 10), Look.dp(c, 6), Look.dp(c, 8), Look.dp(c, 6));
        r.setMinimumHeight(Look.dp(c, 50));
        r.setBackground(Look.round(Look.ROW, Look.dp(c, 12)));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = Look.dp(c, 5);
        r.setLayoutParams(lp);
        if (initial != null) {
            TextView i = text(c, initial, 14, Look.TEXT, false);
            i.setTypeface(Typeface.DEFAULT_BOLD);
            i.setGravity(Gravity.CENTER);
            i.setBackground(Look.round(Look.CHIP, Look.dp(c, 16)));
            i.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
            r.addView(i, new LinearLayout.LayoutParams(Look.dp(c, 32), Look.dp(c, 32)));
        }
        LinearLayout col = new LinearLayout(c);
        col.setOrientation(VERTICAL);
        col.setPadding(Look.dp(c, initial != null ? 12 : 4), 0, Look.dp(c, 8), 0);
        TextView n = text(c, title, 15, quiet ? Look.QUIET : Look.TEXT, true);
        n.setSingleLine(true);
        n.setEllipsize(TextUtils.TruncateAt.END);
        col.addView(n);
        if (sub != null) col.addView(text(c, sub, 12, Look.QUIET, false));
        r.addView(col, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        return r;
    }

    /** A mark at a row's right end (Host, Open, Other mods) */
    private TextView pill(Context c, String s, int fill, int color) {
        TextView t = text(c, s, 12, color, false);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setPadding(Look.dp(c, 8), Look.dp(c, 2), Look.dp(c, 8), Look.dp(c, 2));
        t.setBackground(Look.round(fill, Look.dp(c, 999)));
        t.setSingleLine(true);
        return t;
    }

    /** A name's first character, upper case ("" for none) */
    private static String initial(String name) {
        return name == null || name.isEmpty() ? "" : name.substring(0, Character.charCount(name.codePointAt(0))).toUpperCase(Locale.ROOT);
    }

    /** Remove's question under the player's row */
    private View ask(Context c, PlayersList.Row w) {
        LinearLayout q = new LinearLayout(c);
        q.setOrientation(VERTICAL);
        q.setPadding(Look.dp(c, 10), Look.dp(c, 10), Look.dp(c, 10), Look.dp(c, 10));
        q.setBackground(Look.round(Look.ROW, Look.dp(c, 12)));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = Look.dp(c, 5);
        q.setLayoutParams(lp);
        TextView t = text(c, PlayersList.ask(w), 14, Look.TEXT, true);
        t.setPadding(0, 0, 0, Look.dp(c, 10));
        q.addView(t);
        LinearLayout b = new LinearLayout(c) {
            // Left from Remove goes to Cancel beside it: Rail sends Left from the rows back to the tab on the rail
            @Override public View focusSearch(View focused, int direction) {
                return direction == FOCUS_LEFT && focused == getChildAt(1) ? getChildAt(0) : super.focusSearch(focused, direction);
            }
        };
        b.setOrientation(HORIZONTAL);
        TextView cancel = button(c, "Cancel", Look.TEXT, v -> cancel());
        TextView remove = button(c, "Remove", Look.BAD, v -> remove(w));
        cancel.setTag("cancel");
        remove.setTag("remove");
        LinearLayout.LayoutParams rl = new LinearLayout.LayoutParams(0, Look.dp(c, 40), 1);
        rl.leftMargin = Look.dp(c, 8);
        b.addView(cancel, new LinearLayout.LayoutParams(0, Look.dp(c, 40), 1));
        b.addView(remove, rl);
        q.addView(b);
        return q;
    }

    private TextView button(Context c, String s, int color, View.OnClickListener l) {
        TextView t = text(c, s, 14, color, true);
        t.setGravity(Gravity.CENTER);
        t.setBackground(Look.round(Look.CHIP, Look.dp(c, 10)));
        t.setFocusable(true);
        t.setClickable(true);
        t.setOnClickListener(l);
        return t;
    }
}
