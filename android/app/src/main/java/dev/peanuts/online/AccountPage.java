package dev.peanuts.online;

import android.app.Activity;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;

import java.util.List;

import dev.nxnative.android.R;
import dev.peanuts.local.LocalPage;
import dev.peanuts.ui.BottomPanel;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.Icons;
import dev.peanuts.ui.PUi;
import dev.peanuts.ui.Pads;
import dev.peanuts.ui.ThemeParts;
import dev.peanuts.users.UserFace;
import dev.peanuts.users.UserPictures;
import dev.peanuts.users.UsersPage;
import dev.peanuts.users.UsersPort;

/**
 * A connected user's Online account, a page of its own (Settings › Users › the user's Online account), as chosen on the design canvas ("passport with
 * settings list"), on the theme's backdrop like the app's other pages. On a wide screen the passport on the left, as tall as the page part: the user's
 * picture with the globe, the Nextendo name, whose account it is, the state and the flag as pills, and Disconnect at its foot. On the right the account's
 * settings in groups, one line a row: Account (the Nextendo name, the friend code), Online play (the flag with Change, the games that play online) and
 * Friends and activity (Friends opens the friend list, FriendsPage; Show friends what I play, the player's own switch; Play history, HistoryPage). A phone held upright stacks them, Disconnect at the very bottom. The second screen
 * (the AYN Thor's) shows the user big with the ring, and the flag with Change flag (X) and Use the phone's own (Y). A new flag asks whether Nextendo's
 * profile shows it too (with the profil scope; Not now keeps the profile's own). Disconnect asks first
 * (PUi.confirmDanger): removed here and ended at Nextendo.
 */
final class AccountPage {
    private AccountPage() {}

    static final String TAG = "peanuts-online";

    static void open(Activity a, UsersPort.User u, int index, UsersPage.Sink sink, Runnable changed) {
        String uid = u.uid, account = Nextendo.username(a, uid);
        LocalPage p = new LocalPage(a, NextendoText.ROW, u.name, false).onBack(changed).secondScreen().themed();   // the second screen's buttons work while the page is up
        Configuration cf = a.getResources().getConfiguration();
        boolean wide = cf.screenWidthDp >= 600 && cf.screenWidthDp >= cf.screenHeightDp * 1.25f;   // LocalPage's rule for a wide landscape screen
        if (wide) p.width(1100);

        // ---- The passport ----
        LinearLayout passport = new LinearLayout(a);
        passport.setOrientation(LinearLayout.VERTICAL);
        int raised = raised(a);
        passport.setBackground(ThemeParts.surface(a, ThemeParts.Part.CARD, raised, PUi.dp(a, 20), PUi.col(a, R.color.bn_card_stroke), PUi.dp(a, 1)));
        int pp = PUi.dp(a, 18);
        passport.setPadding(pp, pp, pp, pp);
        passport.addView(picture(a, u, index, wide ? 80 : 76, raised), PUi.wrap());
        TextView name = PUi.text(a, account == null || account.isEmpty() ? NextendoText.ROW : account, 28, R.color.bn_text, 800);
        name.setLetterSpacing(-0.02f);
        name.setSingleLine(true);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        name.setAccessibilityHeading(true);
        PUi.add(passport, name, 10);
        PUi.add(passport, PUi.text(a, NextendoText.accountOf(u.name), 15, R.color.bn_text_2, 400), 2);
        OnlineStatus.Reason refused = Nextendo.refused(a, uid);
        NextendoText.Reach reach = Nextendo.reach(a);
        PUi.add(passport, refused != null ? statePill(a, NextendoText.STATE_HELD, R.color.bn_danger)
                : statePill(a, reach.pill, reach == NextendoText.Reach.OK ? R.color.bn_leaf : R.color.bn_text_2), 10, PUi.wrap());
        if (refused == null && reach != NextendoText.Reach.OK) PUi.add(passport, PUi.small(a, reach.line), 8);
        LinearLayout flagPill = new LinearLayout(a);
        PUi.add(passport, flagPill, 6, PUi.wrap());   // under the state: side by side they do not fit the passport's width
        flagPill(a, flagPill, uid);
        if (refused != null) PUi.add(passport, PUi.small(a, NextendoText.refused(refused)), 8);
        if (NextendoText.fixedOnNextendo(refused)) {   // signed in, held back by Nextendo (a Discord to link, an e-mail to confirm): the way out is its site
            PUi.add(passport, PUi.button(a, NextendoText.NEXTENDO, PUi.Kind.TONAL, Feel.button(v -> {
                try { a.startActivity(Nextendo.browser(android.net.Uri.parse(Nextendo.BASE))); }
                catch (RuntimeException e) { Log.w(TAG, "nextendo.network: " + e.getClass().getSimpleName()); }
            })), 10, PUi.wrap());
        }

        // ---- The settings ----
        LinearLayout list = new LinearLayout(a);
        list.setOrientation(LinearLayout.VERTICAL);
        list.addView(heading(a, "user", NextendoText.ACCOUNT, false));
        LinearLayout acct = group(a);
        line(acct, a, NextendoText.NEXTENDO_NAME, account, null);
        String code = Nextendo.friendCode(a, uid);
        if (code != null) line(acct, a, NextendoText.FRIEND_CODE, code, null);
        PUi.add(list, acct, 6);

        PUi.add(list, heading(a, "globe", NextendoText.ONLINE_PLAY, false), 10);
        LinearLayout play = group(a);
        TextView[] flagValue = new TextView[1];
        Runnable[] picked = new Runnable[1];
        Second second = new Second();
        picked[0] = () -> {   // a new flag: the row, the pill and the second screen say it, then the question about Nextendo's profile
            flagValue[0].setText(flagName(a, uid));
            flagPill(a, flagPill, uid);
            showSecond(a, p, u, index, sink, account, second, picked[0]);
            profileFlag(a, uid);
        };
        View flagRow = line(play, a, NextendoText.FLAG_PICK, flagName(a, uid), Feel.row(v -> SignInPage.pickFlag(a, uid, picked[0])));
        flagValue[0] = flagRow.findViewWithTag("value");
        flagRow.setOnFocusChangeListener((v, has) -> second.flag(has));   // the second screen's flag card only while this row has focus
        View gamesRow = line(play, a, NextendoText.GAMES, "", null);
        TextView gamesValue = gamesRow.findViewWithTag("value");
        new Thread(() -> {   // the library is read off the UI thread
            List<String[]> ready = SignInPage.ready(a);
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed()) return;
                gamesValue.setText(ready.isEmpty() ? NextendoText.GAMES_NONE : String.valueOf(ready.size()));
                if (!ready.isEmpty()) opens(a, gamesRow, Feel.row(v -> games(a, p, u.name, ready)));
            });
        }, "pn-online-account-games").start();
        PUi.add(list, play, 6);

        PUi.add(list, heading(a, "users", NextendoText.FRIENDS_AND_ACTIVITY, false), 10);
        LinearLayout social = group(a);
        line(social, a, NextendoText.FRIENDS, null, Feel.row(v -> FriendsPage.open(a, uid, u.name)));
        switchLine(social, a, NextendoText.SHOW_PLAYING, Nextendo.showPlaying(a, uid), on -> Nextendo.showPlaying(a, uid, on));   // not kept: it goes back
        line(social, a, NextendoText.PLAY_HISTORY, null, Feel.row(v -> HistoryPage.open(a, uid, u.name)));
        PUi.add(list, social, 6);

        // ---- Disconnect, at the passport's foot (wide) or the very bottom (a phone), after a question ----
        PUi.Action disconnect = PUi.action(a, 0, NextendoText.DISCONNECT, PUi.Kind.DANGER, Feel.button(v ->
                PUi.confirmDanger(a, NextendoText.disconnectTitle(account, u.name), NextendoText.disconnectText(u.name, Nextendo.sharedAccount(a, uid)),
                        NextendoText.DISCONNECT, () -> {
                            Nextendo.signOut(a, uid, () -> { if (!a.isFinishing() && !a.isDestroyed()) changed.run(); });   // the Users page once the account is gone here
                            Log.i(TAG, "a user disconnected their Nextendo account");
                            p.close();
                        })));
        Drawable unlink = Icons.get(a, "unlink", Icons.Ink.NORMAL);   // a Peanuts icon takes its ink from the theme, then the label's colour
        if (unlink != null) {
            unlink.mutate().setTint(disconnect.label.getCurrentTextColor());
            disconnect.icon.setImageDrawable(unlink);
            disconnect.icon.setVisibility(View.VISIBLE);
        }

        disconnect.setMinimumHeight(PUi.dp(a, 48));
        if (wide) {
            passport.addView(PUi.spacer(a), new LinearLayout.LayoutParams(1, 0, 1));   // Disconnect stays at the foot when the list is the taller part
            PUi.add(passport, disconnect, 12);
            LinearLayout row = PUi.row(a);
            row.setGravity(Gravity.TOP);
            row.setBaselineAligned(false);
            row.addView(passport, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 0.37f));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 0.63f);
            lp.leftMargin = PUi.dp(a, 18);
            row.addView(list, lp);
            PUi.add(p.main, row, 4);
        } else {
            PUi.add(p.main, passport, 4);
            PUi.add(p.main, list, 18);
            PUi.add(p.main, disconnect, 24);
        }
        showSecond(a, p, u, index, sink, account, second, picked[0]);
        p.show(flagRow);
    }

    // ---- The passport's parts ----

    /** The passport's fill: a step lighter than the cards beside it, in the theme's own colours (a card's and the tint's) */
    private static int raised(Context c) {
        int card = PUi.col(c, R.color.bn_card), tint = PUi.col(c, R.color.bn_tint);
        float t = 0.35f;
        return Color.rgb(Math.round(Color.red(card) + (Color.red(tint) - Color.red(card)) * t), Math.round(Color.green(card) + (Color.green(tint) - Color.green(card)) * t),
                Math.round(Color.blue(card) + (Color.blue(tint) - Color.blue(card)) * t));
    }

    /** The user's picture with the globe on its corner, hanging over the edge on a ring of the passport's colour */
    private static View picture(Context c, UsersPort.User u, int index, int sizeDp, int behind) {
        FrameLayout f = new FrameLayout(c);
        int over = PUi.dp(c, 9);
        View pic = UserFace.box(c, u.name, UserPictures.of(c.getFilesDir(), u.uid, index), sizeDp, Math.max(14, sizeDp / 6), false);
        FrameLayout.LayoutParams pl = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.START);
        pl.rightMargin = pl.bottomMargin = over;
        f.addView(pic, pl);
        TextView globe = PUi.text(c, "", 15, R.color.bn_on_banana, 400);
        globe.setGravity(Gravity.CENTER);
        globe.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        Icons.tile(globe, "globe");
        GradientDrawable dot = new GradientDrawable();
        dot.setShape(GradientDrawable.OVAL);
        dot.setColor(PUi.col(c, R.color.bn_banana));
        dot.setStroke(PUi.dp(c, 3), behind);
        globe.setBackground(dot);   // round, on a ring of the passport's colour (the tile's own background is a square)
        int b = PUi.dp(c, Math.max(30, sizeDp * 9 / 25));
        f.addView(globe, new FrameLayout.LayoutParams(b, b, Gravity.BOTTOM | Gravity.END));
        f.setContentDescription(u.name);
        return f;
    }

    /** The state as a pill in its colour: its dot and word on a faint wash of it */
    private static TextView statePill(Context c, String state, int colorRes) {
        TextView t = PUi.status(c, state, colorRes);
        t.setTextSize(13);
        int col = PUi.col(c, colorRes);
        t.setBackground(ThemeParts.surface(c, ThemeParts.Part.PILL, (col & 0x00FFFFFF) | 0x24000000, PUi.dp(c, 10), 0, 0));
        t.setPadding(PUi.dp(c, 10), PUi.dp(c, 5), PUi.dp(c, 12), PUi.dp(c, 5));
        return t;
    }

    /** The flag as a pill: the country's code on yellow, then its name (the user's pick, else the phone's), or none yet */
    private static void flagPill(Context c, LinearLayout pill, String uid) {
        pill.removeAllViews();
        pill.setOrientation(LinearLayout.HORIZONTAL);
        pill.setGravity(Gravity.CENTER_VERTICAL);
        pill.setBackground(ThemeParts.surface(c, ThemeParts.Part.PILL, PUi.col(c, R.color.bn_tint), PUi.dp(c, 10), 0, 0));
        pill.setPadding(PUi.dp(c, 6), PUi.dp(c, 4), PUi.dp(c, 12), PUi.dp(c, 4));
        String cc = Nextendo.country(c, uid);
        if (cc != null) {
            TextView code = PUi.text(c, cc, 11, R.color.bn_on_banana, 800);
            code.setBackground(ThemeParts.surface(c, ThemeParts.Part.PILL, PUi.col(c, R.color.bn_banana), PUi.dp(c, 5), 0, 0));
            code.setPadding(PUi.dp(c, 5), PUi.dp(c, 1), PUi.dp(c, 5), PUi.dp(c, 1));
            code.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            pill.addView(code, PUi.wrap());
        }
        TextView n = PUi.text(c, flagName(c, uid), 13, R.color.bn_text, 600);
        n.setSingleLine(true);
        LinearLayout.LayoutParams lp = PUi.wrap();
        lp.leftMargin = PUi.dp(c, cc != null ? 7 : 6);
        pill.addView(n, lp);
        pill.setContentDescription(NextendoText.FLAG_PICK + ": " + flagName(c, uid));
    }

    /** After a new flag: whether Nextendo's profile shows it too, when the sign-in allows the profile (Not now keeps the profile's own flag) */
    private static void profileFlag(Activity a, String uid) {
        String cc = Nextendo.country(a, uid);
        if (cc == null || !Nextendo.granted(a, uid, NextendoProfile.SCOPE)) return;
        String name = SignInPage.countryName(cc);
        android.app.AlertDialog d = new dev.peanuts.ui.Sheet(a).setTitle(NextendoText.profileFlagTitle(name)).setMessage(NextendoText.PROFILE_FLAG_LINE)
                .setPositiveButton(NextendoText.SHOW_ON_NEXTENDO, Feel.confirm((x, w) -> FriendsPage.change(a, NextendoText.TROUBLE_CHANGE, acct -> NextendoProfile.country(acct, uid, cc, new Confirmed(NextendoProfile.COUNTRY, 0, cc)), ok -> { if (ok) dev.peanuts.ui.Toasts.makeText(a, NextendoText.profileFlagDone(name), android.widget.Toast.LENGTH_SHORT).show(); })))
                .setNegativeButton(NextendoText.NOT_NOW, null).create();
        Feel.dialog(d);
        d.show();
    }

    /** The flag as the rows say it: its country's name (the user's pick, else the phone's), or none yet */
    private static String flagName(Context c, String uid) {
        String cc = Nextendo.country(c, uid);
        return cc == null ? NextendoText.FLAG_NONE_SHORT : SignInPage.countryName(cc);
    }

    // ---- The settings' parts ----

    /** A group's title with its icon, as the canvas draws it (later: faded, its feature still to come) */
    private static View heading(Context c, String icon, String title, boolean later) {
        LinearLayout h = PUi.row(c);
        h.setGravity(Gravity.CENTER_VERTICAL);
        h.setPadding(PUi.dp(c, 4), 0, 0, 0);
        ImageView i = new ImageView(c);
        i.setImageDrawable(Icons.get(c, icon, Icons.Ink.NORMAL));
        i.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        h.addView(i, new LinearLayout.LayoutParams(PUi.dp(c, 18), PUi.dp(c, 18)));
        TextView t = PUi.text(c, title, 16, later ? R.color.bn_text_2 : R.color.bn_text, 700);
        t.setAccessibilityHeading(true);
        LinearLayout.LayoutParams lp = PUi.wrap();
        lp.leftMargin = PUi.dp(c, 9);
        h.addView(t, lp);
        if (later) h.setAlpha(0.75f);
        return h;
    }

    /** One line of a group: its name on the left, its value on the right (tag "value"), a hairline above all but the first; click: it opens something */
    private static View line(LinearLayout card, Context c, String label, String value, View.OnClickListener click) {
        if (card.getChildCount() > 0) card.addView(rule(c));
        LinearLayout r = PUi.row(c);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setMinimumHeight(PUi.dp(c, 38));
        r.setPadding(PUi.dp(c, 14), PUi.dp(c, 2), PUi.dp(c, 12), PUi.dp(c, 2));
        TextView l = PUi.text(c, label, 15, R.color.bn_text, 600);
        r.addView(l, PUi.weight());
        TextView v = PUi.text(c, value == null ? "" : value, 15, R.color.bn_text_2, 400);
        v.setSingleLine(true);
        v.setEllipsize(android.text.TextUtils.TruncateAt.END);
        v.setTag("value");
        LinearLayout.LayoutParams vl = PUi.wrap();
        vl.leftMargin = PUi.dp(c, 12);
        r.addView(v, vl);
        r.setContentDescription(label + ". " + (value == null ? "" : value));
        card.addView(r, PUi.fill());
        if (click != null) opens(c, r, click);
        return r;
    }

    /** A line that opens something: the chevron, the row's touch, the D-pad's stop */
    private static void opens(Context c, View row, View.OnClickListener click) {
        ImageView chevron = new ImageView(c);
        chevron.setImageDrawable(PUi.icon(c, R.drawable.ic_chevron, R.color.bn_text_2));
        chevron.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        LinearLayout.LayoutParams cl = new LinearLayout.LayoutParams(PUi.dp(c, 18), PUi.dp(c, 18));
        cl.leftMargin = PUi.dp(c, 8);
        ((LinearLayout) row).addView(chevron, cl);
        row.setBackground(ThemeParts.pressable(c, ThemeParts.Part.ROW, Color.TRANSPARENT, PUi.dp(c, 14), 0, 0));
        row.setFocusable(true);
        row.setClickable(true);
        row.setOnClickListener(click);
    }

    /** A line with a switch: its name on the left, the switch on the right; the whole line flips it (one stop for the D-pad); kept false: it goes back */
    private static void switchLine(LinearLayout card, Context c, String label, boolean on, java.util.function.Predicate<Boolean> kept) {
        if (card.getChildCount() > 0) card.addView(rule(c));
        LinearLayout r = PUi.row(c);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setMinimumHeight(PUi.dp(c, 38));
        r.setPadding(PUi.dp(c, 14), PUi.dp(c, 2), PUi.dp(c, 8), PUi.dp(c, 2));
        r.addView(PUi.text(c, label, 15, R.color.bn_text, 600), PUi.weight());
        Switch s = new Switch(c);
        s.setChecked(on);
        s.setClickable(false);   // the line takes the press
        s.setFocusable(false);
        s.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        r.addView(s, PUi.wrap());
        r.setBackground(ThemeParts.pressable(c, ThemeParts.Part.ROW, Color.TRANSPARENT, PUi.dp(c, 14), 0, 0));
        r.setFocusable(true);
        r.setClickable(true);
        r.setContentDescription(label);
        r.setStateDescription(on ? NextendoText.ON : NextendoText.OFF);
        r.setOnClickListener(Feel.row(v -> {
            boolean to = !s.isChecked();
            if (!kept.test(to)) { Feel.refused(c); dev.peanuts.ui.Toasts.makeText(c, NextendoText.NOT_KEPT, android.widget.Toast.LENGTH_SHORT).show(); return; }
            s.setChecked(to);
            r.setStateDescription(to ? NextendoText.ON : NextendoText.OFF);
        }));
        card.addView(r, PUi.fill());
    }

    /** A group's card: the theme's card, its lines reaching its edges (as the canvas: no room above the first line or under the last) */
    private static LinearLayout group(Context c) {
        LinearLayout l = PUi.listCard(c);
        l.setPadding(PUi.dp(c, 6), PUi.dp(c, 2), PUi.dp(c, 6), PUi.dp(c, 2));
        return l;
    }

    private static View rule(Context c) {
        View v = PUi.divider(c);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Math.max(1, PUi.dp(c, 1)));
        lp.leftMargin = lp.rightMargin = PUi.dp(c, 12);
        v.setLayoutParams(lp);
        return v;
    }

    /** Games that play online: the library's games whose profile has online play, each opening its page (both pages close first) */
    private static void games(Activity a, LocalPage account, String userName, List<String[]> ready) {
        LocalPage g = new LocalPage(a, NextendoText.GAMES, userName, false).themed();
        LinearLayout card = PUi.listCard(a);
        for (String[] game : ready) card.addView(SignInPage.gameRow(a, () -> { g.close(); account.close(); }, game[0], game[1]));
        PUi.add(g.main, card, 4);
        g.show(card.getChildCount() > 0 ? card.getChildAt(0) : null);
    }

    // ---- The second screen ----

    /**
     * The second screen's parts and whether the flag row has focus on the top screen. Without it the user's block sits big in the middle; with it the
     * block goes up and smaller and the flag's card comes in under it (and back again when focus leaves)
     */
    private static final class Second {
        static final float BIG = 1.3f;
        static final long MOTION_MS = 260;
        View head, card;
        boolean flag;

        void flag(boolean on) {
            if (flag == on) return;
            flag = on;
            if (head == null || card == null) return;
            card.setVisibility(on ? View.VISIBLE : View.GONE);   // the root's LayoutTransition moves the block and fades the card
            float s = on ? 1f : BIG;
            head.animate().scaleX(s).scaleY(s).setDuration(MOTION_MS).setInterpolator(new android.view.animation.DecelerateInterpolator()).start();
        }
    }

    /**
     * The user big with the ring and the account; under it, while the flag row has focus, the flag with Change flag (X) and Use the phone's own (Y).
     * picked: a new flag (both screens, the question about Nextendo's profile)
     */
    private static void showSecond(Activity a, LocalPage p, UsersPort.User u, int index, UsersPage.Sink sink, String account, Second second, Runnable picked) {
        if (sink == null) return;
        sink.show("online-account:" + u.uid, c -> {
            LinearLayout root = new LinearLayout(c);
            root.setOrientation(LinearLayout.VERTICAL);
            root.setGravity(Gravity.CENTER);
            int pad = PUi.dp(c, 18);
            root.setPadding(pad, PUi.dp(c, 14), pad, pad);
            LinearLayout head = new LinearLayout(c);
            head.setOrientation(LinearLayout.VERTICAL);
            head.setGravity(Gravity.CENTER_HORIZONTAL);
            head.addView(SignInPage.picture(c, u, index, 100, true, false), PUi.wrap());
            TextView n = PUi.text(c, u.name, 30, R.color.bn_text, 800);
            n.setLetterSpacing(-0.02f);
            n.setSingleLine(true);
            n.setEllipsize(android.text.TextUtils.TruncateAt.END);
            n.setGravity(Gravity.CENTER);
            PUi.add(head, n, 8, PUi.wrap());
            TextView on = PUi.text(c, NextendoText.onNextendoLine(account), 15, R.color.bn_text_2, 400);
            on.setGravity(Gravity.CENTER);
            PUi.add(head, on, 0, PUi.wrap());
            root.addView(head, PUi.wrap());
            LinearLayout card = PUi.card(c);
            card.addView(PUi.text(c, NextendoText.FLAG_PICK, 17, R.color.bn_text, 700));
            PUi.add(card, PUi.text(c, NextendoText.flagHelp(u.name), 14, R.color.bn_text_2, 400), 4);
            LinearLayout buttons = PUi.row(c);
            PUi.Action change = PUi.action(c, 0, NextendoText.CHANGE_FLAG, PUi.Kind.PRIMARY, Feel.button(v -> { if (second.flag) SignInPage.pickFlag(a, u.uid, picked); }));
            PUi.Action phone = PUi.action(c, 0, NextendoText.PHONE_OWN, PUi.Kind.TONAL, Feel.button(v -> { if (second.flag) { Nextendo.country(a, u.uid, null); picked.run(); } }));
            for (PUi.Action b : new PUi.Action[] {change, phone}) {   // the label fits beside its key on the half-width button
                b.label.setTextSize(15);
                b.setPadding(PUi.dp(c, 12), 0, PUi.dp(c, 12), 0);
            }
            if (Pads.connected(a)) {   // the face buttons that press them from the top screen's page, as the page's own buttons show theirs
                glyph(c, change, "X", true);
                glyph(c, phone, "Y", false);
                p.press("X", change);
                p.press("Y", phone);
            }
            buttons.addView(change, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
            lp.leftMargin = PUi.dp(c, 10);
            buttons.addView(phone, lp);
            PUi.add(card, buttons, 14);
            PUi.add(root, card, 16);
            card.setVisibility(second.flag ? View.VISIBLE : View.GONE);   // X and Y press it only while it shows
            float s = second.flag ? 1f : Second.BIG;
            head.setScaleX(s);
            head.setScaleY(s);
            android.animation.LayoutTransition t = new android.animation.LayoutTransition();
            t.enableTransitionType(android.animation.LayoutTransition.CHANGING);
            t.setDuration(Second.MOTION_MS);
            root.setLayoutTransition(t);   // animations off: Android's own scale makes it a jump
            second.head = head;
            second.card = card;
            return root;
        });
    }

    private static void glyph(Context c, PUi.Action b, String key, boolean primary) {
        b.icon.setImageDrawable(new BottomPanel.KeyGlyph(c, key, PUi.col(c, primary ? R.color.bn_on_banana : R.color.bn_text), PUi.col(c, primary ? R.color.bn_banana : R.color.bn_tint)));
        b.icon.setVisibility(View.VISIBLE);
    }
}
