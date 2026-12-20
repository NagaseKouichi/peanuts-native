package dev.peanuts.online;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.function.Consumer;

import dev.nxnative.android.R;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.PUi;
import dev.peanuts.users.UsersPort;

/**
 * A game's page: Peanuts Online's tile and area (SPEC 3.4) with its Online play with Nextendo section, and the tile's line. For a game whose profile has online play (Nextendo.offered): whether it plays
 * online now and as whom, the version Nextendo plays and the installed one, and, when it does not go online, why in one calm sentence with the way out
 * (NextendoText.say: Connect, Sign in again, Build, Mods &amp; Cheats, Turn on, nextendo.network). Nothing is chosen before Play: every start of the game goes
 * online too when it can (PlayMode). The one switch turns that off for this game. The installed version and the mods are read off the UI thread
 * (RoomBrowser.local, the same read Peanuts Local's room list makes) and kept for the tile.
 */
public final class OnlineArea {
    private OnlineArea() {}

    static final String TAG = "peanuts-online";
    private static final String PREFS = "peanuts_online";

    // ---- The game's switch (read by the game's process too: PlayMode) ----

    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences(PREFS, Context.MODE_MULTI_PROCESS); }
    private static String key(String titleId) { return "off." + titleId.toUpperCase(Locale.ROOT); }
    /** Whether a start of the game may go online (on unless the player turned it off on its page) */
    public static boolean on(Context c, String titleId) { return titleId == null || !prefs(c).getBoolean(key(titleId), false); }
    static void on(Context c, String titleId, boolean on) { prefs(c).edit().putBoolean(key(titleId), !on).commit(); }   // commit: the game's process reads it at its start

    /**
     * Whether this build has any online provider: Peanuts Online's surfaces (this area, the quick menu's and the Players tab's Online card) show only then.
     * Nextendo alone so far, and parked unless -PnxNextendo=true; Peanuts' own internet rooms join here as a second provider
     */
    public static boolean anyProvider() { return Nextendo.on(); }

    /** Whether the game has the area: a provider is available and knows it (Nextendo) */
    public static boolean offered(String titleId) { return anyProvider() && Nextendo.offered(titleId); }

    // ---- What the game's files say (off the UI thread) ----

    /** The installed version and how many mods and cheats a start would run, as last read; null until read */
    private static final class Read {
        final String installed;
        final int mods;
        Read(String installed, int mods) { this.installed = installed; this.mods = mods; }
    }
    private static final Map<String, Read> read = new HashMap<>();
    private static final Handler UI = new Handler(Looper.getMainLooper());

    /** Reads the game's version and mods in the background; done runs on the UI thread when they changed from what was kept */
    private static void readFiles(Context c, String titleId, Runnable done) {
        Context app = c.getApplicationContext();
        new Thread(() -> {
            Read r;
            try {
                dev.peanuts.local.RoomCompat.Local l = dev.peanuts.local.RoomBrowser.local(app, titleId, true);
                r = new Read(l.display, l.modsOn);
                Nextendo.installed(app, titleId, l.display);   // status compares it with Nextendo's catalog
            } catch (RuntimeException e) {
                Log.w(TAG, "the game's version and mods: " + e.getClass().getSimpleName());
                r = new Read(null, -1);
            }
            Read got = r;
            UI.post(() -> {
                Read old = read.put(titleId, got);
                if (old == null || old.mods != got.mods || !java.util.Objects.equals(old.installed, got.installed)) done.run();
            });
        }, "pn-online-area").start();
    }

    /** The state for the user who plays now (Home's), from what is stored and what was read */
    private static NextendoText.Say say(Context c, String titleId) {
        String uid = UsersPort.defaultUid(c), user = OnlineAccount.userName(c, uid);
        OnlineStatus s = Nextendo.status(c, uid, titleId);
        Read r = read.get(titleId);
        return NextendoText.say(Nextendo.reach(c), !on(c, titleId), s.available() ? null : s.reason, r == null ? -1 : r.mods, Nextendo.expired(c, uid), user,
                Nextendo.username(c, uid), s.requiredVersion, r == null ? null : r.installed);
    }

    // ---- The tile ----

    /** The tile's line (GamePage); each time the page lays, the game's files are read again, and again lays it anew only when they say something else (a mod turned off) */
    public static CharSequence tileLine(Activity a, String titleId, Runnable again) {
        if (again != null) readFiles(a, titleId, again);
        NextendoText.Say say = say(a, titleId);
        // the first read still runs: the version is not known yet, so the tile waits for it (again lays it anew) instead of asking for a build it may not need
        return again != null && read.get(titleId) == null && say.way == NextendoText.Way.BUILD ? NextendoText.READING_VERSION : say.tile;
    }

    // ---- The area ----

    /**
     * The area into body. openArea opens another area of the page (Build, Mods &amp; Cheats); again lays the page anew (after the switch, a sign-in). wide: the
     * Thor's or a tablet's page
     */
    public static void area(Activity a, LinearLayout body, String titleId, String name, boolean wide, Runnable again, Consumer<String> openArea) {
        String uid = UsersPort.defaultUid(a), user = OnlineAccount.userName(a, uid);
        OnlineStatus s = Nextendo.status(a, uid, titleId);
        Read r = read.get(titleId);

        LinearLayout top = PUi.row(a);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.addView(PUi.chip(a, Nextendo.tested(titleId) ? NextendoText.TESTED : NextendoText.NOT_TESTED), PUi.wrap());
        TextView intro = PUi.small(a, NextendoText.intro(name));
        intro.setPadding(PUi.dp(a, 10), 0, 0, 0);
        top.addView(intro, PUi.weight());
        PUi.add(body, top, 4);
        PUi.add(body, PUi.section(a, NextendoText.SECTION), 18);   // Peanuts Online's section for Nextendo (SPEC 3.4); online rooms add theirs

        // the state: one sentence and its way out (a ring while the files are read)
        LinearLayout state = PUi.card(a);
        readFiles(a, titleId, again);   // again only when they changed (the page is laid anew then)
        if (r == null) {
            ProgressBar ring = PUi.progress(a);
            ring.setIndeterminate(true);
            state.addView(ring, PUi.wrap());
        } else {
            NextendoText.Say say = say(a, titleId);
            TextView line = PUi.body(a, say.sentence);
            state.addView(line);
            Button out = say.action == null ? null : PUi.button(a, say.action, PUi.Kind.PRIMARY, Feel.button(v -> wayOut(a, uid, say.way, titleId, again, openArea)));
            if (out != null) { out.setContentDescription(say.sentence + " " + say.action); PUi.add(state, out, 10); }
            else { state.setFocusable(true); state.setContentDescription(say.sentence); }
        }
        PUi.add(body, state, 6);

        // the switch
        LinearLayout card = PUi.listCard(a);
        PUi.Setting sw = new PUi.Setting(a, "", NextendoText.SWITCH, null).value(NextendoText.SWITCH_LINE);
        sw.toggle(a, on(a, titleId), (b, checked) -> { on(a, titleId, checked); Log.i(TAG, "Online play " + (checked ? "on" : "off") + " for " + titleId); again.run(); });
        sw.view.setOnClickListener(Feel.row(v -> sw.toggle.toggle()));
        dev.peanuts.users.UserFace.rowIcon(a, sw.view, "globe");
        sw.view.setContentDescription(NextendoText.SWITCH + ". " + NextendoText.SWITCH_LINE);
        card.addView(sw.view);

        // who plays
        String account = Nextendo.username(a, uid);
        boolean signed = Nextendo.signedIn(a, uid);
        PUi.Setting who = new PUi.Setting(a, "", NextendoText.playingAs(user), signed ? null : Feel.row(v -> connect(a, uid, again)))
                .value(signed ? NextendoText.playingLine(account == null || account.isEmpty() ? "connected" : account) : NextendoText.noAccount(user));
        dev.peanuts.users.UserFace.rowIcon(a, who.view, "user");
        if (!signed && Nextendo.configured()) {
            Button c = PUi.button(a, NextendoText.CONNECT, PUi.Kind.TONAL, Feel.button(v -> connect(a, uid, again)));
            LinearLayout.LayoutParams lp = PUi.wrap();
            lp.setMarginStart(PUi.dp(a, 8));
            who.view.addView(c, lp);
        }
        card.addView(who.view);

        // the version
        if (s.requiredVersion != null) {
            PUi.Setting ver = new PUi.Setting(a, "", NextendoText.VERSION, null).value(NextendoText.version(s.requiredVersion, r == null ? null : r.installed));
            dev.peanuts.users.UserFace.rowIcon(a, ver.view, r != null && s.requiredVersion.equals(r.installed) ? "check" : "update");
            ver.view.setFocusable(true);
            card.addView(ver.view);
        }
        PUi.add(body, card, 12);
        friendsNow(a, body, uid, titleId, again);
    }

    // ---- Friends playing this game now (the friends scope) ----

    /** The last read of a user's friends (null: it did not load) and when, for the page's lays; UI thread */
    private static final class Friends {
        final long at;
        final java.util.List<NextendoFriends.Person> all;
        Friends(long at, java.util.List<NextendoFriends.Person> all) { this.at = at; this.all = all; }
    }
    private static final Map<String, Friends> friends = new HashMap<>();
    private static final java.util.Set<String> readingFriends = new java.util.HashSet<>();
    /** A lay reads the friends again when the last read is older than this */
    static final long FRIENDS_MS = 60_000;

    /** The section under the area's cards: the friends whose presence plays this title, with their line; nothing without the scope or when the list did not load */
    private static void friendsNow(Activity a, LinearLayout body, String uid, String titleId, Runnable again) {
        if (!Nextendo.granted(a, uid, NextendoFriends.SCOPE)) return;
        String key = uid + " " + Nextendo.pid(a, uid);   // another Nextendo account for the same user: its own friends
        Friends f = friends.get(key);
        if (f == null || System.currentTimeMillis() - f.at > FRIENDS_MS) readFriends(a, uid, key, again);
        if (f != null && f.all == null) return;
        PUi.add(body, PUi.section(a, NextendoText.FRIENDS_PLAYING), 18);
        if (f == null) {
            ProgressBar ring = PUi.progress(a);
            ring.setIndeterminate(true);
            PUi.add(body, ring, 6, PUi.wrap());
            return;
        }
        LinearLayout card = PUi.listCard(a);
        for (NextendoFriends.Person x : NextendoFriends.ordered(f.all, java.util.Collections.emptyMap()))   // the favorites first, as on the Friends page
            if (x.presence != null && x.presence.status == 2 && titleId.equalsIgnoreCase(x.presence.titleId))
                card.addView(FriendsPage.row(a, x, x.presence.detail != null ? x.presence.detail : NextendoText.PLAYING_NOW), PUi.fill());
        if (card.getChildCount() == 0) PUi.add(body, PUi.small(a, NextendoText.NO_FRIENDS_PLAYING), 6);
        else PUi.add(body, card, 6);
    }

    /** Reads the friends off the UI thread, one read a user at a time; again lays the page anew once it is in */
    private static void readFriends(Activity a, String uid, String key, Runnable again) {
        if (!readingFriends.add(key)) return;
        Context app = a.getApplicationContext();
        new Thread(() -> {
            java.util.List<NextendoFriends.Person> all = null;
            boolean keep = true;
            try {
                NextendoAccount.Answer r = NextendoFriends.lists(Nextendo.core(app), uid);
                if (r.ok()) all = NextendoFriends.lists(r.reply.json).friends;
                else Log.i(TAG, "friends for the game page: " + r.outcome);
                keep = key.equals(uid + " " + Nextendo.pid(app, uid));   // a sign-out meanwhile (forget): nothing kept for the account that went
            } catch (RuntimeException e) {
                Log.w(TAG, "friends for the game page: " + e.getClass().getSimpleName());   // as a list that did not load: the section stays away
            }
            java.util.List<NextendoFriends.Person> got = all;
            boolean kept = keep;
            UI.post(() -> {
                readingFriends.remove(key);
                if (kept) friends.put(key, new Friends(System.currentTimeMillis(), got));
                if (again != null && !a.isFinishing() && !a.isDestroyed()) again.run();
            });
        }, "pn-online-area-friends").start();
    }

    /** A user signed out or removed (Nextendo.signOut): the friends read for them go; UI thread */
    static void forget(String uid) { friends.keySet().removeIf(k -> k.startsWith(uid + " ")); }

    /** The way out of a state: what its button does */
    /** The button under the state: for the user the page was laid out for (a Who's playing switch since then lays it anew) */
    private static void wayOut(Activity a, String uid, NextendoText.Way way, String titleId, Runnable again, Consumer<String> openArea) {
        switch (way) {
            case CONNECT: case SIGN_IN_AGAIN: connect(a, uid, again); break;
            case BUILD: openArea.accept(dev.peanuts.ui.GameAreas.BUILD); break;
            case MODS: openArea.accept(dev.peanuts.ui.GameAreas.MODS); break;
            case TURN_ON: on(a, titleId, true); again.run(); break;
            case NEXTENDO:
                try { a.startActivity(Nextendo.browser(Uri.parse("https://nextendo.network"))); } catch (RuntimeException e) { Log.w(TAG, "nextendo.network: " + e.getClass().getSimpleName()); }
                break;
            default: break;
        }
    }

    /** The sign-in for the user who plays (Settings › Users' own flow: the notice once, the tab, the page after it) */
    private static void connect(Activity a, String uid, Runnable again) {
        java.util.List<UsersPort.User> all = UsersPort.list(a);
        for (int i = 0; i < all.size(); i++) if (all.get(i).uid.equals(uid)) { OnlineAccount.connect(a, all.get(i), i, null, again); return; }
    }

}
