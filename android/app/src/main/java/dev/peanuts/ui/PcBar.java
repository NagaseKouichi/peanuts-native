package dev.peanuts.ui;

import android.app.Activity;
import android.content.Context;
import android.text.format.DateUtils;
import android.text.format.Formatter;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import dev.peanuts.ctl.PcLink;
import dev.peanuts.ctl.PcWatch;

/**
 * What the PC does for this device and what it can bring (peanuts-docs/development/CONTROL.md, "A file from the PC"), while the PC's pc.json counts (PcWatch.now):
 * the PC bar at the top of Home (on a device with a second screen, a card there instead), the "On your PC" shelf at the end of Home with Get it, a game
 * page's Get the update from the PC, and Settings › Library's Ignore PCs with the last PC. Each view follows PcWatch by itself while it is in a window.
 */
final class PcBar {
    private static final String COPY = "copy", UPDATE = "update";

    private PcBar() {}

    /** r now, and at every change of the PC while v is in a window */
    private static void follow(View v, Runnable r) {
        r.run();
        v.addOnAttachStateChangeListener(new View.OnAttachStateChangeListener() {
            @Override public void onViewAttachedToWindow(View x) { PcWatch.listen(r); r.run(); }
            @Override public void onViewDetachedFromWindow(View x) { PcWatch.unlisten(r); }
        });
    }

    /** Home's bar (Library.render): hidden while there is no bar, and on a device whose second screen shows it as a card (BottomPanel) */
    static View bar(Activity a) {
        View v = view(a);
        follow(v, () -> bind(v, BottomScreen.twoScreens(a) ? null : PcWatch.now()));
        return v;
    }

    /** The second screen's card (BottomPanel): the same bar, at the top of that screen */
    static View card(Context c) {
        View v = view(c);
        follow(v, () -> bind(v, PcWatch.now()));
        return v;
    }

    private static View view(Context c) {
        LinearLayout card = PUi.card(c);
        card.setPadding(PUi.dp(c, 16), PUi.dp(c, 12), PUi.dp(c, 16), PUi.dp(c, 12));
        LinearLayout line = PUi.row(c);
        android.graphics.drawable.Drawable d = Icons.get(c, "link", Icons.Ink.NORMAL);   // null in a build without the Peanuts icons
        if (d != null) {
            android.widget.ImageView icon = new android.widget.ImageView(c);
            icon.setImageDrawable(d);
            line.addView(icon, new LinearLayout.LayoutParams(PUi.dp(c, 24), PUi.dp(c, 24)));
        }
        LinearLayout words = new LinearLayout(c);
        words.setOrientation(LinearLayout.VERTICAL);
        words.setPadding(d != null ? PUi.dp(c, 12) : 0, 0, 0, 0);
        TextView text = PUi.body(c, "");
        text.setTag("text");
        words.addView(text);
        TextView from = PUi.small(c, "");
        from.setTag("from");
        words.addView(from);
        line.addView(words, PUi.weight());
        card.addView(line);
        ProgressBar bar = PUi.progress(c);
        bar.setMax(1000);
        bar.setTag("progress");
        PUi.add(card, bar, 10);
        card.setVisibility(View.GONE);
        return card;
    }

    private static void bind(View v, PcLink.Pc pc) {
        boolean on = pc != null && pc.barText != null;
        v.setVisibility(on ? View.VISIBLE : View.GONE);
        if (!on) return;
        ((TextView) v.findViewWithTag("text")).setText(pc.barText);
        ((TextView) v.findViewWithTag("from")).setText(pc.hold ? PUi.joined(pc.name, "Do not unplug") : pc.name);
        ProgressBar bar = v.findViewWithTag("progress");
        bar.setVisibility(pc.progress == null ? View.GONE : View.VISIBLE);
        if (pc.progress != null) bar.setProgress((int) Math.round(pc.progress * 1000));
        v.setContentDescription(pc.barText + ". " + pc.name + (pc.hold ? ". Do not unplug." : ""));
    }

    /** Home's "On your PC" shelf (Library.render, at the end): the PC's offers of new games, each with Get it; hidden while there are none */
    static View shelf(Activity a) {
        LinearLayout box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        LinearLayout row = PUi.row(a);
        row.setGravity(Gravity.TOP);
        HorizontalScrollView strip = new HorizontalScrollView(a);
        strip.setHorizontalScrollBarEnabled(false);
        strip.setClipToPadding(false);
        strip.addView(row, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        TextView title = PUi.section(a, "On your PC");
        box.addView(title);
        PUi.add(box, strip, 8);
        String[] shown = {null};
        follow(box, () -> {
            PcLink.Pc pc = PcWatch.now();
            StringBuilder sig = new StringBuilder();
            if (pc != null) for (PcLink.Offer o : pc.offers) if (o.kind.equals("new")) sig.append(o.titleId).append(o.name).append(o.bytes).append(waits(o, COPY)).append('\n');
            box.setVisibility(sig.length() == 0 ? View.GONE : View.VISIBLE);
            if (!sig.toString().equals(shown[0])) {   // the same offers: the cards and their focus stay, only their progress moves
                shown[0] = sig.toString();
                View had = row.findFocus();   // Get it pressed with a controller: the focus goes on to the same card, not back to the top of Home
                int at = -1;
                for (int i = 0; i < row.getChildCount(); i++) if (inside(had, row.getChildAt(i))) at = i;
                row.removeAllViews();
                if (pc != null) for (PcLink.Offer o : pc.offers) if (o.kind.equals("new")) row.addView(offer(a, o), offerParams(a, row.getChildCount() > 0));
                if (at >= 0 && row.getChildCount() > 0) row.getChildAt(Math.min(at, row.getChildCount() - 1)).requestFocus();
            }
            if (pc != null) for (PcLink.Offer o : pc.offers) if (o.kind.equals("new")) progress(row.findViewWithTag("progress " + o.titleId), o.progress);
        });
        return box;
    }

    private static boolean inside(View v, View group) {
        for (; v != null; v = v.getParent() instanceof View ? (View) v.getParent() : null) if (v == group) return true;
        return false;
    }

    /** Get it was tapped on this game, or the PC already builds or copies it */
    private static boolean waits(PcLink.Offer o, String want) { return o.progress != null || PcWatch.asked(o.titleId, want); }

    /** The progress line under "The PC is getting it ready": hidden until the PC says how far it is */
    private static ProgressBar progressLine(Context c, String titleId) {
        ProgressBar p = PUi.progress(c);
        p.setMax(1000);
        p.setTag("progress " + titleId);
        p.setVisibility(View.GONE);
        return p;
    }

    private static void progress(ProgressBar p, Double f) {
        if (p == null) return;
        p.setVisibility(f == null ? View.GONE : View.VISIBLE);
        if (f != null) p.setProgress((int) Math.round(f * 1000));
    }

    private static LinearLayout.LayoutParams offerParams(Context c, boolean gap) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(PUi.dp(c, 168), ViewGroup.LayoutParams.WRAP_CONTENT);
        if (gap) lp.leftMargin = PUi.dp(c, PUi.GAP);
        return lp;
    }

    /** One offer: the game's letter tile (the PC has its cover, this device does not yet), its name, its size, and Get it or what the PC does now */
    private static View offer(Activity a, PcLink.Offer o) {
        LinearLayout card = PUi.card(a);
        card.setPadding(PUi.dp(a, 14), PUi.dp(a, 14), PUi.dp(a, 14), PUi.dp(a, 14));
        card.addView(PUi.tile(a, o.name, 64));
        TextView name = PUi.body(a, o.name);
        name.setMaxLines(2);
        PUi.add(card, name, 10);
        PUi.add(card, PUi.small(a, o.bytes > 0 ? Formatter.formatShortFileSize(a, o.bytes) : o.version != null ? "Version " + o.version : ""), 2);
        if (waits(o, COPY)) {
            PUi.add(card, PUi.small(a, "The PC is getting it ready"), 10);
            PUi.add(card, progressLine(a, o.titleId), 8);
            card.setFocusable(true);   // no button now: the controller's focus can still rest on the card
            card.setContentDescription(o.name + ". The PC is getting it ready");
        } else {
            Button get = PUi.button(a, "Get it", PUi.Kind.TONAL, Haptics.on(Haptics.Word.CLICK, v -> PcWatch.request(a, o.titleId, COPY)));
            get.setContentDescription("Get " + o.name + " from the PC");
            PUi.add(card, get, 10);
        }
        return card;
    }

    /** A game page's Get the update from the PC (GamePage, under Play): only while the PC offers an update of this game */
    static View updateButton(Activity a, String titleId) {
        LinearLayout box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        Button b = PUi.button(a, "Get the update from the PC", PUi.Kind.TONAL, Haptics.on(Haptics.Word.CLICK, v -> PcWatch.request(a, titleId, UPDATE)));
        b.setSingleLine(false);   // the game's panel on a wide page is narrow: two lines, not a cut-off label
        b.setMaxLines(2);
        box.addView(b, PUi.fill());
        TextView line = PUi.small(a, "");
        PUi.add(box, line, 6);
        ProgressBar bar = progressLine(a, titleId);
        PUi.add(box, bar, 8);
        follow(box, () -> {
            PcLink.Pc pc = PcWatch.now();
            PcLink.Offer o = pc == null ? null : pc.offer(titleId, UPDATE);
            box.setVisibility(o == null ? View.GONE : View.VISIBLE);
            if (o == null) return;
            boolean asked = waits(o, UPDATE);
            b.setEnabled(!asked);
            String what = (o.version != null ? "Version " + o.version : "An update") + (o.bytes > 0 ? ", " + Formatter.formatShortFileSize(a, o.bytes) : "");
            line.setText(asked ? "The PC is getting it ready" : what + " on " + pc.name);
            progress(bar, o.progress);
        });
        return box;
    }

    /** Settings › Library › Ignore PCs: its value, the last PC whose file counted and when ("Last PC: DESKTOP-4F2K, today 14:02") */
    static String lastLine(Context c) {
        Object[] last = PcWatch.last(c);
        if (last == null) return "No PC has connected yet";
        long at = (Long) last[1];
        String when = DateUtils.isToday(at) ? "today " + DateUtils.formatDateTime(c, at, DateUtils.FORMAT_SHOW_TIME)
                : DateUtils.formatDateTime(c, at, DateUtils.FORMAT_SHOW_DATE | DateUtils.FORMAT_SHOW_TIME | DateUtils.FORMAT_ABBREV_MONTH);
        return "Last PC: " + last[0] + ", " + when;
    }
}
