package dev.peanuts.online;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.graphics.drawable.GradientDrawable;
import android.text.InputType;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.function.Function;

import dev.nxnative.android.R;
import dev.peanuts.local.LocalPage;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.PUi;
import dev.peanuts.ui.Toasts;

/**
 * A user's friends on Nextendo (Settings › Users › the Online account › Friends; one friend list for every game, the site and the apps). First the
 * requests to the player, each with Accept and Decline; then the friends, playing first, then online, then offline, favorites first within each; the
 * requests the player sent; and Blocked, each with Unblock. A friend opens a choice: Favorite, Remove friend, Block. Add a friend takes a friend code.
 * Every change asks first and goes to Nextendo with the player's confirm of that very change (Confirmed), then the lists are read again. A sign-in from
 * before Friends came lacks its scope: the page says so, with Sign in again. Nextendo's lists are read off the UI thread; their names are plain text.
 */
final class FriendsPage {
    private FriendsPage() {}

    static final String TAG = "peanuts-online";

    static void open(Activity a, String uid, String userName) {
        LocalPage p = new LocalPage(a, NextendoText.FRIENDS, userName, false).themed();
        LinearLayout body = new LinearLayout(a);
        body.setOrientation(LinearLayout.VERTICAL);
        PUi.add(p.main, body, 4);
        Runnable[] again = new Runnable[1];
        again[0] = () -> load(a, body, uid, again[0]);
        again[0].run();
        p.show(null);
    }

    /** Nextendo's lists, read off the UI thread (a ring meanwhile), then laid out */
    private static void load(Activity a, LinearLayout body, String uid, Runnable again) {
        Context app = a.getApplicationContext();
        read(a, body, uid, again, "pn-online-friends", () -> {
            NextendoAccount acct = Nextendo.core(app);
            NextendoAccount.Answer l = NextendoFriends.lists(acct, uid);
            if (!l.ok()) return () -> trouble(a, body, uid, l, again);
            NextendoFriends.Lists lists = NextendoFriends.lists(l.reply.json);
            NextendoAccount.Answer b = NextendoFriends.blocked(acct, uid);
            NextendoAccount.Answer rp = NextendoFriends.recent(acct, uid);   // the favorites' order: played with most lately first
            List<NextendoFriends.Person> blocked = b.ok() ? NextendoFriends.blocked(b.reply.json) : Collections.emptyList();
            Map<Long, Long> seen = rp.ok() ? NextendoFriends.seenAt(NextendoFriends.recent(rp.reply.json)) : Collections.emptyMap();
            return () -> lay(a, body, uid, lists, blocked, seen, again);
        });
    }

    /** What a worker thread gives when it broke (an unexpected exception): Nextendo's words for a list or a change it did not take, with Try again */
    static final NextendoAccount.Answer BROKE = new NextendoAccount.Answer(NextendoAccount.Outcome.REFUSED, null, null);

    /**
     * A page's read off the UI thread, the ring meanwhile; HistoryPage's too. work reads and parses on its thread and gives what the UI thread then lays. An
     * unexpected exception shows Try again in the ring's place: never a crash, never a ring that stays
     */
    static void read(Activity a, LinearLayout body, String uid, Runnable again, String name, java.util.function.Supplier<Runnable> work) {
        ring(a, body);
        new Thread(() -> {
            Runnable lay;
            try { lay = work.get(); }
            catch (RuntimeException e) {
                Log.w(TAG, name + ": " + e.getClass().getSimpleName());   // never its message: it may hold Nextendo's text
                lay = () -> trouble(a, body, uid, BROKE, again);
            }
            Runnable then = lay;
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed()) return;
                body.removeAllViews();
                then.run();
            });
        }, name).start();
    }

    /** The page's ring in place of its lists (a read, or a change on its way: nothing else to press meanwhile) */
    private static void ring(Activity a, LinearLayout body) {
        body.removeAllViews();
        ProgressBar ring = PUi.progress(a);
        ring.setIndeterminate(true);
        body.addView(ring, PUi.wrap());
    }

    /** The player whose row has the focus (its PID), kept on the page's body while the lists are read again */
    private static void keepFocus(LinearLayout body) {
        View v = body.findFocus();
        while (v != null && v != body && !(v.getTag() instanceof Long)) v = v.getParent() instanceof View ? (View) v.getParent() : null;
        body.setTag(v != null && v != body ? v.getTag() : null);
    }

    /** No lists: why, and the way out (sign in again for a sign-in without the page's scope, else Try again); HistoryPage's too */
    static void trouble(Activity a, LinearLayout body, String uid, NextendoAccount.Answer r, Runnable again) {
        Log.i(TAG, "friends: " + r.outcome);
        LinearLayout card = PUi.card(a);
        boolean scope = r.outcome == NextendoAccount.Outcome.NOT_GRANTED, signIn = scope || r.outcome == NextendoAccount.Outcome.SIGN_IN_AGAIN;
        if (scope) card.addView(PUi.text(a, NextendoText.NEEDS_SIGN_IN, 17, R.color.bn_text, 700));
        String text = scope ? NextendoText.NEEDS_SIGN_IN_TEXT : signIn ? NextendoText.SIGN_IN_RAN_OUT : NextendoText.trouble(r.outcome.name(), r.code(), NextendoText.TROUBLE_LIST);
        PUi.add(card, PUi.body(a, text), scope ? 6 : 0);
        boolean running = signIn && OnlineAccount.signingIn(uid);   // the sign-in this button started: its Cancel, as on the account's row
        View out = PUi.button(a, running ? NextendoText.CANCEL : signIn ? NextendoText.SIGN_IN_AGAIN : NextendoText.TRY_AGAIN, PUi.Kind.PRIMARY, Feel.button(v -> {
            if (running) { Nextendo.cancelSignIn(); return; }
            if (!signIn) { again.run(); return; }
            signInAgain(a, uid, () -> { if (!a.isFinishing() && !a.isDestroyed()) again.run(); });
        }));
        PUi.add(card, out, 12);
        PUi.add(body, card, 0);
        out.requestFocus();
    }

    /** A menu's choices, each with its icon on the left (the Peanuts icons) */
    private static android.widget.ListAdapter menu(Context c, String[] words, String[] icons) {
        return new android.widget.BaseAdapter() {
            @Override public int getCount() { return words.length; }
            @Override public Object getItem(int i) { return words[i]; }
            @Override public long getItemId(int i) { return i; }
            @Override public View getView(int i, View old, android.view.ViewGroup parent) {
                LinearLayout r = PUi.row(c);
                r.setGravity(Gravity.CENTER_VERTICAL);
                r.setMinimumHeight(PUi.dp(c, 52));
                r.setPadding(PUi.dp(c, 24), PUi.dp(c, 8), PUi.dp(c, 24), PUi.dp(c, 8));
                android.widget.ImageView ic = new android.widget.ImageView(c);
                ic.setImageDrawable(dev.peanuts.ui.Icons.get(c, icons[i], dev.peanuts.ui.Icons.Ink.NORMAL));
                ic.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
                r.addView(ic, new LinearLayout.LayoutParams(PUi.dp(c, 24), PUi.dp(c, 24)));
                TextView t = PUi.text(c, words[i], 16, R.color.bn_text, 500);
                LinearLayout.LayoutParams tl = PUi.weight();
                tl.leftMargin = PUi.dp(c, 16);
                r.addView(t, tl);
                return r;
            }
        };
    }

    /** Sign in again for a page's scope the Users page's way (Nextendo's notice once, the ring, Cancel, the answer's page), for the user the page shows */
    private static void signInAgain(Activity a, String uid, Runnable again) {
        List<dev.peanuts.users.UsersPort.User> all = dev.peanuts.users.UsersPort.list(a);
        for (int i = 0; i < all.size(); i++) if (all.get(i).uid.equals(uid)) { OnlineAccount.connect(a, all.get(i), i, null, again); return; }
    }

    /** The page's dialog now: one at a time, so a second tap on a row opens nothing (the lower one would act on the list as it was) */
    private static java.lang.ref.WeakReference<AlertDialog> open = new java.lang.ref.WeakReference<>(null);

    private static void show(AlertDialog d) {
        AlertDialog o = open.get();
        if (o != null && o.isShowing()) return;
        open = new java.lang.ref.WeakReference<>(d);
        Feel.dialog(d);
        d.show();
    }

    private static void lay(Activity a, LinearLayout body, String uid, NextendoFriends.Lists l, List<NextendoFriends.Person> blocked, Map<Long, Long> seen, Runnable again) {
        LinearLayout top = PUi.row(a);
        top.setGravity(Gravity.CENTER_VERTICAL);
        String mine = Nextendo.friendCode(a, uid);
        top.addView(PUi.small(a, mine == null ? "" : NextendoText.yourCode(mine)), PUi.weight());
        View add = PUi.button(a, NextendoText.ADD_FRIEND, PUi.Kind.PRIMARY, Feel.button(v -> addFriend(a, body, uid, again)));
        top.addView(add, PUi.wrap());
        PUi.add(body, top, 0);

        if (!l.requests.isEmpty()) {
            PUi.add(body, PUi.section(a, NextendoText.FRIENDS_REQUESTS), 18);
            LinearLayout card = PUi.listCard(a);
            for (NextendoFriends.Person x : l.requests) {
                LinearLayout r = row(a, x, NextendoText.WANTS_TO_BE_FRIENDS);
                r.setTag(x.pid);
                String n = x.shown();
                r.addView(PUi.button(a, NextendoText.ACCEPT, PUi.Kind.PRIMARY, Feel.button(v -> onConfirm(a, body, NextendoText.acceptTitle(n), null, NextendoText.ACCEPT, false, acct -> NextendoFriends.act(acct, uid, NextendoFriends.ACCEPT, x.pid, new Confirmed(NextendoFriends.ACCEPT, x.pid, null)), again))), PUi.wrap());
                LinearLayout.LayoutParams dl = PUi.wrap();
                dl.leftMargin = PUi.dp(a, 8);
                r.addView(PUi.button(a, NextendoText.DECLINE, PUi.Kind.TONAL, Feel.button(v -> onConfirm(a, body, NextendoText.declineTitle(n), null, NextendoText.DECLINE, true, acct -> NextendoFriends.act(acct, uid, NextendoFriends.DECLINE, x.pid, new Confirmed(NextendoFriends.DECLINE, x.pid, null)), again))), dl);
                card.addView(r, PUi.fill());
            }
            PUi.add(body, card, 6);
        }

        PUi.add(body, PUi.section(a, NextendoText.FRIENDS), 18);
        if (l.friends.isEmpty()) PUi.add(body, PUi.body(a, NextendoText.NO_FRIENDS), 6);
        else {
            LinearLayout card = PUi.listCard(a);
            for (NextendoFriends.Person x : NextendoFriends.ordered(l.friends, seen)) {
                LinearLayout r = row(a, x, line(x));
                r.setTag(x.pid);
                r.setFocusable(true);
                r.setClickable(true);
                r.setBackground(dev.peanuts.ui.ThemeParts.pressable(a, dev.peanuts.ui.ThemeParts.Part.ROW, android.graphics.Color.TRANSPARENT, PUi.dp(a, 14), 0, 0));
                r.setOnClickListener(Feel.row(v -> friend(a, body, uid, x, again)));
                card.addView(r, PUi.fill());
            }
            PUi.add(body, card, 6);
            if (l.cut) PUi.add(body, PUi.small(a, NextendoText.LIST_CUT), 6);
        }

        if (!l.sent.isEmpty()) {
            PUi.add(body, PUi.section(a, NextendoText.FRIENDS_SENT), 18);
            LinearLayout card = PUi.listCard(a);
            for (NextendoFriends.Person x : l.sent) card.addView(row(a, x, NextendoText.WAITING_FOR_ANSWER), PUi.fill());
            PUi.add(body, card, 6);
        }

        if (!blocked.isEmpty()) {
            PUi.add(body, PUi.section(a, NextendoText.FRIENDS_BLOCKED), 18);
            LinearLayout card = PUi.listCard(a);
            for (NextendoFriends.Person x : blocked) {
                LinearLayout r = row(a, x, null);
                r.setTag(x.pid);
                String n = x.shown();
                r.addView(PUi.button(a, NextendoText.UNBLOCK, PUi.Kind.TONAL, Feel.button(v -> onConfirm(a, body, NextendoText.unblockTitle(n), null, NextendoText.UNBLOCK, false, acct -> NextendoFriends.act(acct, uid, NextendoFriends.UNBLOCK, x.pid, new Confirmed(NextendoFriends.UNBLOCK, x.pid, null)), again))), PUi.wrap());
                card.addView(r, PUi.fill());
            }
            PUi.add(body, card, 6);
        }
        Object kept = body.getTag();   // after a change: the same player's row (a request now a friend), else Add a friend
        body.setTag(null);
        View back = kept == null ? null : body.findViewWithTag(kept);
        if (back == null || !back.requestFocus()) add.requestFocus();
    }

    /** A friend's choice: Favorite (or no longer), Remove friend, Block; each asks first */
    private static void friend(Activity a, LinearLayout body, String uid, NextendoFriends.Person x, Runnable again) {
        String n = x.shown();
        boolean fav = !x.favorite;
        String[] items = {fav ? NextendoText.MAKE_FAVORITE : NextendoText.NOT_FAVORITE, NextendoText.REMOVE_FRIEND, NextendoText.BLOCK};
        String[] icons = {fav ? "star" : "star_off", "trash", "block"};
        AlertDialog d = new dev.peanuts.ui.Sheet(a).setTitle(n).setAdapter(menu(a, items, icons), (dd, w) -> {
            Feel.picked(dd);
            dd.dismiss();   // the menu goes before its question opens: one dialog at a time (show) would drop the question otherwise
            if (w == 0) onConfirm(a, body, NextendoText.favoriteTitle(n, fav), null, items[0], false, acct -> NextendoFriends.favorite(acct, uid, x.pid, fav, new Confirmed(NextendoFriends.FAVORITE, x.pid, fav)), again);
            else if (w == 1) onConfirm(a, body, NextendoText.removeTitle(n), NextendoText.removeText(n), NextendoText.REMOVE_FRIEND, true, acct -> NextendoFriends.act(acct, uid, NextendoFriends.REMOVE, x.pid, new Confirmed(NextendoFriends.REMOVE, x.pid, null)), again);
            else onConfirm(a, body, NextendoText.blockTitle(n), NextendoText.blockText(n), NextendoText.BLOCK, true, acct -> NextendoFriends.act(acct, uid, NextendoFriends.BLOCK, x.pid, new Confirmed(NextendoFriends.BLOCK, x.pid, null)), again);
        }).setNegativeButton("Cancel", null).create();
        show(d);
    }

    /** Add a friend: the friend's code (with or without its dashes), then the question before the request goes */
    private static void addFriend(Activity a, LinearLayout body, String uid, Runnable again) {
        EditText f = new EditText(a);
        f.setSingleLine(true);
        f.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        f.setImeOptions(EditorInfo.IME_ACTION_DONE);
        f.setHint(NextendoText.FRIEND_CODE_HINT);
        f.setContentDescription(NextendoText.FRIEND_CODE);
        LinearLayout box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        box.addView(f);
        PUi.add(box, PUi.small(a, NextendoText.FRIEND_CODE_LINE), 8);
        AlertDialog d = PUi.sheet(a, NextendoText.ADD_FRIEND, box).setPositiveButton(NextendoText.CONTINUE, null).setNegativeButton("Cancel", null).create();
        d.setOnShowListener(x -> d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(Feel.button(v -> {   // its own press: a wrong code keeps the dialog and the text
            String code = friendCode(f.getText().toString());
            if (code == null) { Feel.refused(a); Toasts.makeText(a, NextendoText.CODE_FORM, Toast.LENGTH_LONG).show(); return; }
            d.dismiss();
            onConfirm(a, body, NextendoText.sendTitle(code), null, NextendoText.SEND_REQUEST, false, NextendoText.TROUBLE_REQUEST, acct -> NextendoFriends.send(acct, uid, code, new Confirmed(NextendoFriends.SEND, 0, code)), again);
        })));
        f.setOnEditorActionListener((v, action, e) -> {   // the keyboard's Done (or Enter) is Continue
            boolean enter = e != null && e.getKeyCode() == android.view.KeyEvent.KEYCODE_ENTER && e.getAction() == android.view.KeyEvent.ACTION_DOWN;
            if (action != EditorInfo.IME_ACTION_DONE && !enter) return false;
            android.widget.Button b = d.getButton(AlertDialog.BUTTON_POSITIVE);
            if (b != null) b.performClick();
            return true;
        });
        show(d);
    }

    /** A friend code as Nextendo writes it (SW-1234-5678-9012), from what the player typed (spaces, no dashes, small letters), or null */
    static String friendCode(String typed) {
        String s = typed == null ? "" : typed.replaceAll("[\\s-]", "").toUpperCase(Locale.ROOT);
        if (!s.matches("[A-Z]{2}[0-9]{12}")) return null;
        return s.substring(0, 2) + "-" + s.substring(2, 6) + "-" + s.substring(6, 10) + "-" + s.substring(10);
    }

    /**
     * Asks first (danger: the yes in the danger colour, Cancel the default); yes puts the ring in the lists' place (one change at a time), makes the
     * change (change below), then reads the lists again with the focus back on the same player
     */
    private static void onConfirm(Activity a, LinearLayout body, String title, String text, String yes, boolean danger, Function<NextendoAccount, NextendoAccount.Answer> change, Runnable again) {
        onConfirm(a, body, title, text, yes, danger, NextendoText.TROUBLE_CHANGE, change, again);
    }

    private static void onConfirm(Activity a, LinearLayout body, String title, String text, String yes, boolean danger, int kind, Function<NextendoAccount, NextendoAccount.Answer> change, Runnable again) {
        Runnable go = () -> {
            keepFocus(body);
            ring(a, body);
            change(a, kind, change, ok -> again.run());
        };
        if (danger) { PUi.confirmDanger(a, title, text == null ? "" : text, yes, go); return; }
        AlertDialog.Builder b = new dev.peanuts.ui.Sheet(a).setTitle(title);
        if (text != null) b.setMessage(text);
        AlertDialog d = b.setPositiveButton(yes, Feel.confirm((x, w) -> go.run())).setNegativeButton("Cancel", null).create();
        show(d);
    }

    /**
     * Makes a change the player confirmed, off the UI thread (kind: NextendoText's TROUBLE_CHANGE or TROUBLE_REQUEST, for the words when Nextendo turns it down); done gets
     * whether it went through, on the UI thread
     */
    static void change(Activity a, int kind, Function<NextendoAccount, NextendoAccount.Answer> change, java.util.function.Consumer<Boolean> done) {
        Context app = a.getApplicationContext();
        new Thread(() -> {
            NextendoAccount.Answer res;
            try { res = change.apply(Nextendo.core(app)); }
            catch (RuntimeException e) { Log.w(TAG, "a change on Nextendo: " + e.getClass().getSimpleName()); res = BROKE; }   // as not taken: the lists are read again
            NextendoAccount.Answer r = res;
            Log.i(TAG, "a change on Nextendo: " + r.outcome + " (HTTP " + r.code() + ")");   // never Nextendo's word: it may repeat what the player typed
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed()) return;
                if (!r.ok()) Toasts.makeText(a, NextendoText.trouble(r.outcome.name(), r.code(), kind), Toast.LENGTH_LONG).show();
                done.accept(r.ok());
            });
        }, "pn-online-change").start();
    }

    // ---- A row ----

    /** 2 playing, 1 online, 0 offline */
    private static int status(NextendoFriends.Person x) { return x.presence == null ? 0 : x.presence.status; }

    private static String line(NextendoFriends.Person x) {
        if (status(x) == 2) return NextendoText.playing(x.presence.game);
        return status(x) == 1 ? NextendoText.ONLINE_NOW : NextendoText.OFFLINE_NOW;
    }

    /** A player's row: their initial in a circle, the name, one line under it (or none); buttons or a chip go after */
    static LinearLayout row(Context c, NextendoFriends.Person x, String line) {
        LinearLayout r = PUi.row(c);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setMinimumHeight(PUi.dp(c, 56));
        r.setPadding(PUi.dp(c, 12), PUi.dp(c, 6), PUi.dp(c, 12), PUi.dp(c, 6));
        String n = x.shown();
        TextView face = PUi.text(c, n.isEmpty() ? "?" : n.substring(0, n.offsetByCodePoints(0, 1)).toUpperCase(Locale.ROOT), 16, R.color.bn_text, 800);
        face.setGravity(Gravity.CENTER);
        GradientDrawable dot = new GradientDrawable();
        dot.setShape(GradientDrawable.OVAL);
        dot.setColor(PUi.col(c, R.color.bn_tint));
        face.setBackground(dot);
        face.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        r.addView(face, new LinearLayout.LayoutParams(PUi.dp(c, 38), PUi.dp(c, 38)));
        LinearLayout words = new LinearLayout(c);
        words.setOrientation(LinearLayout.VERTICAL);
        TextView name = PUi.text(c, n, 16, R.color.bn_text, 600);
        name.setSingleLine(true);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        if (x.favorite) {   // a favorite: the star left of the name
            LinearLayout top = PUi.row(c);
            top.setGravity(Gravity.CENTER_VERTICAL);
            android.widget.ImageView star = new android.widget.ImageView(c);
            star.setImageDrawable(dev.peanuts.ui.Icons.get(c, "star", dev.peanuts.ui.Icons.Ink.NORMAL));
            star.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            LinearLayout.LayoutParams sl = new LinearLayout.LayoutParams(PUi.dp(c, 18), PUi.dp(c, 18));
            sl.rightMargin = PUi.dp(c, 6);
            top.addView(star, sl);
            top.addView(name, PUi.weight());
            words.addView(top);
        } else words.addView(name);
        if (line != null) {
            TextView l = PUi.small(c, line);
            l.setSingleLine(true);
            l.setEllipsize(android.text.TextUtils.TruncateAt.END);
            words.addView(l);
        }
        LinearLayout.LayoutParams wl = PUi.weight();
        wl.leftMargin = PUi.dp(c, 12);
        wl.rightMargin = PUi.dp(c, 8);
        r.addView(words, wl);
        String said = x.favorite ? n + ", " + NextendoText.FAVORITE : n;
        r.setContentDescription(line == null ? said : said + ". " + line);
        return r;
    }
}
