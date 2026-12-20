package dev.peanuts.online;

import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;

import dev.nxnative.android.R;
import dev.peanuts.local.LocalPage;
import dev.peanuts.ui.Feel;
import dev.peanuts.ui.PUi;
import dev.peanuts.users.UserFace;
import dev.peanuts.users.UserPictures;
import dev.peanuts.users.UsersPage;
import dev.peanuts.users.UsersPort;

/**
 * The page after a sign-in that did not finish (SPEC 3.6): a full page over Settings › Users, calm, with why, Try again and Back. A sign-in that finished
 * goes straight to the account page (AccountPage) with a short note. Also the parts the account page shares: the user's picture, a game's row, the flag's
 * list.
 */
final class SignInPage {
    private SignInPage() {}

    /** The sign-in did not finish: why, in the player's words (NextendoText.failLine; Nextendo's own words went to the log), Try again and Back */
    static void failed(Activity a, UsersPort.User u, int index, UsersPage.Sink sink, String why, Runnable again, Runnable changed) {
        LocalPage p = new LocalPage(a, NextendoText.ROW, u.name, false).onBack(changed);
        TextView title = PUi.text(a, NextendoText.failTitle(u.name), 22, R.color.bn_text, 800);
        title.setAccessibilityHeading(true);
        PUi.add(p.main, title, 8);
        PUi.add(p.main, PUi.body(a, NextendoText.failLine(why)), 8);
        PUi.Action retry = p.button(p.keys, "A", NextendoText.TRY_AGAIN, PUi.Kind.PRIMARY, Feel.button(v -> { p.close(); again.run(); }));
        p.backButton(p.keys);
        p.show(retry);
    }

    // ---- Parts ----

    /** The user's picture with the globe badge; ring: one slow yellow ring around it that breathes once (no ring and no motion where animations are off) */
    static View picture(Context c, UsersPort.User u, int index, int sizeDp, boolean ring) { return picture(c, u, index, sizeDp, ring, true); }

    /** The same; badge false: without the globe (the account page's second screen, where the line under the name says it) */
    static View picture(Context c, UsersPort.User u, int index, int sizeDp, boolean ring, boolean badge) {
        FrameLayout f = new FrameLayout(c);
        View pic = UserFace.box(c, u.name, UserPictures.of(c.getFilesDir(), u.uid, index), sizeDp, Math.max(14, sizeDp / 7), false);
        f.addView(pic, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        if (ring) {
            View r = new View(c);
            GradientDrawable g = new GradientDrawable();
            g.setCornerRadius(PUi.dp(c, Math.max(14, sizeDp / 7) + 8));
            g.setStroke(PUi.dp(c, 3), PUi.col(c, R.color.bn_banana));
            r.setBackground(g);
            r.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            int size = PUi.dp(c, sizeDp + 16);   // 8 dp around the picture, a size of its own: a plain View would take the whole width
            f.addView(r, new FrameLayout.LayoutParams(size, size, Gravity.CENTER));
            // shortcut: follows Android's own animator switch, not Settings' Motion (its state is the ui package's); upgrade when Motion offers a public check
            if (ValueAnimator.areAnimatorsEnabled()) {
                r.setAlpha(0f);
                r.animate().alpha(1f).scaleX(1.03f).scaleY(1.03f).setDuration(900).withEndAction(() -> r.animate().scaleX(1f).scaleY(1f).alpha(0.7f).setDuration(900).start()).start();
            } else r.setAlpha(0.7f);
        }
        f.setContentDescription(u.name);
        if (!badge) return f;
        TextView globe = PUi.text(c, "", 15, R.color.bn_on_banana, 400);
        globe.setGravity(Gravity.CENTER);
        GradientDrawable dot = new GradientDrawable();
        dot.setShape(GradientDrawable.OVAL);
        dot.setColor(PUi.col(c, R.color.bn_banana));
        globe.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        dev.peanuts.ui.Icons.tile(globe, "globe");
        globe.setBackground(dot);   // the tile's own background is a tinted square; the badge is a round one
        int b = PUi.dp(c, Math.max(30, sizeDp / 4));
        f.addView(globe, new FrameLayout.LayoutParams(b, b, Gravity.BOTTOM | Gravity.END));
        return f;
    }

    /** A game of the library that plays online: its icon, its name and Tested (or Not tested yet); A or a tap opens its page */
    static View gameRow(Activity a, Runnable close, String titleId, String name) {
        String chip = Nextendo.tested(titleId) ? NextendoText.TESTED : NextendoText.NOT_TESTED;
        PUi.Setting s = new PUi.Setting(a, "", name, Feel.row(v -> { close.run(); dev.nxnative.android.GamePagePort.open(a, titleId, null); })).value(chip).chevron(a);
        Bitmap icon = BitmapFactory.decodeFile(new File(dev.peanuts.PeanutsPrefs.iconsDir(a), titleId + ".png").getPath());
        if (icon != null) PUi.tileIcon((TextView) ((LinearLayout) s.view).getChildAt(0), icon);
        else UserFace.rowIcon(a, s.view, "game");
        s.view.setContentDescription(name + ". " + chip);
        return s.view;
    }

    /** The library's games whose profile has online play, {title ID, name}. Reads the app's preferences: never on the UI thread */
    static List<String[]> ready(Context c) {
        List<String[]> out = new ArrayList<>();
        for (java.util.Map.Entry<String, String> g : dev.peanuts.local.RoomBrowser.library(c).entrySet()) if (Nextendo.offered(g.getKey())) out.add(new String[] {g.getKey(), g.getValue()});
        return out;
    }

    // ---- The flag ----

    static String flagTitle(Context c, String uid) {
        String cc = Nextendo.country(c, uid);
        return cc == null ? NextendoText.FLAG_NONE : NextendoText.flagTitle(countryName(cc));
    }

    static String countryName(String cc) { return new Locale.Builder().setRegion(cc).build().getDisplayCountry(); }

    /** The flag's list: the phone's own first, then every country by its name; a pick is kept for this user (Nextendo.country). Also the account page's Change flag (AccountPage) */
    static void pickFlag(Activity a, String uid, Runnable picked) {
        String phone = Nextendo.phoneCountry(a);
        List<String[]> all = new ArrayList<>();
        for (String cc : Locale.getISOCountries()) all.add(new String[] {cc, countryName(cc)});
        Collections.sort(all, (x, y) -> x[1].compareToIgnoreCase(y[1]));
        String[] items = new String[all.size() + 1];
        items[0] = NextendoText.phoneFlag(phone == null ? null : countryName(phone));
        for (int i = 0; i < all.size(); i++) items[i + 1] = all.get(i)[1];
        AlertDialog d = new dev.peanuts.ui.Sheet(a).setTitle(NextendoText.FLAG_PICK).setItems(items, (x, w) -> {
            Feel.picked(x);
            Nextendo.country(a, uid, w == 0 ? null : all.get(w - 1)[0]);
            picked.run();
        }).setNegativeButton("Cancel", null).create();
        Feel.dialog(d);
        d.show();
        if (d.getWindow() != null) dev.nxnative.android.PadFocus.watch(d.getWindow());
    }
}
