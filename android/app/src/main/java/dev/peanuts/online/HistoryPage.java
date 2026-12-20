package dev.peanuts.online;

import android.app.Activity;
import android.content.Context;
import android.text.format.DateUtils;
import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

import dev.nxnative.android.R;
import dev.peanuts.local.LocalPage;
import dev.peanuts.ui.PUi;

/**
 * A user's play history on Nextendo (Settings › Users › the Online account › Play history): every game Nextendo saw the account play, newest first, with
 * the hours and when it was last played. Read only (Nextendo keeps it; applications cannot write it), off the UI thread; names as plain text. A sign-in
 * from before it came lacks the scope: the page says so, with Sign in again (FriendsPage.trouble).
 */
final class HistoryPage {
    private HistoryPage() {}

    static void open(Activity a, String uid, String userName) {
        LocalPage p = new LocalPage(a, NextendoText.PLAY_HISTORY, userName, false).themed();
        LinearLayout body = new LinearLayout(a);
        body.setOrientation(LinearLayout.VERTICAL);
        PUi.add(p.main, body, 4);
        Runnable[] again = new Runnable[1];
        again[0] = () -> load(a, body, uid, again[0]);
        again[0].run();
        p.show(null);
    }

    private static void load(Activity a, LinearLayout body, String uid, Runnable again) {
        Context app = a.getApplicationContext();
        FriendsPage.read(a, body, uid, again, "pn-online-history", () -> {
            NextendoAccount.Answer r = NextendoHistory.mine(Nextendo.core(app), uid);
            if (!r.ok()) return () -> FriendsPage.trouble(a, body, uid, r, again);
            List<NextendoHistory.Played> played = NextendoHistory.parse(r.reply.json);
            return () -> lay(a, body, played);
        });
    }

    private static void lay(Activity a, LinearLayout body, List<NextendoHistory.Played> played) {
        if (played.isEmpty()) { PUi.add(body, PUi.body(a, NextendoText.NO_HISTORY), 0); return; }
        List<NextendoHistory.Played> sorted = new ArrayList<>(played);
        sorted.sort((x, y) -> Long.compare(y.lastPlayed, x.lastPlayed));   // newest first
        long now = System.currentTimeMillis();
        LinearLayout card = PUi.listCard(a);
        for (NextendoHistory.Played g : sorted) {
            long ms = g.lastPlayed * 1000L;   // Nextendo sends seconds
            String when = g.lastPlayed <= 0 ? null : NextendoText.lastPlayed((now - ms) / DateUtils.DAY_IN_MILLIS, java.text.DateFormat.getDateInstance(java.text.DateFormat.MEDIUM).format(new java.util.Date(ms)));
            card.addView(row(a, g.name == null ? g.titleId : g.name, NextendoText.playedLine(g.seconds, when)), PUi.fill());
        }
        PUi.add(body, card, 0);
        card.getChildAt(0).requestFocus();
    }

    /** A game's row: its name, and the hours with when it was last played under it; one stop for the D-pad, TalkBack reads both */
    private static LinearLayout row(Context c, String name, String line) {
        LinearLayout r = new LinearLayout(c);
        r.setOrientation(LinearLayout.VERTICAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setMinimumHeight(PUi.dp(c, 52));
        r.setPadding(PUi.dp(c, 14), PUi.dp(c, 6), PUi.dp(c, 14), PUi.dp(c, 6));
        TextView n = PUi.text(c, name, 16, R.color.bn_text, 600);
        n.setSingleLine(true);
        n.setEllipsize(android.text.TextUtils.TruncateAt.END);
        r.addView(n);
        r.addView(PUi.small(c, line));
        r.setFocusable(true);
        r.setContentDescription(name + ". " + line);
        return r;
    }
}
