package dev.peanuts.overlay;

import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.os.BatteryManager;
import android.os.SystemClock;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.text.style.RelativeSizeSpan;
import android.text.style.TypefaceSpan;

import dev.peanuts.Bridge;
import dev.peanuts.ui.DeviceStats;
import dev.peanuts.ui.GameStats;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/**
 * PEANUTS: the overlay's top-right block as a label / value table (Overlay.tick hands its readings here). Built from spans only, because the upstream path draws a
 * CharSequence into a bitmap and redraws when Overlay.key (text and colours) changes: a row is a RowSpan (icon, label, right-aligned value, all rows one width) and
 * the frame-time histogram a ReplacementSpan over a placeholder whose chars encode the bars (so a new frame changes the key). The table is in the pill's look
 * (its background, colours and icons), its rows in groups set apart by room: the frames (fps, graph, 1% low, frame time, GPU, CPU clock), the phone (temperature,
 * power, battery, memory) and the driver.
 * The style ("table", the default, "pill" or "classic") and the preset are in the launcher's preferences file, the one Prefs uses. The pill is one line: the dot,
 * the fps, a short histogram, 1%L and the temperature (an icon, IconSpan; Normal), with the preset's own items (HudSettings.pillItems) and any value that turns yellow or red.
 */
public final class Hud {
    private Hud() {}

    /** The launcher's SharedPreferences file (Prefs.of); a test checks it against Prefs.java */
    static final String PREFS = "launcher";
    static final String STYLE = "pn_overlay_style", PRESET = "pn_overlay_preset", CORNER = "pn_overlay_corner", SCALE = "pn_overlay_scale";
    static final String HIDE_FOR_STATS = "pn_overlay_hide_for_stats";

    /** Overlay › With bottom stats: the overlay over the game hides while the second screen shows the stats page (dev.peanuts.ui.GameScreen.statsShowing), on by default */
    public static boolean hideForStats(Context c) { return prefs(c).getBoolean(HIDE_FOR_STATS, true); }

    /** The place keys and the host's value of each (vka_ovl.h: VKO_TOP_LEFT, VKO_TOP_RIGHT, VKO_BOTTOM_LEFT, VKO_BOTTOM_RIGHT, VKO_TOP_CENTER, VKO_BOTTOM_CENTER) */
    static final String[] CORNERS = {"tl", "tr", "bl", "br", "tc", "bc"};
    static final int[] CORNER_IDS = {0, 1, 2, 3, 4, 6};
    private static int sentCorner = -1;

    /** The bad value's red (the pill's and the table's alert, beside Look.BAD's orange) */
    private static final int RED = 0xFFF44336;
    /** BARS: the table graph's columns, a frame each; WINDOW: the frames the target (median) and 1% low use (the host's ring, PN_FT_CAP) */
    private static final int BARS = 48, WINDOW = 512;
    /** The graph row's height against a text row: its bars on pace are 5/8 high, so a full row left a gap under the fps */
    private static final float GRAPH_LINE = 0.8f;
    private static final float GIB = 1024f * 1024f * 1024f;

    private static volatile String driver;
    private static final float[] frames = new float[WINDOW];

    @SuppressWarnings("deprecation")
    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences(PREFS, Context.MODE_MULTI_PROCESS); }

    private static boolean item(Context c, String key) { return prefs(c).getBoolean("overlay_" + key, true); }

    /**
     * The build tag's switch (GameActivity: the top-left block): the player's when they set it, else off under the pill (a new player sees the pill alone; the
     * second screen's stats page names the build anyway) and on under the table and classic styles (Prefs.overlayItem's default)
     */
    public static boolean tagOn(Context c) {
        SharedPreferences p = prefs(c);
        return p.contains("overlay_tag") ? p.getBoolean("overlay_tag", true) : !"pill".equals(style(p));
    }

    /** The style: "table" until the player picked one */
    static String style(SharedPreferences p) { return p.getString(STYLE, "table"); }   // PEANUTS: Table stays the default; the pill is a choice (#538)

    /** Whether the overlay style is "classic" */
    public static boolean classic(Context c) { return "classic".equals(style(prefs(c))); }

    /** The place: the player's, else the top centre for the pill and the top right for the taller table and classic blocks */
    static String corner(SharedPreferences p) { return p.getString(CORNER, "pill".equals(style(p)) ? "tc" : "tr"); }

    /** The preset the sheet names: the player's, else Normal for the pill and Full (every item on, Prefs.overlayItem's default) for the others */
    static String preset(SharedPreferences p) { return p.getString(PRESET, "pill".equals(style(p)) ? "normal" : HudSettings.DEFAULT_PRESET); }

    /** Whether an item of the table that Overlay.tick has no switch of its own for is on (the early return) */
    public static boolean extra(Context c) { return item(c, "graph") || item(c, "driver") || item(c, "power"); }

    /** The short driver name the DRV row shows, null before GameActivity set it (the second screen's stats page, dev.peanuts.ui.StatsView) */
    public static String driverName() { return driver; }

    /** The GPU driver's name for the DRV row (null: the system driver) */
    public static void driver(String label) {
        String s = FrameStats.shortDriver(label);
        driver = s.isEmpty() ? "System" : s;
    }

    /** One row: its group (0 the frames, 1 the phone, 2 the driver), label, value, icon (IconSpan, -1 none) and value colour; {@code hist} is the histogram's placeholder */
    private static final class Row {
        final int group;
        final String label, value;
        String hist;
        int icon = -1, color = SECONDARY;
        boolean big;
        Row(int group, String label, String value) { this.group = group; this.label = label; this.value = value; }
    }

    private static Row row(int group, String label, String value, int icon, int level) {
        Row r = new Row(group, label, value);
        r.icon = icon;
        r.color = secondary(level);
        return r;
    }

    private static String fmt(String f, Object... a) { return String.format(Locale.ROOT, f, a); }

    /** The block: {@code classic} when the style is "classic", otherwise the pill or the table (null when no row) */
    public static CharSequence table(Context c, CharSequence classic, float[] rate, boolean fresh, int level, float cap, float batTemp, int batLevel, boolean charging,
                                     long rss, long memTotal, long memAvail, boolean memLow) {
        SharedPreferences p = prefs(c);
        sendCorner(p);
        int scale = p.getInt(SCALE, 100);
        String style = style(p);
        if ("classic".equals(style)) { graphOff(); return scaled(classic, scale); }
        if ("pill".equals(style)) return fit(c, pill(c, p, rate, fresh, level, batTemp, batLevel, charging, memTotal, memAvail, memLow), Math.round(scale * PILL_BASE));
        // the preset's rows (HudSettings.tableItems); Custom: the item switches, 1% low with the graph and the frame time with the fps as before
        java.util.Set<String> on = HudSettings.tableItems(preset(p));
        java.util.function.Predicate<String> has = k -> on != null ? on.contains(k) : item(c, "low".equals(k) ? "graph" : "frame".equals(k) ? "fps" : k);
        boolean fps = has.test("fps"), graph = has.test("graph"), low1 = has.test("low"), ft = has.test("frame") && fresh;
        // the frame-time window: the histogram, 1% low and the frame time's colour all take their target from its median
        int n = graph || low1 || ft || (fps && fresh) ? readFrames() : 0;
        float target = n >= 10 ? FrameStats.median(frames, n) : Float.NaN;
        int pace = fresh && !Float.isNaN(target) && !Float.isNaN(rate[2]) ? FrameStats.level(rate[2], target) : 0;
        List<Row> rows = new ArrayList<>();
        if (fps) {
            Row r = row(0, "FPS", !fresh ? "--" : rate[3] == 1 || rate[3] == 2 ? fmt("%.0f→%.0f", rate[0], rate[1]) : fmt("%.0f", rate[0]), -1, pace);
            r.big = true;   // medium, the same size as the other rows: the graph under it and its place at the top make it the first thing read
            rows.add(r);
        }
        if (graph && n >= 10) {
            Row h = new Row(0, "", "");
            int shown = Math.min(BARS, n);
            h.hist = FrameStats.placeholder(frames, n - shown, shown, target);
            rows.add(h);
        }
        float low = n >= 10 ? FrameStats.onePercentLowFps(frames, n) : Float.NaN;
        if (low1 && !Float.isNaN(low)) rows.add(row(0, "1% low", fmt("%.0f", low), -1, FrameStats.lowLevel(low, target)));
        if (ft) rows.add(row(0, "Frame", fmt("%.1f ms", rate[2]), -1, pace));
        if (has.test("gpu")) {
            String gpuVal = gpuText(rate[5], fresh);
            if (!gpuVal.isEmpty()) rows.add(row(0, "GPU", gpuVal, -1, 0));
        }
        // the main cluster's clock cap (Overlay.mainCap), not its load: never coloured, as a cap is not a fault (the fps, frame and graph show when it slows the game)
        if (has.test("cpu") && !Float.isNaN(cap)) rows.add(row(0, "CPU clock", fmt("%.0f%%", cap * 100f), -1, 0));
        if (has.test("soc")) {
            int t = SocTemp.celsius();
            if (t != SocZones.NONE) rows.add(row(1, "Temp", t + "°", IconSpan.TEMP, t >= SocTemp.HOT ? 2 : t >= 70 ? 1 : 0));
        }
        if (has.test("power")) {
            float w = power(c, charging);
            if (!Float.isNaN(w)) rows.add(row(1, "Power", (charging ? "+" : "") + fmt("%.1f W", w), IconSpan.POWER, 0));
        }
        if (has.test("battery") && batLevel >= 0) {
            int lv = FrameStats.batteryLevel(batTemp);   // the battery's own temperature shows only when it is the problem, as in the pill
            rows.add(row(1, "Battery", (lv > 0 && !Float.isNaN(batTemp) ? fmt("%.0f° ", batTemp) : "") + batLevel + "%", IconSpan.BATTERY, lv));
        }
        if (has.test("memory")) {
            // Game: the app's own resident memory; RAM: the phone's used / total (" low" when it runs short)
            if (rss >= 0) rows.add(row(1, "Game", fmt("%.1f GB", rss / GIB), IconSpan.GAME, 0));
            if (memTotal > 0) rows.add(row(1, "RAM", fmt("%.1f / %.1f GB", (memTotal - memAvail) / GIB, memTotal / GIB) + (memLow ? " low" : ""), IconSpan.RAM,
                    FrameStats.ramLevel(memTotal - memAvail, memTotal, memLow)));
        }
        String drv = driver;
        if (has.test("driver") && drv != null) { Row r = new Row(2, "", drv); r.color = GREY; rows.add(r); }   // a centred caption (RowSpan), not counted in the width
        boolean hasGraph = false;
        for (Row r : rows) hasGraph |= r.hist != null;
        if (!hasGraph) graphOff();   // no bars in this block: the host paints none
        if (rows.isEmpty()) return null;
        return scaled(build(rows), Math.max(25, Math.round(scale * PILL_BASE * tableFit)));
    }

    private static final DeviceStats deviceStats = new DeviceStats(new File("/"));
    private static int gpuBusy = -1, gpuMhz = -1;
    private static long gpuAt;
    private static boolean gpuRead;

    /** GPU load % and clock (MHz) via DeviceStats (sampled at most once per second; -1 when kgsl is unreadable) plus frame time in ms */
    public static String gpuText(float ms, boolean fresh) {
        long now = SystemClock.elapsedRealtime();
        if (!gpuRead || now - gpuAt >= 900L) {
            gpuAt = now;
            gpuRead = true;
            gpuBusy = deviceStats.gpuBusy();
            gpuMhz = deviceStats.gpuMhz();
        }
        return FrameStats.gpuText(ms, fresh, gpuBusy, gpuMhz);
    }

    private static float watts = Float.NaN;
    private static long powerAt;
    private static boolean powerRead, wasCharging;

    /**
     * The power in watts, read as the bottom screen stats page reads it (StatsView.battery: the battery's current and voltage, GameStats), every second and averaged
     * with a time constant of about 3 s (0.3 of each new reading); while charging, what goes into the battery. NaN where the current does not read
     */
    public static float power(Context c, boolean charging) {
        long now = SystemClock.elapsedRealtime();
        if (powerRead && now - powerAt < 900L && charging == wasCharging) return watts;
        powerAt = now;
        powerRead = true;
        if (charging != wasCharging) watts = Float.NaN;   // charging and draining are two different currents
        wasCharging = charging;
        BatteryManager bm = c.getSystemService(BatteryManager.class);
        Intent b;
        try { b = c.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED)); } catch (RuntimeException e) { b = null; }   // the sticky broadcast: no receiver is registered
        float a = bm == null ? Float.NaN : GameStats.amps(bm.getLongProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW));
        float w = GameStats.watts(a, b == null ? -1 : b.getIntExtra(BatteryManager.EXTRA_VOLTAGE, -1));
        watts = Float.isNaN(w) ? Float.NaN : Float.isNaN(watts) ? w : watts + (w - watts) * 0.3f;
        return watts;
    }

    /** The room a group's first row has more above it, in ems */
    private static final float GROUP_ROOM = 0.6f;
    private static float tableEm;
    private static String tableRows;

    /**
     * The table: one line a row, every row tableEm wide; the width only grows while the rows stay the same, so a changing value does not make the block jitter. The
     * driver's caption (no label) is not counted, so the driver's name does not set the width
     */
    private static CharSequence build(List<Row> rows) {
        StringBuilder k = new StringBuilder();
        float em = 0f;
        for (Row r : rows) {
            k.append(r.label).append('/');
            if (r.hist == null && !r.label.isEmpty()) em = Math.max(em, RowSpan.need(r.label, r.value, r.icon >= 0, r.big));
        }
        if (!k.toString().equals(tableRows)) { tableRows = k.toString(); tableEm = 0f; }
        tableEm = Math.max(tableEm, (float) Math.ceil(em * 2f) / 2f);
        SpannableStringBuilder s = new SpannableStringBuilder();
        for (int i = 0; i < rows.size(); i++) {
            Row r = rows.get(i);
            boolean first = i == 0, last = i == rows.size() - 1;
            float lead = !first && r.group != rows.get(i - 1).group ? GROUP_ROOM : 0f;
            if (s.length() > 0) s.append('\n');
            int a = s.length();
            if (r.hist != null) {   // a shorter row: its sizes in ems are against its smaller text, so its width stays the table's
                s.append(r.hist);
                s.setSpan(new HistogramSpan(tableEm / GRAPH_LINE, RowSpan.PAD / GRAPH_LINE, BARS, first, last), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                s.setSpan(new RelativeSizeSpan(GRAPH_LINE), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                continue;
            }
            s.append(r.label).append(' ').append(r.value);
            s.setSpan(new RowSpan(r.label, r.value, r.icon, GREY, r.color, r.big, tableEm, lead, first, last), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            s.setSpan(new ForegroundColorSpan(r.color), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);   // Overlay.key sees a change of colour
        }
        return s;
    }

    /** The whole block at scale percent of its size (a span over all of it, so the histogram's paint is scaled too); null stays null */
    private static CharSequence scaled(CharSequence t, int scale) {
        if (t == null || scale == 100 || scale <= 0) return t;
        SpannableStringBuilder s = new SpannableStringBuilder(t);
        s.setSpan(new RelativeSizeSpan(scale / 100f), 0, s.length(), Spanned.SPAN_INCLUSIVE_INCLUSIVE);
        return s;
    }

    /** Tells the host which corner the block is drawn in, when it changed (the choice is read here, so the first table of a game sends it too) */
    private static void sendCorner(SharedPreferences p) {
        int i = Arrays.asList(CORNERS).indexOf(corner(p));
        int c = i < 0 ? 1 : CORNER_IDS[i];
        if (c == sentCorner) return;
        try { Bridge.overlayCorner(c); sentCorner = c; } catch (UnsatisfiedLinkError e) { /* no host */ }
    }

    private static void graphOff() {
        try { Bridge.graphRect(0, 0, 0, 0); } catch (UnsatisfiedLinkError e) { /* no host */ }
    }

    private static int readFrames() {
        try { return Math.min(Bridge.frameTimes(frames), WINDOW); } catch (UnsatisfiedLinkError e) { return 0; }
    }

    /** The pill's and the table's own size at Size 100 %: 1.5 times the overlay's 8 sp (GameActivity.OVERLAY_SP, small so classic's tall block stays off the games' corner buttons) */
    private static final float PILL_BASE = 1.5f;

    /** The widest the pill may be, as a share of the display's width: room for the build tag (slot 0, top left) beside a centred pill, and no cut by the host */
    private static final float PILL_MAX_WIDTH = 0.75f;
    /** The tallest the table may be, as a share of the game window's height: a Full table at a large Size on a short screen is made smaller, not cut */
    private static final float TABLE_MAX_HEIGHT = 0.9f;

    /**
     * The pill's own factor on its scale, 1 or less: Hud.margins lowers it when the drawn pill is wider than PILL_MAX_WIDTH of the game's window (a Full pill at a
     * large Size: on a 1920 px wide phone it went past the edge, and the host cuts a block to the display) and raises it back when there is room; the next tick
     * (half a second) draws it at that size. From the width the view really laid out, not a measure of our own
     */
    private static volatile float pillFit = 1f;
    /** The table's, from its height (TABLE_MAX_HEIGHT) */
    private static volatile float tableFit = 1f;

    private static CharSequence fit(Context c, CharSequence pill, int scale) {
        if (pill == null) return null;
        return scaled(pill, Math.max(25, Math.round(scale * pillFit)));
    }

    /** Lowers or raises pillFit from the pill the view laid out (vw px wide) against the game window's width; a line in the log when it changes */
    private static void fitTo(android.view.View view, int vw) {
        android.util.DisplayMetrics dm = view.getResources().getDisplayMetrics();
        int sw = screenWidth(view.getContext(), dm);
        if (vw <= 0 || sw <= 0) return;
        float f = refit(pillFit, vw, sw * PILL_MAX_WIDTH);
        if (Math.abs(f - pillFit) < 0.01f) return;
        android.util.Log.i("peanuts", String.format(java.util.Locale.ROOT, "[overlay] pill fit %.2f -> %.2f: drawn %d px, window %d px (metrics %dx%d)", pillFit, f, vw, sw, dm.widthPixels, dm.heightPixels));
        pillFit = f;
    }

    /** Lowers or raises tableFit from the table the view laid out (vh px high) against the game window's height; a line in the log when it changes */
    private static void tableFitTo(android.view.View view, int vh) {
        int sh = view.getContext() instanceof android.app.Activity ? ((android.app.Activity) view.getContext()).getWindowManager().getCurrentWindowMetrics().getBounds().height() : 0;
        if (sh <= 0) { android.util.DisplayMetrics dm = view.getResources().getDisplayMetrics(); sh = Math.min(dm.widthPixels, dm.heightPixels); }   // the game is landscape
        if (vh <= 0 || sh <= 0) return;
        float f = refit(tableFit, vh, sh * TABLE_MAX_HEIGHT);
        if (Math.abs(f - tableFit) < 0.01f) return;
        android.util.Log.i("peanuts", String.format(java.util.Locale.ROOT, "[overlay] table fit %.2f -> %.2f: drawn %d px, window %d px high", tableFit, f, vh, sh));
        tableFit = f;
    }

    /** A fit factor from the size drawn at it against the most allowed: lower when over, back up (to 1) when well under */
    private static float refit(float f, int drawn, float max) {
        if (drawn > max) f = f * max / drawn;
        else if (f < 1f && drawn < max * 0.9f) f = Math.min(1f, f * max * 0.95f / drawn);
        return Math.max(0.25f, f);
    }

    /**
     * The width the game's window has, in px. Not the Resources' metrics alone: on a phone with a second screen (the AYN Thor) they read the 1080 px of the other
     * display at times, and a Full pill was made smaller for nothing. The GameActivity's own window bounds; the metrics' longer side without an Activity (the game
     * is landscape)
     */
    private static int screenWidth(Context c, android.util.DisplayMetrics dm) {
        if (c instanceof android.app.Activity) {
            int w = ((android.app.Activity) c).getWindowManager().getCurrentWindowMetrics().getBounds().width();
            if (w > 0) return w;
        }
        return Math.max(dm.widthPixels, dm.heightPixels);
    }

    /** The pill's and the table's gap to the display's edges (dp): they float */
    private static final int FLOAT_DP = 6;
    /** The table's corners (dp): firmer than the pill's round ends, as a taller block */
    private static final int TABLE_CORNER_DP = 6;

    /**
     * The stats block's transparent margins (left, top, right; px) in its bitmap, from the window's (Overlay.Block.inset: the top-right corner's) and the place
     * (Overlay.Block.draw calls it for slot 1 before drawing). A left place takes the corner's side margin on its left, a centred one on both sides, so it is centred;
     * the pill and the table add FLOAT_DP all round and get their own background (PillBg: round ends, the table's TABLE_CORNER_DP corners); classic gets
     * GameActivity.overlayText's back (black at 50 %, 3 dp corners). The top
     * margin is the bottom one for a bottom place (peanuts_graph.c moves the leading transparent rows below).
     */
    public static int[] margins(android.view.View view, int h, int l, int t, int r) {
        SharedPreferences p = prefs(view.getContext());
        boolean pill = "pill".equals(style(p)), table = "table".equals(style(p));
        float dp = view.getResources().getDisplayMetrics().density, radius = pill ? -1f : TABLE_CORNER_DP * dp;
        if (pill) fitTo(view, view.getMeasuredWidth());
        if (table) tableFitTo(view, view.getMeasuredHeight());
        android.graphics.drawable.Drawable now = view.getBackground();
        if ((pill || table) && !(now instanceof PillBg && ((PillBg) now).radius == radius)) view.setBackground(new PillBg(radius));
        else if (!pill && !table && now instanceof PillBg) {
            android.graphics.drawable.GradientDrawable bg = new android.graphics.drawable.GradientDrawable();
            bg.setColor(0x80000000);
            bg.setCornerRadius(3 * dp);
            view.setBackground(bg);
        }
        int gap = pill || table ? Math.round(FLOAT_DP * dp) : 0, side = Math.max(l, r);
        String place = corner(p);
        if (place.endsWith("c")) return new int[] {side + gap, t + gap, side + gap};
        if (place.endsWith("l")) return new int[] {side + gap, t + gap, 0};
        return new int[] {0, t + gap, side + gap};
    }

    /** The pill's histogram: 6 chars wide, the newest 20 frames (HistogramSpan tells the host, Bridge.graphBars; the table: its width, BARS) */
    private static final int PILL_BARS = 6, PILL_FRAMES = 20;
    /**
     * The pill is plain, in the in-game menu's colours (dev.peanuts.ingame.Look): the frame rate first, in its own segment (ChipSpan: yellow while the game keeps
     * its pace, orange and red when it is slow), then TEXT values with TEXT icons and QUIET labels; orange and red (alert) only mark a problem.
     * Everything is one size (a larger fps number stood out too much on the phone); the items are set apart by room (en spaces), not by lines.
     */
    private static final int GREY = dev.peanuts.ingame.Look.QUIET, ICON = dev.peanuts.ingame.Look.TEXT, SECONDARY = dev.peanuts.ingame.Look.TEXT;
    private static final float SECONDARY_SIZE = 1f, GRAPH_SIZE = 1f;

    /**
     * The pill: one line. Its items are the preset's pill items (HudSettings.pillItems; Custom: the item switches); TEMP, BAT and RAM also show when they are yellow
     * or red, whatever the preset, as far as Overlay.tick read them (BAT and RAM only while their switch is on: it reads nothing else). The fps number takes the
     * frame time's colour against the window's median, as FT does in the table. Null when nothing is left.
     */
    private static CharSequence pill(Context c, SharedPreferences p, float[] rate, boolean fresh, int level, float batTemp, int batLevel, boolean charging,
                                     long memTotal, long memAvail, boolean memLow) {
        java.util.Set<String> on = HudSettings.pillItems(preset(p));
        java.util.function.Predicate<String> has = k -> on != null ? on.contains(k) : item(c, k);
        boolean fps = has.test("fps"), graph = has.test("graph"), low1 = on != null ? on.contains("low") : graph;   // 1%L: Full's (a word few players know), Custom's with the graph
        int n = graph || (fps && fresh) ? readFrames() : 0;
        float target = n >= 10 ? FrameStats.median(frames, n) : Float.NaN;
        // the frames' group: the fps number first, the graph, 1% low
        SpannableStringBuilder s = new SpannableStringBuilder();
        int chipEnd = 0;   // the frame rate segment (ChipSpan) ends here
        if (fps) {
            String v = !fresh ? "--" : rate[3] == 1 || rate[3] == 2 ? String.format(Locale.ROOT, "%.0f→%.0f", rate[0], rate[1]) : String.format(Locale.ROOT, "%.0f", rate[0]);
            int lv = fresh && !Float.isNaN(target) && !Float.isNaN(rate[2]) ? FrameStats.level(rate[2], target) : 0;
            int col = lv == 2 ? RED : lv == 1 ? dev.peanuts.ingame.Look.BAD : dev.peanuts.ingame.Look.YELLOW;
            s.append(v).append(" FPS");
            s.setSpan(new ChipSpan(col), 0, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            s.setSpan(new ForegroundColorSpan(col), 0, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);   // Overlay.key sees a change of state
            chipEnd = s.length();
        }
        boolean bars = false;
        if (graph && n >= 10) {
            int shown = Math.min(PILL_FRAMES, n);
            if (s.length() > 0) s.append('\u2002');   // an en space between the pill's items
            int hs = s.length();
            s.append(FrameStats.placeholder(frames, n - shown, shown, target));
            s.setSpan(new HistogramSpan(PILL_BARS, true), hs, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            s.setSpan(new RelativeSizeSpan(GRAPH_SIZE), hs, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            bars = true;
            float low = FrameStats.onePercentLowFps(frames, n);
            if (low1 && !Float.isNaN(low)) {
                s.append('\u2002');
                put(s, "1% low", GREY, SECONDARY_SIZE, false);
                put(s, String.format(Locale.ROOT, "%.0f", low), secondary(FrameStats.lowLevel(low, target)), SECONDARY_SIZE, false);
            }
        }
        // the phone's group: the temperature, the battery, RAM (the throttle is the bottom screen stats page's: its level reads red on a capped clock, not heat)
        SpannableStringBuilder d = new SpannableStringBuilder();
        int t = SocTemp.celsius();
        if (t != SocZones.NONE) {
            int lv = t >= SocTemp.HOT ? 2 : t >= 70 ? 1 : 0;
            if (has.test("soc") || lv > 0) { icon(d, IconSpan.TEMP, lv); put(d, t + "°", secondary(lv), SECONDARY_SIZE, false); }
        }
        if (batLevel >= 0) {
            int lv = FrameStats.batteryLevel(batTemp);
            if (has.test("battery") || lv > 0) {
                icon(d, IconSpan.BATTERY, lv);
                float w = has.test("power") ? power(c, charging) : Float.NaN;
                put(d, (lv > 0 && !Float.isNaN(batTemp) ? String.format(Locale.ROOT, "%.0f° ", batTemp) : "") + batLevel + "%" + FrameStats.powerText(w, charging), secondary(lv), SECONDARY_SIZE, false);
            }
        }
        if (memTotal > 0) {
            int lv = FrameStats.ramLevel(memTotal - memAvail, memTotal, memLow);
            if (has.test("memory") || lv > 0) {
                icon(d, IconSpan.RAM, lv);
                put(d, String.format(Locale.ROOT, "%.1f GB", (memTotal - memAvail) / GIB) + (memLow ? " low" : ""), secondary(lv), SECONDARY_SIZE, false);
            }
        }
        if (s.length() > 0 && d.length() > 0) s.append(s.length() > chipEnd ? '\u2003' : '\u2002');   // both groups: an em space, twice the room between items, so they read without a line (after the frame rate segment alone, its own tint sets it apart)
        s.append(d);
        if (!bars) graphOff();
        if (s.length() == 0) return null;
        boolean only = fps && s.length() == chipEnd;   // the segment alone (Minimal): its own ring is the room
        if (!fps) s.insert(0, "\u2002");
        if (!only) s.append('\u2002');   // room for the round ends (Hud.margins)
        return s;
    }

    /** A value of the second rank: the dimmer white, or the status's yellow or red at full strength */
    private static int secondary(int level) { return level > 0 ? alert(level) : SECONDARY; }

    /** The pill's warning colours: Look.BAD (orange), then red; yellow is the frame rate segment's colour when all is well */
    private static int alert(int level) { return level == 2 ? RED : dev.peanuts.ingame.Look.BAD; }

    /** An icon of the pill (IconSpan) over one placeholder char at the second rank's size, a space before it: light grey, or the status's yellow or red (the colour span keys Overlay.key) */
    private static void icon(SpannableStringBuilder s, int kind, int level) {
        int color = level > 0 ? alert(level) : ICON;
        if (s.length() > 0) s.append('\u2002');
        int a = s.length();
        s.append('o');
        s.setSpan(new IconSpan(kind, color), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        s.setSpan(new ForegroundColorSpan(color), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        s.setSpan(new RelativeSizeSpan(SECONDARY_SIZE), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
    }

    /** One piece of the pill, a space before it (none before the first), in its colour and at {@code size} times the text's, bold for the fps number */
    private static void put(SpannableStringBuilder s, String t, int color, float size, boolean bold) {
        if (s.length() > 0) s.append(' ');
        int a = s.length();
        s.append(t);
        s.setSpan(new ForegroundColorSpan(color), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        if (size != 1f) s.setSpan(new RelativeSizeSpan(size), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        if (bold) s.setSpan(new TypefaceSpan("sans-serif-medium"), a, s.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);   // medium, as the in-game panel and the stats page
    }
}
