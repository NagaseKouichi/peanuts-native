package dev.peanuts.online;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import dev.nxnative.android.R;
import dev.peanuts.local.LocalPage;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.PUi;
import dev.peanuts.ui.Sheet;
import dev.peanuts.users.UsersPage;
import dev.peanuts.users.UsersPort;

/**
 * Settings › Users' side of online play on Nextendo Network (SPEC 3.6): each user's Online account row, the one question after Add a user, Nextendo's notice
 * once on this device, and the sign-in (Nextendo.signIn: a Custom Tab on Nextendo's own page, PKCE and a loopback redirect; Peanuts never sees the password),
 * which ends on SignInPage. Every action has the D-pad's path: the row's button takes the focus like the box's others, the dialogs have A and B.
 */
public final class OnlineAccount {
    private OnlineAccount() {}

    static final String TAG = "peanuts-online";
    private static final String NOTICE_SEEN = "nextendo_notice_seen";
    private static String signingIn;   // the user whose sign-in runs now (one at a time, as Nextendo's), null for none

    // ---- The row ----

    /**
     * The chosen user's Online account row, at the end of their box: Nextendo's state in one line and its one action (Connect, Sign in again), or a ring
     * with Cancel while the sign-in runs (only the code, this Cancel or the sign-in's 5 minutes end it). Connected, the whole row opens the account's own
     * page (AccountPage: its settings, and Disconnect after a question). changed: the box is drawn again (after Disconnect, a sign-in); sink: the page's second screen, for the page after the
     * sign-in (null: none)
     */
    public static View row(Activity a, UsersPort.User u, int index, boolean wide, UsersPage.Sink sink, Runnable changed) {
        if (!wide) return phoneRow(a, u, index, sink, changed);
        LinearLayout card = PUi.card(a);
        LinearLayout top = PUi.row(a);
        top.setGravity(Gravity.CENTER_VERTICAL);
        TextView tile = PUi.text(a, "", 17, R.color.bn_text, 400);
        tile.setGravity(Gravity.CENTER);
        tile.setBackground(dev.peanuts.ui.ThemeParts.surface(a, dev.peanuts.ui.ThemeParts.Part.TILE, PUi.col(a, R.color.bn_tint), PUi.dp(a, 11), 0, 0));
        tile.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        dev.peanuts.ui.Icons.tile(tile, "globe");
        top.addView(tile, new LinearLayout.LayoutParams(PUi.dp(a, 36), PUi.dp(a, 36)));
        LinearLayout words = new LinearLayout(a);
        words.setOrientation(LinearLayout.VERTICAL);
        words.setPadding(PUi.dp(a, 12), 0, PUi.dp(a, 4), 0);
        words.addView(PUi.text(a, NextendoText.ROW, 15, R.color.bn_text, 600));
        State s = state(a, u.uid);
        TextView line = PUi.small(a, s.line);
        words.addView(line);
        if (s.second != null) PUi.add(words, PUi.text(a, s.second, 13, R.color.bn_danger, 400), 2);
        top.addView(words, PUi.weight());
        card.addView(top, PUi.fill());
        View action;
        if (u.uid.equals(signingIn)) {   // the ring while the browser has the sign-in, and the player's own way out of it
            ProgressBar ring = PUi.progress(a);
            ring.setIndeterminate(true);
            LinearLayout waiting = PUi.row(a);
            waiting.setGravity(Gravity.CENTER_VERTICAL);
            waiting.addView(ring, PUi.wrap());
            Button cancel = PUi.button(a, NextendoText.CANCEL, PUi.Kind.TONAL, Feel.button(v -> Nextendo.cancelSignIn()));
            cancel.setContentDescription(NextendoText.CANCEL_SPOKEN);
            LinearLayout.LayoutParams lp = PUi.weight();
            lp.leftMargin = PUi.dp(a, 12);
            waiting.addView(cancel, lp);
            action = waiting;
            card.setContentDescription(NextendoText.rowSpoken(s.line, null));
        } else if (s.connected) {   // the whole row opens the account's page, where its settings and Disconnect are
            action = null;
            android.widget.ImageView chevron = new android.widget.ImageView(a);
            chevron.setImageDrawable(PUi.icon(a, R.drawable.ic_chevron, R.color.bn_text_2));
            chevron.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            top.addView(chevron, new LinearLayout.LayoutParams(PUi.dp(a, 20), PUi.dp(a, 20)));
            card.setFocusable(true);
            card.setClickable(true);
            card.setOnClickListener(Feel.row(v -> AccountPage.open(a, u, index, sink, changed)));
            card.setContentDescription(NextendoText.rowSpoken(s.second != null ? s.line + " " + s.second : s.line, NextendoText.OPEN_ACCOUNT));
        } else if (s.action == null) {
            action = null;
            card.setFocusable(true);   // the D-pad still reaches the row, so TalkBack and the frame say why there is no button
            card.setContentDescription(NextendoText.rowSpoken(s.line, null));
        } else {
            Button b = PUi.button(a, s.action, PUi.Kind.PRIMARY, Feel.button(v -> connect(a, u, index, sink, changed)));
            b.setContentDescription(NextendoText.rowSpoken(s.second != null ? s.line + " " + s.second : s.line, s.action));
            action = b;
        }
        if (action != null) PUi.add(card, action, 10, action instanceof ProgressBar ? PUi.wrap() : PUi.fill());
        return card;
    }

    /**
     * A phone held upright, where the open user's buttons stand one under another: Peanuts Online is one more of them, its icon and the account's line,
     * Connect on its right. Connected, the whole button opens the account's page; while the browser has the sign-in, the ring and Cancel stand there
     */
    private static View phoneRow(Activity a, UsersPort.User u, int index, UsersPage.Sink sink, Runnable changed) {
        State s = state(a, u.uid);
        LinearLayout r = PUi.row(a);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setMinimumHeight(PUi.dp(a, 60));
        r.setPadding(PUi.dp(a, 14), PUi.dp(a, 6), PUi.dp(a, 8), PUi.dp(a, 6));
        r.setBackground(dev.peanuts.ui.ThemeParts.pressable(a, dev.peanuts.ui.ThemeParts.Part.BUTTON, PUi.col(a, R.color.bn_tint), PUi.dp(a, 14), 0, 0));   // as the box's tonal buttons
        ImageView icon = new ImageView(a);
        icon.setImageDrawable(dev.peanuts.ui.Icons.get(a, "peanuts_online", dev.peanuts.ui.Icons.Ink.NORMAL));
        icon.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        r.addView(icon, new LinearLayout.LayoutParams(PUi.dp(a, 24), PUi.dp(a, 24)));
        LinearLayout words = new LinearLayout(a);
        words.setOrientation(LinearLayout.VERTICAL);
        words.setPadding(PUi.dp(a, 12), 0, PUi.dp(a, 8), 0);
        words.addView(PUi.text(a, NextendoText.PEANUTS_ONLINE, 15, R.color.bn_text, 600));
        words.addView(PUi.small(a, NextendoText.NOT_CONNECTED.equals(s.line) ? NextendoText.NOT_CONNECTED_SHORT : s.line));   // Connect beside it says the rest
        if (s.second != null) PUi.add(words, PUi.text(a, s.second, 13, R.color.bn_danger, 400), 2);
        r.addView(words, PUi.weight());
        String spoken = s.second != null ? s.line + " " + s.second : s.line;
        if (u.uid.equals(signingIn)) {
            ProgressBar ring = PUi.progress(a);
            ring.setIndeterminate(true);
            r.addView(ring, new LinearLayout.LayoutParams(PUi.dp(a, 28), PUi.dp(a, 28)));
            Button cancel = PUi.button(a, NextendoText.CANCEL, PUi.Kind.SOFT, Feel.button(v -> Nextendo.cancelSignIn()));
            cancel.setContentDescription(NextendoText.CANCEL_SPOKEN);
            LinearLayout.LayoutParams lp = PUi.wrap();
            lp.leftMargin = PUi.dp(a, 8);
            r.addView(cancel, lp);
            r.setContentDescription(NextendoText.rowSpoken(s.line, null));
        } else if (s.connected) {
            ImageView chevron = new ImageView(a);
            chevron.setImageDrawable(PUi.icon(a, R.drawable.ic_chevron, R.color.bn_text_2));
            chevron.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            r.addView(chevron, new LinearLayout.LayoutParams(PUi.dp(a, 20), PUi.dp(a, 20)));
            r.setFocusable(true);
            r.setClickable(true);
            r.setOnClickListener(Feel.button(v -> AccountPage.open(a, u, index, sink, changed)));
            r.setContentDescription(NextendoText.rowSpoken(spoken, NextendoText.OPEN_ACCOUNT));
        } else if (s.action == null) {
            r.setFocusable(true);   // the D-pad still reaches it, so TalkBack and the frame say why there is no button
            r.setContentDescription(NextendoText.rowSpoken(s.line, null));
        } else {
            Button b = PUi.button(a, s.action, PUi.Kind.PRIMARY, Feel.button(v -> connect(a, u, index, sink, changed)));
            b.setContentDescription(NextendoText.rowSpoken(spoken, s.action));
            r.addView(b, PUi.wrap());
        }
        return r;
    }

    /** What the row says and offers for a user (plain facts from Nextendo: no network) */
    static final class State {
        final String line, second, action;
        final boolean connected;
        State(String line, String second, String action, boolean connected) { this.line = line; this.second = second; this.action = action; this.connected = connected; }
    }

    static State state(Context c, String uid) {
        if (!Nextendo.configured()) return new State(NextendoText.NO_APPLICATION, null, null, false);
        if (Nextendo.signedIn(c, uid)) return new State(NextendoText.connected(Nextendo.username(c, uid)), NextendoText.refused(Nextendo.refused(c, uid)), NextendoText.OPEN_ACCOUNT, true);
        if (Nextendo.expired(c, uid)) return new State(NextendoText.expired(Nextendo.username(c, uid) == null ? null : Nextendo.username(c, uid)), null, NextendoText.SIGN_IN_AGAIN, false);
        return new State(NextendoText.NOT_CONNECTED, null, NextendoText.CONNECT, false);
    }

    // ---- After Add a user, once ----

    /** The question right after a user was added: Connect opens the sign-in for them, Later keeps the row for later. Nothing in a build that cannot sign in */
    public static void askAfterAdd(Activity a, UsersPort.User u, int index, UsersPage.Sink sink, Runnable changed) {
        if (!Nextendo.configured()) return;
        Sheet.Body box = new Sheet.Body(a);
        box.text(NextendoText.askText(u.name));
        box.note(NextendoText.ASK_SMALL);
        AlertDialog d = PUi.sheet(a, NextendoText.askTitle(u.name), box)
                .setPositiveButton(NextendoText.CONNECT, Feel.confirm((x, w) -> connect(a, u, index, sink, changed)))
                .setNegativeButton(NextendoText.LATER, null).create();
        LocalPage.keys(d);
        Feel.dialog(d);
        d.show();
    }

    // ---- The sign-in ----

    /** Nextendo's notice first (once on this device), then the sign-in in the browser; the page after it says how it ended */
    static void connect(Activity a, UsersPort.User u, int index, UsersPage.Sink sink, Runnable changed) {
        SharedPreferences p = a.getSharedPreferences("peanuts", Context.MODE_PRIVATE);
        if (!p.getBoolean(NOTICE_SEEN, false)) {
            Sheet.Body box = new Sheet.Body(a);
            for (String para : NextendoText.NOTICE) box.text(para);
            box.note(NextendoText.NOTICE_SUBTITLE);
            AlertDialog d = PUi.sheet(a, NextendoText.NOTICE_TITLE, box)
                    .setPositiveButton(NextendoText.CONTINUE, Feel.confirm((x, w) -> {
                        p.edit().putBoolean(NOTICE_SEEN, true).apply();
                        signIn(a, u, index, sink, changed);
                    }))
                    .setNegativeButton(NextendoText.NOT_NOW, null).create();
            LocalPage.keys(d);
            Feel.dialog(d);
            d.show();
            return;
        }
        signIn(a, u, index, sink, changed);
    }

    private static void signIn(Activity a, UsersPort.User u, int index, UsersPage.Sink sink, Runnable changed) {
        if (signingIn != null) return;
        signingIn = u.uid;
        changed.run();   // the row's ring
        Nextendo.signIn(a, u.uid, why -> {
            signingIn = null;
            Log.i(TAG, why == null ? "signed in to Nextendo" : "the sign-in did not finish: " + why);
            if (Nextendo.CANCELLED.equals(why)) { changed.run(); return; }   // the player left the browser: nothing to show (SPEC 3.6)
            front(a);
            changed.run();
            if (a.isFinishing() || a.isDestroyed()) return;
            if (why == null || Nextendo.signedIn(a, u.uid)) {   // held back by Nextendo (a Discord to link, say) is still connected: the account page says why
                dev.peanuts.ui.Toasts.makeText(a, NextendoText.connectedNote(u.name, Nextendo.username(a, u.uid)), android.widget.Toast.LENGTH_SHORT).show();
                AccountPage.open(a, u, index, sink, changed);
            } else SignInPage.failed(a, u, index, sink, why, () -> connect(a, u, index, sink, changed), changed);
        });
    }

    /** The app to the front again: its singleTask screen closes the sign-in's browser tab above it (a plain intent: MainActivity.fromIntent does nothing with it) */
    private static void front(Activity a) {
        try { a.startActivity(new Intent(a, a.getClass()).addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT)); }
        catch (RuntimeException e) { Log.w(TAG, "back to the app: " + e.getClass().getSimpleName()); }   // the page's own Back to Peanuts is left
    }

    // ---- A user removed ----

    /** Settings › Users removed a user: their account goes too (deleted here, revoked at Nextendo) */
    public static void removed(Context c, String uid) { Nextendo.signOut(c, uid, null); }

    /** The user whose sign-in runs now (the row shows a ring), null for none */
    public static boolean signingIn(String uid) { return uid != null && uid.equals(signingIn); }

    /** For SignInPage and the game page: whether a user is connected, by name for TalkBack */
    static String userName(Context c, String uid) {
        for (UsersPort.User u : UsersPort.list(c)) if (u.uid.equals(uid)) return u.name;
        return "Player";
    }
}
