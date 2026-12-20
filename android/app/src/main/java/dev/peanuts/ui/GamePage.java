package dev.peanuts.ui;

import android.app.Activity;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Outline;
import android.view.FocusFinder;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewOutlineProvider;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import dev.nxnative.android.R;

/**
 * A game's page in areas: the game at the left (its cover, name, version,
 * publisher, play time, its build kit's What's new and Play), its areas at the right (GameAreas: Graphics, Mods &amp; Cheats, Saves, Game options, Controls, Companion, Files,
 * Help, Advanced) as tiles that say what is set, and an area's rows in their place once it is opened. Upstream's GameSettings and MainActivity.gameTab
 * build every row as before (dev.nxnative.android.GamePagePort takes them off their tabs); this lays them out, gives each its Peanuts icon, and keeps
 * the rows' own listeners, dialogs and values.
 * <ul>
 * <li>The page opens on the tiles. A (or a tap) opens an area at the right, the game stays at the left; L1 / R1 step to the area before or after
 *     it; B goes back to the tiles, on the tile of the area it came from, and from the tiles to Home. Y plays, except in Mods &amp; Cheats, whose
 *     rows keep Y for their details. Settings › Users opens the page in Saves (GamePagePort.at).</li>
 * <li>Mods &amp; Cheats is the page of Mods &amp; Cheats (dev.peanuts.mods.CheatsPage) inside the area; Saves has the user cards of #422.</li>
 * <li>On a device with a second screen, that screen explains what the focus is on (BottomScreen.explain, as Settings does): the game and what is set
 *     in each area, an area and its rows with their values, Play, or a row with what it does (GameHelp), its value now and, for a switch, Off | On to
 *     flip it by touch. While a controller is connected, the keys for it are at the bottom.</li>
 * </ul>
 * A window 600 dp wide or more (the Thor's top screen, a tablet, a phone on its side) has the game in a panel at the left of the page; a narrower one
 * (a phone) has it at the top of the tiles (cover, name, facts, Play across the width) and each area as a page of its own, with Back to the tiles.
 */
public final class GamePage {
    private GamePage() {}

    public static final String SAVES_AREA = GameAreas.SAVES;
    static final int WIDE_DP = 600, PANEL_DP = 210, GAP_DP = 18;

    /** What GamePagePort hands over: the game, its harvested tabs, and what the page does */
    public static final class Facts {
        public String titleId, name, gameDir, packDir, missing, savesLine;
        public Runnable again, close, top, play;
        public boolean edition, built;
        public Boolean recommended;   // null: no recommendation for this device
        public LinearLayout performance, saves, storage;   // upstream's page with every section, its Saves and Storage tabs (when their area shows)
        public java.util.function.Consumer<Meta> meta;
        /** The game's build (its Build area and, for a game without a build, the page's yellow button); scanned: a game without a build, not in upstream's
         *  list: its page has Build, Files and Help only */
        public GameSheet sheet;
        public boolean scanned;
    }

    /** The game's icon, version and publisher, once read (any may be null) */
    public interface Meta { void meta(Bitmap icon, String version, String publisher); }

    private static String area;        // the area that shows, null: the tiles
    private static String areaFor;     // the title its area is kept for
    private static String pending;     // the area the page opens at (Settings › Users: Saves)
    private static String cameFrom;    // Back from this area: its tile takes the focus
    private static boolean entering;   // another area (or the tiles) shows: it enters, and the focus starts at its top
    private static Activity owner;
    private static Facts facts;

    /** The page's own "make it again", for a result that comes back after a picker (GamePictures); null while no game page shows */
    static Runnable again() { Facts f = facts; return f == null ? null : f.again; }
    private static LinearLayout pane;  // the right side (the page's column)
    private static View play, paneLast, panelView, modsBody, buildBody;
    private static String playLabel = "Play";   // what Y does on the page: Play, or a game without a build's Build / Add to queue / Add keys
    private static Got got;
    private static Object explained;   // what the second screen explains now (a row, an area's key, "play", "game")
    private static final android.os.Handler UI = new android.os.Handler(android.os.Looper.getMainLooper());
    private static final List<String> shown = new ArrayList<>();
    private static final Map<String, TextView> tileLines = new HashMap<>();   // the tiles' lines, for the ones that change while the page shows (Companion)
    private static View shaderView;    // the optional shader update's line (shaderLine), null when there is none
    private static CharSequence shaderWords;   // its card's words, for its sheet and the second screen
    private static View newsView;      // the build kit's What's new line (newsLine), null when the build has the newest kit or there is no history
    private static List<dev.peanuts.build.KitNotes.Version> news;   // that history, newest first, of the game newsFor
    private static String newsFor, newsKit;   // newsKit: the version of the game's kit this app builds with (Kits.version)
    private static final Presses playPress = new Presses();   // Y's presses the page saw (playKey): the panel's and the pane's, a press on one may come up on the other

    // ---- Hooks ----

    /** Whether this window gets the page in areas (GamePagePort.build): every window, the game at the left (wide) or at the top of the tiles */
    public static boolean used(Context c) { return true; }

    /** The game in a panel at the left of the page (else at the top of the tiles, each area a page of its own) */
    static boolean wide(Context c) { return c.getResources().getConfiguration().screenWidthDp >= WIDE_DP; }

    /** The area the page shows for this title (or opens at next), null: the tiles */
    public static String area(String titleId) {
        if (pending != null) return pending;
        return titleId.equals(areaFor) ? area : null;
    }

    /** Whether the page needs upstream's Storage tab now (its rows are in Files and Help, and its Prepare rows in Build) */
    public static boolean storageWanted(String area) { return GameAreas.FILES.equals(area) || GameAreas.HELP.equals(area) || GameAreas.BUILD.equals(area); }   // Build: upstream's Prepare rows

    /** GameSettings.openOn (GamePagePort.at): the page opens at this area (null: the tiles) */
    public static void openAt(String key) { pending = key; }

    /** L1 / R1 (GamePagePort.step): the area before or after; false on the tiles; null when this page does not show */
    public static Boolean step(String titleId, int delta) {
        if (pane == null || !pane.isAttachedToWindow() || !titleId.equals(areaFor)) return null;
        if (area == null) return false;
        String next = GameAreas.step(shown, area, delta);
        if (next.equals(area)) return false;
        leaveArea(next);
        area = next;
        entering = true;
        return true;
    }

    /** MainActivity.onBackPressed (through SettingsPage.onBack): an area goes back to the tiles; true when it did */
    public static boolean onBack(Activity a) {
        if (a != owner || pane == null || !pane.isAttachedToWindow() || area == null || facts == null) return false;
        if (GameAreas.AMIIBO.equals(area) && dev.peanuts.amiibo.AmiiboPage.back()) return true;   // an amiibo's page, or a search: back to the pictures
        cameFrom = area;
        leaveArea(null);
        area = null;
        entering = true;
        facts.top.run();
        return true;
    }

    /** Home or Settings shows (BottomScreen.home, SettingsPage.lay): a game's page opens on its tiles again */
    public static void left() {
        leaveArea(null);
        area = null;
        areaFor = null;
        cameFrom = null;
        pane = null;
        play = null;
        paneLast = null;
    }

    private static void leaveArea(String next) {
        if (GameAreas.MODS.equals(area) && !GameAreas.MODS.equals(next)) dev.peanuts.mods.CheatsPage.leaveArea();
        if (GameAreas.AMIIBO.equals(area) && !GameAreas.AMIIBO.equals(next)) dev.peanuts.amiibo.AmiiboPage.leave();
    }

    // ---- The page ----

    /** GamePagePort.build: the page into content (upstream's scrolling column), the game at the left of it */
    public static void lay(Activity a, LinearLayout content, Facts f) {
        owner = a;
        facts = f;
        if (!f.titleId.equals(areaFor)) { areaFor = f.titleId; area = null; cameFrom = null; }
        if (pending != null) { area = pending; pending = null; entering = true; }
        tileLines.clear();
        modsBody = null;
        buildBody = null;
        panelView = null;
        explained = null;
        shaderView = null;
        shaderWords = null;
        newsView = null;
        if (!f.titleId.equals(newsFor)) { newsFor = f.titleId; news = dev.peanuts.build.Kits.history(a, f.titleId); newsKit = dev.peanuts.build.Kits.version(a, f.titleId); }   // read once a game, not at every area
        Got got = new Got(a, f);
        GamePage.got = got;
        shown.clear();
        for (GameAreas.Area ar : GameAreas.ALL) if (got.has(ar.key)) shown.add(ar.key);
        if (area != null && !shown.contains(area)) area = null;
        if (!GameAreas.MODS.equals(area)) dev.peanuts.mods.CheatsPage.leaveArea();
        content.removeAllViews();
        Pane p = new Pane(a);
        p.setOrientation(LinearLayout.VERTICAL);
        content.addView(p, PUi.fill());
        pane = p;
        paneLast = null;
        boolean wide = wide(a);
        play = null;
        if (wide) panel(a, content, f);
        if (area == null) {
            if (!wide) phoneTop(a, p, f);
            hub(a, p, got, f, wide);
        } else areaPage(a, p, got, f, area, wide);
        watchFocus(a);
        boolean enter = entering;
        entering = false;
        if (enter) Motion.enterPage(p, area == null ? 0 : 1);
        String from = cameFrom;
        cameFrom = null;
        if (!content.isInTouchMode() && (enter || from != null)) p.post(() -> {   // a controller: the tile it came back from, or the area's first row
            View t = from != null ? tileOf(p, from) : null;
            if (t == null && area == null) t = tileOf(p, shown.isEmpty() ? "" : shown.get(0));
            if (t == null) t = SettingsPage.firstClickable(p.getChildCount() > 1 ? p.getChildAt(1) : p);
            if (t == null) t = SettingsPage.firstClickable(p);
            if (t != null) t.requestFocus();
        });
        else if (!content.isInTouchMode() && area == null && a.getCurrentFocus() == null) p.post(() -> {   // the page opened: its first tile
            if (a.getCurrentFocus() != null && a.getCurrentFocus().isAttachedToWindow()) return;
            View t = tileOf(p, shown.isEmpty() ? "" : shown.get(0));
            if (t != null) t.requestFocus();
        });
        explainRows(got);
        p.post(() -> { if (pane == p && p.isAttachedToWindow() && (a.getCurrentFocus() == null || !isIn(a.getCurrentFocus(), p) && !isIn(a.getCurrentFocus(), panelView))) explainNothing(); });   // the focus on the page explains itself (watchFocus)
        dev.peanuts.ctl.Ctl.screen();
    }

    // ---- A phone: the game at the top of the tiles ----

    /** Back, then the cover with the name, the facts and the play time beside it, then Play across the width (the canvas' phone board) */
    private static void phoneTop(Activity a, LinearLayout p, Facts f) {
        LinearLayout bar = PUi.row(a);
        bar.setMinimumHeight(PUi.dp(a, 48));
        bar.addView(PUi.back(a, v -> backKey(a)));
        p.addView(bar);
        LinearLayout head = PUi.row(a);
        head.setGravity(Gravity.CENTER_VERTICAL);
        ImageView cover = coverView(a);
        head.addView(cover, new LinearLayout.LayoutParams(PUi.dp(a, 112), PUi.dp(a, 112)));
        LinearLayout col = new LinearLayout(a);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(PUi.dp(a, 14), 0, 0, 0);
        TextView name = PUi.text(a, f.name, 20, R.color.bn_text, 800);
        name.setMaxLines(3);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        name.setAccessibilityHeading(true);
        col.addView(name);
        LinearLayout facts = PUi.row(a);
        TextView version = chip(a), publisher = chip(a);
        facts.addView(version, PUi.wrap());
        LinearLayout.LayoutParams pl = PUi.wrap();
        pl.setMarginStart(PUi.dp(a, 6));
        facts.addView(publisher, pl);
        facts.setVisibility(View.GONE);
        PUi.add(col, facts, 6);
        if (f.edition) {
            TextView ed = PUi.chip(a, "Switch 2 Edition");
            ed.setSingleLine(true);
            PUi.add(col, ed, 6, PUi.wrap());
        }
        View unsigned = unsignedChip(a, f);
        if (unsigned != null) PUi.add(col, unsigned, 6, PUi.wrap());
        CharSequence played = dev.peanuts.launch.PlayTime.line(a, f.titleId);
        if (played != null) PUi.add(col, PUi.small(a, played), 6);
        head.addView(col, PUi.weight());
        PUi.add(p, head, 8);
        View whatsNew = newsLine(a, f);
        if (whatsNew != null) PUi.add(p, whatsNew, 12);
        View pb = f.play == null ? primaryButton(a, f) : null;
        if (f.play != null) {
            Button b = playButton(a, f);
            PUi.add(p, b, 14, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(a, 48)));
            play = b;
        } else if (pb != null) {
            PUi.add(p, pb, 14);
        } else if (f.missing != null) {
            PUi.add(p, PUi.small(a, f.missing), 12);
        }
        if (got != null && got.shader != null) PUi.add(p, shaderLine(a, got.shader), 10);   // the optional shader update: one line under Play
        PUi.add(p, PcBar.updateButton(a, f.titleId), 10);   // an update the connected PC has for this game
        cover(a, f, cover, version, publisher, facts);
    }

    /**
     * The yellow button of a game without a build (its Build area's primary: Build, Add to queue with its place, or the setup step first), with the line under
     * it; null when the page has none (a built game's is Play; a game that builds now has its progress in the area). Y presses it, as Y plays a built game
     */
    private static View primaryButton(Activity a, Facts f) {
        GameSheet.Primary pr = f.sheet == null ? null : f.sheet.primary();
        if (pr == null) return null;
        LinearLayout box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        Button b = PUi.button(a, pr.label, PUi.Kind.PRIMARY, Feel.heavy(v -> pr.run.run()));
        b.setCompoundDrawablesRelativeWithIntrinsicBounds(PUi.icon(a, pr.icon, R.color.bn_on_banana), null, null, null);
        b.setCompoundDrawablePadding(PUi.dp(a, 4));
        b.setGravity(Gravity.CENTER);
        b.setEnabled(pr.enabled);
        box.addView(b, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(a, 48)));
        if (pr.line != null && !pr.line.isEmpty()) {
            TextView l = PUi.small(a, pr.line);
            l.setGravity(Gravity.CENTER);
            l.setMaxLines(3);
            PUi.add(box, l, 6);
        }
        play = b;
        playLabel = pr.label;
        return box;
    }

    private static Button playButton(Activity a, Facts f) {
        playLabel = "Play";
        Button b = PUi.button(a, "Play", PUi.Kind.PRIMARY, Feel.launch(v -> { dev.peanuts.local.LocalStart.clear(a); f.play.run(); }));   // a plain start: no Local start armed
        b.setCompoundDrawablesRelativeWithIntrinsicBounds(PUi.icon(a, R.drawable.ic_play, R.color.bn_on_banana), null, null, null);
        b.setCompoundDrawablePadding(PUi.dp(a, 4));
        b.setGravity(Gravity.CENTER);
        return b;
    }

    /** The page's cover carries this tag: Home's cover flies into it when the page opens (FlipCovers.toPage) */
    static final String COVER_TAG = "peanuts.gamecover";

    /** The cover's view: rounded, the tint until the icon is read */
    private static ImageView coverView(Context a) {
        ImageView cover = new ImageView(a);
        cover.setTag(COVER_TAG);
        cover.setScaleType(ImageView.ScaleType.CENTER_CROP);
        float coverR = ThemeParts.radius(a, ThemeParts.Part.COVER, PUi.dp(a, 16));
        cover.setBackground(PUi.round(PUi.col(a, R.color.bn_tint), coverR, 0, 0));
        cover.setForeground(ThemeParts.coverRim(a, PUi.dp(a, 16)));   // a theme of parts: the light round the cover (none as built)
        cover.setOutlineProvider(new ViewOutlineProvider() {
            @Override public void getOutline(View v, Outline o) { o.setRoundRect(0, 0, v.getWidth(), v.getHeight(), coverR); }
        });
        cover.setClipToOutline(true);
        cover.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        return cover;
    }

    // ---- The game at the left ----

    /** The game's panel beside upstream's scrolling column, in its gutter (as Settings' sidebar): Back, cover, name, facts, play time and Play */
    private static void panel(Activity a, LinearLayout content, Facts f) {
        if (!(content.getParent() instanceof ScrollView) || !(content.getParent().getParent() instanceof FrameLayout)) return;
        ScrollView scroll = (ScrollView) content.getParent();
        FrameLayout frame = (FrameLayout) scroll.getParent();
        int at = frame.indexOfChild(scroll);
        View scrim = at + 1 < frame.getChildCount() ? frame.getChildAt(at + 1) : null;   // Ui.page's scrim under the status bar, above both
        Panel side = new Panel(a);
        side.setOrientation(LinearLayout.VERTICAL);
        panelView = side;
        ImageView back = PUi.back(a, v -> backKey(a));
        side.addView(back, new LinearLayout.LayoutParams(PUi.dp(a, 40), PUi.dp(a, 40)));
        ImageView cover = coverView(a);
        side.cover = cover;
        LinearLayout.LayoutParams cp = new LinearLayout.LayoutParams(PUi.dp(a, 140), PUi.dp(a, 140));
        cp.topMargin = PUi.dp(a, 10);
        side.addView(cover, cp);
        TextView name = PUi.text(a, f.name, 18, R.color.bn_text, 800);
        name.setMaxLines(3);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        name.setAccessibilityHeading(true);
        PUi.add(side, name, 10);
        LinearLayout facts = PUi.row(a);
        TextView version = chip(a), publisher = chip(a);
        facts.addView(version, PUi.wrap());
        LinearLayout.LayoutParams pl = PUi.wrap();
        pl.setMarginStart(PUi.dp(a, 6));
        facts.addView(publisher, pl);
        PUi.add(side, facts, 6);
        facts.setVisibility(View.GONE);
        if (f.edition) {
            TextView ed = PUi.chip(a, "Switch 2 Edition");
            ed.setSingleLine(true);
            PUi.add(side, ed, 6, PUi.wrap());
        }
        View unsigned = unsignedChip(a, f);
        if (unsigned != null) PUi.add(side, unsigned, 6, PUi.wrap());
        CharSequence played = dev.peanuts.launch.PlayTime.line(a, f.titleId);
        if (played != null) {
            TextView pt = PUi.small(a, played);
            pt.setMaxLines(2);
            PUi.add(side, pt, 6);
        }
        View whatsNew = newsLine(a, f);
        if (whatsNew != null) PUi.add(side, whatsNew, 10);
        if (got != null && got.shader != null) PUi.add(side, shaderLine(a, got.shader), 12);   // the optional shader update: one line, not a card over the tiles
        PUi.add(side, PcBar.updateButton(a, f.titleId), 12);   // an update the connected PC has for this game
        side.addView(new View(a), new LinearLayout.LayoutParams(1, 0, 1));
        View pb = f.play == null ? primaryButton(a, f) : null;
        if (f.play != null) {
            Button b = playButton(a, f);
            LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(a, 48));
            bp.topMargin = PUi.dp(a, 12);
            side.addView(b, bp);
            play = b;
        } else if (pb != null) {
            LinearLayout.LayoutParams bp = PUi.fill();
            bp.topMargin = PUi.dp(a, 12);
            side.addView(pb, bp);
        } else if (f.missing != null) {
            TextView m = PUi.small(a, f.missing);
            m.setMaxLines(6);
            PUi.add(side, m, 12);
        }
        cover(a, f, cover, version, publisher, facts);
        FrameLayout.LayoutParams sp = new FrameLayout.LayoutParams(PUi.dp(a, PANEL_DP), ViewGroup.LayoutParams.MATCH_PARENT);
        frame.addView(side, at + 1, sp);
        scroll.setOnApplyWindowInsetsListener((v, in) -> {   // Ui.page's gutter and width (its game page's: 1040 dp), the game in its left part
            Insets i = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            int w = a.getResources().getDisplayMetrics().widthPixels;
            int gutter = PUi.dp(a, a.getResources().getConfiguration().screenWidthDp < 360 ? 16 : 20);
            int edge = Math.max(gutter, (w - i.left - i.right - PUi.dp(a, 1040)) / 2);
            v.setPadding(edge + i.left + PUi.dp(a, PANEL_DP + GAP_DP), i.top + PUi.dp(a, 8), edge + i.right, i.bottom + PUi.dp(a, 24));
            side.setPadding(0, i.top + PUi.dp(a, 8), 0, i.bottom + PUi.dp(a, 16));
            if (sp.leftMargin != edge + i.left) { sp.leftMargin = edge + i.left; side.setLayoutParams(sp); }
            if (scrim != null && scrim.getLayoutParams() != null && scrim.getLayoutParams().height != i.top) { scrim.getLayoutParams().height = i.top; scrim.requestLayout(); }
            return in;
        });
        frame.requestApplyInsets();
    }

    /**
     * A phone's Build area: the page's yellow button in a bar at the bottom, where the thumb is (as Home's dock), over the page's end; the page scrolls under it
     * with room for it. Gone when the area has no button (a game that builds now, a built game)
     */
    private static void dock(Activity a, LinearLayout pane, Facts f) {
        if (f.play != null || f.sheet == null || f.sheet.primary() == null) return;
        LinearLayout content = pane.getParent() instanceof LinearLayout ? (LinearLayout) pane.getParent() : null;
        if (content == null || !(content.getParent() instanceof ScrollView) || !(content.getParent().getParent() instanceof FrameLayout)) return;
        ScrollView scroll = (ScrollView) content.getParent();
        FrameLayout frame = (FrameLayout) scroll.getParent();
        View pb = primaryButton(a, f);
        if (pb == null) return;
        LinearLayout bar = new LinearLayout(a);
        bar.setOrientation(LinearLayout.VERTICAL);
        int p16 = PUi.dp(a, 16);
        bar.setPadding(p16, PUi.dp(a, 10), p16, PUi.dp(a, 14));
        bar.setBackground(ThemeParts.surface(a, ThemeParts.Part.TOPBAR, PUi.col(a, R.color.bn_bg), 0, 0, 0));
        bar.setElevation(PUi.dp(a, 6));
        bar.addView(pb, PUi.fill());
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
        frame.addView(bar, lp);
        View.OnAttachStateChangeListener gone = new View.OnAttachStateChangeListener() {   // the page drawn again (another area, Back): the bar goes with it
            @Override public void onViewAttachedToWindow(View v) {}
            @Override public void onViewDetachedFromWindow(View v) { if (bar.getParent() == frame) frame.removeView(bar); }
        };
        pane.addOnAttachStateChangeListener(gone);
        bar.setOnApplyWindowInsetsListener((v, in) -> {   // above the system's own bar at the bottom
            Insets i = in.getInsets(WindowInsets.Type.systemBars());
            v.setPadding(p16, PUi.dp(a, 10), p16, PUi.dp(a, 14) + i.bottom);
            return in;
        });
        bar.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {   // the page's end scrolls out from under it
            int h = b - t;
            if (content.getPaddingBottom() < h) content.setPadding(content.getPaddingLeft(), content.getPaddingTop(), content.getPaddingRight(), h + PUi.dp(a, 12));
        });
        frame.requestApplyInsets();
    }

    /** The game's Unsigned kit mark (dev.peanuts.build.Kits.mark), or that its pack needs a signed kit now that unsigned kits are off; null for every other game */
    private static TextView unsignedChip(Context c, Facts f) {
        String m = dev.peanuts.build.Kits.mark(c, f.titleId, f.packDir == null ? null : new java.io.File(f.packDir));
        if (m == null) return null;
        TextView t = PUi.chip(c, m);
        t.setSingleLine(true);
        t.setContentDescription(m.equals(dev.peanuts.build.Kits.MARK) ? "Unsigned build kit, not checked by the project" : "Built with an unsigned build kit: needs a signed kit");
        return t;
    }

    private static TextView chip(Context c) {
        TextView t = PUi.chip(c, "");
        t.setSingleLine(true);
        t.setEllipsize(android.text.TextUtils.TruncateAt.END);
        t.setVisibility(View.GONE);
        return t;
    }

    /** The cover: the library's copy of the game's icon (files/icons), else the one in its files; the version and publisher once read */
    private static void cover(Activity a, Facts f, ImageView cover, TextView version, TextView publisher, View facts) {
        File kept = new File(dev.peanuts.PeanutsPrefs.iconsDir(a), f.titleId.toUpperCase(java.util.Locale.ROOT) + ".png");
        new Thread(() -> {
            Bitmap b = kept.isFile() ? BitmapFactory.decodeFile(kept.getPath()) : null;
            if (b != null) a.runOnUiThread(() -> { if (cover.getDrawable() == null) cover.setImageBitmap(b); });
        }, "peanuts-game-cover").start();
        if (f.meta == null) return;
        boolean chosen = GamePictures.ownCover(a, f.titleId);   // the player's cover (Game options › Pictures) wins over the game's own, whichever is read first
        f.meta.accept((icon, v, p) -> a.runOnUiThread(() -> {
            if (icon != null && !chosen && cover.getDrawable() == null) cover.setImageBitmap(icon);
            boolean any = false;
            if (v != null && !v.isEmpty()) { version.setText(v); version.setVisibility(View.VISIBLE); any = true; }
            if (p != null && !p.isEmpty()) { publisher.setText(p); publisher.setVisibility(View.VISIBLE); any = true; }
            facts.setVisibility(any ? View.VISIBLE : View.GONE);
        }));
    }

    @SuppressWarnings("deprecation")   // MainActivity's own Back (onBackPressed): an area to the tiles, the tiles to Home
    private static void backKey(Activity a) { a.onBackPressed(); }

    /**
     * The game's panel: its cover takes the height Back, the name, the facts and Play leave (square, at most as wide as the panel). Right goes into the
     * page (where the focus was last, else its first item); up and down stay in the panel. Y plays
     */
    private static final class Panel extends LinearLayout {
        ImageView cover;
        Panel(Context c) { super(c); }

        @Override protected void onMeasure(int w, int h) {
            super.onMeasure(w, h);
            if (cover == null || MeasureSpec.getMode(h) == MeasureSpec.UNSPECIFIED) return;
            int others = getPaddingTop() + getPaddingBottom();
            for (int i = 0; i < getChildCount(); i++) {
                View c = getChildAt(i);
                if (c == cover || c.getVisibility() == GONE) continue;
                LayoutParams lp = (LayoutParams) c.getLayoutParams();
                others += lp.weight > 0 ? 0 : c.getMeasuredHeight() + lp.topMargin + lp.bottomMargin;
            }
            LayoutParams cp = (LayoutParams) cover.getLayoutParams();
            others += cp.topMargin + cp.bottomMargin;
            int side = Math.max(PUi.dp(getContext(), 56), Math.min(MeasureSpec.getSize(w) - getPaddingLeft() - getPaddingRight(), MeasureSpec.getSize(h) - others));
            if (cp.width != side) { cp.width = side; cp.height = side; super.onMeasure(w, h); }
        }

        @Override public View focusSearch(View focused, int dir) {
            View next = super.focusSearch(focused, dir);
            if (focused == null || !isIn(focused, this)) return next;
            if (dir == FOCUS_RIGHT) { View t = paneTarget(); if (t != null) return t; }
            if ((dir == FOCUS_UP || dir == FOCUS_DOWN) && next != null && !isIn(next, this)) return focused;
            return next;
        }

        @Override public boolean dispatchKeyEvent(KeyEvent e) { return playKey(e) || super.dispatchKeyEvent(e); }
    }

    /** The page's right side: up and down stay in it, left from its left edge goes to Play (else Back). Y plays (not in Mods &amp; Cheats) */
    private static final class Pane extends LinearLayout {
        Pane(Context c) { super(c); }

        @Override public View focusSearch(View focused, int dir) {
            View next = super.focusSearch(focused, dir);
            if (focused == null || !isIn(focused, this)) return next;
            if (next != null && isIn(next, this)) return next;
            if (dir == FOCUS_LEFT) {
                if (play != null && play.isShown()) return play;
                return next;
            }
            if (dir == FOCUS_UP || dir == FOCUS_DOWN) {
                View in = FocusFinder.getInstance().findNextFocus(this, focused, dir);
                return in != null ? in : focused;
            }
            return next;
        }

        @Override public boolean dispatchKeyEvent(KeyEvent e) { return playKey(e) || super.dispatchKeyEvent(e); }
    }

    /**
     * Y plays (its press and its release are taken; Play runs on the release of a press the page saw: Home opens the page at Y's press, and that press's
     * release is not a Play, issue #599); in Mods &amp; Cheats Y stays its rows' (their details)
     */
    private static boolean playKey(KeyEvent e) {
        if (e.getKeyCode() != KeyEvent.KEYCODE_BUTTON_Y || GameAreas.MODS.equals(area) || play == null || !play.isShown()) return false;
        if (playPress.released(e.getKeyCode(), e.getAction(), e.getRepeatCount(), e.getDownTime(), e.getFlags())) play.performClick();
        return true;
    }

    private static View paneTarget() {
        LinearLayout p = pane;
        if (p == null || !p.isShown()) return null;
        if (paneLast != null && paneLast.isAttachedToWindow() && paneLast.isShown() && isIn(paneLast, p)) return paneLast;
        View t = area == null ? tileOf(p, shown.isEmpty() ? "" : shown.get(0)) : null;
        if (t == null) t = SettingsPage.firstClickable(p.getChildCount() > 1 ? p.getChildAt(1) : p);
        return t != null ? t : SettingsPage.firstClickable(p);
    }

    private static Activity focusWatched;

    private static void watchFocus(Activity a) {
        if (focusWatched == a) return;
        focusWatched = a;
        a.getWindow().getDecorView().getViewTreeObserver().addOnGlobalFocusChangeListener((was, now) -> {
            LinearLayout p = pane;
            if (now != null && p != null && isIn(now, p)) paneLast = now;
            if (now != null) explain(now);
            // the row the focus was on went (an area's rows drawn again, the Companion's once its catalog is read): the page's scroll took it, the area gets it back
            if (now instanceof ScrollView && p != null && p.isAttachedToWindow() && p.getParent() != null && p.getParent().getParent() == now && !now.isInTouchMode())
                p.post(() -> { View t = paneTarget(); if (t != null && t.isShown()) t.requestFocus(); });
        });
    }

    static boolean isIn(View v, View group) {
        for (View x = v; x != null; x = x.getParent() instanceof View ? (View) x.getParent() : null) if (x == group) return true;
        return false;
    }

    /** A controller is connected (the face buttons it names; touch shows none) */
    static boolean controller() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            if (d != null && !d.isVirtual() && (d.getSources() & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD) return true;
        }
        return false;
    }

    // ---- The optional shader update: one line, its words in a sheet ----

    /**
     * Upstream's optional shader update (GameSettings.shaderUpdateCard: its heading, its words and Update shaders) as one line of the game's: in the
     * panel under the play time (wide), under Play on a phone. A or a tap opens the card's words in the app's sheet, with the card's own Update shaders;
     * the second screen explains it while it has the focus. The card's text stays upstream's
     */
    private static View shaderLine(Activity a, View card) {
        View update = null;   // upstream's Update shaders (Ui.Action: a row with its own click)
        CharSequence words = null;
        if (card instanceof ViewGroup) for (int i = 1; i < ((ViewGroup) card).getChildCount(); i++) {   // 0 is the heading
            View v = ((ViewGroup) card).getChildAt(i);
            if (v instanceof TextView && !(v instanceof Button)) { if (words == null) words = ((TextView) v).getText(); }
            else if (update == null && v.hasOnClickListeners()) update = v;
        }
        LinearLayout t = PUi.row(a);
        t.setGravity(Gravity.CENTER_VERTICAL);
        t.setMinimumHeight(PUi.dp(a, 52));
        t.setPadding(PUi.dp(a, 8), PUi.dp(a, 6), PUi.dp(a, 10), PUi.dp(a, 6));
        t.setBackground(ThemeParts.pressable(a, ThemeParts.Part.CARD, PUi.col(a, R.color.bn_card), PUi.dp(a, 14), PUi.col(a, R.color.bn_card_stroke), PUi.dp(a, 1)));
        t.addView(rowTile(a, "update"), new LinearLayout.LayoutParams(PUi.dp(a, 36), PUi.dp(a, 36)));
        LinearLayout col = new LinearLayout(a);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(PUi.dp(a, 10), 0, 0, 0);
        TextView name = PUi.text(a, "Shader update", 14, R.color.bn_text, 600);
        name.setSingleLine(true);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        col.addView(name);
        TextView line = PUi.text(a, "Optional", 12, R.color.bn_text_2, 400);
        line.setSingleLine(true);
        col.addView(line);
        t.addView(col, PUi.weight());
        t.setFocusable(true);
        t.setClickable(true);
        t.setContentDescription("Shader update available. Optional");
        View press = update;
        CharSequence said = words;
        t.setOnClickListener(Feel.row(v -> shaderSheet(a, said, press)));
        shaderView = t;
        shaderWords = words;
        return t;
    }

    // ---- The build kit's What's new: one line, every version in a sheet ----

    /**
     * The build kit's What's new as one line of the game's, under its facts (a phone: between them and Play): the newest version, its day and its first
     * sentence. A or a tap opens every version (KitsUi.history, the sheet the Build area's row opens); the second screen shows the three newest while it has
     * the focus. Only while the game's build is older than that version (KitNotes.news): none for a game that is not built or was built with it, and none
     * when the app has no history of the game's kit (an APK without baked kits, before a first fetch). Every version stays in the Build kit row's sheet
     */
    private static View newsLine(Activity a, Facts f) {
        dev.peanuts.build.KitNotes.Version v = dev.peanuts.build.KitNotes.news(news, inUse(f), newsKit);
        if (v == null) return null;
        String day = KitsUi.day(v.date), said = firstSentence(v);
        LinearLayout t = PUi.row(a);
        t.setGravity(Gravity.CENTER_VERTICAL);
        t.setMinimumHeight(PUi.dp(a, 52));
        t.setPadding(PUi.dp(a, 8), PUi.dp(a, 6), PUi.dp(a, 10), PUi.dp(a, 6));
        t.setBackground(PUi.ripple(a, PUi.round(PUi.col(a, R.color.bn_card), PUi.dp(a, 14), PUi.col(a, R.color.bn_card_stroke), PUi.dp(a, 1))));
        t.addView(rowTile(a, "history"), new LinearLayout.LayoutParams(PUi.dp(a, 36), PUi.dp(a, 36)));
        LinearLayout col = new LinearLayout(a);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(PUi.dp(a, 10), 0, 0, 0);
        TextView name = PUi.text(a, "What's new", 14, R.color.bn_text, 600);
        name.setSingleLine(true);
        col.addView(name);
        String when = v.version + (day == null ? "" : ", " + day);
        TextView line = PUi.text(a, said == null ? when : when + ": " + said, 12, R.color.bn_text_2, 400);
        line.setSingleLine(true);
        line.setEllipsize(android.text.TextUtils.TruncateAt.END);
        col.addView(line);
        t.addView(col, PUi.weight());
        t.setFocusable(true);
        t.setClickable(true);
        t.setContentDescription("What's new in the build kit. " + when + (said == null ? "" : ". " + said));
        t.setOnClickListener(Feel.row(x -> KitsUi.history(a, f.titleId, f.name, inUse(f))));
        newsView = t;
        return t;
    }

    /** A version's first sentence for players (where the kit comes from left out), null without one */
    private static String firstSentence(dev.peanuts.build.KitNotes.Version v) {
        for (dev.peanuts.build.KitNotes.Note n : v.notes) if (!n.kind.equals(dev.peanuts.build.KitNotes.ABOUT)) return n.text;
        return v.notes.isEmpty() ? null : v.notes.get(0).text;
    }

    /** The kit version the game's build was made with, "" when it keeps none */
    private static String inUse(Facts f) { return f.packDir == null ? "" : dev.peanuts.build.Kits.keptVersion(new File(f.packDir)); }

    /** The What's new line: the three newest versions, each with its day and first sentence */
    private static void explainNews() {
        Facts f = facts;
        List<dev.peanuts.build.KitNotes.Version> h = news;
        if (f == null || h == null) return;
        BottomScreen.Explain e = start("news", "history", "What's new", f.name + ", build kit", null);
        String used = inUse(f);
        e.rows = new ArrayList<>();
        for (int i = 0; i < h.size() && i < 3; i++) {
            dev.peanuts.build.KitNotes.Version v = h.get(i);
            String day = KitsUi.day(v.date), said = firstSentence(v);
            e.rows.add(new CharSequence[] {v.version + (day == null ? "" : ", " + day) + (v.version.equals(used) ? ", in use" : ""), said});
        }
        e.keys = keys(new String[] {"A", "All versions"}, playKeyIf(), new String[] {"B", area == null ? "Home" : "Back"});
        show(e);
    }

    /** The shader update's words in the app's sheet: Update shaders (the card's own button, so upstream's action) or Later */
    private static void shaderSheet(Activity a, CharSequence words, View update) {
        android.app.AlertDialog.Builder b = PUi.sheet(a, "Shader update available", PUi.body(a, words == null ? "" : words)).setNegativeButton("Later", null);
        if (update != null) b.setPositiveButton("Update shaders", (d, w) -> update.performClick());
        android.app.AlertDialog d = b.create();
        Feel.dialog(d);
        d.show();
    }

    // ---- The tiles ----

    private static void hub(Activity a, LinearLayout p, Got got, Facts f, boolean wide) {
        int right = Math.min(a.getResources().getConfiguration().screenWidthDp, 1040) - 40 - (wide ? PANEL_DP + GAP_DP : 0);   // the page's right side, in dp
        int cols = right >= 700 ? 3 : 2;
        boolean upright = !wide;   // a phone: icon over name over two lines
        List<View> tiles = new ArrayList<>();
        for (String key : shown) if (!key.equals(GameAreas.ADVANCED) && !key.equals(GameAreas.ONLINE)) tiles.add(tile(a, GameAreas.area(key), got.line(key), false, upright));
        View local = localTile(a, f, upright);   // Peanuts Local: after the areas, for a game with local wireless
        if (local != null) tiles.add(local);
        if (shown.contains(GameAreas.ONLINE)) tiles.add(tile(a, GameAreas.area(GameAreas.ONLINE), got.line(GameAreas.ONLINE), false, upright));   // Peanuts Online beside it (SPEC 3.4)
        LinearLayout row = null;
        int n = 0;
        for (View t : tiles) {
            if (n % cols == 0) { row = PUi.row(a); row.setBaselineAligned(false); PUi.add(p, row, n == 0 ? (wide ? 4 : 16) : 8); }
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
            if (n % cols > 0) lp.setMarginStart(PUi.dp(a, 8));
            row.addView(t, lp);
            n++;
        }
        int free = n % cols == 0 ? 0 : cols - n % cols;   // the last row's empty places
        if (free > 0 && shown.contains(GameAreas.ADVANCED)) {   // Advanced takes them, so no gap stays beside the last tiles; a full row only after a full row
            // width: the empty places' gaps as its base, their places as its weight, so the tiles beside it keep the width of the tiles above
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(PUi.dp(a, 8) * (free - 1), ViewGroup.LayoutParams.MATCH_PARENT, free);
            lp.setMarginStart(PUi.dp(a, 8));
            row.addView(tile(a, GameAreas.area(GameAreas.ADVANCED), got.line(GameAreas.ADVANCED), true, upright), lp);
            return;
        }
        for (int k = n % cols; row != null && k > 0 && k < cols; k++) {   // the last row's empty places keep the tiles' width
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
            lp.setMarginStart(PUi.dp(a, 8));
            row.addView(new android.widget.Space(a), lp);
        }
        if (shown.contains(GameAreas.ADVANCED)) PUi.add(p, tile(a, GameAreas.area(GameAreas.ADVANCED), got.line(GameAreas.ADVANCED), true, false), n == 0 ? 4 : 8);
    }

    /** An area's tile: its icon, its name and what is set in it; A or a tap opens the area */
    private static View tile(Activity a, GameAreas.Area ar, CharSequence line, boolean quiet, boolean upright) {
        LinearLayout t = upright ? new LinearLayout(a) : PUi.row(a);
        if (upright) t.setOrientation(LinearLayout.VERTICAL);
        t.setTag(new Tile(ar.key));
        t.setMinimumHeight(PUi.dp(a, upright ? 104 : quiet ? 48 : 60));
        int pad = PUi.dp(a, upright ? 12 : 10);
        t.setPadding(pad, PUi.dp(a, upright ? 12 : 8), pad, PUi.dp(a, upright ? 12 : 8));
        t.setBackground(ThemeParts.pressable(a, ThemeParts.Part.CARD, quiet ? Color.TRANSPARENT : PUi.col(a, R.color.bn_card), PUi.dp(a, 16), PUi.col(a, R.color.bn_card_stroke), PUi.dp(a, 1)));
        TextView ic = rowTile(a, ar.icon);
        t.addView(ic, new LinearLayout.LayoutParams(PUi.dp(a, 36), PUi.dp(a, 36)));
        LinearLayout col = new LinearLayout(a);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(upright ? 0 : PUi.dp(a, 12), upright ? PUi.dp(a, 8) : 0, PUi.dp(a, 4), 0);
        TextView name = PUi.text(a, ar.label, 15, R.color.bn_text, 600);
        name.setSingleLine(true);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        col.addView(name);
        TextView l = PUi.text(a, line == null ? "" : line, 13, R.color.bn_text_2, 400);
        if (upright) l.setMaxLines(2); else l.setSingleLine(true);
        l.setEllipsize(android.text.TextUtils.TruncateAt.END);
        l.setVisibility(line == null || line.length() == 0 ? View.GONE : View.VISIBLE);
        col.addView(l);
        tileLines.put(ar.key, l);
        t.addView(col, upright ? PUi.fill() : PUi.weight());
        t.setFocusable(true);
        t.setClickable(true);
        t.setContentDescription(ar.label + (line == null || line.length() == 0 ? "" : ". " + line));
        t.setOnClickListener(Feel.row(v -> open(ar.key)));
        return t;
    }

    /** The tile's tag: its area */
    private static final class Tile {
        final String key;
        Tile(String key) { this.key = key; }
    }

    private static View tileOf(View v, String key) {
        if (v.getTag() instanceof Tile && key.equals(((Tile) v.getTag()).key)) return v;
        if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) { View t = tileOf(((ViewGroup) v).getChildAt(i), key); if (t != null) return t; }
        return null;
    }

    // ---- Peanuts Local: the tile that opens Play together (dev.peanuts.local.PlayTogether) ----

    private static final GameAreas.Area LOCAL = new GameAreas.Area("local", dev.peanuts.local.LocalText.TILE, "peanuts_local", dev.peanuts.local.LocalText.TILE_TEXT);
    private static View localTile;   // on the page now, null: none

    /**
     * Peanuts Local's tile for a game with local wireless (PlayTogether.offered): A or a tap opens Play together. Null without local wireless, without Play
     * (a game not ready), or while its pack is read; the page lays again once the read says yes (Home's card usually read it before the page opened)
     */
    private static View localTile(Activity a, Facts f, boolean upright) {
        localTile = null;
        if (f.play == null || f.gameDir == null || f.packDir == null) return null;
        Runnable again = f.again;
        Boolean on = dev.peanuts.local.PlayTogether.offered(f.titleId, f.packDir, () -> {
            if (facts == f && area == null && pane != null && pane.isAttachedToWindow() && again != null
                    && Boolean.TRUE.equals(dev.peanuts.local.PlayTogether.offered(f.titleId, f.packDir, () -> { }))) again.run();
        });
        if (!Boolean.TRUE.equals(on)) return null;
        View t = tile(a, LOCAL, dev.peanuts.local.LocalText.TILE_LINE, false, upright);
        t.setOnClickListener(Feel.row(v -> dev.peanuts.local.PlayTogether.open(a, f.titleId, f.name, f.gameDir, f.packDir, f.play)));
        localTile = t;
        return t;
    }

    private static void explainLocal() {
        Facts f = facts;
        if (f == null) return;
        BottomScreen.Explain e = start("local", LOCAL.icon, LOCAL.label, f.name, LOCAL.line);
        e.keys = keys(new String[] {"A", "Open"}, playKeyIf(), new String[] {"B", "Home"});
        show(e);
    }

    /** A tile of 36 dp with a Peanuts icon (as a settings row's) */
    private static TextView rowTile(Context c, String icon) {
        TextView t = PUi.text(c, "", 17, R.color.bn_text, 400);
        t.setGravity(Gravity.CENTER);
        t.setBackground(ThemeParts.surface(c, ThemeParts.Part.TILE, PUi.col(c, R.color.bn_tint), PUi.dp(c, 11), 0, 0));
        t.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        t.setLayoutParams(new LinearLayout.LayoutParams(PUi.dp(c, 36), PUi.dp(c, 36)));
        Icons.tile(t, icon);
        return t;
    }

    private static void open(String key) {
        Facts f = facts;
        if (f == null || key.equals(area)) return;
        leaveArea(key);
        area = key;
        entering = true;
        f.top.run();
    }

    // ---- An area ----

    private static void areaPage(Activity a, LinearLayout p, Got got, Facts f, String key, boolean wide) {
        GameAreas.Area ar = GameAreas.area(key);
        LinearLayout h = PUi.row(a);
        h.setMinimumHeight(PUi.dp(a, wide ? 40 : 56));
        if (!wide) h.addView(PUi.back(a, v -> backKey(a)));   // a phone: the area is a page of its own, Back to the tiles
        LinearLayout t = new LinearLayout(a);
        t.setOrientation(LinearLayout.VERTICAL);
        t.setPadding(wide ? 0 : PUi.dp(a, 14), 0, PUi.dp(a, 8), 0);
        TextView title = PUi.text(a, ar.label, wide ? 20 : 22, R.color.bn_text, 800);
        title.setAccessibilityHeading(true);
        t.addView(title);
        if (!wide) {
            TextView game = PUi.text(a, f.name, 12, R.color.bn_text_2, 400);
            game.setSingleLine(true);
            game.setEllipsize(android.text.TextUtils.TruncateAt.END);
            t.addView(game);
        }
        h.addView(t, PUi.weight());
        p.addView(h);
        LinearLayout body = new LinearLayout(a);
        body.setOrientation(LinearLayout.VERTICAL);
        PUi.add(p, body, 4);
        switch (key) {
            case GameAreas.MODS:
                modsBody = body;   // its rows explain themselves on the second screen (CheatsPage)
                dev.peanuts.mods.CheatsPage.area(a, body, f.titleId, f.name, f.gameDir, f.packDir, f.again);
                return;
            case GameAreas.AMIIBO:
                dev.peanuts.amiibo.AmiiboPage.area(a, body, f.titleId, f.name, wide);
                return;
            case GameAreas.ONLINE:
                dev.peanuts.online.OnlineArea.area(a, body, f.titleId, f.name, wide, f.again, GamePage::open);
                return;
            case GameAreas.COMPANION:
                if (got.companion != null) {   // in a card, as it sat in the Game tab's
                    LinearLayout card = PUi.add(body, PUi.listCard(a), 4);
                    card.addView(detach(got.companion));
                }
                return;
            case GameAreas.SAVES:
                for (View v : got.saves) PUi.add(body, detach(v), body.getChildCount() == 0 ? 4 : 8);
                return;
            case GameAreas.GRAPHICS:
                if (got.recommend != null) PUi.add(body, detach(got.recommend), 4);
                break;
            case GameAreas.BUILD:
                buildBody = body;   // its cards and rows explain themselves on the second screen (GameSheet.explain)
                if (f.sheet != null) f.sheet.area(body, f.again);
                break;   // then upstream's own Prepare rows (Prepare again, Preparing), in a group of their own
            case GameAreas.FILES:
                if (f.scanned && f.sheet != null) { f.sheet.filesArea(body); return; }
                for (View v : got.gameFiles) PUi.add(body, detach(v), body.getChildCount() == 0 ? 4 : 6);
                break;
            case GameAreas.HELP:
                if (f.scanned && f.sheet != null) { f.sheet.helpArea(body); return; }
                break;
            case GameAreas.OPTIONS:
                GamePictures.rows(a, body, f.titleId, f.again);   // Cover and Banner, at the top
                break;
            default:
                break;
        }
        groups(a, body, got, key);
        if (key.equals(GameAreas.BUILD) && !wide) dock(a, p, f);
        if (key.equals(GameAreas.HELP) && got.details != null) PUi.add(body, detach(got.details), 12);
        if (key.equals(GameAreas.ADVANCED) && got.reset != null) PUi.add(body, detach(got.reset), 20, PUi.wrap());
        if (key.equals(GameAreas.FILES) && got.remove != null) PUi.add(body, detach(got.remove), 20, PUi.wrap());
    }

    /** The area's groups in their order, each its label (not when it only repeats the area's name) over a card of its rows, and its line under it */
    private static void groups(Activity a, LinearLayout body, Got got, String key) {
        Map<String, List<View>> gs = got.rows.get(key);
        if (gs == null) return;
        List<String> order = GameAreas.groups(key);
        int filled = 0;
        for (String g : order) if (gs.containsKey(g) && !gs.get(g).isEmpty()) filled++;
        String label = GameAreas.area(key).label;
        for (String g : order) {
            List<View> rows = gs.get(g);
            if (rows == null || rows.isEmpty()) continue;
            boolean named = filled > 1 || !g.equals(label) && !g.equals(GameAreas.MORE);
            if (named) PUi.add(body, PUi.section(a, g), body.getChildCount() == 0 ? 6 : 18);
            LinearLayout card = PUi.add(body, PUi.listCard(a), named ? 6 : (body.getChildCount() == 0 ? 4 : 12));
            for (View r : inOrder(got, rows)) card.addView(detach(r));
            String info = got.info.get(g);
            if (info != null) {
                TextView t = PUi.add(body, PUi.small(a, info), 6);
                t.setTextSize(12);
                t.setPadding(PUi.dp(a, 4), 0, PUi.dp(a, 4), 0);
            }
        }
    }

    /**
     * A group's rows in the table's order (GameAreas: Build again before Prepare again, whatever order the tab built them in), each with the views that
     * followed it in its card; a row the table does not know keeps its place after the known ones (a stable sort)
     */
    private static List<View> inOrder(Got got, List<View> rows) {
        List<List<View>> units = new ArrayList<>();
        for (View v : rows) {
            if (SettingsPage.title(v) != null || units.isEmpty()) units.add(new ArrayList<>());
            units.get(units.size() - 1).add(v);
        }
        units.sort((x, y) -> Integer.compare(got.orderOf.getOrDefault(x.get(0), Integer.MAX_VALUE), got.orderOf.getOrDefault(y.get(0), Integer.MAX_VALUE)));
        List<View> out = new ArrayList<>();
        for (List<View> u : units) out.addAll(u);
        return out;
    }

    private static <V extends View> V detach(V v) {
        if (v.getParent() instanceof ViewGroup) ((ViewGroup) v.getParent()).removeView(v);
        return v;
    }

    // ---- Upstream's rows, taken off its tabs ----

    /** What upstream built: each row in its area and group, with the views that followed it in its card, and the cards and lines of their own */
    private static final class Got {
        final Map<String, Map<String, List<View>>> rows = new HashMap<>();
        final Map<String, String> values = new HashMap<>();   // a row's value as it is now, by its title (the tiles' lines)
        final Map<String, Boolean> switches = new HashMap<>();
        final Map<String, String> info = new HashMap<>();     // a group's line under its card (upstream's section line)
        final Map<View, Integer> orderOf = new HashMap<>();   // a row's place in its group (GameAreas), for the order of the page
        final List<View> saves = new ArrayList<>(), gameFiles = new ArrayList<>();
        final Map<View, String[]> placeOf = new HashMap<>();   // a row: its title and its area (the second screen's explanation)
        View recommend, shader, reset, details, remove, companion;
        final Activity a;
        final Facts f;

        Got(Activity a, Facts f) {
            this.a = a;
            this.f = f;
            if (f.performance != null) walk(f.performance);
            if (f.saves != null) for (int i = 0; i < f.saves.getChildCount(); i++) saves.add(f.saves.getChildAt(i));
            if (f.saves != null) for (View v : saves) icons(v, GameAreas.SAVES);
            if (f.storage != null) storage(f.storage);
        }

        boolean has(String key) {
            if (f.scanned) return key.equals(GameAreas.BUILD) || key.equals(GameAreas.FILES) || key.equals(GameAreas.HELP);   // the rest come with the first build
            switch (key) {
                case GameAreas.BUILD: return f.sheet != null || rows.containsKey(key);
                case GameAreas.MODS: return f.missing == null;   // its row was on the Game tab: a game with a profile (Mods & Cheats, Part D)
                case GameAreas.SAVES: case GameAreas.FILES: case GameAreas.HELP: return true;
                case GameAreas.COMPANION: return companion != null;
                case GameAreas.AMIIBO: return dev.peanuts.amiibo.AmiiboStand.usesAmiibo(a, f.titleId);   // AmiiboAPI lists the game, or it looked for one
                case GameAreas.ONLINE: return dev.peanuts.online.OnlineArea.offered(f.titleId);   // Nextendo knows the game
                case GameAreas.GRAPHICS: return recommend != null || rows.containsKey(key);
                default: return rows.containsKey(key);
            }
        }

        /** One of upstream's settings tabs, built in its narrow column: its headings, cards, rows and lines */
        private void walk(LinearLayout col) {
            String heading = null;
            boolean afterCard = false;
            List<View> kids = children(col);
            for (View v : kids) {
                if (v instanceof TextView && v.isAccessibilityHeading()) { heading = text(v); afterCard = false; continue; }
                TextView head = headOf(v);
                if (head != null) { heading = text(head); afterCard = false; continue; }   // Advanced's label with Show / Hide
                if (v instanceof Button) {
                    if (reset == null && "Reset to defaults".contentEquals(((Button) v).getText())) reset = v;
                    continue;
                }
                if (v instanceof TextView) {
                    if (afterCard && heading != null && !info.containsKey(heading)) info.put(heading, text(v));
                    continue;
                }
                if (!(v instanceof LinearLayout) || ((LinearLayout) v).getOrientation() != LinearLayout.VERTICAL) continue;
                LinearLayout card = (LinearLayout) v;
                String first = card.getChildCount() > 0 && card.getChildAt(0) instanceof TextView ? text(card.getChildAt(0)) : null;
                if ("Recommended for this phone".equals(first)) { if (recommend == null) recommend = card; continue; }
                if ("Shader update available".equals(first)) { if (shader == null) shader = card; continue; }
                boolean any = false;
                View last = null;
                for (View k : children(card)) {
                    String t = SettingsPage.title(k);
                    if (t != null) { last = add(k, t, heading) ? k : null; any = true; continue; }
                    if (k instanceof LinearLayout && ((LinearLayout) k).getOrientation() == LinearLayout.VERTICAL) {   // a section of Peanuts' own in the card
                        String label = ((LinearLayout) k).getChildCount() > 0 && ((LinearLayout) k).getChildAt(0) instanceof TextView ? text(((LinearLayout) k).getChildAt(0)) : null;
                        if ("Companion".equalsIgnoreCase(label)) { if (companion == null) { companion = companionBody((LinearLayout) k); } any = true; continue; }
                        if ("Mods & Cheats".equalsIgnoreCase(label) || "Mods".equalsIgnoreCase(label)) { any = true; continue; }   // its area has the page
                        if (last != null) after(last, k);
                        continue;
                    }
                    if (last != null) after(last, k);
                }
                afterCard = any;
            }
        }

        /** The Companion section without its own label (the area's title says it), its rows getting their icons as it draws them again */
        private View companionBody(LinearLayout box) {
            box.removeViewAt(0);
            icons(box, GameAreas.COMPANION);
            box.setOnHierarchyChangeListener(new ViewGroup.OnHierarchyChangeListener() {
                @Override public void onChildViewAdded(View parent, View child) { icons(child, GameAreas.COMPANION); }
                @Override public void onChildViewRemoved(View parent, View child) {}
            });
            for (int i = 0; i < box.getChildCount(); i++) if (box.getChildAt(i) instanceof ViewGroup) {
                ViewGroup body = (ViewGroup) box.getChildAt(i);
                body.setOnHierarchyChangeListener(new ViewGroup.OnHierarchyChangeListener() {
                    @Override public void onChildViewAdded(View parent, View child) { icons(child, GameAreas.COMPANION); }
                    @Override public void onChildViewRemoved(View parent, View child) {}
                });
            }
            return box;
        }

        /** Upstream's Storage tab: Game files (its card filled off the main thread stays one view), Pack and More's rows by their titles, Details and Remove */
        private void storage(LinearLayout col) {
            String heading = null;
            for (View v : children(col)) {
                if (v instanceof TextView && v.isAccessibilityHeading()) {
                    heading = text(v);
                    if ("Game files".equalsIgnoreCase(heading)) gameFiles.add(v);
                    continue;
                }
                if (v instanceof Button) { remove = v; continue; }
                if ("Game files".equalsIgnoreCase(heading) && v instanceof LinearLayout && gameFiles.size() == 1) { gameFiles.add(v); filesIcons((LinearLayout) v); continue; }
                if (v.getClass().getSimpleName().equals("Details")) { details = v; continue; }
                if (!(v instanceof LinearLayout) || ((LinearLayout) v).getOrientation() != LinearLayout.VERTICAL) continue;
                View last = null;
                for (View k : children((LinearLayout) v)) {
                    String t = SettingsPage.title(k);
                    if (t != null) { last = add(k, t, heading) ? k : null; continue; }
                    if (last != null) after(last, k);
                }
            }
        }

        /** Game files' rows (read off the main thread, so they come later): base, update, DLC, a file that cannot be read, by their emoji */
        private void filesIcons(LinearLayout card) {
            ViewGroup.OnHierarchyChangeListener l = new ViewGroup.OnHierarchyChangeListener() {
                @Override public void onChildViewAdded(View parent, View child) {
                    String e = tileText(child), icon = e == null ? null : e.startsWith("🎮") ? "game" : e.startsWith("⬆") ? "update" : e.startsWith("🧩") ? "dlc" : e.startsWith("⚠") ? "warning" : null;
                    if (icon != null) Icons.tile((TextView) ((LinearLayout) child).getChildAt(0), icon);
                }
                @Override public void onChildViewRemoved(View parent, View child) {}
            };
            card.setOnHierarchyChangeListener(l);
            for (View k : children(card)) l.onChildViewAdded(card, k);
        }

        /** The rows of an area as the second screen lists them: each title and its value or switch as it is now */
        List<CharSequence[]> listed(String key) {
            List<CharSequence[]> out = new ArrayList<>();
            for (Map.Entry<View, String[]> e : placeOf.entrySet()) if (e.getValue()[1].equals(key) && e.getKey().getVisibility() == View.VISIBLE) out.add(new CharSequence[] {e.getValue()[0], shown(e.getKey())});
            List<String> groups = GameAreas.groups(key);   // in the page's order: its groups, then each group's rows
            out.sort((x, y) -> {
                GameAreas.Place px = GameAreas.place(String.valueOf(x[0]), null, null), py = GameAreas.place(String.valueOf(y[0]), null, null);
                int g = Integer.compare(groups.indexOf(px.group), groups.indexOf(py.group));
                return g != 0 ? g : Integer.compare(px.order, py.order);
            });
            return out;
        }

        /** A row into its area and group, its icon on its tile; false when a row of that title is placed already (the other tab built it too) */
        private boolean add(View row, String title, String heading) {
            if (values.containsKey(title)) return false;
            GameAreas.Place p = GameAreas.place(title, heading, tileText(row));
            rows.computeIfAbsent(p.area, k -> new LinkedHashMap<>()).computeIfAbsent(p.group, k -> new ArrayList<>()).add(row);
            orderOf.put(row, p.order);
            placeOf.put(row, new String[] {title, p.area});
            TextView v = value(row);
            android.widget.Switch sw = toggle(row);
            values.put(title, v != null && v.getVisibility() == View.VISIBLE ? String.valueOf(v.getText()) : "");
            if (sw != null) switches.put(title, sw.isChecked());
            String icon = GameAreas.icon(p, title, v == null ? null : v.getText(), sw == null ? null : sw.isChecked());
            if (icon != null && ((LinearLayout) row).getChildAt(0) instanceof TextView) Icons.tile((TextView) ((LinearLayout) row).getChildAt(0), icon);
            return true;
        }

        private final Map<View, List<View>> afters = new HashMap<>();

        /** A view that followed a row in its card (a line under it) moves with it */
        private void after(View row, View v) {
            for (Map.Entry<String, Map<String, List<View>>> a : rows.entrySet())
                for (List<View> l : a.getValue().values()) {
                    int i = l.indexOf(row);
                    if (i < 0) continue;
                    int at = i + 1;
                    List<View> more = afters.computeIfAbsent(row, k -> new ArrayList<>());
                    at += more.size();
                    more.add(v);
                    l.add(at, v);
                    return;
                }
        }

        /** The icons of the rows inside v (a section of Peanuts' own, the Saves tab's card), by their titles */
        private void icons(View v, String area) {
            String t = SettingsPage.title(v);
            if (t != null) {
                GameAreas.Place p = GameAreas.place(t, null, tileText(v));
                placeOf.put(v, new String[] {t, area});
                TextView val = value(v);
                android.widget.Switch sw = toggle(v);
                String icon = GameAreas.icon(p, t, val == null ? null : val.getText(), sw == null ? null : sw.isChecked());
                if (icon == null && area.equals(GameAreas.COMPANION) && String.valueOf(tileText(v)).startsWith("⚠")) icon = "warning";   // the pack's notice: its title is a sentence
                if (icon != null && ((LinearLayout) v).getChildAt(0) instanceof TextView) Icons.tile((TextView) ((LinearLayout) v).getChildAt(0), icon);
                if (area.equals(GameAreas.COMPANION) && t.equals("Dual-screen companion")) {   // the catalog read: the tile says it
                    values.put("Companion", val == null ? "" : String.valueOf(val.getText()));
                    TextView tl = tileLines.get(GameAreas.COMPANION);
                    if (tl != null) { CharSequence l = line(GameAreas.COMPANION); tl.setText(l); tl.setVisibility(l == null || l.length() == 0 ? View.GONE : View.VISIBLE); }
                }
                return;
            }
            if (v instanceof ViewGroup && !(v instanceof HorizontalScrollView)) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) icons(((ViewGroup) v).getChildAt(i), area);
        }

        /** A tile's line: what is set in the area, short */
        CharSequence line(String key) {
            switch (key) {
                case GameAreas.GRAPHICS:
                    return GameAreas.line(Boolean.TRUE.equals(f.recommended) ? "Recommended" : null, sv("Resolution"), sv("Upscaler"), sv("Frame rate cap"));
                case GameAreas.MODS:
                    return dev.peanuts.mods.CheatsPage.tileLine(a, f.titleId, f.name, f.gameDir, f.packDir);
                case GameAreas.AMIIBO:
                    return dev.peanuts.amiibo.AmiiboPage.tileLine(a, f.titleId);
                case GameAreas.ONLINE:
                    return dev.peanuts.online.OnlineArea.tileLine(a, f.titleId, f.again);
                case GameAreas.SAVES:
                    return f.savesLine != null ? f.savesLine : "Back up, restore and import";
                case GameAreas.OPTIONS: {
                    int on = 0;
                    Map<String, List<View>> gs = rows.get(GameAreas.OPTIONS);
                    if (gs != null) for (List<View> l : gs.values()) for (View r : l) { String t = SettingsPage.title(r); if (t != null && Boolean.TRUE.equals(switches.get(t))) on++; }
                    return GameAreas.line(sv("Game language"), on == 0 ? null : on + (on == 1 ? " switch on" : " switches on"));
                }
                case GameAreas.CONTROLS: {
                    String map = values.get("Button mapping");
                    return GameAreas.line(switches.containsKey("Rumble") ? (switches.get("Rumble") ? "Rumble on" : "Rumble off") : null,
                            map == null ? null : map.startsWith("As in Settings") ? "buttons as in Settings" : "own buttons");
                }
                case GameAreas.COMPANION:
                    return sv("Companion");
                case GameAreas.BUILD:
                    return f.sheet != null ? f.sheet.tileLine() : f.built ? "Rebuild, import again" : "Not built yet";
                case GameAreas.FILES:
                    return f.scanned ? "Import pack, home screen shortcut" : "Pack, folders and shortcut";
                case GameAreas.HELP:
                    return f.scanned ? "Build log and title ID" : "Share log, title ID and folders";
                case GameAreas.ADVANCED: {   // Advanced switches' line says how many are set ("3 set"; none: "Search every switch; ...")
                    String v = values.getOrDefault("Advanced switches", "");
                    int i = 0;
                    while (i < v.length() && Character.isDigit(v.charAt(i))) i++;
                    String n = v.substring(0, i);
                    return !n.isEmpty() && v.startsWith(n + " set") ? n + (n.equals("1") ? " switch set" : " switches set") + ". For testing" : "For testing. Every switch at Auto";
                }
                default:
                    return null;
            }
        }

        private String sv(String title) { return GameAreas.shortValue(values.get(title)); }
    }

    // ---- The second screen: what the focus is on (BottomScreen.explain) ----

    private static final String[] PLAY = {"Y", "Play"};

    /** What the focus is on, explained; false when it is on nothing of the page (or on Mods &amp; Cheats' rows, which explain themselves) */
    private static boolean explain(View now) {
        Activity a = owner;
        Got g = got;
        if (a == null || g == null || now == null || pane == null || !pane.isAttachedToWindow()) return false;
        if (!isIn(now, pane) && (panelView == null || !isIn(now, panelView))) return false;
        if (modsBody != null && isIn(now, modsBody)) {   // Mods & Cheats' rows explain themselves (a focus listener of their own); its other views: the area
            for (View v = now; v != null && v != modsBody; v = v.getParent() instanceof View ? (View) v.getParent() : null) if (v.getOnFocusChangeListener() != null) return true;
            explainArea(GameAreas.MODS);
            return true;
        }
        if (buildBody != null && isIn(now, buildBody) && facts != null && facts.sheet != null && facts.sheet.explain(now)) return true;
        if (now == play) { if (facts != null && facts.play == null && facts.sheet != null) facts.sheet.explainPrimary(); else explainPlay(); return true; }
        if (now == shaderView) { explainShader(); return true; }
        if (now == newsView) { explainNews(); return true; }
        if (localTile != null && isIn(now, localTile)) { explainLocal(); return true; }   // Peanuts Local
        for (View v = now; v != null && v != pane; v = v.getParent() instanceof View ? (View) v.getParent() : null) {
            if (v.getTag() instanceof Tile) { explainArea(((Tile) v.getTag()).key); return true; }
            String[] place = g.placeOf.get(v);
            if (place != null) { explainRow(v, place[0], place[1]); return true; }
        }
        explainNothing();
        return true;
    }

    /** Nothing in particular: in an area, the area; on the tiles, the game */
    private static void explainNothing() {
        if (area != null) explainArea(area); else explainGame();
    }

    private static BottomScreen.Explain start(Object key, String icon, String title, String place, String text) {
        BottomScreen.Explain e = new BottomScreen.Explain();
        e.key = key;
        e.icon = icon;
        e.title = title;
        e.place = place;
        e.text = text;
        return e;
    }

    private static List<String[]> keys(String[]... k) {
        List<String[]> out = new ArrayList<>();
        for (String[] x : k) if (x != null) out.add(x);
        return out;
    }

    private static String[] playKeyIf() { return play != null && !GameAreas.MODS.equals(area) ? ("Play".equals(playLabel) ? PLAY : new String[] {"Y", playLabel}) : null; }

    /** The game: what is set in each of its areas */
    private static void explainGame() {
        Facts f = facts;
        Got g = got;
        if (f == null || g == null) return;
        CharSequence played = dev.peanuts.launch.PlayTime.line(owner, f.titleId);
        BottomScreen.Explain e = start("game:" + f.titleId, "game", f.name, f.edition ? "Switch 2 Edition" : "", f.missing != null ? f.missing : null);
        e.rows = new ArrayList<>();
        if (played != null) e.rows.add(new CharSequence[] {"Played", played});   // a row: its bar between the time and the date is a span (PUi.joined)
        for (String k : shown)   // what a player looks at before a start (the others are a tile away): fits the screen
            if (k.equals(GameAreas.GRAPHICS) || k.equals(GameAreas.MODS) || k.equals(GameAreas.SAVES) || k.equals(GameAreas.OPTIONS) || k.equals(GameAreas.CONTROLS))
                e.rows.add(new CharSequence[] {GameAreas.area(k).label, g.line(k)});
        e.keys = keys(new String[] {"A", "Open"}, playKeyIf(), new String[] {"B", "Home"});
        show(e);
    }

    /** An area: its line, and its rows with their values (an area whose rows are not built yet: what its tile says) */
    private static void explainArea(String key) {
        Facts f = facts;
        Got g = got;
        GameAreas.Area ar = GameAreas.area(key);
        if (f == null || g == null || ar == null) return;
        BottomScreen.Explain e = start("area:" + key + (key.equals(area) ? ":in" : ""), ar.icon, ar.label, f.name, ar.line);
        e.rows = g.listed(key);
        if (e.rows.isEmpty()) e.rows.add(new CharSequence[] {ar.label, g.line(key)});
        e.keys = key.equals(area) ? keys(playKeyIf(), new String[] {"B", "Back"}, new String[] {"L", ""}, new String[] {"R", "Areas"})
                : keys(new String[] {"A", "Open"}, playKeyIf(), new String[] {"B", "Home"});
        show(e);
    }

    /** The optional shader update's line: the card's words */
    private static void explainShader() {
        Facts f = facts;
        if (f == null) return;
        BottomScreen.Explain e = start("shader", "update", "Shader update available", f.name, shaderWords == null ? "" : shaderWords.toString());
        e.keys = keys(new String[] {"A", "Details"}, new String[] {"B", area == null ? "Home" : "Back"});
        show(e);
    }

    private static void explainPlay() {
        Facts f = facts;
        Got g = got;
        if (f == null || g == null) return;
        BottomScreen.Explain e = start("play", "play", "Play", f.name, f.edition ? "Starts the game's Switch 2 Edition with what is set on this page." : "Starts the game with what is set on this page.");
        e.rows = new ArrayList<>();
        if (shown.contains(GameAreas.GRAPHICS)) e.rows.add(new CharSequence[] {"Graphics", g.line(GameAreas.GRAPHICS)});
        if (shown.contains(GameAreas.MODS)) e.rows.add(new CharSequence[] {"Mods & Cheats", g.line(GameAreas.MODS)});
        CharSequence played = dev.peanuts.launch.PlayTime.line(owner, f.titleId);
        if (played != null) e.rows.add(new CharSequence[] {"Played", played});
        e.keys = keys(new String[] {"A", "Play"}, new String[] {"B", area == null ? "Home" : "Back"});
        show(e);
    }

    /** A row: what it does, its value now, or for a switch Off | On (a touch flips it on the top screen too) */
    private static void explainRow(View row, String title, String areaKey) {
        Facts f = facts;
        if (f == null) return;
        GameAreas.Area ar = GameAreas.area(areaKey);
        TextView v = value(row);
        android.widget.Switch sw = toggle(row);
        String icon = GameAreas.icon(GameAreas.place(title, null, tileText(row)), title, v == null ? null : v.getText(), sw == null ? null : sw.isChecked());
        String help = GameHelp.of(title);
        BottomScreen.Explain e = start(row, icon != null ? icon : ar != null ? ar.icon : "game", title, (ar != null ? ar.label + ", " : "") + f.name, help != null ? help : "");
        if (sw != null) {
            e.on = sw.isChecked();
            e.flip = () -> { if (sw.isEnabled()) { sw.toggle(); explainRow(row, title, areaKey); } };
        } else if (v != null && v.getVisibility() == View.VISIBLE && !GameHelp.action(title)) e.value = v.getText();   // an action's line says what it does: no "Now"
        String a = !row.isClickable() ? null : sw != null ? (sw.isChecked() ? "Turn off" : "Turn on") : GameHelp.action(title) ? "Open" : "Change";   // Played: nothing to press
        e.keys = keys(a == null ? null : new String[] {"A", a}, playKeyIf(), new String[] {"B", area == null ? "Home" : "Back"},
                area == null ? null : new String[] {"L", ""}, area == null ? null : new String[] {"R", "Areas"});
        boolean fresh = explained != row;
        show(e);
        if (sw != null && fresh) UI.postDelayed(new Runnable() {   // a switch flipped on the top screen (A, a tap) changes no text: looked at while it is explained
            boolean was = sw.isChecked();
            @Override public void run() {
                if (explained != row || !row.isAttachedToWindow()) return;
                if (sw.isChecked() != was) { was = sw.isChecked(); explainRow(row, title, areaKey); }
                UI.postDelayed(this, 250);
            }
        }, 250);
    }

    private static void show(BottomScreen.Explain e) {
        if (owner == null) return;
        explained = e.key;
        BottomScreen.explain(owner, e);
    }

    /** The rows of the area that shows: a tap explains its row, a value that changes explains it again */
    private static void explainRows(Got g) {
        for (Map.Entry<View, String[]> en : g.placeOf.entrySet()) {
            View row = en.getKey();
            String[] place = en.getValue();
            if (area == null || !area.equals(place[1])) continue;
            row.setOnTouchListener((x, ev) -> { if (ev.getActionMasked() == android.view.MotionEvent.ACTION_UP) explainRow(row, place[0], place[1]); return false; });
            TextView v = value(row);
            if (v != null) v.addTextChangedListener(new android.text.TextWatcher() {
                @Override public void beforeTextChanged(CharSequence x, int st, int c, int af) {}
                @Override public void onTextChanged(CharSequence x, int st, int b, int c) {}
                @Override public void afterTextChanged(android.text.Editable x) { if (explained == row) explainRow(row, place[0], place[1]); }
            });
        }
    }

    /** A row's value as the second screen lists it: On / Off for a switch, else its value line */
    private static CharSequence shown(View row) {
        android.widget.Switch sw = toggle(row);
        if (sw != null) return sw.isChecked() ? "On" : "Off";
        TextView v = value(row);
        return v != null && v.getVisibility() == View.VISIBLE ? v.getText() : "";
    }

    private static List<View> children(ViewGroup g) {
        List<View> out = new ArrayList<>();
        for (int i = 0; i < g.getChildCount(); i++) out.add(g.getChildAt(i));
        return out;
    }

    private static String text(View v) { return v instanceof TextView ? String.valueOf(((TextView) v).getText()).trim() : null; }

    /** A row of a label over Show / Hide (upstream's folded Advanced): its label */
    private static TextView headOf(View v) {
        if (!(v instanceof LinearLayout) || ((LinearLayout) v).getOrientation() != LinearLayout.HORIZONTAL || ((LinearLayout) v).getChildCount() == 0) return null;
        View c = ((LinearLayout) v).getChildAt(0);
        return c instanceof TextView && c.isAccessibilityHeading() ? (TextView) c : null;
    }

    /** A row's tile text (its emoji) */
    private static String tileText(View row) {
        View t = row instanceof LinearLayout && ((LinearLayout) row).getChildCount() > 0 ? ((LinearLayout) row).getChildAt(0) : null;
        return t instanceof TextView ? String.valueOf(((TextView) t).getText()) : null;
    }

    /** The row's value line (Ui.Setting: the second line of its column), or null */
    static TextView value(View row) {
        if (!(row instanceof LinearLayout) || ((LinearLayout) row).getChildCount() < 2 || !(((LinearLayout) row).getChildAt(1) instanceof LinearLayout)) return null;
        LinearLayout col = (LinearLayout) ((LinearLayout) row).getChildAt(1);
        return col.getChildCount() > 1 && col.getChildAt(1) instanceof TextView ? (TextView) col.getChildAt(1) : null;
    }

    /** The row's switch (Ui.Setting.toggle: its last view), or null */
    static android.widget.Switch toggle(View row) {
        if (!(row instanceof LinearLayout)) return null;
        LinearLayout r = (LinearLayout) row;
        View last = r.getChildAt(r.getChildCount() - 1);
        return last instanceof android.widget.Switch ? (android.widget.Switch) last : null;
    }
}
