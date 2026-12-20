package dev.peanuts.ui;

import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.BatteryManager;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.style.ForegroundColorSpan;
import android.text.style.RelativeSizeSpan;
import android.util.TypedValue;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

import dev.nxnative.android.R;
import dev.peanuts.Bridge;
import dev.peanuts.ingame.Look;
import dev.peanuts.PeanutsPrefs;
import dev.peanuts.overlay.FrameStats;
import dev.peanuts.overlay.Hud;
import dev.peanuts.overlay.SocTemp;

/**
 * The second screen while a game with no companion runs (GameScreen, Settings › Library › Games without a companion: Stats), in the Home bottom screen's card
 * style (BottomPanel):
 * <ul>
 * <li>a header with the cover, the name, a gear (the settings sheet) and three pills: the console mode the game sees (DOCKED or HANDHELD, Bridge.opMode; its
 *     blinking dot says the page is live), the GPU driver (Hud.driverName) and the state (GameStats.cause): COOL or WARM from Android's thermal status and
 *     headroom, THROTTLING when the system cuts the clocks, GPU-BOUND when the game is behind with a full GPU; a tap on the console mode pill or on the frame
 *     rate opens a centred pop-up to set the console mode or the frame rate cap (GameControls), as the in-game panel does;</li>
 * <li>the frame rate against the game's target, and ON PACE: the share of the newest frames within 15 % of the target (GameStats.onPace);</li>
 * <li>a frame-time graph that scrolls once a display frame (Graph), with its scale, the target and the 1% low; first the last 30 s (the worst
 *     frame of each half second, calm beside the game), a tap the live last 2 s;</li>
 * <li>up to eight tiles, four a row at most: the frame time, the 1% low, the GPU's load and clock with the game's GPU memory (VRAM), the main CPU cluster's
 *     clock and its cap (DeviceStats, sysfs; a tile hides where its files do not read), the SoC's temperature, the power in watts with the battery's level and
 *     time left (its current, voltage and charge counter; the level's fall an hour where the current does not read), the game's RAM (its CPU side and its GPU
 *     memory; the label the phone's RAM in use over its whole RAM, the meter the game's share, the rest in use faint behind it, the free part empty) and the
 *     run's clock. The meters mark the run's peak, and TEMP names it when it is above now.</li>
 * </ul>
 * What shows is the player's (StatsConfig: the preset Simple or Full; a stored Normal or hand-picked set reads as Full), from the gear's sheet, kept for every game
 * (PeanutsPrefs.statsShown). Frame times come from the host (Bridge.frameTimes, on whether or not the overlay is); the numbers update 4 times a second and roll to
 * a new value (Num), GPU and CPU once a second, the rest every 2 s; nothing is read while the page is not shown.
 * <p>
 * Burn-in guard (the AYN Thor's bottom screen is AMOLED, and this page stays still for hours), each switchable in the sheet (PeanutsPrefs.statsGuard), all on by
 * default: a black page (its pixels are off), the pixel shifter (the page goes round a circle of 8 pixels, a pixel
 * every 30 s: GameStats.orbit), a dim after 10 minutes without a touch. A touch brings it back
 * (and does nothing else). The build tag (GameScreen.buildTag) does not show on this page: it sat on the edge of Simple's cards.
 */
public final class StatsView extends FrameLayout {
    private static final long TICK_MS = 250;
    private static final int BARS = 60, WINDOW = 512, PACE_FRAMES = 150;
    private static final float GIB = 1024f * 1024f * 1024f;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private final float[] frames = new float[WINDOW];
    private final DeviceStats device = new DeviceStats(new File("/"));
    private final boolean night;   // the app's own theme

    // the settings (StatsConfig), read at each build
    private Set<String> shown;
    private boolean black, shift, dimLabels, autoDim, autoOff;

    // the views and colours of the current build (build)
    private boolean dark;   // the cards are dark: the light-grey menu icons and the bright group colours read on them
    private int warnYellow, warnRed, good, text, text2, labelCol, tileBg, track, pageBg, edge, banana, accent;
    private int cFps, cGpu, cCpu, cSoc, cBat, cMem;   // each tile group's colour, one hue each, darker on the light theme (tone)
    private FrameLayout content;   // the card, centred; the pixel shifter moves it
    private LinearLayout card;
    private View sheet, dim, ember, live, thrDot;
    private TextView tile, name, driver, thrText, modeText, target, capUnit, capCaret, graphNote;   // target, capUnit, capCaret: the frame rate cap pill
    private TextView vLow, vCpu, vRam, vRun, vBat;
    private Num fps, pace, frame, gpu, soc, watts;
    private Meter mGpu, mCpu, mSoc, mBat, mRam;
    private Graph graph;
    private TextView buildTag;   // never made: this page shows no build tag (buildTag(CharSequence) keeps its text)
    private CharSequence buildTagText;
    private FrameLayout popup;
    private LinearLayout fgPill;      // frame generation's pill (GameControls.frameGen) and the game's own rate under the number while it makes images
    private TextView fgText, fpsGame;
    private Runnable fgRefresh;       // the open frame generation pop-up's "Now:" line
    private int fpsCol;
    private static final int CAP = 0, MODE = 1, FG = 2;   // openControl's pop-ups
    private boolean bento;            // Simple's cards (build): its tiles name their reading in their own header, so the labels under the numbers change
    private ImageView paceIcon;
    private ImageView pauseBtn;   // beside the gear while a game runs: pauses or continues it (GameControls.paused)
    // the tiles' icons by item (tileView, bentoTile): the battery's and the SoC's take their meter's state colour (iconTint); green, orange and red are states only,
    // so the GPU is teal, not the overlay's green
    private final Map<String, ImageView> tileIcons = new HashMap<>();       // the bento's ON PACE gauge, in the pace's colour
    private TextView infoLine;        // the bento's driver and state line, beside the console mode pill   // the console mode or frame rate cap pop-up (openControl), null when closed
    private final Map<String, View> tiles = new HashMap<>();
    private boolean bigTiles;   // Simple's larger tiles (tileView)

    private String gameName = "";
    private Bitmap cover;
    private boolean running, sheetOpen;
    private int stage;   // 0 lit, 1 dimmed, 2 black (GameStats.DIM_MS, OFF_MS)
    private int ticks, stale;
    private float lastTail = Float.NaN;
    private long startedAt, touchedAt;
    private int batFrom = -1;
    private long batFromAt;
    private boolean wasCharging;
    private float ampsAvg = Float.NaN, headroom = Float.NaN;
    private int thermal = -1, gpuBusy = -1, cause = -1, causeSeen = -2;   // the state pill: the last reading of each, the cause shown and the one seen last second
    private float paceNow = Float.NaN;
    private int socPeak = SocTemp.NONE, gpuPeak = -1;   // this run's peaks
    private long ramPeak = -1;

    public StatsView(Context c) {
        super(c);
        night = (c.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
        setClipChildren(false);
        setClipToPadding(false);
        build();
    }

    /** Reads the settings and makes the page again (its numbers come back at the next tick; the graph starts a new history) */
    private void build() {
        Context base = getContext();
        shown = StatsConfig.parse(PeanutsPrefs.statsShown(base));
        if (!StatsConfig.match(shown).equals(StatsConfig.SIMPLE)) shown = StatsConfig.preset(StatsConfig.FULL);   // two presets, Simple and Full: a stored Normal or hand-picked set reads as Full
        black = PeanutsPrefs.statsGuard(base, StatsConfig.BLACK);
        shift = PeanutsPrefs.statsGuard(base, StatsConfig.SHIFT);
        dimLabels = false;   // no longer an option: the labels are the quiet grey already
        autoDim = PeanutsPrefs.statsGuard(base, StatsConfig.AUTO_DIM);
        autoOff = false;   // no longer an option: idle only dims. Black after 30 min without a touch hid the stats in a long session played on the controller
        Context c = base;
        if (black && !night) {   // the black page: the theme's dark colours on it
            Configuration cf = new Configuration(base.getResources().getConfiguration());
            cf.uiMode = (cf.uiMode & ~Configuration.UI_MODE_NIGHT_MASK) | Configuration.UI_MODE_NIGHT_YES;
            c = base.createConfigurationContext(cf);
            Themes.apply(c);   // bn_* read theme attributes (Themes): this night context needs the chosen theme's colours too, else they resolve to magenta
        }
        boolean was = running;
        if (graph != null) graph.live(false);
        nums.clear();
        removeAllViews();
        tileIcons.clear();
        paceIcon = null;
        infoLine = null;
        popup = null;
        fgRefresh = null;
        tiles.clear();
        causeSeen = -2;
        cause = -1;

        // three steps that read apart at a glance: the banana (a frame on pace, the brand), orange (slow, warm), red (bad). Amber was too near the banana: a slow
        // frame in the graph looked like a good one
        int cardBg = PUi.col(c, R.color.bn_card);
        // the cards, not the page: Paper, Frost and a light custom theme keep light cards on the black page too (they have no dark colours), so they get
        // the theme's ink and the darker group colours (tone) there as well
        dark = Color.luminance(cardBg) < 0.5f;
        warnYellow = dark ? 0xFFFF9F1A : 0xFFB25E00;
        warnRed = dark ? 0xFFFF5A4E : 0xFFC62828;
        good = dark ? 0xFF4CAF50 : 0xFF2E7D32;
        // the app theme's colours (bn_*, Themes), as the launcher's pages: the page its ground (black: black), the cards its cards
        pageBg = PUi.col(c, R.color.bn_bg);
        edge = PUi.col(c, R.color.bn_card_stroke);
        text = PUi.col(c, R.color.bn_text);
        text2 = PUi.col(c, R.color.bn_text_2);
        tileBg = blend(cardBg, text, 0.06f);   // the graph and Full's tiles a step off their card
        track = blend(cardBg, text, 0.12f);    // pills and meters: a step further
        labelCol = dimLabels ? blend(text2, cardBg, 0.35f) : text2;   // the words that never change, a step quieter than the numbers
        // the meters in the top screen panel's yellow (its sliders); orange and red mean a warning (warnYellow, warnRed); the 1% low line
        // keeps the frame times' blue
        cFps = tone(FrameStats.LABEL_FPS); banana = PUi.col(c, R.color.bn_banana);
        accent = PUi.col(c, R.color.bn_accent);   // words in the theme's colour, as the launcher's: the banana on a dark card, a deep gold that reads on cream
        cGpu = cCpu = cSoc = cBat = cMem = banana;   // the theme's banana
        setBackgroundColor(black ? Color.BLACK : Color.TRANSPARENT);   // GameScreen's theme background (Backdrop) shows through, as on the launcher's pages; still while the game runs

        Configuration cf = c.getResources().getConfiguration();
        boolean wide = cf.screenWidthDp >= 600 && cf.screenWidthDp >= cf.screenHeightDp * 1.25f;
        boolean simple = StatsConfig.match(shown).equals(StatsConfig.SIMPLE);
        // Simple on a wide screen (the Thor's bottom one): cards ("bento"), the game's on top (as Full's header), under it the frame rate's and the four large tiles 2 x 2 cards beside it;
        // the game's card (a medium cover, its name, the console mode) the top third, the page filled; on a narrow screen (a phone held upright) one card, stacked, the cover above
        boolean side = simple && cf.screenWidthDp >= 480, stacked = simple && !side;
        bento = side;
        bigTiles = simple;
        int pad = PUi.dp(c, wide ? 24 : 16);
        content = new FrameLayout(c);
        content.setPadding(pad, pad, pad, pad);
        content.setClipChildren(false);
        content.setClipToPadding(false);

        card = PUi.card(c);
        card.setBackground(PUi.round(cardBg, PUi.dp(c, 20), edge, PUi.dp(c, 1)));

        // the parts: the cover, the name, the pills, the gear
        // the side cover: as large as the card leaves it, at most 192 dp: under the card's height (with its name and pill below) and beside the right column's
        // 260 dp (the frame rate and the 2 x 2 tiles); the Thor's bottom screen (538 x 468 dp) gives the 192
        // the bento's game card a third of the page with an 88 dp cover (the rest: the frame rate and the tiles, no empty room in them), Full's header a small cover
        int coverDp = side ? 88 : stacked ? 96 : 44;
        tile = PUi.tile(c, "?", coverDp);
        name = PUi.text(c, "", stacked ? 20 : 17, R.color.bn_text, 500);
        name.setTextColor(text);
        if (simple) name.setMaxLines(2); else name.setSingleLine(true);
        name.setEllipsize(TextUtils.TruncateAt.END);
        LinearLayout pills = PUi.row(c);
        live = dot(c, good);
        LinearLayout livePill = pill(c, live, "Live");
        modeText = (TextView) livePill.getChildAt(1);
        livePill.setOnClickListener(v -> openControl(v, MODE));
        pills.addView(livePill);
        driver = pillText(c, "");
        LinearLayout drvPill = pill(c, null, null);
        drvPill.addView(driver);
        pills.addView(drvPill, gapLeft(c, 6));
        thrDot = dot(c, good);
        LinearLayout thrPill = pill(c, thrDot, "");
        thrText = (TextView) thrPill.getChildAt(1);
        thrPill.setVisibility(View.GONE);
        pills.addView(thrPill, gapLeft(c, 6));
        if (!shown.contains(StatsConfig.PILLS)) { drvPill.setVisibility(View.GONE); thrPill.setVisibility(View.GONE); }
        ImageView gear = PUi.iconButton(c, R.drawable.ic_settings, "Stats settings", PUi.Kind.QUIET, v -> { Haptics.play(v, Haptics.Word.TICK); openSheet(true); });
        android.graphics.drawable.Drawable gs = Look.icon(c, "settings", Look.Ink.MENU);   // the top screen menu's solid icon (pis_settings), else the gear in its grey
        if (gs != null && dark) gear.setImageDrawable(gs); else gear.setColorFilter(text);
        gear.setAlpha(0.8f);
        pauseBtn = PUi.iconButton(c, R.drawable.ic_play, "Pause the game", PUi.Kind.QUIET, v -> {
            GameControls.Host h = GameControls.host();
            if (h == null || h.paused() < 0) return;
            Haptics.play(v, Haptics.Word.TICK);
            h.paused(h.paused() == 0);
            pauseIcon();
        });
        pauseBtn.setAlpha(0.8f);
        pauseIcon();

        // the frame rate and its target; ON PACE beside it (on the right, or next to it in Simple)
        LinearLayout big = PUi.row(c);
        big.setGravity(simple ? Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL : Gravity.BOTTOM);
        TextView fpsView = PUi.text(c, "--", side ? 72 : stacked ? 100 : 52, R.color.bn_accent, 500);   // Simple: 72 sp, so "120" and FPS fit the Thor's 160 dp card
        fpsView.setTextSize(TypedValue.COMPLEX_UNIT_DIP, side ? 72 : stacked ? 100 : 52);   // dp, not sp: the number keeps its size with a larger system font
        fpsView.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));   // medium, as the top screen panel
        fpsView.setIncludeFontPadding(false);
        fps = new Num(fpsView, v -> String.format(Locale.ROOT, "%.0f", v), "--", 2f);
        big.addView(fpsView);
        fpsCol = fpsView.getCurrentTextColor();
        fpsView.setOnClickListener(v -> openControl(v, CAP));
        fpsView.setOnLongClickListener(v -> { explain(v, "fps"); return true; });
        // the cap in effect (or the target and "FPS") in a pill, as the header's: it reads as a button (the frame rate cap's pop-up), with a caret while a game runs
        LinearLayout capPill = pill(c, null, null);
        capPill.setGravity(Gravity.CENTER_VERTICAL);
        capPill.setPadding(PUi.dp(c, 10), PUi.dp(c, 4), PUi.dp(c, 10), PUi.dp(c, 4));
        target = PUi.text(c, "", 15, R.color.bn_text_2, 400);
        target.setTextColor(text2);
        target.setTypeface(Typeface.DEFAULT);
        target.setTextColor(labelCol);
        target.setIncludeFontPadding(false);
        capPill.addView(target);
        capUnit = label(c, "FPS");
        if (simple) capUnit.setTextSize(12);
        capPill.addView(capUnit, gapLeft(c, 6));
        capCaret = pillText(c, "\u25BE");
        capCaret.setVisibility(GameControls.host() != null ? View.VISIBLE : View.GONE);
        capPill.addView(capCaret, gapLeft(c, 6));
        capPill.setOnClickListener(v -> openControl(v, CAP));
        fgPill = pill(c, null, null);
        fgPill.setPadding(PUi.dp(c, 10), PUi.dp(c, 4), PUi.dp(c, 10), PUi.dp(c, 4));
        fgText = PUi.text(c, "", 15, R.color.bn_text_2, 400);
        fgText.setIncludeFontPadding(false);
        fgPill.addView(fgText);
        fgPill.setVisibility(View.GONE);
        fgPill.setOnClickListener(v -> openControl(v, FG));
        fpsGame = label(c, "");
        fpsGame.setVisibility(View.GONE);
        // Simple: the pill on a line of its own under the frame rate, centred (beside a 100 sp number it was squeezed to a letter a line)
        TextView paceView = PUi.text(c, "", 20, R.color.bn_text, 500);
        paceView.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));   // medium, as the top screen panel
        paceView.setIncludeFontPadding(false);
        pace = new Num(paceView, v -> Math.round(v) + "%", "\u2014", 3f);
        paceView.setOnLongClickListener(v -> { explain(v, "pace"); return true; });
        View fpsBlock = big;
        if (side) {   // the bento's frame rate card: the cap pill on top, the number with a small "FPS" beside it, ON PACE under it with its gauge
            LinearLayout col = column(c);
            col.setGravity(Gravity.CENTER_HORIZONTAL);
            col.addView(capPill, PUi.wrap());
            PUi.add(col, fgPill, 6, PUi.wrap());
            col.addView(new View(c), new LinearLayout.LayoutParams(1, 0, 1f));
            TextView unit = label(c, "FPS");
            unit.setTextSize(12);
            LinearLayout.LayoutParams ul = gapLeft(c, 6);
            ul.bottomMargin = PUi.dp(c, 8);
            big.addView(unit, ul);
            col.addView(big, PUi.wrap());
            col.addView(fpsGame, PUi.wrap());
            col.addView(new View(c), new LinearLayout.LayoutParams(1, 0, 1f));
            LinearLayout paceRow = PUi.row(c);
            android.graphics.drawable.Drawable g = Icons.get(c, "gauge", Icons.Ink.NORMAL);
            if (g != null) {
                paceIcon = new ImageView(c);
                paceIcon.setImageDrawable(g.mutate());
                paceRow.addView(paceIcon, new LinearLayout.LayoutParams(PUi.dp(c, 18), PUi.dp(c, 18)));
            }
            paceView.setTextSize(18);
            paceRow.addView(paceView, paceRow.getChildCount() > 0 ? gapLeft(c, 6) : PUi.wrap());
            paceRow.addView(label(c, "On pace"), gapLeft(c, 6));
            col.addView(paceRow, PUi.wrap());
            fpsBlock = col;
        } else if (simple) {
            LinearLayout col = column(c);
            col.setGravity(Gravity.CENTER_HORIZONTAL);
            col.addView(big);
            col.addView(fpsGame, PUi.wrap());
            PUi.add(col, capPill, 8, PUi.wrap());
            PUi.add(col, fgPill, 6, PUi.wrap());
            fpsBlock = col;
        } else {   // Full: the number with the cap pill under it, at the graph's left
            LinearLayout col = column(c);
            col.addView(big, PUi.wrap());
            col.addView(fpsGame, PUi.wrap());
            PUi.add(col, fgPill, 6, PUi.wrap());
            PUi.add(col, capPill, 6, PUi.wrap());
            fpsBlock = col;
        }
        View paceBox = null;   // Full: under the graph, with the frame time and the 1% low
        if (shown.contains(StatsConfig.PACE)) {
            LinearLayout pc = column(c);
            pc.setGravity(simple ? Gravity.END : Gravity.START);
            if (!simple) paceView.setTextSize(16);
            pc.addView(paceView, PUi.wrap());
            PUi.add(pc, label(c, "On pace"), 3, PUi.wrap());   // wrap: a match_parent child in a wrap_content column is cut to its sibling's width
            LinearLayout.LayoutParams pl = gapLeft(c, 20);
            pl.bottomMargin = PUi.dp(c, 12);
            if (simple) big.addView(pc, pl); else paceBox = pc;
        }

        // the graph, flat on the card, and its span alone under it (no legend, no scale); a tap switches 30 s / 2 s
        graph = new Graph(c);
        graph.longView = !PeanutsPrefs.statsGraphLive(c);   // the sheet's GRAPH: where it opens
        LinearLayout gbox = null;
        if (shown.contains(StatsConfig.GRAPH)) {
            gbox = column(c);
            gbox.addView(graph, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(c, 66)));
            graphNote = PUi.text(c, "", 11, R.color.bn_text_2, 400);
            graphNote.setSingleLine(true);
            graphNote.setTextColor(labelCol);
            PUi.add(gbox, graphNote, 3, PUi.wrap());
            gbox.setOnClickListener(v -> { Haptics.play(v, Haptics.Word.TICK); graph.toggle(); frameStats(); });
            gbox.setContentDescription("Frame-time graph. Tap to switch between Live and Last 30 s.");
        } else graphNote = new TextView(c);   // not shown: the tick writes to a view that is not on the page

        // the tiles: every one made, the shown ones (StatsConfig.tiles) laid out in rows of four at most, or two (Simple's 2 x 2)
        mGpu = new Meter(c); mCpu = new Meter(c); mSoc = new Meter(c); mBat = new Meter(c); mRam = new Meter(c);
        frame = new Num(tileView(c, StatsConfig.FRAME, "Frame", cFps, null), v -> unit(String.format(Locale.ROOT, "%.1f", v), " ms"), "\u2014", 1f);
        vLow = tileView(c, StatsConfig.LOW, "1% low", cFps, null);
        gpu = new Num(tileView(c, StatsConfig.GPU, "GPU", cGpu, mGpu), v -> {
            int mhz = device.gpuMhz();
            return unit(Math.round(v) + "%", mhz > 0 ? " " + mhz + "MHz" : "");
        }, "\u2014", 5f);
        vCpu = tileView(c, StatsConfig.CPU, "CPU", cCpu, mCpu);
        soc = new Num(tileView(c, StatsConfig.SOC, "Temp", cSoc, mSoc), v -> Math.round(v) + "\u00B0", "\u2014", 2f);
        vBat = tileView(c, StatsConfig.BAT, "Battery", cBat, mBat);
        watts = new Num(vBat, v -> unit((wasCharging ? "+" : "") + String.format(Locale.ROOT, "%.1f", v), "W"), "\u2014", 0.5f);
        vRam = tileView(c, StatsConfig.RAM, "Game RAM", cMem, mRam);
        Meter none = new Meter(c);
        vRun = tileView(c, StatsConfig.RUN, "This run", PUi.col(c, R.color.bn_banana), none);
        none.setVisibility(View.INVISIBLE);   // no meter, but its room: the clock lines up with its neighbours
        List<String> shownTiles = StatsConfig.tiles(shown, device.hasGpu(), device.cpuKHz() > 0);
        List<String> gridTiles = new java.util.ArrayList<>(shownTiles);
        if (!simple) { gridTiles.remove(StatsConfig.FRAME); gridTiles.remove(StatsConfig.LOW); }   // Full: those two are with the pace, under the graph
        LinearLayout grid = column(c);
        int gap = PUi.dp(c, simple ? 8 : 7);
        List<List<String>> gridRows = new java.util.ArrayList<>();   // Simple two a row; Full three (the hardware, small)
        for (int i = 0; i < gridTiles.size(); i += simple ? 2 : 3) gridRows.add(gridTiles.subList(i, Math.min(gridTiles.size(), i + (simple ? 2 : 3))));
        for (List<String> row : gridRows) {
            LinearLayout r = PUi.row(c);
            r.setGravity(Gravity.FILL_VERTICAL);
            for (int i = 0; i < row.size(); i++) {
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
                if (i > 0) lp.leftMargin = gap;
                r.addView(tiles.get(row.get(i)), lp);
            }
            if (row.size() < (simple ? 2 : 3)) r.setWeightSum(simple ? 2 : 3);   // a short last row keeps the tiles' width
            LinearLayout.LayoutParams rl = PUi.fill();
            if (grid.getChildCount() > 0) rl.topMargin = gap;
            grid.addView(r, rl);
        }

        // put together
        View box = card;
        if (side) {   // the bento: no outer card, cards of their own
            int gapB = PUi.dp(c, 10);
            LinearLayout bento = column(c);
            LinearLayout top = PUi.row(c);
            LinearLayout fpsCard = bentoCard(c, black, cardBg);
            fpsCard.addView(fpsBlock, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
            top.addView(fpsCard, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 38));
            LinearLayout gameCard = bentoCard(c, black, cardBg);
            gameCard.setOrientation(LinearLayout.HORIZONTAL);
            gameCard.setGravity(Gravity.CENTER_VERTICAL);
            gameCard.addView(tile);
            LinearLayout info = column(c);
            info.addView(name);
            pills.setGravity(Gravity.CENTER_VERTICAL);
            infoLine = label(c, "");   // the driver and the state (chips), as the pills Simple leaves out, beside the console mode pill: one line
            infoLine.setSingleLine(true);
            infoLine.setEllipsize(TextUtils.TruncateAt.END);
            pills.addView(infoLine, gapLeft(c, 10));
            PUi.add(info, pills, 4);
            LinearLayout.LayoutParams il = PUi.weight();
            il.leftMargin = PUi.dp(c, 12);
            gameCard.addView(info, il);
            gameCard.addView(pauseBtn, new LinearLayout.LayoutParams(PUi.dp(c, 36), PUi.dp(c, 36)));
            LinearLayout.LayoutParams gearL = new LinearLayout.LayoutParams(PUi.dp(c, 36), PUi.dp(c, 36));
            gearL.leftMargin = PUi.dp(c, 4);
            gameCard.addView(gear, gearL);
            View withGear = gameCard;
            // the tiles: 2 x 2 cards beside the frame rate's (each tile's own background made a card's)
            LinearLayout tileCol = column(c), row = null;
            for (int i = 0; i < shownTiles.size(); i++) {
                View t = tiles.get(shownTiles.get(i));
                if (t.getParent() != null) ((ViewGroup) t.getParent()).removeView(t);   // the grid above took them first
                t.setBackground(bentoBack(c, black, cardBg));
                bentoTile(c, shownTiles.get(i), (LinearLayout) t);
                if (i % 2 == 0) {
                    row = PUi.row(c);
                    LinearLayout.LayoutParams rl = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f);
                    if (i > 0) rl.topMargin = gapB;
                    tileCol.addView(row, rl);
                }
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1);
                if (i % 2 > 0) lp.leftMargin = gapB;
                row.addView(t, lp);
            }
            LinearLayout.LayoutParams gl = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 62);
            gl.leftMargin = gapB;
            top.addView(tileCol, gl);
            bento.addView(withGear, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 0.5f));   // the game's card on top, a third of the page
            LinearLayout.LayoutParams tl = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f);
            tl.topMargin = gapB;
            bento.addView(top, tl);
            box = bento;
        } else {
            LinearLayout top = PUi.row(c);
            top.addView(tile);
            LinearLayout info = column(c);
            info.setPadding(PUi.dp(c, stacked ? 16 : 12), 0, PUi.dp(c, 6), 0);
            info.addView(name);
            PUi.add(info, pills, stacked ? 8 : 5);
            top.addView(info, PUi.weight());
            LinearLayout.LayoutParams gl = new LinearLayout.LayoutParams(PUi.dp(c, 36), PUi.dp(c, 36));
            gl.gravity = Gravity.TOP;
            LinearLayout.LayoutParams pl = new LinearLayout.LayoutParams(PUi.dp(c, 36), PUi.dp(c, 36));
            pl.gravity = Gravity.TOP;
            pl.rightMargin = PUi.dp(c, 4);
            top.addView(pauseBtn, pl);
            top.addView(gear, gl);
            card.addView(top);
            if (simple) {   // a phone held upright: one card, stacked
                PUi.add(card, fpsBlock, 18);
                if (gbox != null) PUi.add(card, gbox, 10);
                if (grid.getChildCount() > 0) PUi.add(card, grid, 18);
            } else {
                // what says how the game runs together: the frame rate beside its graph, the pace, the frame time and the 1% low under the graph; then the
                // hardware, small, under a hairline
                LinearLayout mid = PUi.row(c);
                LinearLayout.LayoutParams fl = PUi.wrap();
                fl.gravity = Gravity.CENTER_VERTICAL;
                mid.addView(fpsBlock, fl);
                LinearLayout right = column(c);
                if (gbox != null) {   // the card fills the page: the graph takes the height the rest leaves (at least its 66 dp)
                    graph.setMinimumHeight(PUi.dp(c, 66));
                    graph.setLayoutParams(new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
                    right.addView(gbox, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
                }
                LinearLayout paceLine = PUi.row(c);
                for (View v : new View[] {paceBox, shown.contains(StatsConfig.FRAME) ? tiles.get(StatsConfig.FRAME) : null, shown.contains(StatsConfig.LOW) ? tiles.get(StatsConfig.LOW) : null})
                    if (v != null) paceLine.addView(v, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
                if (paceLine.getChildCount() > 0) PUi.add(right, paceLine, gbox != null ? 6 : 0);
                LinearLayout.LayoutParams rp = PUi.weight();
                rp.leftMargin = PUi.dp(c, 16);
                rp.height = ViewGroup.LayoutParams.MATCH_PARENT;
                mid.addView(right, rp);
                LinearLayout.LayoutParams ml = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f);
                ml.topMargin = PUi.dp(c, 14);
                card.addView(mid, ml);
                if (grid.getChildCount() > 0) {
                    View hair = new View(c);
                    hair.setBackgroundColor(edge);
                    PUi.add(card, hair, 14, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(c, 1)));
                    PUi.add(card, grid, 10);
                }
            }
        }

        // every preset fills the page's height: Simple's parts centred in its card, Full's graph takes what the rest leaves
        if (simple && !side) card.setGravity(Gravity.CENTER_VERTICAL);
        content.addView(new Capped(c, PUi.dp(c, wide ? 640 : 560), box, true),   // every preset fills the page's height
                new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT, Gravity.CENTER));
        addView(content, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        if (dev.peanuts.ingame.BottomMenu.on(getContext())) content.addView(dev.peanuts.ingame.BottomMenu.grip(getContext()));   // the menu's grip: a swipe up opens it; it moves with the pixel shifter
        sheet = sheet(c);
        sheet.setVisibility(sheetOpen ? View.VISIBLE : View.GONE);
        addView(sheet, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        dim = new View(c);
        dim.setBackgroundColor(Color.BLACK);
        dim.setAlpha(stage == 0 ? veil() : stage == 1 ? dimAlpha() : 1f);
        dim.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        addView(dim, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        ember = new View(c);   // black after 30 min: a small dot that moves, so the page is seen to be there
        ember.setBackground(PUi.round(0xFF5A4A2A, PUi.dp(c, 3), 0, 0));
        ember.setVisibility(stage == 2 ? View.VISIBLE : View.GONE);
        addView(ember, new FrameLayout.LayoutParams(PUi.dp(c, 6), PUi.dp(c, 6)));

        bindHeader();
        lastTail = Float.NaN;
        if (was) { graph.live(graphRuns()); ui.removeCallbacks(tick); ticks = 0; ui.post(tick); }
    }

    /** The build tag, moved here from over the game while the overlay hides for this page (GameScreen.buildTag); null hides it */
    public void buildTag(CharSequence t) {
        if (t == null ? buildTagText == null : buildTagText != null && t.toString().contentEquals(buildTagText)) return;
        buildTagText = t;
        if (buildTag != null) { buildTag.setText(t); buildTag.setVisibility(t == null ? GONE : VISIBLE); }
    }

    /** The game's name and cover; the run's clock starts at {@code since} (SystemClock.elapsedRealtime) */
    public void bind(String gameName, Bitmap icon, long since) {
        this.gameName = gameName == null ? "" : gameName;
        cover = icon;
        bindHeader();
        if (since != startedAt) {   // a new run: its own battery stretch and peaks
            startedAt = since;
            batFrom = -1;
            ampsAvg = Float.NaN;
            socPeak = SocTemp.NONE;
            gpuPeak = -1;
            ramPeak = -1;
        }
    }

    private void bindHeader() {
        name.setText(gameName);
        String n = gameName.trim();
        tile.setText(n.isEmpty() ? "?" : n.substring(0, n.offsetByCodePoints(0, 1)).toUpperCase(Locale.ROOT));
        PUi.tileIcon(tile, null);
        if (cover != null) PUi.tileIcon(tile, cover);
    }

    public void icon(Bitmap b) { if (b != null) { cover = b; Motion.cover(tile, b); } }

    /** Ticks while shown; nothing is read while it is not */
    public void setRunning(boolean on) {
        if (on == running) return;
        running = on;
        ui.removeCallbacks(tick);
        if (on) { touchedAt = SystemClock.elapsedRealtime(); wake(); ticks = 0; ui.post(tick); }
        graph.live(graphRuns());
    }

    @Override protected void onDetachedFromWindow() {
        ui.removeCallbacks(tick);
        if (clockPosted) { clockPosted = false; Choreographer.getInstance().removeFrameCallback(clockCb); }
        super.onDetachedFromWindow();
    }
    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); if (running) { ui.removeCallbacks(tick); ui.post(tick); graph.live(graphRuns()); } }

    /** A touch wakes a dimmed or black page and does nothing else (a tap on the graph does not switch it); otherwise it goes on to what is under it */
    @Override public boolean onInterceptTouchEvent(MotionEvent e) {
        if (e.getActionMasked() != MotionEvent.ACTION_DOWN) return swallow;
        touchedAt = SystemClock.elapsedRealtime();
        if (stage == 0) return false;
        wake();
        swallow = true;
        return true;
    }
    private boolean swallow;   // the rest of the gesture that woke the page

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (swallow) { if (e.getActionMasked() == MotionEvent.ACTION_UP || e.getActionMasked() == MotionEvent.ACTION_CANCEL) swallow = false; return true; }
        return e.getActionMasked() == MotionEvent.ACTION_DOWN || super.onTouchEvent(e);
    }

    private void wake() {
        if (stage == 0) return;
        stage = 0;
        graph.live(graphRuns());
        ember.setVisibility(View.GONE);
        dim.animate().alpha(veil()).setDuration(Motion.on() ? Motion.ENTER : 0).start();
        frameStats();   // the numbers it shows at once are now, not from when it went black
    }

    private float dimAlpha() { return Math.max(veil(), dark ? 0.65f : 0.55f); }

    /** The sheet's brightness: the black veil over the lit page */
    private float veil() { return 1f - PeanutsPrefs.statsBrightness(getContext()) / 100f; }

    /**
     * Whether the graph draws on its own (30 a second): while the page is shown and lit, and the GPU has room. With the GPU 85 % busy or more for two readings
     * the graph is frugal: drawn with the numbers, 4 times a second, so a GPU-bound game does not give its frames to the page; back on its own under 75 %.
     */
    private boolean graphRuns() { return running && stage == 0 && !frugal; }

    /**
     * The page's clock: once a display frame, at most 30 a second, it moves the graph (while it runs on its own) and the rolling numbers, so they change in the
     * same frames and the page draws at most 30 times a second; it stops when neither has anything to do. The page took the shared GPU 1-2 ms a draw (median
     * and 90th percentile of dumpsys gfxinfo for the game's process, Kirby and the Forgotten Land on the AYN Thor, 2026-11-21): at 60 that was up to 12 % of it.
     */
    private static final long CLOCK_NS = 32_000_000L;
    private final List<Num> nums = new java.util.ArrayList<>();
    private boolean clockPosted;
    private long clockAt;
    private final Choreographer.FrameCallback clockCb = new Choreographer.FrameCallback() {
        @Override public void doFrame(long nowNs) {
            clockPosted = false;
            if (!running || !isAttachedToWindow()) return;
            boolean more = graphRuns() && graph.isAttachedToWindow();
            if (nowNs - clockAt >= CLOCK_NS) {
                clockAt = nowNs;
                if (more) graph.step(nowNs);
                for (Num n : nums) if (n.advance(nowNs)) more = true;
            } else for (Num n : nums) if (n.rolling) more = true;
            if (more) clock();
        }
    };

    /** Starts the clock if it is not running */
    private void clock() {
        if (clockPosted || !running || !isAttachedToWindow()) return;
        clockPosted = true;
        Choreographer.getInstance().postFrameCallback(clockCb);
    }
    private boolean frugal;
    private int busyRun;   // readings in a row on the other side of the line

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            if (!running || !isAttachedToWindow()) return;
            if (stage < 2) {   // black: nothing to show, nothing read but the clock
                frameStats();
                if (frugal && stage == 0 && graph.isAttachedToWindow()) graph.step(System.nanoTime());   // the graph, frugal: with the numbers
                if (ticks % 8 == 0) slowStats();   // every 2 s (first: chips() reads the thermal level it leaves)
                if (ticks % 4 == 0) { chips(); pauseIcon(); live.setAlpha(live.getAlpha() > 0.6f ? 0.35f : 1f); }   // once a second
            } else if (ticks % 4 == 0) ember.setAlpha(ember.getAlpha() > 0.6f ? 0.3f : 1f);
            burnIn();
            ticks++;
            ui.postDelayed(this, TICK_MS);
        }
    };

    private void frameStats() {
        int n;
        try { n = Math.min(Bridge.frameTimes(frames), WINDOW); } catch (UnsatisfiedLinkError e) { n = 0; }
        // the newest frame times unchanged a second long: the game is not presenting (a pause, a load); the numbers would be old
        float tail = n > 0 ? frames[n - 1] + frames[Math.max(0, n - 2)] * 7f : Float.NaN;
        stale = tail == lastTail ? stale + 1 : 0;
        lastTail = tail;
        boolean fresh = n > 0 && stale < 4;
        float rate = fresh ? GameStats.fps(frames, n) : Float.NaN;
        float med = n >= 10 ? FrameStats.median(frames, n) : Float.NaN;
        // the cap in effect (GameControls) is the target when the game runs near it: 120 or 90 are no common rate GameStats.target knows
        GameControls.Host h = GameControls.host();
        int cap = h != null ? h.capRunning() : -1;   // the one the game runs at, not one waiting for a restart
        int aim = GameStats.aim(h != null && cap != -1 ? h.capRate(cap) : 0, med);
        // the target frames are measured against: the game's own rate when the median is near one (a game held at 25 fps by a slow phone would otherwise read
        // as on pace against its own median), else the median
        float tgt = aim > 0 ? 1000f / aim : med;
        float shown = h != null && fresh ? h.frameGenShown() : Float.NaN;   // frame generation: the number is the images shown, the game's own rate under it
        fps.set(Float.isNaN(shown) ? rate : shown);
        fps.view.setTextColor(Float.isNaN(shown) ? fpsCol : accent);
        fpsGame.setVisibility(Float.isNaN(shown) ? View.GONE : View.VISIBLE);
        if (!Float.isNaN(shown)) fpsGame.setText(String.format(Locale.ROOT, "game %.0f fps", rate));
        // the pill names the cap in effect while a game runs ("120 FPS", "Game owned": what its pop-up changes), else the target the frames are measured against
        boolean named = h != null && cap != -1;
        target.setText(named ? capText(h) : aim > 0 ? "/" + aim : "");
        capUnit.setVisibility(named ? View.GONE : View.VISIBLE);
        capCaret.setVisibility(h != null ? View.VISIBLE : View.GONE);
        paceNow = fresh ? GameStats.onPace(frames, n, PACE_FRAMES, tgt) : Float.NaN;
        pace.set(paceNow * 100f);
        pace.view.setTextColor(Float.isNaN(paceNow) ? text2 : paceNow >= 0.9f ? good : paceNow >= 0.75f ? warnYellow : warnRed);
        if (paceIcon != null) { int pc = pace.view.getCurrentTextColor(); if (pc == warnYellow || pc == warnRed) paceIcon.setColorFilter(pc); else paceIcon.clearColorFilter(); }   // the bento's gauge: a warning's colour
        float ft = Float.isNaN(rate) ? Float.NaN : 1000f / rate;
        frame.set(ft);
        frame.view.setTextColor(Float.isNaN(ft) || Float.isNaN(tgt) ? text : warn(FrameStats.level(ft, tgt)));
        float low = fresh ? FrameStats.onePercentLowFps(frames, n) : Float.NaN;
        vLow.setText(Float.isNaN(low) ? "—" : String.format(Locale.ROOT, "%.0f", low));
        vRun.setText(GameStats.clock(SystemClock.elapsedRealtime() - startedAt));
        graph.aim(tgt, Float.isNaN(low) ? Float.NaN : 1000f / low);
        if (graph.longView) graphNote.setText("Last 30 s");
        else {
            int shownBars = Math.min(BARS, n);
            float span = 0f;
            for (int i = n - shownBars; i < n; i++) span += frames[i];
            graphNote.setText(shownBars == 0 ? "Waiting for frames" : "Live");
        }
    }

    /** The pause button: shown while a game that can pause runs, its icon what a tap does (pause, or continue a game paused here or on the top screen) */
    private void pauseIcon() {
        GameControls.Host h = GameControls.host();
        int p = h == null ? -1 : h.paused();
        pauseBtn.setVisibility(p < 0 ? View.GONE : View.VISIBLE);
        if (p < 0 || Integer.valueOf(p).equals(pauseBtn.getTag())) return;
        pauseBtn.setTag(p);
        String name = p == 1 ? "play" : "pause";
        // the menu's solid icons are light grey: on a light theme the launcher's icon in the theme's ink
        android.graphics.drawable.Drawable d = dark ? Look.icon(getContext(), name, Look.Ink.MENU) : Icons.get(getContext(), name, Icons.Ink.NORMAL);
        if (d != null) pauseBtn.setImageDrawable(d);
        pauseBtn.setContentDescription(p == 1 ? "Continue the game" : "Pause the game");
    }

    /** The GPU, the CPU, the console mode and the state pill, once a second */
    private void chips() {
        gpuBusy = device.gpuBusy();
        boolean other = frugal ? gpuBusy >= 0 && gpuBusy < 75 : gpuBusy >= 85;
        busyRun = other ? busyRun + 1 : 0;
        if (busyRun >= 2) { frugal = !frugal; busyRun = 0; graph.live(graphRuns()); }
        gpu.set(gpuBusy < 0 ? Float.NaN : gpuBusy);
        gpu.view.setTextColor(gpuBusy >= 95 ? warnYellow : text);
        if (gpuBusy > gpuPeak) gpuPeak = gpuBusy;
        mGpu.set(gpuBusy < 0 ? 0f : gpuBusy / 100f, gpuBusy >= 95 ? warnYellow : cGpu);
        mGpu.peak(gpuPeak < 0 ? -1f : gpuPeak / 100f);
        long cur = device.cpuKHz(), max = device.cpuMaxKHz();
        float cap = device.cpuCap();
        vCpu.setText(cur <= 0 ? "—" : unit(String.format(Locale.ROOT, "%.1f", cur / 1e6f), max > 0 ? String.format(Locale.ROOT, "/%.1fGHz", max / 1e6f) : "GHz"));
        // the cap (scaling_max_freq) is information, not a warning: a performance mode sets it as well as heat (slowStats)
        ((TextView) vCpu.getTag()).setText(!Float.isNaN(cap) && cap < 0.99f ? "CPU cap " + Math.round(cap * 100) + "%" : "CPU");
        mCpu.set(cur > 0 && max > 0 ? (float) cur / max : 0f, cCpu);
        int mode = Bridge.opModeSafe();   // the in-game panel can change it while the game runs
        modeText.setText((mode == 1 ? "Docked" : mode == 0 ? "Handheld" : "Live") + (GameControls.host() != null && GameControls.host().consoleMode() >= 0 ? " \u25BE" : ""));
        String fg = GameControls.host() != null ? GameControls.host().frameGen() : null;
        fgPill.setVisibility(fg != null ? View.VISIBLE : View.GONE);
        if (fg != null) { fgText.setText(fg + " \u25BE"); fgText.setTextColor(fg.endsWith("off") ? labelCol : accent); }
        if (fgRefresh != null) fgRefresh.run();
        state();
        if (infoLine != null) infoLine.setText(cause >= 0 ? PUi.joined(driver.getText(), thrText.getText()) : driver.getText());   // PEANUTS: PUi.joined, not a middle dot (test_separators)
    }

    /** The state pill (GameStats.cause). A new cause shows once it has held two readings in a row, so a single slow second does not flash it */
    private void state() {
        int now = GameStats.cause(thermal, gpuBusy, paceNow);
        boolean held = now == causeSeen;
        causeSeen = now;
        if (now == cause || (!held && cause != -1)) return;
        cause = now;
        View p = (View) thrText.getParent();
        p.setVisibility(now < 0 || !shown.contains(StatsConfig.PILLS) ? View.GONE : View.VISIBLE);
        if (now < 0) return;
        thrText.setText(now == GameStats.COOL ? "Cool" : now == GameStats.WARM ? "Warm" : now == GameStats.THROTTLING ? "Throttling" : "GPU-bound");
        int col = now == GameStats.COOL ? good : now == GameStats.THROTTLING ? warnRed : warnYellow;
        thrDot.setBackground(PUi.round(col, PUi.dp(getContext(), 3), 0, 0));
    }

    private void slowStats() {
        Context c = getContext();
        String d = Hud.driverName();
        driver.setText(d == null ? "" : d);
        ((View) driver.getParent()).setVisibility(d == null || !shown.contains(StatsConfig.PILLS) ? View.GONE : View.VISIBLE);

        PowerManager pm = (PowerManager) c.getSystemService(Context.POWER_SERVICE);
        int th = pm != null ? pm.getCurrentThermalStatus() : -1;
        if (pm != null) { float h = pm.getThermalHeadroom(10); if (!Float.isNaN(h)) headroom = h; }   // NaN when asked again within about a second (the overlay asks too): the last one
        // Android's thermal signals only. Overlay's dot also counts a CPU cap below 85 % as throttling, but on the AYN Thor the main cluster sits at 64 % of its
        // top clock in the default performance mode with thermal status 0 (seen 2026-11-21): a cap is a mode as often as heat, so the CPU tile shows it instead
        thermal = GameStats.throttle(th, headroom, Float.NaN);

        int t = SocTemp.celsius();
        if (t != SocTemp.NONE && (socPeak == SocTemp.NONE || t > socPeak)) socPeak = t;
        soc.set(t == SocTemp.NONE ? Float.NaN : t);
        int socLv = t == SocTemp.NONE ? 0 : t >= 80 ? 2 : t >= 70 ? 1 : 0;
        soc.view.setTextColor(warn(socLv));
        mSoc.set(t == SocTemp.NONE ? 0f : t / 100f, socLv > 0 ? warn(socLv) : cSoc);
        iconTint(StatsConfig.SOC, socLv > 0 ? warn(socLv) : cSoc);
        mSoc.peak(socPeak == SocTemp.NONE ? -1f : socPeak / 100f);
        // the peak named when it is 3 degrees above now: a run that warmed and cooled again
        boolean peaked = t != SocTemp.NONE && socPeak >= t + 3;
        ((TextView) soc.view.getTag()).setText(bento ? (peaked ? "\u25B2" + socPeak + "\u00B0 peak" : "Now") : peaked ? "Temp \u25B2" + socPeak + "\u00B0" : "Temp");

        battery(c);
        memory(c);
    }

    /**
     * The power, the level and the time left. The current (BATTERY_PROPERTY_CURRENT_NOW) and the voltage give watts at once, the tile's value; the time left
     * is the charge counter over the current, averaged over the last readings. While charging the watts are what goes into the battery (+): what the phone
     * uses then does not show in the battery's current. Where the current does not read, the value is the level and the level's fall an hour gives the time
     * left (GameStats.drainPerHour: after 5 minutes and a fall of 2 points).
     */
    private void battery(Context c) {
        TextView lab = (TextView) vBat.getTag();
        Intent b;
        try { b = c.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED)); } catch (RuntimeException e) { b = null; }
        int level = -1, mv = -1;
        float temp = Float.NaN;
        boolean charging = false;
        if (b != null) {
            int l = b.getIntExtra(BatteryManager.EXTRA_LEVEL, -1), sc = b.getIntExtra(BatteryManager.EXTRA_SCALE, 100), tc = b.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Integer.MIN_VALUE);
            int st = b.getIntExtra(BatteryManager.EXTRA_STATUS, -1);
            level = l >= 0 && sc > 0 ? l * 100 / sc : -1;
            temp = tc != Integer.MIN_VALUE ? tc / 10f : Float.NaN;
            mv = b.getIntExtra(BatteryManager.EXTRA_VOLTAGE, -1);
            charging = st == BatteryManager.BATTERY_STATUS_CHARGING || st == BatteryManager.BATTERY_STATUS_FULL || b.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0;
        }
        if (level < 0) { watts.set(Float.NaN); lab.setText("Battery"); mBat.set(0f, good); iconTint(StatsConfig.BAT, good); return; }
        BatteryManager bm = (BatteryManager) c.getSystemService(Context.BATTERY_SERVICE);
        float amps = bm == null ? Float.NaN : GameStats.amps(bm.getLongProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW));
        long charge = bm == null ? -1 : bm.getLongProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER);
        long now = SystemClock.elapsedRealtime();
        if (charging != wasCharging) ampsAvg = Float.NaN;   // charging and draining are two different currents
        if (charging != wasCharging || batFrom < 0 || level > batFrom) { batFrom = level; batFromAt = now; }
        wasCharging = charging;
        if (!Float.isNaN(amps)) ampsAvg = Float.isNaN(ampsAvg) ? amps : ampsAvg + (amps - ampsAvg) * 0.3f;   // about 6 s to settle
        float w = GameStats.watts(ampsAvg, mv);
        mBat.set(level / 100f, level <= 15 ? warnRed : level <= 30 ? warnYellow : cBat);
        iconTint(StatsConfig.BAT, level <= 15 ? warnRed : level <= 30 ? warnYellow : good);
        int left = charging ? -1 : GameStats.minutesLeftAt(charge, ampsAvg);
        if (!charging && left < 0) left = GameStats.minutesLeft(level, GameStats.drainPerHour(batFrom, batFromAt, level, now));
        String until = charging || left < 0 ? "" : GameStats.shortDuration(left);
        if (Float.isNaN(w)) {   // no current on this phone: the level is the value, as before
            watts.clear(level + "%");
            lab.setText(charging ? "Charging" : left < 0 ? "Battery" : PUi.joined("Bat", until));
        } else {
            watts.set(w);
            lab.setText(charging ? level + "% ⚡︎" : PUi.joined(level + "%", until));
        }
        watts.view.setTextColor(warn(FrameStats.batteryLevel(temp)));   // the battery's temperature colours it
    }

    private void memory(Context c) {
        ActivityManager am = (ActivityManager) c.getSystemService(Context.ACTIVITY_SERVICE);
        if (am == null) return;
        ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
        am.getMemoryInfo(mi);
        if (mi.totalMem <= 0) { vRam.setText("—"); return; }
        long used = mi.totalMem - mi.availMem;
        // the game's own: its CPU side and its GPU side (DeviceStats); the phone's RAM in use behind it on the meter
        int pid = android.os.Process.myPid();   // this page runs in the game's process
        long cpu = device.appCpuBytes(pid), gpuMem = device.appGpuBytes(pid);
        long game = cpu < 0 ? -1 : cpu + Math.max(0, gpuMem);
        if (game > ramPeak) ramPeak = game;
        vRam.setText(game < 0 ? unit(String.format(Locale.ROOT, "%.1f", used / GIB), String.format(Locale.ROOT, "/%.0fGB", mi.totalMem / GIB))
                : unit(String.format(Locale.ROOT, "%.1f", game / GIB), "GB"));
        vRam.setContentDescription(String.format(Locale.ROOT, "Game RAM %.1f GB, at most %.1f GB this run; the phone %.1f of %.1f GB in use",
                Math.max(0, game) / GIB, Math.max(0, ramPeak) / GIB, used / GIB, mi.totalMem / GIB));
        // the value is the game's; the label the phone's RAM in use over all of it, coloured when it runs short (the run's peak is the meter's tick)
        int lv = FrameStats.ramLevel(used, mi.totalMem, mi.lowMemory);
        TextView lab = (TextView) vRam.getTag();
        lab.setText(game < 0 ? "RAM" : String.format(Locale.ROOT, "%.1f/%.0fGB", used / GIB, mi.totalMem / GIB));
        lab.setTextColor(game >= 0 && lv > 0 ? warn(lv) : labelCol);
        vRam.setTextColor(game < 0 ? warn(lv) : text);
        int col = lv > 0 ? warn(lv) : cMem;
        mRam.set(game < 0 ? (float) used / mi.totalMem : (float) game / mi.totalMem, col, (float) used / mi.totalMem);
        mRam.peak(game < 0 ? -1f : (float) ramPeak / mi.totalMem);
        if (gpuMem > 0) ((TextView) gpu.view.getTag()).setText(String.format(Locale.ROOT, "VRAM %.1fGB", gpuMem / GIB));
    }

    /** The pixel shifter and the dim and black stages after a while without a touch */
    private void burnIn() {
        long now = SystemClock.elapsedRealtime();
        int[] at = shift ? GameStats.orbit(now - startedAt) : new int[] {0, 0};
        if (content.getTranslationX() != at[0] || content.getTranslationY() != at[1]) { content.setTranslationX(at[0]); content.setTranslationY(at[1]); }
        if (sheetOpen || popup != null) return;   // the sheet or a pop-up is being read
        long idle = now - touchedAt;
        if (stage < 2 && autoOff && idle >= GameStats.OFF_MS) {
            stage = 2;
            graph.live(false);
            dim.animate().alpha(1f).setDuration(Motion.on() ? 1500 : 0).start();
            ember.setVisibility(View.VISIBLE);
        } else if (stage == 0 && autoDim && idle >= GameStats.DIM_MS) {
            stage = 1;
            graph.live(false);   // dimmed: the graph holds still, no draw a display frame
            dim.animate().alpha(dimAlpha()).setDuration(Motion.on() ? 1500 : 0).start();
        }
        if (stage == 2 && ticks % 240 == 0) {   // the dot moves once a minute, somewhere in the middle of the page
            int w = getWidth(), h = getHeight(), s = ember.getWidth();
            if (w > 0 && h > 0) {
                java.util.Random r = new java.util.Random(now);
                ember.setTranslationX(w * 0.2f + r.nextFloat() * (w * 0.6f - s));
                ember.setTranslationY(h * 0.2f + r.nextFloat() * (h * 0.6f - s));
            }
        }
    }

    // ---- the guide: what each number means, in the sheet and on a long press of its tile ----

    private static final String[][] GUIDE = {
            {"fps", "FPS", "Frames each second. The pill under it sets the frame rate cap.", "Frames each second. The pill sets the cap."},
            {"pace", "On pace", "The share of the latest frames that came on time. 90 % or more feels smooth.", "Frames on time. 90 % or more feels smooth."},
            {StatsConfig.FRAME, "Frame", "How long one frame takes. 16.7 ms is 60 FPS; lower is faster.", "Time per frame. 16.7 ms is 60 FPS."},
            {StatsConfig.LOW, "1% low", "The frame rate of the slowest 1 % of frames. Close to the FPS means no stutter.", "Slowest 1 % of frames. Close to FPS: no stutter."},
            {StatsConfig.GPU, "GPU", "How busy the graphics chip is, its clock, and the video memory the game uses (VRAM).", "Graphics chip load, clock and VRAM."},
            {StatsConfig.CPU, "CPU", "The main cores' clock now and at most. CPU cap: how far the system lets them run.", "Main cores' clock. Cap: what the system allows."},
            {StatsConfig.SOC, "Temp", "The chip's temperature. The ▲ number is the highest this run.", "Chip temperature; ▲ is this run's highest."},
            {StatsConfig.BAT, "Power", "The battery's charge, or the power drawn in watts, and the time left.", "Charge or watts, and time left."},
            {StatsConfig.RAM, "RAM", "The memory the game uses, and the phone's memory in use of all of it.", "Game memory, and the phone's in use."},
            {StatsConfig.RUN, "Time", "How long this game has been running.", "How long this game has run."},
    };

    /** A tile's line of the guide in a pop-up, as the console mode's; a tap anywhere closes it */
    private void explain(View from, String key) {
        for (String[] g : GUIDE) if (g[0].equals(key) && popup == null) {
            Haptics.play(from, Haptics.Word.TICK);
            Context c = getContext();
            FrameLayout scrim = new FrameLayout(c);
            scrim.setBackgroundColor(0x99000000);
            scrim.setOnClickListener(v -> closeControl());
            LinearLayout box = column(c);
            int p = PUi.dp(c, 16);
            box.setPadding(p, p, p, p);
            box.setBackground(PUi.round(tileBg, PUi.dp(c, 16), track, PUi.dp(c, 1)));
            box.addView(section(c, g[1]));
            TextView t = PUi.text(c, g[2], 15, R.color.bn_text, 400);
            t.setTextColor(text);
            PUi.add(box, t, 8);
            scrim.addView(box, new FrameLayout.LayoutParams(Math.min(PUi.dp(c, 360), getWidth() - 2 * PUi.dp(c, 24)), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
            popup = scrim;
            addView(scrim, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }
    }

    // ---- the console mode and frame rate cap pop-ups ----

    /** A centred pop-up over the page: Docked / Handheld (MODE), the frame rate caps (CAP) or frame generation's settings (FG; they stay open for more picks), from
     *  GameControls; a pick applies at once and closes it, a tap outside closes it */
    private void openControl(View from, int kind) {
        GameControls.Host h = GameControls.host();
        if (h == null || popup != null) return;
        Haptics.play(from, Haptics.Word.TICK);
        touchedAt = SystemClock.elapsedRealtime();
        Context c = getContext();
        FrameLayout scrim = new FrameLayout(c);
        scrim.setBackgroundColor(0x99000000);
        scrim.setClickable(true);
        scrim.setOnClickListener(v -> closeControl());
        LinearLayout box = column(c);
        int p = PUi.dp(c, 16);
        box.setPadding(p, p, p, p);
        // a hairline in the tiles' colour sets it off the page. Frame generation's rows are the top screen panel's (Lsfg.rows, light words in the game's
        // dark context): their box stays the panel's dark grey
        box.setBackground(PUi.round(kind == FG ? 0xFF202124 : tileBg, PUi.dp(c, 16), track, PUi.dp(c, 1)));
        box.setClickable(true);   // a tap on the box is not a tap outside
        if (kind == FG) fgRefresh = h.frameGenRows(box);   // the in-game panel's rows, with their own heading
        else if (kind == MODE) {
            box.addView(section(c, "Console mode"));
            int cur = h.consoleMode();
            PUi.add(box, choices(c, new String[] {"Docked", "Handheld"}, cur, new boolean[] {cur >= 0, cur >= 0},
                    m -> { h.consoleMode(m); modeText.setText((m == 0 ? "Docked" : "Handheld") + " \u25BE"); closeControl(); }), 8);
            if (cur < 0) { TextView n = PUi.small(c, "This game's Resolution sets the mode (Game settings)."); n.setTextColor(labelCol); PUi.add(box, n, 8); }
        } else {
            box.addView(section(c, "Frame rate cap"));
            int[] caps = h.caps();
            int cur = h.cap(), at = -1;
            String[] labels = new String[caps.length];
            boolean[] offered = new boolean[caps.length];
            for (int i = 0; i < caps.length; i++) { labels[i] = h.capLabel(caps[i]); offered[i] = h.capOffered(caps[i]); if (caps[i] == cur) at = i; }
            PUi.add(box, choices(c, labels, at, offered, i -> {
                h.cap(caps[i]);
                target.setText(capText(h));
                closeControl();
                // a pick the game takes only at its next start (to or from Game owned, a limited game's 120): the pop-up opens again with its note,
                // "Restart the game to apply 60 fps.", so the game running on at its old rate does not read as the pick not taken
                if (h.capRunning() != h.cap()) openControl(from, CAP);
            }), 8);
            String note = h.capNote();
            if (note != null) { TextView n = PUi.small(c, note); n.setTextColor(labelCol); PUi.add(box, n, 8); }
        }
        PanelPolish.apply(box);   // as the top screen panel's choices: up to 4 short ones one track, more a list with round marks
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(Math.min(PUi.dp(c, 360), getWidth() - 2 * PUi.dp(c, 24)), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER);
        View shown = box;
        if (kind == FG) { android.widget.ScrollView sv = new android.widget.ScrollView(c); sv.addView(box); shown = sv; }   // four settings: taller than a small screen
        scrim.addView(shown, lp);
        popup = scrim;
        addView(scrim, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
    }

    /** The cap pill's text: the cap the game runs at ("120 FPS", "Game owned"), and the picked one while it waits for a restart ("120 \u2192 90 FPS", "60 FPS → Game") */
    private static String capText(GameControls.Host h) {
        if (h.heldForHeat()) return "30 FPS (hot)";   // held for heat: its pop-up's line says until when
        int run = h.capRunning(), picked = h.cap();
        String a = h.capLabel(run).replace("fps", "FPS");
        if (picked == run || picked == -1) return a;
        String b = h.capLabel(picked).replace("fps", "FPS").replace("Game owned", "Game");
        a = a.replace("Game owned", "Game");
        if (a.endsWith(" FPS") && b.endsWith(" FPS")) a = a.substring(0, a.length() - 4);   // one unit for both: "120 \u2192 90 FPS"
        return a + " \u2192 " + b;
    }

    private void closeControl() {
        if (popup == null) return;
        removeView(popup);
        popup = null;
        fgRefresh = null;
        touchedAt = SystemClock.elapsedRealtime();
    }

    /** A pop-up's choices, PanelPolish styles them; {@code enabled} false: greyed out, no tap */
    private android.widget.RadioGroup choices(Context c, String[] labels, int picked, boolean[] enabled, java.util.function.IntConsumer pick) {
        android.widget.RadioGroup g = new android.widget.RadioGroup(c);
        for (int i = 0; i < labels.length; i++) {
            int k = i;
            android.widget.RadioButton b = new android.widget.RadioButton(c);
            b.setId(View.generateViewId());
            b.setText(labels[i]);
            b.setTextSize(15);
            b.setTextColor(enabled[i] ? text : text2);
            g.addView(b);
            b.setChecked(i == picked);
            b.setEnabled(enabled[i]);
            b.setOnClickListener(v -> { Haptics.play(v, Haptics.Word.CLICK); pick.accept(k); });
        }
        return g;
    }

    // ---- the settings sheet ----

    private void openSheet(boolean on) {
        sheetOpen = on;
        if (guideBack != null) guideBack.run();   // it opens on the settings, not on the guide left open
        sheet.setVisibility(on ? View.VISIBLE : View.GONE);
        touchedAt = SystemClock.elapsedRealtime();
    }

    /** Presets, the items shown and the burn-in guards; each change is kept at once (PeanutsPrefs) and the page made again behind the sheet */
    private View sheet(Context c) {
        FrameLayout f = new FrameLayout(c);
        f.setBackgroundColor(blend(black && dark ? Color.BLACK : pageBg, Color.BLACK, 0.1f) & 0xF7FFFFFF);   // a light theme's words need its own ground, black page or not
        f.setClickable(true);   // touches stop here, not on the card under it
        ScrollView sv = new ScrollView(c);
        sv.setFillViewport(true);
        sv.setVerticalScrollBarEnabled(false);
        LinearLayout col = column(c);
        int pad = PUi.dp(c, 16);
        col.setPadding(pad + PUi.dp(c, 2), pad, pad + PUi.dp(c, 2), pad);
        // as the top screen's side panel (SidePanel, PanelPolish): a boxed back button beside the title, the presets one track, a switch a row
        col.addView(sheetHead(c, "Bottom Screen Stats", "Close", v -> openSheet(false)));

        PUi.add(col, section(c, "Preset"), 16);
        android.widget.RadioGroup seg = new android.widget.RadioGroup(c);   // PanelPolish makes it one track, the picked one brown
        String now = StatsConfig.match(shown);
        String[] names = {"Simple", "Full"};   // two presets; what each shows is fixed (no picking items by hand)
        String[] keys = {StatsConfig.SIMPLE, StatsConfig.FULL};
        for (int i = 0; i < keys.length; i++) {
            String k = keys[i];
            android.widget.RadioButton b = new android.widget.RadioButton(c);
            b.setId(View.generateViewId());
            b.setText(names[i]);
            b.setTextSize(15);
            seg.addView(b);
            b.setChecked(k.equals(now));
            b.setOnClickListener(v -> { Haptics.play(v, Haptics.Word.CLICK); setShown(StatsConfig.preset(k)); });
        }
        PUi.add(col, seg, 8);

        if (shown.contains(StatsConfig.GRAPH)) {   // where the graph opens; a tap on it still switches
            PUi.add(col, section(c, "Graph"), 16);
            boolean liveNow = PeanutsPrefs.statsGraphLive(getContext());
            PUi.add(col, choices(c, new String[] {"Last 30 s", "Live"}, liveNow ? 1 : 0, new boolean[] {true, true},
                    i -> { PeanutsPrefs.statsGraphLive(getContext(), i == 1); build(); }), 8);
        }

        // the screen: its brightness (a veil over this page only) and the black page; then the burn-in guards. Dim fixed labels and black after 30 min
        // are no longer offered (build)
        PUi.add(col, section(c, "Screen"), 16);
        // name left, value right, as PanelPolish makes a slider's label, but in the theme's words: its row (valued) is the dark panel's light grey
        LinearLayout brow = PUi.row(c);
        TextView bn = PUi.text(c, "Brightness", 16, R.color.bn_text, 400), bl = PUi.text(c, PeanutsPrefs.statsBrightness(getContext()) + " %", 16, R.color.bn_text, 400);
        bn.setTextColor(text);
        bl.setTextColor(text);
        bl.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        brow.addView(bn, PUi.weight());
        brow.addView(bl, PUi.wrap());
        PUi.add(col, brow, 4);
        android.widget.SeekBar bright = new android.widget.SeekBar(c);
        bright.setMax(70);   // 30..100 %
        bright.setProgress(PeanutsPrefs.statsBrightness(getContext()) - 30);
        bright.setOnSeekBarChangeListener(new android.widget.SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(android.widget.SeekBar s, int p, boolean user) {
                if (!user) return;
                PeanutsPrefs.statsBrightness(getContext(), p + 30);
                bl.setText((p + 30) + " %");
                if (stage == 0) dim.setAlpha(veil());
            }
            @Override public void onStartTrackingTouch(android.widget.SeekBar s) {}
            @Override public void onStopTrackingTouch(android.widget.SeekBar s) {}
        });
        PUi.add(col, bright, 2);
        String[] guards = {StatsConfig.BLACK, StatsConfig.SHIFT, StatsConfig.AUTO_DIM};
        String[] guardNames = {"Black background", "Pixel shifter", "Dim after 10 min"};
        for (int i = 0; i < guards.length; i++) {
            String k = guards[i];
            half(c, col, toggle(c, guardNames[i], PeanutsPrefs.statsGuard(getContext(), k), v -> {
                PeanutsPrefs.statsGuard(getContext(), k, !PeanutsPrefs.statsGuard(getContext(), k));
                build();
            }));
        }

        // the guide on a page of its own (reading, not a setting), as the top screen menu's rows that open a page
        ScrollView guide = guidePage(c);
        View hair = new View(c);
        hair.setBackgroundColor(edge);
        PUi.add(col, hair, 14, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(c, 1)));
        LinearLayout gr = PUi.row(c);
        gr.setGravity(Gravity.CENTER_VERTICAL);
        gr.setMinimumHeight(PUi.dp(c, 44));
        TextView gn = PUi.text(c, "Guide", 16, R.color.bn_text, 400);
        gn.setTextColor(text);
        gr.addView(gn, PUi.weight());
        TextView chev = PUi.text(c, "›", 20, R.color.bn_text_2, 400);
        chev.setTextColor(text2);
        gr.addView(chev, PUi.wrap());
        gr.setOnClickListener(v -> { Haptics.play(v, Haptics.Word.CLICK); sv.setVisibility(View.GONE); guide.setVisibility(View.VISIBLE); });
        PUi.add(col, gr, 4);
        TextView note = PUi.small(c, "Tip: hold any number to see what it means. Kept for every game; a touch wakes a dimmed screen.");
        note.setTextColor(labelCol);
        PUi.add(col, note, 6);
        PanelPolish.apply(col);
        sv.addView(col);
        f.addView(sv, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        guide.setVisibility(View.GONE);
        f.addView(guide, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        guideBack = () -> { guide.setVisibility(View.GONE); sv.setVisibility(View.VISIBLE); };
        return f;
    }

    private Runnable guideBack;   // the guide page's back: to the sheet

    /** The sheet's and the guide's head: a boxed back button (the top screen panel's pis_back) beside the title */
    private LinearLayout sheetHead(Context c, String title, String backLabel, View.OnClickListener back) {
        LinearLayout head = PUi.row(c);
        head.setGravity(Gravity.CENTER_VERTICAL);
        ImageView close = PUi.iconButton(c, R.drawable.ic_back, backLabel, PUi.Kind.QUIET, v -> { Haptics.play(v, Haptics.Word.TICK); back.onClick(v); });
        android.graphics.drawable.Drawable bs = Look.icon(c, "back", Look.Ink.MENU);
        if (bs != null && dark) close.setImageDrawable(bs); else close.setColorFilter(text);
        close.setBackground(PUi.round(tileBg, PUi.dp(c, 12), 0, 0));
        head.addView(close, new LinearLayout.LayoutParams(PUi.dp(c, 44), PUi.dp(c, 44)));
        TextView t = PUi.text(c, title, 22, R.color.bn_text, 400);
        t.setTextColor(text);
        LinearLayout.LayoutParams tl = PUi.weight();
        tl.leftMargin = PUi.dp(c, 14);
        head.addView(t, tl);
        return head;
    }

    /** The guide: each number's name and its short line, two a row so it fits the bottom screen */
    private ScrollView guidePage(Context c) {
        ScrollView sv = new ScrollView(c);
        sv.setFillViewport(true);
        sv.setVerticalScrollBarEnabled(false);
        LinearLayout col = column(c);
        int pad = PUi.dp(c, 16);
        col.setPadding(pad + PUi.dp(c, 2), pad, pad + PUi.dp(c, 2), pad);
        col.addView(sheetHead(c, "Guide", "Back", v -> { if (guideBack != null) guideBack.run(); }));
        LinearLayout row = null;
        for (int i = 0; i < GUIDE.length; i++) {
            if (i % 2 == 0) { row = PUi.row(c); row.setBaselineAligned(false); PUi.add(col, row, i == 0 ? 16 : 12); }   // not baseline aligned: both columns start at the top
            LinearLayout cell = column(c);
            TextView n = PUi.text(c, GUIDE[i][1], 15, R.color.bn_text, 500);
            n.setTextColor(text);
            cell.addView(n);
            TextView b = PUi.small(c, GUIDE[i][3]);
            b.setTextColor(text2);
            PUi.add(cell, b, 2);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
            if (i % 2 > 0) lp.leftMargin = PUi.dp(c, 16);
            row.addView(cell, lp);
        }
        sv.addView(col);
        return sv;
    }

    private void setShown(Set<String> s) {
        PeanutsPrefs.statsShown(getContext(), StatsConfig.format(s));
        build();
    }

    /** A section head, as the top screen panel's (PanelPolish: CONTROLLERS): bold capitals in the theme's accent, spaced */
    private TextView section(Context c, String s) {
        TextView t = PUi.text(c, s, 12, R.color.bn_text_2, 700);
        t.setTextColor(accent);
        t.setAllCaps(true);
        t.setLetterSpacing(0.08f);
        return t;
    }

    /** A switch row, as the top screen panel's (PanelPolish draws the switch): its name at the left, the switch at the right */
    private android.widget.CheckBox toggle(Context c, String label, boolean on, View.OnClickListener l) {
        android.widget.CheckBox b = new android.widget.CheckBox(c);
        b.setText(label);
        b.setTextSize(16);
        b.setTextColor(text);
        b.setChecked(on);
        b.setOnClickListener(v -> { Haptics.play(v, Haptics.Word.CLICK); l.onClick(v); });
        PanelPolish.apply(b);   // before it has a place: the switch, but not the panel's full width (half keeps it to its half)
        return b;
    }

    /** A switch into two a row: the names are short, so the sheet fits the bottom screen with less scrolling */
    private static void half(Context c, LinearLayout col, View t) {
        View last = col.getChildCount() > 0 ? col.getChildAt(col.getChildCount() - 1) : null;
        LinearLayout row;
        if (last instanceof LinearLayout && "pair".equals(last.getTag()) && ((LinearLayout) last).getChildCount() == 1) row = (LinearLayout) last;
        else { row = PUi.row(c); row.setTag("pair"); row.setWeightSum(2); col.addView(row, PUi.fill()); }   // weight sum 2: a last one alone keeps its half
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        // the weights share what the margins leave: a first one holds the whole 24 dp gap (alone, it lines up with the pairs), a second takes it over
        if (row.getChildCount() > 0) { ((LinearLayout.LayoutParams) row.getChildAt(0).getLayoutParams()).rightMargin = 0; lp.leftMargin = PUi.dp(c, 24); }
        else lp.rightMargin = PUi.dp(c, 24);
        row.addView(t, lp);
    }

    // ---- helpers ----

    /** A group colour as it is on the dark theme; on the light one 35 % darker, so the pastel reads on cream */
    private int tone(int color) {
        if (dark) return color;
        return blend(color, Color.BLACK, 0.35f);
    }

    /** a moved towards b by t (0..1), opaque */
    private static int blend(int a, int b, float t) {
        int r = Math.round(Color.red(a) + (Color.red(b) - Color.red(a)) * t), g = Math.round(Color.green(a) + (Color.green(b) - Color.green(a)) * t),
                bl = Math.round(Color.blue(a) + (Color.blue(b) - Color.blue(a)) * t);
        return Color.rgb(r, g, bl);
    }

    private int warn(int level) { return level >= 2 ? warnRed : level == 1 ? warnYellow : text; }

    /** A value with its unit smaller and quieter */
    private CharSequence unit(String value, String unit) {
        SpannableStringBuilder s = new SpannableStringBuilder(value);
        if (unit.isEmpty()) return s;
        int a = s.length();
        s.append(unit);
        s.setSpan(new RelativeSizeSpan(0.7f), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        s.setSpan(new ForegroundColorSpan(text2), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        return s;
    }

    /**
     * One stat tile, kept by its item (laid into a row by build): the value, a coloured dot and the label, a meter when given. Returns the value; its tag is
     * the label (the battery's, the CPU's and the RAM's change)
     */
    private TextView tileView(Context c, String key, String labelText, int dotColor, Meter meter) {
        LinearLayout t = column(c);
        int p = bigTiles ? 14 : 8;   // Simple's tiles: larger, to read at a glance
        t.setPadding(PUi.dp(c, p), PUi.dp(c, p + 1), PUi.dp(c, p), PUi.dp(c, p));
        if (bigTiles) t.setBackground(PUi.round(tileBg, PUi.dp(c, 10), 0, 0));   // Full: flat on their card, no card in a card
        TextView v = PUi.text(c, "—", bigTiles ? 28 : 16, R.color.bn_text, 500);   // Simple: a step under the frame rate, which leads
        if (bigTiles) v.setTextSize(TypedValue.COMPLEX_UNIT_DIP, 28);   // dp, not sp: as the frame rate
        v.setTextColor(text);
        v.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));   // medium, as the top screen panel
        v.setSingleLine(true);
        t.addView(v);
        LinearLayout l = PUi.row(c);
        l.setGravity(Gravity.CENTER_VERTICAL);
        // the reading's icon in its group's colour (tileIcon), else the dot of that colour (a build without the Peanuts icons)
        android.graphics.drawable.Drawable ic = Icons.get(c, tileIcon(key), Icons.Ink.NORMAL);
        View d;
        if (ic != null) {
            ic = ic.mutate();
            ImageView iv = new ImageView(c);
            iv.setImageDrawable(ic);
            int s = PUi.dp(c, bigTiles ? 16 : 14);
            iv.setLayoutParams(new LinearLayout.LayoutParams(s, s));
            tileIcons.put(key, iv);
            d = iv;
        } else {
            d = dot(c, dotColor);
            if (bigTiles) { d.setLayoutParams(new LinearLayout.LayoutParams(PUi.dp(c, 8), PUi.dp(c, 8))); d.setBackground(PUi.round(dotColor, PUi.dp(c, 4), 0, 0)); }
        }
        l.addView(d);
        TextView lab = label(c, labelText);
        if (bigTiles) lab.setTextSize(12);
        l.addView(lab, gapLeft(c, bigTiles ? 6 : 5));
        PUi.add(t, l, bigTiles ? 2 : 1);
        v.setTag(lab);
        if (meter != null) PUi.add(t, meter, bigTiles ? 8 : 6, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, PUi.dp(c, bigTiles ? 5 : 3)));
        tiles.put(key, t);
        t.setOnLongClickListener(x -> { explain(x, key); return true; });   // its line of the guide
        return v;
    }

    /** A tile's icon (Icons, pi_<name>): the frame times a stopwatch, the GPU a graphics card, the CPU a chip, the SoC a thermometer, the battery, the game's
     *  memory, the run's clock */
    private static String tileIcon(String key) {
        switch (key) {
            case StatsConfig.FRAME: case StatsConfig.LOW: return "frame";
            case StatsConfig.GPU: return "gpu";
            case StatsConfig.CPU: return "cpu";
            case StatsConfig.SOC: return "temp";
            case StatsConfig.BAT: return "battery";
            case StatsConfig.RAM: return "storage";
            case StatsConfig.RUN: return "clock";
            default: return null;
        }
    }

    /** A bento tile: a header (its icon, 26 dp in the tile's colour, and its name) over the number, the line under it and the meter, the header at the top and the
     *  rest at the bottom so the tall tile is filled; the dot before the line goes (the icon has its colour) */
    private void bentoTile(Context c, String key, LinearLayout t) {
        String icon, title;
        int col;
        switch (key) {
            case StatsConfig.SOC: icon = "temp"; title = "Temp"; col = cSoc; break;
            case StatsConfig.BAT: icon = "battery"; title = "Power"; col = cBat; break;
            case StatsConfig.RAM: icon = "storage"; title = "RAM"; col = cMem; break;
            case StatsConfig.RUN: icon = "clock"; title = "Time"; col = PUi.col(c, R.color.bn_banana); break;
            default: return;   // not one of Simple's: as it is
        }
        View value = t.getChildAt(0), line = t.getChildAt(1), meter = t.getChildCount() > 2 ? t.getChildAt(2) : null;
        ((LinearLayout) line).getChildAt(0).setVisibility(View.GONE);
        t.removeAllViews();
        LinearLayout head = PUi.row(c);
        android.graphics.drawable.Drawable d = Icons.get(c, icon, Icons.Ink.NORMAL);
        if (d != null) {
            ImageView iv = new ImageView(c);
            d = d.mutate();
            iv.setImageDrawable(d);
            head.addView(iv, new LinearLayout.LayoutParams(PUi.dp(c, 26), PUi.dp(c, 26)));
            tileIcons.put(key, iv);
        }
        head.addView(PUi.spacer(c));
        TextView h = label(c, title);
        h.setTextSize(11);
        head.addView(h, PUi.wrap());
        t.addView(head, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        t.addView(new View(c), new LinearLayout.LayoutParams(1, 0, 1f));
        t.addView(value);
        t.addView(line);
        if (meter != null) t.addView(meter);
    }

    /** A card of the Simple bento (build), as the page's card: rounded 20 dp, the card's colour, its hairline (darker on a black page) */
    private LinearLayout bentoCard(Context c, boolean black, int cardBg) {
        LinearLayout k = column(c);
        k.setBackground(bentoBack(c, black, cardBg));
        int p = PUi.dp(c, 14);
        k.setPadding(p, p, p, p);
        return k;
    }

    private android.graphics.drawable.Drawable bentoBack(Context c, boolean black, int cardBg) {
        return PUi.round(cardBg, PUi.dp(c, 20), edge, PUi.dp(c, 1));
    }

    /** A tile's icon in a warning's colour (the battery's level, the SoC's heat), as its meter; its own inks otherwise */
    private void iconTint(String key, int color) {
        ImageView iv = tileIcons.get(key);
        if (iv != null) { if (color == warnYellow || color == warnRed) iv.setColorFilter(color); else iv.clearColorFilter(); }
    }

    private static View dot(Context c, int color) {
        View d = new View(c);
        d.setBackground(PUi.round(color, PUi.dp(c, 3), 0, 0));
        d.setLayoutParams(new LinearLayout.LayoutParams(PUi.dp(c, 6), PUi.dp(c, 6)));
        return d;
    }

    private static LinearLayout.LayoutParams gapLeft(Context c, int dp) {
        LinearLayout.LayoutParams lp = PUi.wrap();
        lp.leftMargin = PUi.dp(c, dp);
        return lp;
    }

    private TextView label(Context c, String s) {
        TextView l = PUi.text(c, s, 11, R.color.bn_text_2, 400);
        l.setSingleLine(true);
        l.setTextColor(labelCol);
        return l;
    }

    /** A rounded chip; with a dot, the dot and a label (child 1) */
    private LinearLayout pill(Context c, View dot, String s) {
        LinearLayout p = PUi.row(c);
        p.setBackground(PUi.round(track, PUi.dp(c, 999), 0, 0));
        p.setPadding(PUi.dp(c, 8), PUi.dp(c, 3), PUi.dp(c, 8), PUi.dp(c, 3));
        if (dot != null) { p.addView(dot); p.addView(pillText(c, s), gapLeft(c, 5)); }
        return p;
    }

    private TextView pillText(Context c, String s) {
        TextView t = PUi.text(c, s, 11, R.color.bn_text_2, 400);
        t.setSingleLine(true);
        t.setTextColor(text2);   // the pills change, so not dimmed with the fixed labels
        return t;
    }

    private static LinearLayout column(Context c) {
        LinearLayout l = new LinearLayout(c);
        l.setOrientation(LinearLayout.VERTICAL);
        return l;
    }

    /**
     * A number that rolls to its next value (about 0.3 s, eased out) instead of jumping, as a speedometer: its view shows fmt of the value in between, moved on
     * by the page's clock (clock: 30 a second, with the graph, so the two draw in the same frames). It rolls only for a change of at least {@code step} (a
     * small one is written at once) and not while the GPU is busy (frugal) or the page is dimmed, and its view is written only when its text changes. Rolling on its own animator
     * at every 4 Hz reading kept the page drawing 55-60 times a second (dumpsys gfxinfo, 2026-11-21). NaN shows the dash at once; under reduced motion
     * (Motion.on false) every value is set at once.
     */
    private final class Num {
        final TextView view;
        private final java.util.function.Function<Float, CharSequence> fmt;
        private final String none;
        private final float step;
        private float shown = Float.NaN, from, to = Float.NaN;
        private long startNs;
        private boolean rolling;

        Num(TextView view, java.util.function.Function<Float, CharSequence> fmt, String none, float step) {
            this.view = view; this.fmt = fmt; this.none = none; this.step = step;
            view.setText(none);
            nums.add(this);
        }

        void set(float v) {
            if (Float.isNaN(v)) { rolling = false; shown = Float.NaN; write(none); return; }
            if (rolling && Math.abs(v - to) < step) { to = v; return; }   // rolling already, to about this: it lands there
            if (Float.isNaN(shown) || !Motion.on() || frugal || stage != 0 || Math.abs(v - shown) < step) { rolling = false; shown = v; write(fmt.apply(v)); return; }
            from = shown;
            to = v;
            startNs = System.nanoTime();
            rolling = true;
            clock();
        }

        /** One step of the roll at the clock's time; true while it is still rolling */
        boolean advance(long nowNs) {
            if (!rolling) return false;
            float k = Math.min(1f, (nowNs - startNs) / 300e6f), e = 1f - (1f - k) * (1f - k);   // eased out
            shown = from + (to - from) * e;
            write(fmt.apply(k >= 1f ? to : shown));
            if (k >= 1f) { shown = to; rolling = false; }
            return rolling;
        }

        /** The view's text, set only when it is other text (a TextView draws again at every setText) */
        private void write(CharSequence s) {
            CharSequence now = view.getText();
            if (now == null || !TextUtils.equals(now.toString(), s.toString())) view.setText(s);
        }

        /** Shows other text (the battery's level where there is no current) and forgets the value, so the next one does not roll from it */
        void clear(CharSequence s) { rolling = false; shown = Float.NaN; write(s); }

        void stop() { rolling = false; }
    }

    /** A thin bar: a share of its width in a colour, on the track; a fainter share behind it, and a tick at the run's peak */
    private final class Meter extends View {
        private final Paint back = new Paint(Paint.ANTI_ALIAS_FLAG), fill = new Paint(Paint.ANTI_ALIAS_FLAG), under = new Paint(Paint.ANTI_ALIAS_FLAG),
                mark = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF r = new RectF();
        private float share, behind, top = -1f;

        Meter(Context c) {
            super(c);
            back.setColor(track);
            mark.setColor(text);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        void set(float s, int color) { set(s, color, 0f); }

        /** s in color over {@code b} (a larger share, the same colour faint behind it: the game's RAM over the phone's in use) */
        void set(float s, int color, float b) {
            s = Math.max(0f, Math.min(1f, s));
            b = Math.max(0f, Math.min(1f, b));
            if (s == share && b == behind && fill.getColor() == color) return;
            share = s;
            behind = b;
            fill.setColor(color);
            under.setColor(color);
            under.setAlpha(80);
            invalidate();
        }

        /** The run's peak as a share (a tick on the bar where it is above now); -1 none */
        void peak(float p) {
            p = p < 0f ? -1f : Math.min(1f, p);
            if (p == top) return;
            top = p;
            invalidate();
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            r.set(0, 0, w, h);
            c.drawRoundRect(r, h / 2, h / 2, back);
            if (behind > share) { r.set(0, 0, w * behind, h); c.drawRoundRect(r, h / 2, h / 2, under); }
            if (share > 0f) { r.set(0, 0, w * share, h); c.drawRoundRect(r, h / 2, h / 2, fill); }
            if (top > share + 0.01f) {   // the peak, above where the bar is now
                float half = PUi.dp(getContext(), 1), x = Math.max(half, Math.min(w - half, w * top));
                r.set(x - half, 0, x + half, h);
                c.drawRect(r, mark);
            }
        }
    }

    /**
     * The frame times as bars, coloured against the target (FrameStats.level), with the target (dashed), the 1% low (blue) and the scale's numbers on the
     * right. It runs on the page's clock (at most 30 a second, clock), so it scrolls smoothly; the newest frames are read from the host at each step (64
     * values, Bridge.frameTimes) and matched to the last read (GameStats.newFrames).
     * <ul>
     * <li>2 s (the default): the newest 60 frames, one bar each. Each new frame comes in at the right edge and slides one slot left over about one frame time.</li>
     * <li>30 s (a tap): the worst frame of each half second (GameStats.worst), from its own history of the frames' end times (the host keeps 512 frames: 17 s at
     *     30 fps). The bars slide with the clock.</li>
     * </ul>
     * The older bars fade towards the left; the scale and the lines ease to new values instead of jumping. It stops while the page is not running, is dimmed or
     * black, or is not shown (no draw a display frame).
     */
    private final class Graph extends View {
        private static final int READ = 64, HISTORY = 4096;
        private static final long BUCKET_NS = 500_000_000L, LONG_NS = 30_000_000_000L;
        private static final int BUCKETS = (int) (LONG_NS / BUCKET_NS);
        private final Paint bar = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG), lowLine = new Paint(Paint.ANTI_ALIAS_FLAG),
                num = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF r = new RectF();
        private final float[] ms = new float[BARS + 1];   // oldest first; one more than fits, the one sliding out on the left
        private final float[] read = new float[READ], last = new float[READ];
        private final float[] histMs = new float[HISTORY];   // the 30 s view's history: each frame's time and when it ended, oldest first
        private final long[] histEnd = new long[HISTORY];
        private final float[] worst = new float[BUCKETS + 1];
        private final int normal;
        private final float labelW;
        private int n, lastN, hist;
        private long arrivedNs, drawnNs, prevNs;
        private float pace = 33.3f;   // the newest frames' time, smoothed: how long the slide takes
        private float target = Float.NaN, scale = Float.NaN, low = Float.NaN;   // eased, ms
        private float aimTo = Float.NaN, lowTo = Float.NaN;
        boolean longView = true;   // the last 30 s first: the live bars move every frame and pull the eye from the game; a tap shows them

        Graph(Context c) {
            super(c);
            normal = PUi.col(c, R.color.bn_accent);
            line.setColor(text2);
            line.setAlpha(150);
            line.setStyle(Paint.Style.STROKE);
            line.setStrokeWidth(PUi.dp(c, 1));
            line.setPathEffect(new DashPathEffect(new float[] {PUi.dp(c, 3), PUi.dp(c, 3)}, 0));
            lowLine.setColor(cFps);
            lowLine.setAlpha(190);
            lowLine.setStrokeWidth(PUi.dp(c, 1));
            num.setTypeface(Typeface.DEFAULT);
            num.setTextSize(PUi.dp(c, 11));
            num.setTextAlign(Paint.Align.RIGHT);
            labelW = 0;   // no scale numbers: the bars against the target line say it
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        /** Runs on the page's clock while on is true (graphRuns); the clock stops by itself when nothing moves */
        void live(boolean on) { if (on) clock(); }

        /** 2 s / 30 s */
        void toggle() { longView = !longView; invalidate(); }

        /** The target the bars are coloured against (the game's rate, else the median frame time) and the 1% low's frame time, both ms (NaN: none yet), from StatsView's tick */
        void aim(float targetMs, float lowMs) { aimTo = targetMs; lowTo = lowMs; }

        /** One read and draw: from the page's clock, or from its tick while the GPU is busy (frugal: the graph does not run on the clock then) */
        void step(long nowNs) {
            drawnNs = nowNs;
            int m;
            try { m = Bridge.frameTimes(read); } catch (UnsatisfiedLinkError e) { m = 0; }
            int k = GameStats.newFrames(last, lastN, read, m);
            if (k > 0) {
                boolean first = lastN == 0 || k == m;
                push(read, m - k, k);
                remember(read, m - k, k, nowNs);
                if (!first) arrivedNs = nowNs;   // a fresh history (the first read, a reset) is not slid in
                pace += (read[m - 1] - pace) * 0.25f;
            }
            System.arraycopy(read, 0, last, 0, m);
            lastN = m;
            float dt = prevNs == 0 ? 1f : 1f - (float) Math.exp(-(nowNs - prevNs) / 250e6);   // about a quarter second to settle
            prevNs = nowNs;
            if (aimTo > 0f) target = Float.isNaN(target) ? aimTo : target + (aimTo - target) * dt;
            float want = (target > 0f ? target : 33.3f) * 2.1f;
            scale = Float.isNaN(scale) ? want : scale + (want - scale) * dt;
            if (lowTo > 0f) low = Float.isNaN(low) ? lowTo : low + (lowTo - low) * dt;
            else low = Float.NaN;
            invalidate();
        }

        private void push(float[] src, int from, int count) {
            int keep = Math.max(0, Math.min(n, ms.length - count));
            System.arraycopy(ms, n - keep, ms, 0, keep);
            int add = Math.min(count, ms.length);
            System.arraycopy(src, from + count - add, ms, keep, add);
            n = keep + add;
        }

        /** The 30 s history: the new frames, the newest ending now and each one before it ending when the next began */
        private void remember(float[] src, int from, int count, long nowNs) {
            if (hist + count > HISTORY) {   // full: the older half goes (more than 30 s even at 60 fps)
                int drop = Math.min(hist, Math.max(hist / 2, hist + count - HISTORY));
                System.arraycopy(histMs, drop, histMs, 0, hist - drop);
                System.arraycopy(histEnd, drop, histEnd, 0, hist - drop);
                hist -= drop;
            }
            count = Math.min(count, HISTORY - hist);
            long end = nowNs;
            for (int i = count - 1; i >= 0; i--) {
                histMs[hist + i] = src[from + i];
                histEnd[hist + i] = end;
                end -= (long) (src[from + i] * 1e6f);
            }
            hist += count;
        }

        @Override protected void onDraw(Canvas c) {
            float h = getHeight(), w = getWidth() - labelW;   // the bars' width; the scale's numbers on the right
            float t = target > 0 ? target : 33.3f, top = scale > 0 ? scale : t * 2.1f;
            float slot = w / BARS, bw = Math.max(1f, slot * 0.7f), rad = Math.min(bw / 2, PUi.dp(getContext(), 1.2f)), fade = w * 0.42f;
            c.save();
            c.clipRect(0, 0, w, h);
            if (low > 0) { float y = h - Math.min(h, low / top * h); c.drawLine(0, y, w, y, lowLine); }
            if (longView) {
                long now = System.nanoTime(), first = Math.floorDiv(now, BUCKET_NS) - BUCKETS;   // the newest bucket is the one filling now
                GameStats.worst(histMs, histEnd, hist, first, BUCKETS + 1, BUCKET_NS, worst);
                float bucketW = w * BUCKET_NS / LONG_NS, lw = bucketW * 0.7f;
                for (int j = 0; j <= BUCKETS; j++) {
                    if (Float.isNaN(worst[j])) continue;
                    long start = (first + j) * BUCKET_NS;   // the bucket's place follows the clock: the bars slide continuously
                    float x = w - (now - start) / (float) LONG_NS * w + (bucketW - lw) / 2;
                    drawBar(c, x, lw, rad, worst[j], t, top, h, fade);
                }
            } else {
                // the slide: 0 when the newest frame just came (it sits just past the right edge), 1 once a frame time has passed (it is in place)
                float phase = arrivedNs == 0 ? 1f : Math.min(1f, (System.nanoTime() - arrivedNs) / (Math.max(8f, pace) * 1e6f));
                phase = 1f - (1f - phase) * (1f - phase);   // eased out
                float right = w + slot * (1f - phase);
                for (int i = 0; i < n; i++) drawBar(c, right - (n - i) * slot + (slot - bw) / 2, bw, rad, ms[i], t, top, h, fade);
            }
            float ty = h - t / top * h;
            c.drawLine(0, ty, w, ty, line);
            c.restore();
        }

        private void drawBar(Canvas c, float x, float bw, float rad, float v, float t, float top, float h, float fade) {
            if (x + bw < 0) return;
            float bh = Math.max(PUi.dp(getContext(), 1), Math.min(h, v / top * h));
            // 30 s: each bar is the worst frame of half a second, a little over the target even when the game keeps pace; orange from 1.5 x the target
            // (a hitch you feel), red from 2.6 x, not the live view's 1.15 x and 2 x
            int lv = FrameStats.level(v, longView ? t * 1.3f : t);
            bar.setColor(lv == 0 ? normal : lv == 1 ? warnYellow : warnRed);
            bar.setAlpha(Math.round(255 * Math.max(0.12f, Math.min(1f, x / fade))));   // the older bars fade towards the left
            r.set(x, h - bh, x + bw, h);
            c.drawRoundRect(r, rad, rad, bar);
        }
    }

    /** At most max wide, centred; tall: the child as tall as this */
    private static final class Capped extends FrameLayout {
        private final int max;
        Capped(Context c, int max, View child, boolean tall) {
            super(c);
            this.max = max;
            setClipChildren(false);
            addView(child, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, tall ? ViewGroup.LayoutParams.MATCH_PARENT : ViewGroup.LayoutParams.WRAP_CONTENT));
        }
        @Override protected void onMeasure(int w, int h) {
            int size = MeasureSpec.getSize(w);
            if (size > max) w = MeasureSpec.makeMeasureSpec(max, MeasureSpec.EXACTLY);
            super.onMeasure(w, h);
        }
    }
}
