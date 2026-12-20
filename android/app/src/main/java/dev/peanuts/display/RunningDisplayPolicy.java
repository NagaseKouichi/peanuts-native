package dev.peanuts.display;

/** Pure policy for the running game's window, independent of saved or pending preferences. */
public final class RunningDisplayPolicy {
    private RunningDisplayPolicy() {}

    public static final class Mode {
        public final int id, width, height;
        public final float hz;
        public Mode(int id, int width, int height, float hz) {
            this.id = id; this.width = width; this.height = height; this.hz = hz;
        }
    }

    /** The rates of the second native status field's bits (hle_fpslock.c k_rates) */
    private static final int[] RATES = {15, 20, 30, 40, 45, 60};

    /**
     * The held cap, by the host's rule (hle_fpslock.c dm_fps_cap_get: the lower of the frame limit and a cap an engine limiter holds): the fourth native status field
     * (the frame limit, 0: none) and the first (the cap) when an engine limiter of the game holds it (its bit in the second field), whichever is lower. Status
     * 40 8 60 45 (a 45 limit, an engine holding 40) gives 40. Both the 30 fps rule (mode) and the even rule (evenMode) take it. A zero game rate (third field) means
     * no state yet.
     */
    public static int effectiveCap(String status) {
        if (status == null) return 0;
        String[] fields = status.trim().split("\\s+");
        try {
            if (fields.length < 4 || Integer.parseInt(fields[2]) <= 0) return 0;
            int held = Math.max(0, Integer.parseInt(fields[3])), cap = Integer.parseInt(fields[0]), rates = Integer.parseInt(fields[1]);
            for (int i = 0; i < RATES.length; i++) if (RATES[i] == cap && (rates & (1 << i)) != 0 && (held == 0 || cap < held)) return cap;
            return held;
        }
        catch (NumberFormatException e) { return 0; }
    }

    /** hz is a whole multiple of fps (within 1 %); for a limit above 60, hz is at least fps: a slower panel drops frames the game still draws */
    static boolean evenFor(float hz, int fps) {
        if (fps <= 0) return false;
        if (fps > 60) return hz >= 0.99f * fps;
        float m = hz / fps;
        return m >= 0.99f && Math.abs(m - Math.round(m)) < 0.01f;
    }

    /**
     * The rate the game's frames come at: the held cap (effectiveCap), else the game's own (the third native status field, hle_nvn.c nvn_game_fps: 60, or 30 while
     * the game presents at interval 2). A cap that no limiter holds leaves the game at its own rate, so that counts then. 0: unknown
     */
    public static int contentRate(String status) {
        int cap = effectiveCap(status);
        if (cap > 0 || status == null) return cap;
        String[] fields = status.trim().split("\\s+");
        try { return fields.length >= 4 ? Math.max(0, Integer.parseInt(fields[2])) : 0; }
        catch (NumberFormatException e) { return 0; }
    }

    /**
     * A rate (a held 30 cap has mode below first) that does not fall on whole refreshes of the display's rate: the fastest mode at this resolution it
     * does fall on, below maxHz when that is set (0: none; RunningDisplayMode sets it when the display did not take the request, so the next slower even mode is
     * asked). The system's peak refresh rate is not a ceiling. A request already made (this rule's or the 30 fps rule's) that the rate falls on stays, so a cap change
     * whose rate the current mode suits switches nothing (cap 30 then 60 keeps the 60 Hz of the 30 rule). A game's own 30 (interval 2) is a rate like any other
     * (30 fps on 144 Hz asks 120 or 60). A frame limit above 60 asks only when the display is slower than it. Zero: no request. Why and what was measured: docs/reference/frame-rate.md, "A frame rate
     * the panel's refresh does not divide is shown unevenly"
     */
    public static int evenMode(int rate, int frameGenerationEnabled, int width, int height, float hz, int requested, float maxHz, Mode[] modes) {
        if (rate <= 0 || frameGenerationEnabled != 0) return 0;
        if (requested != 0) for (Mode mode : modes) if (mode.id == requested && mode.width == width && mode.height == height && evenFor(mode.hz, rate) && (maxHz <= 0 || mode.hz < maxHz)) return requested;
        if (evenFor(hz, rate)) return 0;
        int id = 0; float best = 0;
        for (Mode mode : modes)
            if (mode.width == width && mode.height == height && evenFor(mode.hz, rate) && (maxHz <= 0 || mode.hz < maxHz) && mode.hz > best) { best = mode.hz; id = mode.id; }
        return id;
    }

    /**
     * On a TV or monitor (Play on the TV, #358): a mode near 60 Hz when the display runs at a rate that is not a whole multiple of 60 (30 or 50 Hz, or 144),
     * at its own resolution when it has one, else the largest below it (a 4K TV behind an HDMI 1.4 adapter runs 4K at 30 Hz and 1080p at 60). A game's
     * 30 and 60 fps fall evenly on 60 and 120 Hz; on 30 or 50 Hz they judder. Zero: no request.
     */
    public static int tvMode(int width, int height, float hz, Mode[] modes) {
        if (evenFor60(hz)) return 0;
        int id = 0; long best = -1;
        for (Mode mode : modes) {
            if (Math.abs(mode.hz - 60f) >= 0.5f || mode.width > width || mode.height > height) continue;
            long pixels = (long) mode.width * mode.height;
            if (pixels > best) { best = pixels; id = mode.id; }
        }
        return id;
    }

    /** 60, 120, 180 or 240 Hz (59.94 counts): a game's 30 and 60 fps fall on whole refreshes */
    static boolean evenFor60(float hz) {
        float m = hz / 60f;
        return m >= 0.99f && Math.abs(m - Math.round(m)) < 0.01f;
    }

    /**
     * The rate the window shows: frame generation's output, its target when it has one (0: a fixed multiplier), else the game's rate times the multiplier.
     * Frame generation off, or no rate known yet: the rate itself. Frame generation holds whole refreshes of this rate (vka_fg_pace.h vka_fg_pace_step), and a
     * generated frame needs a refresh of its own, so the panel's mode must run at least this fast or the host reports "no refresh left for a generated frame"
     * and generates nothing.
     */
    public static int shownRate(int rate, int frameGenerationEnabled, int mult, int target) {
        if (frameGenerationEnabled == 0 || rate <= 0) return rate;
        return target > 0 ? target : rate * (mult < 2 ? 2 : mult > 4 ? 4 : mult);
    }

    /**
     * The mode for frame generation's rate (shownRate): that rate when the display has it, else the slowest mode a whole number of times it (90 fps on a
     * 144 Hz panel runs evenly at 180 Hz, not at 144), else the slowest mode above it. requested while the display already runs a mode the rate falls on
     * (whole: the request stays, no switch), else none; nothing at this resolution with room for the rate: none. Zero: no request.
     */
    public static int framegenMode(int shown, int requested, int width, int height, float hz, Mode[] modes) {
        if (shown <= 0) return 0;
        if (whole(hz, shown)) return requested;
        int id = 0; float best = 0;
        for (Mode mode : modes)
            if (mode.width == width && mode.height == height && Math.abs(mode.hz - shown) < 0.01f * shown && (id == 0 || mode.hz < best)) { best = mode.hz; id = mode.id; }
        if (id != 0) return id;
        for (Mode mode : modes)
            if (mode.width == width && mode.height == height && mode.hz > 1.01f * shown && whole(mode.hz, shown) && (id == 0 || mode.hz < best)) { best = mode.hz; id = mode.id; }
        if (id != 0) return id;
        for (Mode mode : modes)
            if (mode.width == width && mode.height == height && mode.hz >= 0.99f * shown && (id == 0 || mode.hz < best)) { best = mode.hz; id = mode.id; }
        return id;
    }

    /** hz is a whole number of times rate (within 1 %): generated frames keep a whole number of refreshes each, uneven otherwise (evenFor lets any faster mode serve a rate above 60) */
    private static boolean whole(float hz, int rate) {
        float m = hz / rate;
        return m >= 0.99f && Math.abs(m - Math.round(m)) < 0.01f;
    }

    /** Zero releases the request. Unknown frame-generation state must never restrict its output. */
    public static int mode(int cap, int frameGenerationEnabled, int width, int height, Mode[] modes) {
        if (cap != 30 || frameGenerationEnabled != 0) return 0;
        int id = 0; float distance = 0.5f;
        for (Mode mode : modes) {
            float delta = Math.abs(mode.hz - 60f);
            if (mode.width == width && mode.height == height && delta < distance) {
                id = mode.id; distance = delta;
            }
        }
        return id;
    }
}
