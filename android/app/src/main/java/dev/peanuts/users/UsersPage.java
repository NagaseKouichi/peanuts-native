package dev.peanuts.users;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.GradientDrawable;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.IOException;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

import dev.nxnative.android.R;
import dev.peanuts.mii.MiiStore;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.PUi;

/**
 * Settings › Users as a part of a page: the console's users (up to 8, each with saves of its own), Add a user, the "Who's playing?" setting and the Miis every
 * user shares. It fills a column under the page's own title: Settings' Users section (dev.peanuts.ui.SettingsPage). Every action is on the page, so the D-pad
 * reaches it: on a wide screen (the Thor's top screen, a tablet) the users are cards and the chosen user's box with its actions sits under them; on a phone held
 * upright they are a list and the chosen user opens in place. A second screen shows the chosen user big with their saves, for touch (a {@link Sink}).
 */
public final class UsersPage {
    /** Where the chosen user's view goes: the page's second screen (Settings' own); key is the same while it shows the same user */
    public interface Sink { void show(String key, Bottom.Builder view); }

    private final Activity a;
    private final LinearLayout col;
    private final int start;
    private final boolean wide;
    private final Sink sink;
    private final Map<String, View> cards = new HashMap<>();
    private List<UsersPort.User> users;
    private String focused;
    private LinearLayout boxHolder;   // a wide screen: the chosen user's box under the cards, made anew when another card is chosen
    private View tail;   // Settings: the section's other groups (amiibo), at the end each time the part is drawn anew

    private UsersPage(Activity a, LinearLayout col, boolean wide, Sink sink) {
        this.a = a; this.col = col; this.wide = wide; this.sink = sink;
        start = col.getChildCount();
    }

    /** Fills col below what it holds (the page's title); wide: cards four a row with the box under them (the Thor, a tablet), else the list. Call {@link #refresh} when the page comes back */
    public static UsersPage fill(Activity a, LinearLayout col, boolean wide, Sink sink) {
        UsersPage p = new UsersPage(a, col, wide, sink);
        p.refresh();
        return p;
    }

    /**
     * Settings' Users section (dev.peanuts.ui.SettingsPage): the chosen user's view on the launcher's second screen (BottomScreen.explain, a view of its own), and
     * the part read again when the window has the focus back (after the picture page, a rename or the editor), since Settings builds its column only once
     */
    public static UsersPage fill(Activity a, LinearLayout col, boolean wide) { return fill(a, col, wide, (View) null); }

    /** The same, with tail (Settings › Users' other groups, amiibo; null for none) after the users' part */
    public static UsersPage fill(Activity a, LinearLayout col, boolean wide, View tail) {
        UsersPage p = new UsersPage(a, col, wide, (key, view) -> {
            if (!Bottom.onSecondScreen(a)) return;   // one screen: the chosen user's box is in the page already
            dev.peanuts.ui.BottomScreen.Explain e = new dev.peanuts.ui.BottomScreen.Explain();
            e.key = key;
            e.view = view::build;
            dev.peanuts.ui.BottomScreen.explain(a, e);
        });
        p.tail = tail;
        p.refresh();
        // on the window's observer only while col is in it: added there for good, every Settings laid out again left one more (and its page) behind
        android.view.ViewTreeObserver.OnWindowFocusChangeListener focus = has -> { if (has && col.isAttachedToWindow()) p.refresh(); };
        col.addOnAttachStateChangeListener(new View.OnAttachStateChangeListener() {
            @Override public void onViewAttachedToWindow(View v) { v.getViewTreeObserver().addOnWindowFocusChangeListener(focus); }
            @Override public void onViewDetachedFromWindow(View v) { v.getViewTreeObserver().removeOnWindowFocusChangeListener(focus); }
        });
        if (col.isAttachedToWindow()) col.getViewTreeObserver().addOnWindowFocusChangeListener(focus);
        return p;
    }

    public String focused() { return focused; }
    public void focus(String uid) { focused = uid; }

    /** Reads the users again and draws the part anew (after a picture, a rename, the editor) */
    public void refresh() {
        users = UsersPort.list(a);
        if (focused == null || find(focused) == null) focused = UsersPort.defaultUid(a);
        if (find(focused) == null) focused = users.get(0).uid;
        while (col.getChildCount() > start) col.removeViewAt(start);
        cards.clear();
        View focus = wide ? cardsAndBox() : list();
        LinearLayout card = PUi.add(col, PUi.listCard(a), 12);
        card.addView(new PUi.Setting(a, "", "Who's playing?", Feel.row(v -> whoPlays())).value(whoLabel()).chevron(a).view);
        UserFace.rowIcon(a, card.getChildAt(0), "user");
        int miis = MiiStore.load(a.getFilesDir()).size();
        card.addView(new PUi.Setting(a, "", "Miis", Feel.row(v -> a.startActivity(new Intent().setClassName(a.getPackageName(), "dev.peanuts.mii.MiiActivity"))))
                .value(miis == 0 ? "No Miis yet, shared by every user" : miis == 1 ? "1 Mii, shared by every user" : miis + " Miis, shared by every user").chevron(a).view);
        UserFace.rowIcon(a, card.getChildAt(1), "mii");
        if (tail != null) {
            if (tail.getParent() instanceof ViewGroup) ((ViewGroup) tail.getParent()).removeView(tail);
            PUi.add(col, tail, 0);   // its first heading has the gap between groups
        }
        if (focus != null) { View f = focus; f.post(f::requestFocus); }
        sink.show("users:" + focused, this::view);
    }

    private UsersPort.User find(String uid) { for (UsersPort.User u : users) if (u.uid.equals(uid)) return u; return null; }

    // ---- A wide screen: cards, the chosen user's box under them ----

    private View cardsAndBox() {
        int cols = 4;
        LinearLayout row = null;
        View focus = null;
        int n = users.size() + (users.size() < UsersPort.MAX ? 1 : 0);
        for (int i = 0; i < n; i++) {
            if (i % cols == 0) { row = new LinearLayout(a); row.setOrientation(LinearLayout.HORIZONTAL); PUi.add(col, row, i == 0 ? 12 : 8); }
            View cell = i < users.size() ? card(users.get(i), i) : addCard();
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
            lp.leftMargin = i % cols == 0 ? 0 : PUi.dp(a, 8);
            row.addView(cell, lp);
            if (i < users.size() && users.get(i).uid.equals(focused)) focus = cell;
        }
        for (int i = n; i % cols != 0; i++) {   // keep the last row's cards their width
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, 0, 1);
            lp.leftMargin = PUi.dp(a, 8);
            row.addView(new View(a), lp);
        }
        boxHolder = PUi.add(col, PUi.card(a), 12);
        boxHolder.setPadding(PUi.dp(a, 12), PUi.dp(a, 12), PUi.dp(a, 12), PUi.dp(a, 12));
        boxHolder.addView(box(find(focused)));
        return focus;
    }

    private static GradientDrawable cardBg(Context c, boolean on) {
        return PUi.round(PUi.col(c, R.color.bn_card), PUi.dp(c, 18), PUi.col(c, on ? R.color.bn_banana : R.color.bn_card_stroke), PUi.dp(c, on ? 2 : 1));
    }

    private View card(UsersPort.User u, int index) {
        LinearLayout c = new LinearLayout(a);
        c.setOrientation(LinearLayout.VERTICAL);
        int p = PUi.dp(a, 6);
        c.setPadding(p, p, p, PUi.dp(a, 10));
        c.setBackground(cardBg(a, u.uid.equals(focused)));
        c.setFocusable(true);
        c.setClickable(true);
        c.setContentDescription(u.name);
        c.addView(UserFace.box(a, u.name, UserPictures.of(a.getFilesDir(), u.uid, index), 84, 14, true));
        TextView name = PUi.text(a, u.name, 15, R.color.bn_text, 600);
        name.setSingleLine(true);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        name.setPadding(PUi.dp(a, 4), PUi.dp(a, 6), PUi.dp(a, 4), 0);
        c.addView(name);
        TextView meta = PUi.small(a, meta(u));
        meta.setPadding(PUi.dp(a, 4), 0, PUi.dp(a, 4), 0);
        c.addView(meta);
        cards.put(u.uid, c);
        c.setOnFocusChangeListener((v, has) -> { if (has) pick(u.uid); });
        c.setOnClickListener(Feel.row(v -> { pick(u.uid); v.requestFocus(); }));
        return c;
    }

    private View addCard() {
        LinearLayout c = new LinearLayout(a);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setGravity(Gravity.CENTER);
        c.setMinimumHeight(PUi.dp(a, 136));
        GradientDrawable d = PUi.round(0, PUi.dp(a, 18), 0, 0);
        d.setStroke(PUi.dp(a, 1.5f), PUi.col(a, R.color.bn_text_2), PUi.dp(a, 6), PUi.dp(a, 4));
        c.setBackground(PUi.ripple(a, d));
        c.setFocusable(true);
        c.setClickable(true);
        ImageView plus = new ImageView(a);
        plus.setImageDrawable(PUi.icon(a, R.drawable.ic_add, R.color.bn_text_2));
        c.addView(plus, new LinearLayout.LayoutParams(PUi.dp(a, 26), PUi.dp(a, 26)));
        TextView t = PUi.text(a, "Add a user", 13, R.color.bn_text_2, 600);
        t.setPadding(0, PUi.dp(a, 6), 0, 0);
        c.addView(t, PUi.wrap());
        c.setOnClickListener(Feel.button(v -> addUser()));
        return c;
    }

    /** A card got the focus or a tap: the ring moves to it, its box shows under the cards and its view on the second screen */
    private void pick(String uid) {
        if (!uid.equals(focused)) {
            focused = uid;
            for (Map.Entry<String, View> e : cards.entrySet()) e.getValue().setBackground(cardBg(a, e.getKey().equals(uid)));
            if (boxHolder != null) { boxHolder.removeAllViews(); boxHolder.addView(box(find(uid))); }
        }
        sink.show("users:" + uid, this::view);
    }

    // ---- A phone held upright: the list, the chosen user open in place ----

    private View list() {
        boxHolder = null;
        LinearLayout card = PUi.add(col, PUi.listCard(a), 12);
        View focus = null;
        for (int i = 0; i < users.size(); i++) {
            UsersPort.User u = users.get(i);
            boolean open = u.uid.equals(focused);
            View row = row(u, i, open);
            if (open) {   // the chosen user: their row and box in one ringed part
                LinearLayout part = new LinearLayout(a);
                part.setOrientation(LinearLayout.VERTICAL);
                part.setBackground(PUi.round(PUi.col(a, R.color.bn_card), PUi.dp(a, 16), PUi.col(a, R.color.bn_banana), PUi.dp(a, 2)));   // the card's own colour: the tonal buttons keep their tint
                part.setPadding(0, 0, 0, PUi.dp(a, 10));
                part.addView(row);
                View box = box(u);
                LinearLayout.LayoutParams lp = PUi.fill();
                lp.leftMargin = lp.rightMargin = PUi.dp(a, 10);
                part.addView(box, lp);
                LinearLayout.LayoutParams plp = PUi.fill();
                plp.topMargin = plp.bottomMargin = PUi.dp(a, 4);
                card.addView(part, plp);
                focus = row;
            } else card.addView(row);
        }
        if (users.size() < UsersPort.MAX) {
            PUi.Setting add = new PUi.Setting(a, "", "Add a user", Feel.button(v -> addUser())).value("Up to " + UsersPort.MAX + ", each with saves of their own");
            add.view.setContentDescription("Add a user");
            UserFace.rowIcon(a, add.view, "add");
            card.addView(add.view);
        }
        return focus;
    }

    /** A user's row: their picture, name and saves; a tap opens it (the open one: its box below) */
    private View row(UsersPort.User u, int index, boolean open) {
        LinearLayout r = PUi.row(a);
        r.setPadding(PUi.dp(a, 10), PUi.dp(a, 8), PUi.dp(a, 12), PUi.dp(a, 8));
        r.setMinimumHeight(PUi.dp(a, 64));
        r.setBackground(PUi.ripple(a, PUi.round(0, PUi.dp(a, 14), 0, 0)));
        r.setFocusable(true);
        r.setClickable(true);
        r.setContentDescription(u.name + (open ? ", open" : ""));
        r.addView(UserFace.box(a, u.name, UserPictures.of(a.getFilesDir(), u.uid, index), open ? 56 : 46, 13, false));
        LinearLayout text = new LinearLayout(a);
        text.setOrientation(LinearLayout.VERTICAL);
        text.setPadding(PUi.dp(a, 14), 0, PUi.dp(a, 8), 0);
        TextView name = PUi.text(a, u.name, open ? 18 : 16, R.color.bn_text, 600);
        name.setSingleLine(true);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        text.addView(name);
        text.addView(PUi.small(a, meta(u)));
        r.addView(text, PUi.weight());
        ImageView chevron = new ImageView(a);
        chevron.setImageDrawable(PUi.icon(a, R.drawable.ic_chevron, R.color.bn_text_2));
        chevron.setRotation(open ? -90 : 90);
        chevron.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        r.addView(chevron, new LinearLayout.LayoutParams(PUi.dp(a, 20), PUi.dp(a, 20)));
        r.setOnClickListener(Feel.row(v -> {
            if (u.uid.equals(focused)) return;
            focused = u.uid;
            refresh();
        }));
        return r;
    }

    // ---- The chosen user's box: the same on every screen ----

    /**
     * Change picture, Rename, Show saves, Switch to, Remove user. A wide screen puts them in two rows under the cards, a phone one under another in the open
     * row. The user's Online account (Nextendo, dev.peanuts.online.OnlineAccount) is the box's end: a card on a wide screen, one more button on a phone
     */
    private View box(UsersPort.User u) {
        LinearLayout b = new LinearLayout(a);
        b.setOrientation(LinearLayout.VERTICAL);
        if (u == null) return b;
        int index = users.indexOf(u);
        boolean starts = u.uid.equals(UsersPort.defaultUid(a));
        List<dev.nxnative.android.UserSaves.Saved> mine = dev.nxnative.android.UserSaves.of(a, u.uid);
        View picture = PUi.button(a, "Change picture", PUi.Kind.PRIMARY, Feel.button(v ->
                a.startActivity(new Intent(a, PictureActivity.class).putExtra(PictureActivity.EXTRA_UID, u.uid).putExtra(PictureActivity.EXTRA_INDEX, index))));
        View rename = PUi.button(a, "Rename", PUi.Kind.TONAL, Feel.button(v -> name("Rename", u.name, nn -> { UsersPort.rename(a, u.uid, nn); refresh(); })));
        View saves = mine.isEmpty() ? null : PUi.button(a, "Show saves", PUi.Kind.TONAL, Feel.button(v -> showSaves(u, mine)));   // each game's Saves tab, this user picked
        View switchTo = starts || users.size() < 2 ? null   // the user playing now: games start as them
                : PUi.button(a, "Switch to " + u.name, PUi.Kind.SOFT, Feel.button(v -> { UsersPort.setDefault(a, u.uid); refresh(); }));
        View remove = u.first() ? null : PUi.button(a, "Remove user", PUi.Kind.DANGER, Feel.button(v -> remove(u)));
        if (wide) {
            buttons(b, picture, rename, saves);
            buttons(b, switchTo, remove);
        } else {
            buttons(b, picture);
            buttons(b, rename, saves);
            buttons(b, switchTo);
            buttons(b, remove);
        }
        if (dev.peanuts.online.Nextendo.on()) PUi.add(b, dev.peanuts.online.OnlineAccount.row(a, u, index, wide, sink, this::refresh), wide ? 12 : 8);   // Nextendo parked: no row
        return b;
    }

    /** One row of buttons of equal width (the ones that are there), under the box's earlier rows */
    private void buttons(LinearLayout b, View... vs) {
        LinearLayout r = new LinearLayout(a);
        r.setOrientation(LinearLayout.HORIZONTAL);
        for (View v : vs) {
            if (v == null) continue;
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
            if (r.getChildCount() > 0) lp.leftMargin = PUi.dp(a, 8);
            r.addView(v, lp);
        }
        if (r.getChildCount() > 0) PUi.add(b, r, b.getChildCount() == 0 ? 0 : 8);
    }

    // ---- The second screen: the chosen user big, their saves to open by touch ----

    private View view(Context c) {
        UsersPort.User u = find(focused);
        LinearLayout root = new LinearLayout(c);
        root.setOrientation(LinearLayout.HORIZONTAL);
        int p = PUi.dp(c, 18);
        root.setPadding(p, p, p, p);
        if (u == null) return root;
        LinearLayout who = new LinearLayout(c);
        who.setOrientation(LinearLayout.VERTICAL);
        who.setGravity(Gravity.CENTER_HORIZONTAL);
        who.addView(UserFace.box(c, u.name, UserPictures.of(a.getFilesDir(), u.uid, users.indexOf(u)), 160, 22, false));
        TextView name = PUi.text(c, u.name, 26, R.color.bn_text, 800);
        name.setSingleLine(true);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        name.setGravity(Gravity.CENTER);
        PUi.add(who, name, 10, PUi.wrap());
        List<dev.nxnative.android.UserSaves.Saved> mine = dev.nxnative.android.UserSaves.of(a, u.uid);
        if (u.uid.equals(UsersPort.defaultUid(a)) && users.size() > 1) PUi.add(who, PUi.chip(c, "Playing now"), 6, PUi.wrap());
        PUi.add(who, PUi.chip(c, savesText(mine.size())), 6, PUi.wrap());
        root.addView(who, new LinearLayout.LayoutParams(PUi.dp(c, 170), ViewGroup.LayoutParams.WRAP_CONTENT));
        LinearLayout right = new LinearLayout(c);
        right.setOrientation(LinearLayout.VERTICAL);
        right.addView(PUi.section(c, u.name + "'s saves"));
        if (mine.isEmpty()) PUi.add(right, PUi.small(c, "No saves yet. Each game keeps a save for every user."), 8);
        else {
            ScrollView sv = new ScrollView(c);
            LinearLayout card = PUi.listCard(c);
            sv.addView(card);
            for (dev.nxnative.android.UserSaves.Saved s : mine) {
                View row = new PUi.Setting(c, "", s.name, Feel.row(v -> {
                    if (!dev.nxnative.android.UserSaves.open(a, s.titleId, u.uid)) dev.peanuts.ui.Toasts.makeText(a, s.name + " is not in the library", Toast.LENGTH_SHORT).show();
                })).chevron(c).view;
                android.graphics.Bitmap icon = android.graphics.BitmapFactory.decodeFile(new java.io.File(dev.peanuts.PeanutsPrefs.iconsDir(c), s.titleId + ".png").getPath());
                if (icon != null) PUi.tileIcon((TextView) ((LinearLayout) row).getChildAt(0), icon);   // the game's own icon in the row's tile
                else UserFace.rowIcon(c, row, "saves");
                card.addView(row);
            }
            PUi.add(right, sv, 8, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        }
        LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
        rlp.leftMargin = PUi.dp(c, 18);
        root.addView(right, rlp);
        return root;
    }

    // ---- What a user's card or row says ----

    private String meta(UsersPort.User u) {
        if (u.uid.equals(UsersPort.defaultUid(a)) && users.size() > 1) return "Playing now";
        return savesText(saves(a, u.uid));
    }

    static String savesText(int n) { return n == 0 ? "No saves yet" : n == 1 ? "1 save" : n + " saves"; }

    /**
     * How many games of the library keep a save for this user: their folder of each game's save (UserSaves.of: the game's own save folder for the first user, the
     * folder beside it for another; a save folder picked in a game's Folders as well), a file in it
     */
    static int saves(Context c, String uid) { return dev.nxnative.android.UserSaves.of(c, uid).size(); }

    /** The games this user has a save of, with its size (read off the main thread first); one opens that game's page on its Saves tab with this user picked */
    private void showSaves(UsersPort.User u, List<dev.nxnative.android.UserSaves.Saved> mine) {
        new Thread(() -> {
            String[] items = new String[mine.size()];
            for (int i = 0; i < items.length; i++) items[i] = mine.get(i).name + "\n" + dev.nxnative.android.UserSaves.size(dev.nxnative.android.UserSaves.bytes(mine.get(i).dir));
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed()) return;
                AlertDialog d = new dev.peanuts.ui.Sheet(a).setTitle(u.name + "'s saves")
                        .setItems(items, (x, w) -> {
                            Feel.picked(x);
                            if (!dev.nxnative.android.UserSaves.open(a, mine.get(w).titleId, u.uid))
                                dev.peanuts.ui.Toasts.makeText(a, mine.get(w).name + " is not in the library", Toast.LENGTH_SHORT).show();
                        })
                        .setNegativeButton("Cancel", null).create();
                Feel.dialog(d);
                d.show();
                if (d.getWindow() != null) dev.nxnative.android.PadFocus.watch(d.getWindow());
            });
        }, "pn-user-saves").start();
    }

    private void remove(UsersPort.User u) {
        PUi.confirmDanger(a, "Remove " + u.name + "?", "Games no longer offer this user. Their saves stay on the phone: each game's Saves tab shows them as a removed "
                + "user's, to back up, copy to another user or delete.", "Remove", () -> {
            UsersPort.remove(a, u.uid);
            if (dev.peanuts.online.Nextendo.on()) dev.peanuts.online.OnlineAccount.removed(a, u.uid);   // their Nextendo account: deleted here and revoked (parked: kept as it is)
            try { UserPictures.remove(a.getFilesDir(), u.uid); } catch (IOException ignored) { }
            UserImages.removed(a, u.uid);
            focused = null;
            refresh();
        });
    }

    private void addUser() {
        name("Add a user", "", n -> {
            UsersPort.User u = UsersPort.add(a, n);
            if (u == null) { dev.peanuts.ui.Toasts.makeText(a, "There are already " + UsersPort.MAX + " users", Toast.LENGTH_SHORT).show(); return; }
            focused = u.uid;
            refresh();
            UsersPort.User added = find(u.uid);
            if (added != null && dev.peanuts.online.Nextendo.on()) dev.peanuts.online.OnlineAccount.askAfterAdd(a, added, users.indexOf(added), sink, this::refresh);   // the one question: play online as them?
        });
    }

    // ---- Dialogs ----

    private void name(String title, String initial, java.util.function.Consumer<String> done) {
        AlertDialog d = nameDialog(a, title, initial, done);
        d.show();
        if (d.getWindow() != null) dev.nxnative.android.PadFocus.watch(d.getWindow());
    }

    /**
     * The Rename and Add dialog (the canvas' P9): NAME over the field, the counter under it ("5 of 10", NameHint) and the two sentences, that games show the
     * name and others see it when playing together, and that Switch games show up to 10 characters. done gets the cleaned name on OK; an empty name is
     * refused. Returned unshown
     */
    public static AlertDialog nameDialog(Activity a, String title, String initial, java.util.function.Consumer<String> done) {
        return nameDialog(a, title, initial, null, "OK", done);
    }

    /**
     * The same with one sentence of its own under the field instead of the counter and the two (line, or null for those) and its own OK: Play together's
     * question at the first host or join while the user is still called "Player" (P6, "Your name in rooms", Save; dev.peanuts.local.PlayTogether)
     */
    public static AlertDialog nameDialog(Activity a, String title, String initial, String line, String ok, java.util.function.Consumer<String> done) {
        EditText f = new EditText(a);
        f.setSingleLine(true);
        f.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_WORDS);
        f.setImeOptions(EditorInfo.IME_ACTION_DONE);
        f.setText(initial);
        f.setSelection(f.getText().length());
        f.setHint("Name");
        f.setContentDescription("Name");
        dev.peanuts.ui.Sheet.Body box = new dev.peanuts.ui.Sheet.Body(a);
        TextView label = PUi.section(a, "Name");
        label.setTextColor(PUi.col(a, R.color.bn_accent));
        label.setPadding(0, 0, 0, 0);
        label.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);   // the field says it
        box.group(label);
        box.under(f);
        if (line == null) {
            TextView count = PUi.small(a, NameHint.count(initial));
            count.setGravity(Gravity.END);
            Runnable tint = () -> count.setTextColor(PUi.col(a, NameHint.over(f.getText().toString()) ? R.color.bn_danger : R.color.bn_text_2));
            tint.run();
            f.addTextChangedListener(new android.text.TextWatcher() {
                @Override public void beforeTextChanged(CharSequence s, int st, int c, int n) { }
                @Override public void onTextChanged(CharSequence s, int st, int b, int c) { count.setText(NameHint.count(s.toString())); tint.run(); }
                @Override public void afterTextChanged(android.text.Editable e) { }
            });
            box.add(count, dev.peanuts.ui.Sheet.NOTE);
            box.note(NameHint.SEEN);
            box.note(NameHint.LONG);
        } else {
            box.note(line);
        }
        AlertDialog d = PUi.sheet(a, title, box).setPositiveButton(ok, Feel.confirm((x, w) -> {
            String n = UsersPort.clean(f.getText().toString());
            if (n.isEmpty()) { Feel.refused(a); dev.peanuts.ui.Toasts.makeText(a, "A user needs a name", Toast.LENGTH_SHORT).show(); return; }
            done.accept(n);
        })).setNegativeButton("Cancel", null).create();
        f.setOnEditorActionListener((v, action, e) -> {   // the keyboard's Done (or Enter) is OK: it did nothing, so the next word went into the same name
            boolean enter = e != null && e.getKeyCode() == android.view.KeyEvent.KEYCODE_ENTER && e.getAction() == android.view.KeyEvent.ACTION_DOWN;
            if (action != EditorInfo.IME_ACTION_DONE && !enter) return false;
            android.widget.Button b = d.getButton(AlertDialog.BUTTON_POSITIVE);
            if (b != null) b.performClick();
            return true;
        });
        Feel.dialog(d);
        return d;
    }

    private String whoLabel() {
        if (users.size() < 2) return "Asks when there are two or more users";
        if (UsersPrefs.whoMode(a) == WhoPlays.ASK) return "Asks when the app opens and before games from shortcuts";
        UsersPort.User d = find(UsersPort.defaultUid(a));
        return "Don't ask, " + (d != null ? d.name : users.get(0).name) + " plays";
    }

    private void whoPlays() {
        String[] items = {"Ask when the app opens and before games from shortcuts or frontends", "Don't ask"};   // one setting for both questions (WhoPlays)
        AlertDialog d = new dev.peanuts.ui.Sheet(a).setTitle("Who's playing?")
                .setSingleChoiceItems(items, UsersPrefs.whoMode(a), (x, w) -> { UsersPrefs.whoMode(a, w); Feel.picked(x); x.dismiss(); refresh(); })
                .setNegativeButton("Cancel", null).create();
        Feel.dialog(d);
        d.show();
        if (d.getWindow() != null) dev.nxnative.android.PadFocus.watch(d.getWindow());
    }
}
