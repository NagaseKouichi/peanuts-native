package dev.peanuts.local;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import dev.nxnative.android.R;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.Icons;
import dev.peanuts.ui.PUi;
import dev.peanuts.users.UsersPage;
import dev.peanuts.users.UsersPort;

import java.io.File;
import java.util.HashMap;
import java.util.Map;
import java.util.function.Consumer;

/**
 * "Play together" (DESIGN 6.1, 6.2, the canvas' P1 to P10, T3 and T4): opened from the game page's Peanuts Local tile and Home's card for every game whose
 * main imports nn::ldn (LdnGames, {@link #offered}), its sheet with two rows, Host a room and Join a room, the Join row saying how many rooms of the game are nearby. Each opens a page of its
 * own (LocalPage): Host a room shows the room code large and the address small, the player's name, the game version, the mods, and Start game; Join a room
 * lists the rooms nearby (RoomsView) and takes a room code or an address, and a room picked and reached opens its page with what was checked and the steps
 * in the game. Start game arms a Local start (LocalStart.arm) and starts the game through the page's own Play path (MainActivity.launch with all its
 * questions); the game's process then writes the start lines (LocalStart.lines).
 */
public final class PlayTogether {
    private PlayTogether() {}

    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static final Map<String, Boolean> OFFERED = new HashMap<>();   // main image (path, size, time) to whether it imports nn::ldn
    private static final Map<String, java.util.List<Runnable>> READING = new HashMap<>();   // main image being read to whoever asked meanwhile
    // one reader for every main image (LdnGames.importsLdn can hold tens of MB of dynamic tables): a library of games reads one image at a time, not one thread each
    private static final java.util.concurrent.ExecutorService READ = java.util.concurrent.Executors.newSingleThreadExecutor(r -> new Thread(r, "pn-ldn"));

    /**
     * Whether the game gets Play together (its pack's main imports nn::ldn and LdnGames does not leave it out): for the game page's Peanuts Local tile and
     * Home's card. Null while the main is read (a few small reads, off the main thread), then every known passed meanwhile runs on the main thread (a page
     * that laid again during the read is told too). Main thread only; read once per main image.
     */
    public static Boolean offered(String titleId, String packDir, Runnable known) {
        if (titleId == null || packDir == null) return false;
        File main = new File(packDir, "main.patched.bin");
        String key = main.getPath() + "\t" + main.length() + "\t" + main.lastModified();
        Boolean on = OFFERED.get(key);
        if (on != null) return on;
        java.util.List<Runnable> waiting = READING.get(key);
        if (waiting != null) { waiting.add(known); return null; }
        READING.put(key, waiting = new java.util.ArrayList<>());
        waiting.add(known);
        READ.execute(() -> {
            boolean ldn;
            try { ldn = LdnGames.offered(titleId, new File(packDir)); } catch (java.io.IOException e) { ldn = false; android.util.Log.w(LocalStart.TAG, "nn::ldn imports: " + e); }
            boolean v = ldn;
            UI.post(() -> { OFFERED.put(key, v); for (Runnable r : READING.remove(key)) r.run(); });
        });
        return null;
    }

    /** The game the sheet is for: its page's facts and its Play */
    private static final class Game {
        final String titleId, name;
        final File gameDir, packDir;
        final Runnable play;
        Game(String titleId, String name, File gameDir, File packDir, Runnable play) { this.titleId = titleId; this.name = name; this.gameDir = gameDir; this.packDir = packDir; this.play = play; }
        /** Where its mods are (ModRuntime.modsRoot's game home): the game folder, or the folder of its .nup */
        File home() { return dev.peanuts.build.NspDirect.gameHome(gameDir); }
    }

    // ---- P1: the sheet ----

    static void sheet(Activity a, Game g) {
        String titleId = g.titleId;
        dev.peanuts.ui.Sheet.Body box = new dev.peanuts.ui.Sheet.Body(a);
        LinearLayout head = PUi.row(a);   // the game's cover beside the title, as on the board
        TextView cover = PUi.tile(a, g.name, 64);
        cover(a, cover, titleId);
        head.addView(cover);
        LinearLayout words = LocalPage.column(a);
        words.setPadding(PUi.dp(a, 14), 0, 0, 0);
        TextView title = PUi.text(a, LocalText.PLAY_TOGETHER, 19, R.color.bn_text, 700);
        title.setAccessibilityHeading(true);
        words.addView(title);
        words.addView(PUi.small(a, LocalText.where(g.name)));
        PUi.add(words, PUi.chip(a, LdnGames.tested(titleId) ? "Tested" : "Not tested yet"), 6, PUi.wrap());
        head.addView(words, PUi.weight());
        box.group(head);
        AlertDialog[] d = new AlertDialog[1];
        View host = box.group(row(a, "users", LocalText.HOST, LocalText.HOST_LINE, v -> { d[0].dismiss(); host(a, g); }));
        View join = box.add(row(a, "link", LocalText.JOIN, null, v -> { d[0].dismiss(); join(a, g); }), 10);   // filled tiles, not a list's rows: their own gap between them
        TextView nearby = (TextView) join.getTag();
        if (LocalStart.linkPlaySet(a, titleId)) box.note(LocalText.LINK_PLAY);
        else box.note(LocalText.PLAY_ALONE);   // Play is a ready start (LocalGame) unless Link Play keeps it
        box.note(LocalText.READY_NOTE);
        d[0] = PUi.sheet(a, null, box).setNegativeButton(LocalText.CLOSE, null).create();
        Feel.dialog(d[0]);
        LocalPage.keys(d[0]);
        // P1's "1 room nearby": a short browse while the sheet shows, this title's rooms of protocol 1 whatever their version (the list says why one cannot be joined)
        RoomBrowser browse = new RoomBrowser(a, rooms -> {
            String n = LocalText.nearby(RoomBrowser.nearby(rooms, titleId));
            nearby.setText(n == null ? "" : n);
            nearby.setVisibility(n == null ? View.GONE : View.VISIBLE);
        });
        d[0].setOnDismissListener(x -> browse.stop());
        d[0].show();
        browse.start();
        host.requestFocus();
    }

    /** The game's cover from the library's icons (files/icons, as RoomsView), read off the main thread; the letter tile until then or without one */
    private static void cover(Activity a, TextView tile, String titleId) {
        File f = new File(dev.peanuts.PeanutsPrefs.iconsDir(a), titleId.toUpperCase(java.util.Locale.ROOT) + ".png");
        new Thread(() -> {
            Bitmap b = f.isFile() ? BitmapFactory.decodeFile(f.getPath()) : null;
            if (b != null) UI.post(() -> PUi.tileIcon(tile, b));
        }, "pn-local-cover").start();
    }

    /** The user games start with (their name is the one others see) */
    private static UsersPort.User user(Context c) {
        String uid = UsersPort.defaultUid(c);
        for (UsersPort.User u : UsersPort.list(c)) if (u.uid.equals(uid)) return u;
        return UsersPort.list(c).get(0);
    }

    // ---- P2 and T4: Host a room ----

    private static void host(Activity a, Game g) {
        RoomCode.Endpoint at = LocalStart.hostAddress(a);
        LocalPage p = new LocalPage(a, LocalText.HOST, g.name, true).onBack(() -> sheet(a, g));
        UsersPort.User me = user(a);
        Runnable rename = () -> {
            AlertDialog r = UsersPage.nameDialog(a, LocalText.RENAME, me.name, n -> UsersPort.rename(a, me.uid, n));
            r.setOnDismissListener(x -> { p.close(); host(a, g); });
            LocalPage.keys(r);
            r.show();
        };
        LinearLayout code = PUi.card(a);
        if (at != null) {
            code.addView(LocalPage.label(a, LocalText.ROOM_CODE));
            TextView big = PUi.text(a, RoomCode.encode(at.ip, at.port), 40, R.color.bn_text, 800);
            big.setTypeface(Typeface.create(Typeface.MONOSPACE, 800, false));
            big.setLetterSpacing(0.06f);
            big.setTextIsSelectable(true);
            PUi.add(code, big, 6);
            PUi.add(code, PUi.small(a, p.wide ? LocalText.CODE_LINE_WIDE : LocalText.CODE_LINE), 8);
            PUi.add(code, PUi.small(a, LocalText.address(at.host())), 6);
        } else {
            code.addView(PUi.body(a, LocalStart.NO_WIFI));
        }
        p.main.addView(code, PUi.fill());
        View change = p.wide ? null : link(a, LocalText.CHANGE, v -> rename.run());   // T4 has X Rename instead
        PUi.add(p.main, LocalPage.value(a, LocalText.YOUR_NAME, me.name, change), 16);
        LinearLayout version = PUi.add(p.main, LocalPage.value(a, LocalText.GAME_VERSION, "", null), 8);
        LinearLayout mods = PUi.add(p.main, LocalPage.value(a, LocalText.MODS, "", null), 8);
        version.setVisibility(View.GONE);
        mods.setVisibility(View.GONE);
        PUi.add(p.main, LocalPage.value(a, LocalText.PLAYERS, LocalText.UP_TO, null), 8);
        PUi.add(p.main, checked(a, LocalText.SAME_NEEDED), 14);
        String[] play = LdnGames.play(g.titleId);
        if (p.wide) {
            TextView ready = PUi.text(a, LocalText.READY_TO_HOST, 18, R.color.bn_text, 700);
            ready.setAccessibilityHeading(true);
            p.side.addView(ready);
            PUi.add(p.side, PUi.small(a, LocalText.hostNow(play)), 8);
            PUi.add(p.side, PUi.small(a, LocalText.KEEP_ON), 8);
        } else {
            PUi.add(p.main, PUi.small(a, LocalText.hostSteps(play)), 12);
        }
        PUi.Action start = p.button(p.keys, "A", LocalText.START, PUi.Kind.PRIMARY, Feel.heavy(v -> start(a, p, g, null, p::close)));
        start.setEnabled(at != null);
        if (p.wide) p.button(p.keys, "X", LocalText.RENAME, PUi.Kind.TONAL, Feel.button(v -> rename.run()));
        p.backButton(p.keys);
        new Thread(() -> {   // the game version from the pack's rows at once, then the mods on from the forecast (its first run hashes a large RomFS mod: minutes)
            RoomCompat.Local pack = RoomBrowser.local(a, g.titleId, false);
            UI.post(() -> {
                if (p.d.isShowing() && pack.display != null) { ((TextView) version.getChildAt(1)).setText(pack.display); version.setVisibility(View.VISIBLE); Feel.appeared(version); }
            });
            RoomCompat.Local here = RoomBrowser.local(a, g.titleId);
            UI.post(() -> {
                if (!p.d.isShowing()) return;
                ((TextView) mods.getChildAt(1)).setText(LocalText.modsOn(here.modsOn));
                mods.setVisibility(View.VISIBLE);
                Feel.appeared(mods);
            });
        }, "pn-local-host").start();
        p.show(at != null ? start : null);
    }

    /** A sentence after the banana check (P2's "Others need the same game version and the same mods.") */
    private static View checked(Context c, CharSequence s) {
        LinearLayout r = PUi.row(c);
        r.setGravity(Gravity.TOP);
        r.addView(LocalPage.disc(c, null, 20), new LinearLayout.LayoutParams(PUi.dp(c, 20), PUi.dp(c, 20)));
        TextView t = PUi.small(c, s);
        t.setPadding(PUi.dp(c, 8), 0, 0, 0);
        r.addView(t, PUi.weight());
        return r;
    }

    /** A link in the accent (P2's Change) */
    private static TextView link(Context c, CharSequence s, View.OnClickListener l) {
        TextView t = PUi.text(c, s, 14, R.color.bn_accent, 700);
        t.setPadding(PUi.dp(c, 10), PUi.dp(c, 8), PUi.dp(c, 10), PUi.dp(c, 8));
        t.setBackground(PUi.ripple(c, PUi.round(Color.TRANSPARENT, PUi.dp(c, 12), 0, 0)));
        t.setFocusable(true);
        t.setClickable(true);
        t.setOnClickListener(Feel.button(l));
        return t;
    }

    // ---- P3, P4 and T3: Join a room ----

    private static void join(Activity a, Game g) {
        LocalPage p = new LocalPage(a, LocalText.JOIN, LocalText.JOIN_SUB, true).onBack(() -> sheet(a, g));
        View[] list = new View[1];
        Details details = p.wide ? new Details(a, p, g) : null;
        // Rooms nearby (CONTRACT C7): RoomsView probes a picked room itself and hands it over only when it answers
        Consumer<RoomsView.Room> picked = room -> {
            RoomCode.Endpoint to = RoomCode.address(room.host + ":" + room.port);
            if (to == null || !p.d.isShowing()) return;
            if (p.wide) start(a, p, g, to, p::close);   // T3: A starts and joins; the details beside the list said what was checked
            else room(a, g, list[0], room, room.open(), to, p::close);   // RoomsView probed an open room; one not open yet comes without a probe
        };
        list[0] = p.wide ? RoomsView.create(a, g.titleId, picked, details::show) : RoomsView.create(a, g.titleId, picked);
        p.main.addView(list[0], PUi.fill());

        LinearLayout code = PUi.card(a);   // P4: the code or the address
        code.addView(LocalPage.label(a, LocalText.CODE_FIELD));
        EditText field = new EditText(a);
        field.setSingleLine(true);
        field.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);   // a room code: no names or passwords offered over it
        field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        field.setImeOptions(EditorInfo.IME_ACTION_GO);
        field.setTypeface(Typeface.create(Typeface.MONOSPACE, 700, false));
        field.setTextSize(22);
        field.setLetterSpacing(0.06f);
        field.setTextColor(PUi.col(a, R.color.bn_text));
        field.setPadding(PUi.dp(a, 16), 0, PUi.dp(a, 16), 0);
        field.setBackground(PUi.round(PUi.col(a, R.color.bn_bg), PUi.dp(a, 16), PUi.col(a, R.color.bn_banana), PUi.dp(a, 2)));
        field.setContentDescription(LocalText.CODE_FIELD);
        PUi.add(code, field, 10, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, PUi.dp(a, 54)));
        TextView error = PUi.small(a, "");
        error.setTextColor(PUi.col(a, R.color.bn_danger));
        error.setVisibility(View.GONE);
        PUi.add(code, error, 6);
        PUi.add(code, PUi.small(a, LocalText.CODE_HINT), 10);
        Runnable go = () -> {
            String why = RoomCode.joinError(field.getText().toString());
            error.setText(why == null ? "" : why);
            error.setVisibility(why == null ? View.GONE : View.VISIBLE);
            if (why != null) { Feel.refused(a); field.requestFocus(); return; }
            RoomCode.Endpoint to = RoomCode.join(field.getText().toString());
            probe(a, p, g, to, list[0], p::close);
        };
        p.button(code, "A", LocalText.JOIN_BUTTON, PUi.Kind.PRIMARY, Feel.button(v -> go.run()));
        field.setOnEditorActionListener((v, id, e) -> { if (id != EditorInfo.IME_ACTION_GO) return false; go.run(); return true; });
        View tip = LocalPage.note(a, "info", LocalText.HOTSPOT, v -> hotspot(a));   // P10 opens from the hotspot sentence

        PUi.Action[] y = new PUi.Action[1];
        if (p.wide) {   // T3: the focused room's details beside the list; Y the code instead
            p.side.addView(details.box, PUi.fill());
            p.side.addView(code, PUi.fill());
            code.setBackground(null);
            code.setPadding(0, 0, 0, 0);
            PUi.add(p.side, tip, 12);
            details.startButton = p.button(p.keys, "A", LocalText.START_AND_JOIN, PUi.Kind.PRIMARY, Feel.heavy(v -> details.pick()));
            y[0] = p.button(p.keys, "Y", LocalText.CODE_SHORT, PUi.Kind.TONAL, Feel.button(v -> details.code(!details.coding)));
            details.code = code;
            details.tip = tip;
            details.list = list[0];
            details.code(true);
            RoomsView.onChange(list[0], () -> { if (RoomsView.empty(list[0]) && !details.coding) details.code(true); });
        } else {   // P3 and P4: the code under the list, shown by Y or when no room shows up
            PUi.add(p.main, code, 16);
            PUi.add(p.main, tip, 12);
            code.setVisibility(View.GONE);
            tip.setVisibility(View.GONE);
            Runnable open = () -> {
                code.setVisibility(View.VISIBLE);
                tip.setVisibility(View.VISIBLE);
                if (y[0] != null) y[0].setVisibility(View.GONE);
            };
            y[0] = p.button(p.keys, "Y", LocalText.CODE_BUTTON, PUi.Kind.TONAL, Feel.button(v -> { open.run(); field.requestFocus(); p.reveal(code); }));
            RoomsView.onChange(list[0], () -> { if (RoomsView.empty(list[0])) open.run(); });
        }
        if (p.wide) p.backButton(p.keys);   // a phone goes back with B, the arrow and the system back (P3 has no Back button)
        p.show(null);
    }

    /** T3: the focused room beside the list (a wide screen): what was checked, or why it cannot be joined, and the steps; or the code (Y) */
    private static final class Details {
        final Activity a;
        final LocalPage p;
        final Game g;
        final LinearLayout box;
        View code, tip, list;
        PUi.Action startButton;
        boolean coding;
        RoomsView.Room shown;

        Details(Activity a, LocalPage p, Game g) { this.a = a; this.p = p; this.g = g; box = LocalPage.column(a); }

        void code(boolean on) {
            coding = on || shown == null;
            box.setVisibility(coding ? View.GONE : View.VISIBLE);
            code.setVisibility(coding ? View.VISIBLE : View.GONE);
            tip.setVisibility(coding ? View.VISIBLE : View.GONE);
            startButton.setVisibility(coding ? View.GONE : View.VISIBLE);
        }

        void show(RoomsView.Room r) {
            if (r == null) return;
            shown = r;
            box.removeAllViews();
            TextView t = PUi.text(a, LocalText.room(r.name), 18, R.color.bn_text, 700);
            t.setSingleLine(true);
            t.setEllipsize(TextUtils.TruncateAt.END);
            box.addView(t);
            String game = r.game != null ? r.game : g.name;
            box.addView(PUi.small(a, game + ", " + LocalText.players(r.count, r.max).toLowerCase(java.util.Locale.ROOT)));
            LocalText.Why why = RoomsView.why(list, r);
            if (r.joinable()) {
                String version = r.display != null ? r.display : r.here.display;
                if (version != null) PUi.add(box, LocalPage.check(a, LocalText.SAME_VERSION, version), 12);
                PUi.add(box, LocalPage.check(a, LocalText.SAME_MODS, LocalText.modsOn(r.here.modsOn)), 8);
                if (r.open()) {
                    LinearLayout reached = PUi.add(box, LocalPage.check(a, LocalText.REACHED, LocalText.JUST_NOW), 8);
                    reached.setVisibility(View.GONE);
                    new Thread(() -> {   // "Room reached": a probe while the room has the focus (A probes again before the start)
                        boolean ok = RoomBrowser.reachable(r.host, r.port);
                        UI.post(() -> { if (ok && shown == r) { reached.setVisibility(View.VISIBLE); Feel.appeared(reached); } });
                    }, "pn-local-reach").start();
                } else PUi.add(box, PUi.small(a, LocalText.notOpen(LdnGames.play(g.titleId), r.name)), 8);   // no probe: nothing answers before it opens
                PUi.add(box, PUi.small(a, LocalText.joinNow(LdnGames.play(g.titleId), r.name)), 12);
            } else if (why != null) {
                PUi.add(box, PUi.text(a, why.title, 15, R.color.bn_text, 600), 12);
                PUi.add(box, PUi.small(a, why.text), 6);
            }
            startButton.setEnabled(r.joinable());
            code(false);
        }

        /** A: the shown room, probed first when it is open (RoomsView's own tap does the same on the row); one not open yet starts at once */
        void pick() {
            RoomsView.Room r = shown;
            if (r == null || !r.joinable()) return;
            if (!r.open()) {
                RoomCode.Endpoint to = RoomCode.address(r.host + ":" + r.port);
                if (to != null) start(a, p, g, to, p::close);
                return;
            }
            p.busy(true);
            new Thread(() -> {
                boolean ok = RoomBrowser.reachable(r.host, r.port);
                UI.post(() -> {
                    if (!p.d.isShowing()) return;
                    p.busy(false);
                    RoomCode.Endpoint to = RoomCode.address(r.host + ":" + r.port);
                    if (ok && to != null) start(a, p, g, to, p::close);
                    else LocalPage.explain(a, LocalText.unreached(r.name), this::pick);
                });
            }, "pn-local-reach").start();
        }
    }

    /**
     * A join by code or address: a short TCP probe of the host's port (C3: at most 1.5 s), then the room's page with what is known of it (the list's room
     * at that address, else the code alone). Unreachable: the C8 sentence, Try again, or start anyway (the host may not have opened its room yet)
     */
    private static void probe(Activity a, LocalPage p, Game g, RoomCode.Endpoint to, View list, Runnable closeJoin) {
        p.busy(true);
        new Thread(() -> {
            boolean reached = RoomBrowser.reachable(to.host(), to.port);
            UI.post(() -> {
                if (a.isFinishing() || !p.d.isShowing()) return;
                p.busy(false);
                if (reached) { room(a, g, list, RoomsView.find(list, to.host(), to.port), true, to, closeJoin); return; }
                AlertDialog q = new dev.peanuts.ui.Sheet(a).setTitle("Couldn't reach the room").setMessage(LocalText.REACH)
                        .setPositiveButton(LocalText.TRY_AGAIN, Feel.confirm((x, w) -> probe(a, p, g, to, list, closeJoin)))
                        .setNeutralButton("Start anyway", (x, w) -> start(a, p, g, to, closeJoin))
                        .setNegativeButton(LocalText.BACK, null).create();
                Feel.dialog(q);
                LocalPage.keys(q);
                q.show();
            });
        }, "pn-probe").start();
    }

    // ---- P7: a room picked (reached, or not open yet) ----

    /**
     * The room's page: what was checked (the list's room), or what is known (a code), the three steps with the player's name, Start game. reached: the room
     * answered just now; false for a room of the list the host's game has not opened yet (nothing answers there before)
     */
    private static void room(Activity a, Game g, View list, RoomsView.Room r, boolean reached, RoomCode.Endpoint to, Runnable closeJoin) {
        String title = r != null ? LocalText.room(r.name) : LocalText.codeRoom(RoomCode.encode(to.ip, to.port));
        String sub = r != null ? (r.game != null ? r.game : g.name) + ", " + LocalText.players(r.count, r.max).toLowerCase(java.util.Locale.ROOT) : g.name;
        LocalPage p = new LocalPage(a, title, sub, false);
        LinearLayout card = PUi.card(a);
        if (r != null && r.joinable()) {
            PUi.add(card, LocalPage.check(a, LocalText.SAME_GAME, LocalText.READY), 0);
            String version = r.display != null ? r.display : r.here.display;
            if (version != null) PUi.add(card, LocalPage.check(a, LocalText.SAME_VERSION, version), 12);
            PUi.add(card, LocalPage.check(a, LocalText.SAME_MODS, LocalText.modsOn(r.here.modsOn)), 12);
            if (reached) PUi.add(card, LocalPage.check(a, LocalText.REACHED, LocalText.JUST_NOW), 12);
            else PUi.add(card, PUi.small(a, LocalText.notOpen(LdnGames.play(g.titleId), r.name)), 12);
        } else {   // a code: only that the room answered (and what the list knows against it); the game checks the rest at the join
            PUi.add(card, LocalPage.check(a, LocalText.REACHED, LocalText.JUST_NOW), 0);
            LocalText.Why why = r == null ? null : RoomsView.why(list, r);
            if (why != null) {
                PUi.add(card, PUi.text(a, why.title, 15, R.color.bn_text, 600), 12);
                PUi.add(card, PUi.small(a, why.text), 6);
            }
            PUi.add(card, PUi.small(a, LocalText.CHECKED_AT_JOIN), 12);
        }
        p.main.addView(card, PUi.fill());
        String[] steps = LocalText.joinSteps(LdnGames.play(g.titleId), r != null ? r.name : null, user(a).name);
        for (int i = 0; i < steps.length; i++) PUi.add(p.main, LocalPage.step(a, i + 1, null, steps[i], false), i == 0 ? 16 : 8);
        PUi.Action start = p.button(p.keys, "A", LocalText.START, PUi.Kind.PRIMARY, Feel.heavy(v -> start(a, p, g, to, () -> { p.close(); closeJoin.run(); })));
        p.backButton(p.keys);
        p.show(start);
    }

    // ---- P10: Play without Wi-Fi ----

    /** The hotspot guide, opened from the hotspot sentence */
    static void hotspot(Activity a) {
        LocalPage p = new LocalPage(a, LocalText.NO_WIFI_TITLE, null, false);
        p.main.addView(PUi.small(a, LocalText.NO_WIFI_INTRO));
        for (int i = 0; i < LocalText.NO_WIFI_STEPS.length; i++)
            PUi.add(p.main, LocalPage.step(a, i + 1, LocalText.NO_WIFI_STEPS[i][0], LocalText.NO_WIFI_STEPS[i][1], true), i == 0 ? 14 : 10);
        PUi.add(p.main, LocalPage.note(a, "battery", LocalText.NO_WIFI_NOTE, null), 14);
        PUi.Action back = p.backButton(p.keys);
        p.show(back);
    }

    // ---- Start game ----

    /**
     * Start game: the mods' file hashes read first (off the main thread: the game's process then reads no large file at its start), the start armed, the
     * pages closed (done), then Play
     */
    private static void start(Activity a, LocalPage p, Game g, RoomCode.Endpoint join, Runnable done) {
        p.busy(true);
        new Thread(() -> {
            try { LocalStart.modsForecast(a, g.titleId, g.gameDir.getPath(), g.packDir.getPath()); } catch (RuntimeException e) { android.util.Log.w(LocalStart.TAG, "mods: " + e); }
            UI.post(() -> {
                if (a.isFinishing()) return;
                p.busy(false);
                if (!LocalStart.arm(a, g.titleId, join)) {
                    AlertDialog d = new dev.peanuts.ui.Sheet(a).setTitle("The game was not started")
                            .setMessage(LocalStart.NOT_ARMED.substring(LocalStart.NOT_ARMED.indexOf(". ") + 2)).setNegativeButton("OK", null).create();
                    LocalPage.keys(d);
                    d.show();
                    return;
                }
                done.run();
                g.play.run();
            });
        }, "pn-local-start").start();
    }

    // ---- Small views ----

    /** A row of the sheet: its icon on the tint, its title, a line under it (or none, filled later: the view's tag), a chevron; focusable for a controller */
    private static View row(Activity a, String icon, String title, String line, View.OnClickListener l) {
        LinearLayout r = PUi.row(a);
        r.setMinimumHeight(PUi.dp(a, 72));
        r.setPadding(PUi.dp(a, 14), PUi.dp(a, 12), PUi.dp(a, 14), PUi.dp(a, 12));
        r.setBackground(PUi.ripple(a, PUi.round(PUi.col(a, R.color.bn_tint), PUi.dp(a, 20), Color.TRANSPARENT, 0)));
        r.setFocusable(true);
        r.setClickable(true);
        r.setOnClickListener(Feel.row(l));
        ImageView i = new ImageView(a);
        i.setImageDrawable(Icons.get(a, icon, Icons.Ink.NORMAL));
        i.setScaleType(ImageView.ScaleType.CENTER);
        i.setBackground(PUi.round(PUi.col(a, R.color.bn_card), PUi.dp(a, 14), 0, 0));
        i.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        r.addView(i, new LinearLayout.LayoutParams(PUi.dp(a, 44), PUi.dp(a, 44)));
        LinearLayout col = LocalPage.column(a);
        col.setPadding(PUi.dp(a, 14), 0, PUi.dp(a, 8), 0);
        TextView t = PUi.text(a, title, 16, R.color.bn_text, 700);
        t.setSingleLine(true);
        t.setEllipsize(TextUtils.TruncateAt.END);
        col.addView(t);
        TextView sub = PUi.small(a, line == null ? "" : line);
        sub.setVisibility(line == null ? View.GONE : View.VISIBLE);
        col.addView(sub);
        r.setTag(sub);
        r.addView(col, PUi.weight());
        ImageView ch = new ImageView(a);
        ch.setImageDrawable(PUi.icon(a, R.drawable.ic_chevron, R.color.bn_text_2));
        ch.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        r.addView(ch, new LinearLayout.LayoutParams(PUi.dp(a, 20), PUi.dp(a, 20)));
        return r;
    }

    /** Home's game card (dev.peanuts.ui.Library, canvas board T2): the same sheet as the game page's button. play: Home's Play, run after the start is armed */
    public static void open(Activity a, String titleId, String name, String gameDir, String packDir, Runnable play) {
        sheet(a, new Game(titleId, name, new File(gameDir), new File(packDir), play));
    }
}
