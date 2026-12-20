package dev.peanuts.ingame;

import android.app.Activity;
import android.content.Context;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import dev.peanuts.online.Nextendo;
import dev.peanuts.online.NextendoText;
import dev.peanuts.online.OnlineArea;
import dev.peanuts.online.OnlineStatus;
import dev.peanuts.play.OnlineRun;
import dev.peanuts.play.PlayMode;

/**
 * The Players tab's Online card (SPEC 3.1: no second tab), for a game Nextendo knows. In a start that went online: who plays online (the account's Nextendo
 * name), the flag beside the name, and how the connection to Nextendo stands (Bridge.onlineState: Not connected yet, Connected, No answer). In any other
 * start: why online is off, in the game page's words (NextendoText.say), and Restart online once a fresh check says this start could go online now (signed
 * in since, mods turned off, the switch turned on): one mode per start, so the game starts again (CheatsBridge.restart) and PlayMode decides anew. The
 * game's process cannot sign in (Nextendo runs that in the launcher), so a missing account says where to do it. No friends list: the host's friends calls
 * are stand-ins (pn_friends.c).
 */
public final class OnlineCard {
    private OnlineCard() {}

    /** The card as the Players tab takes it (ModsPanel hands it to PlayersTab.fill): no key while the run's game is not one Nextendo knows */
    public static final PlayersTab.Card CARD = new PlayersTab.Card() {
        @Override public String key() { return wanted() ? OnlineCard.key() : null; }
        @Override public View view(Context c) { return OnlineCard.view(c, () -> { }); }
        @Override public boolean playing() { return wanted() && PlayMode.online().on() && NextendoText.onlineNow(dev.peanuts.Bridge.onlineStateSafe()); }
        @Override public java.util.List<String> players() { return NextendoText.players(dev.peanuts.Bridge.onlinePlayersSafe()); }
    };

    private static Boolean couldNow;   // a fresh check, read off the UI thread: this start could go online now; null until read
    private static Context app;   // the application, for key()'s reach (the tab asks for the key without a Context); null until the card was built once
    private static long checkedAt;

    /** Whether the tab shows the card: the run's game is one Nextendo knows */
    static boolean wanted() { return OnlineArea.anyProvider() && PlayMode.online().offered(); }

    /** What the card shows now, for the tab's rebuild key (it is built again only when this changed) */
    static String key() {
        OnlineRun run = PlayMode.online();
        Context c = app;
        return run.why + "/" + (run.on() ? NextendoText.connection(dev.peanuts.Bridge.onlineStateSafe()) : couldNow) + "/" + (c == null ? null : Nextendo.reach(c));
    }

    /** The card; recheck: the tab's tick, so a fresh check runs at most every 3 s while it shows (again: the tab reads anew once it is in) */
    static View view(Context c, Runnable again) {
        app = c.getApplicationContext();
        OnlineRun run = PlayMode.online();
        String uid = PlayMode.user();
        LinearLayout card = new LinearLayout(c);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(Look.dp(c, 14), Look.dp(c, 12), Look.dp(c, 14), Look.dp(c, 12));
        card.setBackground(Look.round(Look.PEANUT, Look.dp(c, 14)));
        if (run.on()) {
            NextendoText.Connection conn = NextendoText.connection(dev.peanuts.Bridge.onlineStateSafe());
            LinearLayout top = new LinearLayout(c);
            top.setGravity(Gravity.CENTER_VERTICAL);
            top.addView(text(c, NextendoText.CARD_ON, 17, Look.TEXT, true), new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
            boolean good = conn == NextendoText.Connection.CONNECTED || conn == NextendoText.Connection.PLAYING;
            NextendoText.Reach reach = good ? NextendoText.Reach.OK : Nextendo.reach(c);   // not connected: no network, or Nextendo did not answer, says so
            boolean bad = conn == NextendoText.Connection.NO_ANSWER || reach != NextendoText.Reach.OK;
            String said = reach == NextendoText.Reach.OK ? conn.pill : reach.pill, line = reach == NextendoText.Reach.OK ? conn.line : reach.line;
            top.addView(pill(c, said, good ? Look.YELLOW : Look.CHIP, good ? Look.ON_YELLOW : bad ? Look.BAD : Look.QUIET));
            card.addView(top);
            String cc = Nextendo.country(c, uid);
            line(card, c, NextendoText.cardAccount(Nextendo.username(c, uid)), Look.TEXT, 6);
            line(card, c, NextendoText.cardFlag(cc == null ? null : new java.util.Locale.Builder().setRegion(cc).build().getDisplayCountry()), Look.TAN, 2);
            line(card, c, line, bad ? Look.BAD : Look.TAN, 6);
            card.setFocusable(true);
            card.setContentDescription(NextendoText.CARD_ON + ". " + said + ". " + NextendoText.cardAccount(Nextendo.username(c, uid)) + ". " + line);
            return card;
        }
        NextendoText.Say say = say(c, run, uid);
        card.addView(text(c, NextendoText.CARD_OFF, 17, Look.TEXT, true));
        line(card, c, say.sentence, Look.TAN, 4);
        if (say.way == NextendoText.Way.CONNECT || say.way == NextendoText.Way.SIGN_IN_AGAIN) line(card, c, NextendoText.SIGN_IN_FIRST, Look.TAN, 4);
        recheck(c, run, again);
        if (Boolean.TRUE.equals(couldNow) && c instanceof Activity) {
            line(card, c, NextendoText.RESTART_LINE, Look.TEXT, 8);
            TextView restart = pill(c, NextendoText.RESTART, Look.YELLOW, Look.ON_YELLOW);
            restart.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
            restart.setPadding(Look.dp(c, 14), Look.dp(c, 8), Look.dp(c, 14), Look.dp(c, 8));
            restart.setFocusable(true);
            restart.setClickable(true);
            restart.setContentDescription(NextendoText.RESTART + ". " + NextendoText.RESTART_LINE);
            restart.setOnClickListener(v -> dev.nxnative.android.CheatsBridge.restart((Activity) c));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.topMargin = Look.dp(c, 8);
            card.addView(restart, lp);
        } else {
            card.setFocusable(true);
            card.setContentDescription(NextendoText.CARD_OFF + ". " + say.sentence);
        }
        return card;
    }

    /** The reason in the game page's words, with this start's facts (turned off, Nextendo's reason, its mods) */
    private static NextendoText.Say say(Context c, OnlineRun run, String uid) {
        OnlineStatus s = run.status;
        return NextendoText.say(Nextendo.reach(c), run.why == OnlineRun.Why.TURNED_OFF, run.why == OnlineRun.Why.STATUS ? s.reason : null, run.why == OnlineRun.Why.MODS ? NextendoText.SOME : 0,
                Nextendo.expired(c, uid), userName(c, uid), Nextendo.username(c, uid), s.requiredVersion, null);
    }

    /**
     * A fresh check off the UI thread: would a start now go online (Nextendo's status for the user now, the game's switch, its mods as its next start would
     * run them)? At most every 3 s; again when the answer changed
     */
    private static void recheck(Context c, OnlineRun run, Runnable again) {
        long now = android.os.SystemClock.uptimeMillis();
        if (now - checkedAt < 3000) return;
        checkedAt = now;
        Context app = c.getApplicationContext();
        String uid = PlayMode.user(), tid = run.status == null ? null : titleOf(c);
        if (tid == null) return;
        new Thread(() -> {
            boolean ok;
            try {
                dev.peanuts.local.RoomCompat.Local l = dev.peanuts.local.RoomBrowser.local(app, tid, true);
                Nextendo.installed(app, tid, l.display);   // the version as it is now (an update built since the start)
                OnlineStatus s = Nextendo.status(app, uid, tid);
                int mods = l.modsOn;
                ok = OnlineRun.decide(s, mods != 0, !OnlineArea.on(app, tid)).on();
            } catch (RuntimeException e) { ok = false; }
            boolean got = ok;
            new Handler(Looper.getMainLooper()).post(() -> {
                Boolean was = couldNow;
                couldNow = got;
                if (was == null || was != got) again.run();
            });
        }, "pn-online-card").start();
    }

    private static String titleOf(Context c) { return c instanceof Activity ? ((Activity) c).getIntent().getStringExtra("title_id") : null; }

    private static String userName(Context c, String uid) {
        for (dev.peanuts.users.UsersPort.User u : dev.peanuts.users.UsersPort.list(c)) if (u.uid.equals(uid)) return u.name;
        return "Player";
    }

    private static void line(LinearLayout card, Context c, String s, int color, int topDp) {
        TextView t = text(c, s, 12, color, false);
        t.setPadding(0, Look.dp(c, topDp), 0, 0);
        card.addView(t);
    }

    private static TextView text(Context c, String s, float sp, int color, boolean medium) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        if (medium) t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        return t;
    }

    private static TextView pill(Context c, String s, int fill, int color) {
        TextView t = text(c, s, 12, color, false);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setPadding(Look.dp(c, 8), Look.dp(c, 2), Look.dp(c, 8), Look.dp(c, 2));
        t.setBackground(Look.round(fill, Look.dp(c, 999)));
        t.setSingleLine(true);
        return t;
    }
}
