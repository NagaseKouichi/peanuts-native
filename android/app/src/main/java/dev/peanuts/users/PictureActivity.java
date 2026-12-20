package dev.peanuts.users;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.IOException;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

import dev.nxnative.android.R;
import dev.peanuts.mii.MiiEditor;
import dev.peanuts.mii.MiiStore;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.PUi;
import dev.peanuts.ui.UiPort;

/**
 * A user's profile picture (Settings › Users › Change picture): one of the player's Miis, drawn from the firmware's parts, or one of the firmware's own pictures,
 * on a background colour. The page lists them (New Mii first), each on the chosen background, in as many columns as the width holds. A bar holds the background
 * colours, Edit this Mii and Use this picture, so the D-pad reaches everything: under the pictures on a phone; beside them on a wide screen, as a panel of the
 * page's height with the pick big at its top and Use this picture at its foot. A second screen shows the pick big too. New Mii and Edit this Mii open the Mii
 * editor, which comes back here with that Mii picked.
 */
public final class PictureActivity extends Activity {
    public static final String EXTRA_UID = "dev.peanuts.user.uid", EXTRA_INDEX = "dev.peanuts.user.index";
    static final int EDIT = 1;

    private String uid, name;
    private UserPictures.Picture pick;
    private int tab;
    private FrameLayout frame;
    private Bottom bottom;
    private boolean wide;
    private final Map<String, View> cells = new HashMap<>();
    private FrameLayout barHolder;
    private TextView barLabel;
    private FrameLayout preview;   // a wide screen: the pick big at the top of the panel
    private View edit, use;
    private final List<View> swatches = new java.util.ArrayList<>();

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        uid = getIntent().getStringExtra(EXTRA_UID);
        int index = getIntent().getIntExtra(EXTRA_INDEX, 0);
        name = "";
        for (UsersPort.User u : UsersPort.list(this)) if (u.uid.equals(uid)) name = u.name;
        pick = UserPictures.of(getFilesDir(), uid, index);
        if (saved != null) pick = new UserPictures.Picture(saved.getString("source", ""), saved.getInt("bg", pick.background));
        tab = pick.firmware() != null ? 1 : 0;
        wide = getResources().getConfiguration().screenWidthDp >= 600;
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);   // the bar beside the pictures on a wide screen (one Right reaches it), under them on a phone
        root.setBackgroundColor(PUi.col(this, R.color.bn_bg));
        frame = new FrameLayout(this);
        root.addView(frame, wide ? new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1) : new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        barHolder = new FrameLayout(this);
        root.addView(barHolder, wide ? new LinearLayout.LayoutParams(PUi.dp(this, 300), ViewGroup.LayoutParams.MATCH_PARENT)
                : new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        barHolder.setOnApplyWindowInsetsListener((v, ins) -> {   // the page draws edge to edge: the bar keeps clear of the system bars, as Bottom's half did
            android.graphics.Insets bars = ins.getInsets(android.view.WindowInsets.Type.systemBars() | android.view.WindowInsets.Type.displayCutout());
            v.setPadding(wide ? 0 : bars.left, wide ? bars.top : 0, bars.right, bars.bottom);
            return ins;
        });
        FrameLayout inline = new FrameLayout(this);   // Bottom's place on one screen, kept empty: the bar is on the page
        root.addView(inline, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        setContentView(root);
        bottom = new Bottom(this, inline);
        dev.nxnative.android.PadFocus.watch(getWindow());   // a controller's focus frame, as on Home and in Settings
    }

    @Override protected void onSaveInstanceState(Bundle out) { super.onSaveInstanceState(out); out.putString("source", pick.source); out.putInt("bg", pick.background); }
    @Override protected void onStart() { super.onStart(); bottom.start(); build(); }
    @Override protected void onStop() { bottom.stop(); super.onStop(); }

    // ---- The top screen ----

    private void build() {
        frame.removeAllViews();
        cells.clear();
        LinearLayout content = PUi.page(this, frame, wide ? 4000 : 760);   // beside the panel the page keeps its gutter only: the width limit counts the whole screen
        View seg = UiPort.segmented(this, new String[] {"Miis", "Firmware"}, tab, k -> { tab = k; build(); });
        LinearLayout head = PUi.header(this, PUi.back(this, v -> finish()), "Picture", null);
        head.addView(seg, new LinearLayout.LayoutParams(PUi.dp(this, wide ? 290 : 220), ViewGroup.LayoutParams.WRAP_CONTENT));
        content.addView(head);
        PUi.add(content, PUi.small(this, name), 0);
        TileGrid grid = new TileGrid(this, wide ? 112 : 100, 8, 8);   // its columns from its own width, so the panel beside it never cuts a tile
        View focus = null;
        if (tab == 0) {
            grid.addView(newMii());
            List<MiiStore.Mii> miis = MiiStore.load(getFilesDir());
            for (MiiStore.Mii m : miis) {
                String id = MiiStore.hex(m.createId);
                View c = card("mii:" + id, m.name, UserPictures.mii(id, pick.background));
                grid.addView(c);
                if (("mii:" + id).equals(pick.source)) focus = c;
            }
        } else {
            List<String> pics = FirmwarePictures.names(this);
            if (pics.isEmpty()) {
                TextView t = PUi.body(this, "The console's own pictures come from your firmware. The app reads them from it at its next start, or when you choose the firmware again under Console in Settings.");
                PUi.add(content, PUi.card(this), 12).addView(t);
            }
            for (String n : pics) {
                View c = card("fw:" + n, null, UserPictures.firmware(n, pick.background));
                grid.addView(c);
                if (("fw:" + n).equals(pick.source)) focus = c;
            }
        }
        PUi.add(content, grid, 12);
        if (focus != null) { View f = focus; f.setFocusedByDefault(true); f.post(f::requestFocus); }   // the first D-pad press lands on it, not on Back
        barHolder.removeAllViews();
        barHolder.addView(bar());
        bottom.set(Bottom.onSecondScreen(this) ? this::panel : null);
        Feel.page(content, 1);
    }

    private static GradientDrawable cardBg(Context c, boolean on) {
        return PUi.round(PUi.col(c, R.color.bn_card), PUi.dp(c, 18), PUi.col(c, on ? R.color.bn_banana : R.color.bn_card_stroke), PUi.dp(c, on ? 2 : 1));
    }

    /** A picture to pick: its face on the current background, the Mii's name under it */
    private View card(String source, String label, UserPictures.Picture p) {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setGravity(Gravity.CENTER_HORIZONTAL);
        int pad = PUi.dp(this, 6);
        c.setPadding(pad, pad, pad, label != null ? PUi.dp(this, 8) : pad);
        c.setBackground(cardBg(this, source.equals(pick.source)));
        c.setFocusable(true);
        c.setClickable(true);
        c.setContentDescription(label != null ? label : "A picture from your firmware");
        View box = UserFace.box(this, label != null ? label : name, p, 84, 14, true);
        box.setTag(BOX);
        c.addView(box);
        if (label != null) {
            TextView t = PUi.text(this, label, 13, R.color.bn_text, 600);
            t.setSingleLine(true);
            t.setEllipsize(android.text.TextUtils.TruncateAt.END);
            t.setGravity(Gravity.CENTER);
            t.setPadding(0, PUi.dp(this, 6), 0, 0);
            c.addView(t);
        }
        cells.put(source, c);
        c.setOnFocusChangeListener((v, has) -> { if (has) choose(source); });
        c.setOnClickListener(Feel.row(v -> { choose(source); v.requestFocus(); }));
        return c;
    }

    private View newMii() {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setGravity(Gravity.CENTER);
        c.setMinimumHeight(PUi.dp(this, 124));
        GradientDrawable d = PUi.round(0, PUi.dp(this, 18), 0, 0);
        d.setStroke(PUi.dp(this, 1.5f), PUi.col(this, R.color.bn_text_2), PUi.dp(this, 6), PUi.dp(this, 4));
        c.setBackground(PUi.ripple(this, d));
        c.setFocusable(true);
        c.setClickable(true);
        ImageView plus = new ImageView(this);
        plus.setImageDrawable(PUi.icon(this, R.drawable.ic_add, R.color.bn_text_2));
        c.addView(plus, new LinearLayout.LayoutParams(PUi.dp(this, 26), PUi.dp(this, 26)));
        TextView t = PUi.text(this, "New Mii", 13, R.color.bn_text_2, 600);
        t.setPadding(0, PUi.dp(this, 6), 0, 0);
        c.addView(t, PUi.wrap());
        c.setOnClickListener(Feel.button(v -> MiiEditor.edit(this, EDIT, null)));
        return c;
    }

    private static final String BOX = "picture";

    /** The grid's pictures on the background just picked, as the picture will be (their faces stay, only the colour behind them changes) */
    private void recolor() {
        for (View cell : cells.values()) {
            View box = cell.findViewWithTag(BOX);
            if (box != null) box.setBackground(PUi.round(0xff000000 | pick.color(), PUi.dp(this, 14), 0, 0));
        }
    }

    private void choose(String source) {
        if (source.equals(pick.source)) return;
        pick = new UserPictures.Picture(source, pick.background);
        for (Map.Entry<String, View> e : cells.entrySet()) e.getValue().setBackground(cardBg(this, e.getKey().equals(source)));
        markBar();
        bottom.refresh();
    }

    // ---- The bar: the background, Edit this Mii, Use this picture; on a wide screen a panel with the pick big at its top ----

    private View bar() {
        swatches.clear();
        LinearLayout card = PUi.card(this);
        int p = PUi.dp(this, 14);
        card.setPadding(p, PUi.dp(this, 12), p, p);
        preview = null;
        if (wide) {   // the height the colours and the buttons leave
            preview = new FrameLayout(this);
            preview.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> { if (r - l != or - ol || b - t != ob - ot) v.post(this::showPreview); });
            card.addView(preview, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        }
        barLabel = PUi.section(this, "");
        card.addView(barLabel);
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        for (int k = 0; k < UserPictures.BACKGROUNDS.length; k++) {
            int kk = k;
            View s = new View(this);
            s.setContentDescription(UserPictures.BACKGROUND_NAMES[k]);
            s.setFocusable(true);
            s.setClickable(true);
            s.setOnClickListener(Feel.row(v -> { pick = pick.withBackground(kk); recolor(); markBar(); bottom.refresh(); }));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, PUi.dp(this, 36), 1);
            if (k > 0) lp.leftMargin = PUi.dp(this, 6);
            row.addView(s, lp);
            swatches.add(s);
        }
        PUi.add(card, row, 8);
        edit = PUi.button(this, "Edit this Mii", PUi.Kind.TONAL, Feel.button(v -> { if (pick.mii() != null) MiiEditor.edit(this, EDIT, pick.mii()); }));
        use = PUi.button(this, "Use this picture", PUi.Kind.PRIMARY, Feel.heavy(v -> use()));
        if (wide) {   // a column at the panel's foot: Use this picture last
            PUi.add(card, edit, 12);
            PUi.add(card, use, 8);
        } else {
            LinearLayout buttons = new LinearLayout(this);
            buttons.setOrientation(LinearLayout.HORIZONTAL);
            buttons.addView(edit, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
            LinearLayout.LayoutParams ulp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.4f);
            ulp.leftMargin = PUi.dp(this, 8);
            buttons.addView(use, ulp);
            PUi.add(card, buttons, 12);
        }
        markBar();
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, wide ? ViewGroup.LayoutParams.MATCH_PARENT : ViewGroup.LayoutParams.WRAP_CONTENT);
        int m = PUi.dp(this, 12);
        if (wide) lp.setMargins(0, m, m, m); else lp.setMargins(m, 0, m, m);
        card.setLayoutParams(lp);
        return card;
    }

    /** The bar for the pick as it is now: its background ringed and named, Edit this Mii only for a Mii, Use this picture once there is one */
    private void markBar() {
        if (barLabel == null) return;
        barLabel.setText("Background: " + UserPictures.BACKGROUND_NAMES[pick.background]);
        for (int k = 0; k < swatches.size(); k++) {
            boolean on = k == pick.background;
            swatches.get(k).setBackground(PUi.ripple(this, PUi.round(0xff000000 | UserPictures.BACKGROUNDS[k], PUi.dp(this, 11), PUi.col(this, on ? R.color.bn_banana : R.color.bn_card_stroke), PUi.dp(this, on ? 3 : 1))));
        }
        edit.setVisibility(pick.mii() != null ? View.VISIBLE : View.GONE);
        use.setEnabled(!pick.none());
        showPreview();
    }

    /** The panel's top: the pick on its background as big as the panel's width and the height left allow, its name under it */
    private void showPreview() {
        if (preview == null || preview.getHeight() == 0) return;   // laid out later: the layout listener calls again
        preview.removeAllViews();
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setGravity(Gravity.CENTER);
        float d = getResources().getDisplayMetrics().density;
        int size = Math.max(48, (int) (Math.min(preview.getWidth(), preview.getHeight() - PUi.dp(this, 36)) / d));
        col.addView(UserFace.box(this, name, pick, size, 22, false));
        TextView n = PUi.text(this, shownName(), 17, R.color.bn_text, 800);
        n.setSingleLine(true);
        n.setEllipsize(android.text.TextUtils.TruncateAt.END);
        n.setGravity(Gravity.CENTER);
        PUi.add(col, n, 8, PUi.wrap());
        preview.addView(col, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT, Gravity.CENTER));
    }

    // ---- The second screen: the pick big ----

    private View panel(Context c) {
        LinearLayout col = new LinearLayout(c);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setGravity(Gravity.CENTER);
        int p = PUi.dp(c, 18);
        col.setPadding(p, p, p, p);
        col.addView(UserFace.box(c, name, pick, 220, 26, false));
        TextView n = PUi.text(c, shownName(), 26, R.color.bn_text, 800);
        n.setSingleLine(true);
        n.setEllipsize(android.text.TextUtils.TruncateAt.END);
        n.setGravity(Gravity.CENTER);
        PUi.add(col, n, 12, PUi.wrap());
        String bg = UserPictures.BACKGROUND_NAMES[pick.background].toLowerCase(java.util.Locale.ROOT);
        PUi.add(col, PUi.small(c, pick.mii() != null ? "For " + name + ", on " + bg : "On " + bg), 4, PUi.wrap());   // the title names the user already when it is not a Mii
        return col;
    }

    private String shownName() {
        String mii = pick.mii();
        if (mii == null) return name;
        for (MiiStore.Mii m : MiiStore.load(getFilesDir())) if (MiiStore.hex(m.createId).equals(mii)) return m.name;
        return name;
    }

    private void use() {
        try { UserPictures.set(getFilesDir(), uid, pick); }
        catch (IOException e) { dev.peanuts.ui.Toasts.makeText(this, "The picture was not saved: the app could not write its files. Try again.", Toast.LENGTH_LONG).show(); return; }
        UserImages.write(this, uid, pick);   // the picture a game asks the console for
        Feel.done(this);
        setResult(RESULT_OK);
        finish();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        String id = MiiEditor.result(result, data);
        if (request == EDIT && id != null) { pick = UserPictures.mii(id, pick.background); tab = 0; }   // the editor comes back with its Mii picked (build() runs in onStart)
        else if (request == EDIT && pick.mii() != null && !miiExists(pick.mii())) pick = new UserPictures.Picture("", pick.background);   // the picked Mii was deleted in the editor: nothing picked, Use waits for another picture
    }

    private boolean miiExists(String id) {
        for (MiiStore.Mii m : MiiStore.load(getFilesDir())) if (MiiStore.hex(m.createId).equals(id)) return true;
        return false;
    }
}
