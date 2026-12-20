package dev.nxnative.android;

/**
 * Sticks: Floating and Hidden, the pure rule (TouchControls): which stick a new touch takes. It runs the host's own hit test first (input_map.c hit(): the control
 * nearest in its radii within its grab, 1.5 for a button, 1.3 for the D-pad, 1.4 for a stick), so the launcher never floats a touch the host gives a button or the D-pad.
 * Otherwise the touch floats the nearest free stick whose zone holds it: Floating, ZONE radii around the stick; Hidden and Swipe, the stick's half of the view.
 * Each stick has its own mode (the layout's stick "mode": fixed, floating, hidden, swipe; swipe for the right stick only). In these modes
 * TouchControls gives the host the sticks parked off the view and sends that pointer shifted by (parked centre − touch-down point), so the host sees it come down on
 * the stick's centre and tilts the stick from there: no host change, every host build takes it.
 * A floated touch waits for its first move (settle()): once it moves it is the stick, and a tap, lifted before it moves, goes to the game's touchscreen where it came
 * down (no stick there for the host), also on a stick's own spot. So Floating and Hidden take no tap from the game.
 * Swipe (the right stick, a camera): the stick follows the finger's movement since its last event, not its place (swipe()), and goes back to the centre once the
 * finger rests SWIPE_REST_MS.
 * Plain Java, no Android: dm/tools/tests/test_android_sticks.py runs StickFloatJvmTest on it.
 */
final class StickFloat {
    static final int STICK = 1, DPAD = 2;   // input_map.h NXT_*
    /** A button and the ring around it (1.5 radii, the touch feel of #2303: the middle between two buttons pressed together, else the game's touch screen)
     *  never float a stick, so a stick and the buttons next to it feel the same */
    static final float BUTTON_GRAB = 1.5f;
    // shortcut: a fixed zone, in the stick's radii; a hold or a drag that starts in it is the stick's, not the game's touchscreen (a tap still reaches the game)
    // Widen it if thumbs miss the stick, narrow it if a game loses touch drags near the edges
    static final float ZONE = 2.5f;
    static final int WAIT = 0, FLOAT = 1, TAP = 2, NONE = 3;   // settle()
    /** A stick's mode, at its index in MODES (the format's names, ControlsDoc.MODES) */
    static final int FIXED = 0, FLOATING = 1, HIDDEN = 2, SWIPE = 3;
    static final String[] MODES = {"fixed", "floating", "hidden", "swipe"};
    // shortcut: a fixed scale; a finger moving one stick radius in about 100 ms (0.15 radii a 16 ms frame) tilts it fully at sensitivity 1, change it if swipes
    // feel slow or jumpy on most phones
    static final float SWIPE_SCALE = 0.15f;
    /** Swipe: no movement for this long and the stick is back at its centre */
    static final long SWIPE_REST_MS = 60;
    private StickFloat() {}

    /** The host's own hit test (input_map.c hit()): the control nearest in its radii within its grab (BUTTON_GRAB for a button, 1.3 for the D-pad, 1.4 for a stick), or -1, the
     *  game's touchscreen */
    static int hit(int n, int[] kind, float[] cx, float[] cy, float[] r, float x, float y) {
        int host = -1; float hd = 0;
        for (int i = 0; i < n; i++) {
            float d = (float) Math.hypot(x - cx[i], y - cy[i]) / r[i], grab = kind[i] == STICK ? 1.4f : kind[i] == DPAD ? 1.3f : BUTTON_GRAB;
            if (d <= grab && (host < 0 || d < hd)) { host = i; hd = d; }
        }
        return host;
    }

    /** A mode's name (the layout's) as its index; Fixed for one this version does not know */
    static int mode(String name) {
        for (int i = 0; i < MODES.length; i++) if (MODES[i].equals(name)) return i;
        return FIXED;
    }

    /** The control (index) a touch down at (x, y) floats, or -1 (the host picks a button or the D-pad, or no free stick's zone holds it). taken[s]: the pointer
     *  floating stick s (0 left, 1 right), -1 when it is free. modes[s]: stick s's mode: Floating takes ZONE radii around it, Hidden and Swipe every touch on its
     *  side of mid (the view's middle), Fixed none (the host's own grab) */
    static int pick(int n, int[] kind, int[] stick, float[] cx, float[] cy, float[] r, int[] taken, float x, float y, int[] modes, float mid) {
        int host = hit(n, kind, cx, cy, r, x, y), best = -1; float bd = 0;
        if (host >= 0 && kind[host] != STICK) return -1;
        for (int i = 0; i < n; i++) {
            if (kind[i] != STICK) continue;
            float d = (float) Math.hypot(x - cx[i], y - cy[i]) / r[i];
            int md = modes[stick[i]];
            boolean in = md == FLOATING ? d <= ZONE : (md == HIDDEN || md == SWIPE) && (x < mid) == (cx[i] < mid);
            if (kind[i] == STICK && taken[stick[i]] < 0 && in && (best < 0 || d < bd)) { best = i; bd = d; }
        }
        return best;
    }

    /** A waiting touch (see above), now (dx, dy) from where it came down, ms after: FLOAT once it has moved past slop (the stick, tilted from where it came down);
     *  lifted (up) before that, TAP within tapMs (the game's touchscreen gets the tap) or NONE later (a thumb that rested and lifted: nothing); else WAIT */
    /** Swipe: the finger's movement (dx, dy, pixels) since its last event as the stick's tilt (x right, y up, each -1..1, at most 1 long): sens × movement /
     *  (SWIPE_SCALE × r), r the stick's radius */
    static float[] swipe(float dx, float dy, float r, float sens) {
        float k = sens / (SWIPE_SCALE * r), sx = dx * k, sy = -dy * k, m = (float) Math.hypot(sx, sy);
        return m > 1 ? new float[] {sx / m, sy / m} : new float[] {sx, sy};
    }

    static int settle(float dx, float dy, long ms, boolean up, float slop, long tapMs) {
        if (Math.hypot(dx, dy) > slop) return FLOAT;
        return !up ? WAIT : ms <= tapMs ? TAP : NONE;
    }
}
