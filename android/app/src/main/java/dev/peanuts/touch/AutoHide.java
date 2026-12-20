package dev.peanuts.touch;

/**
 * When the on-screen controls show (Settings › On-screen controller › Show and Hide after no touch), without any View: Auto hides them at the first input from
 * a real controller and brings them back when the last controller disconnects, or at once when a finger touches the screen (that touch counts: it presses
 * what it lands on; the controller's next input hides them again); On keeps them with a controller; Off never shows them. Hide after no touch hides
 * them in Auto and On once no finger touched the screen for its time (never while a finger is down), and the next touch only brings them back.
 * Pure Java: checked on the JVM (AutoHideJvmTest).
 */
public final class AutoHide {
    public static final int AUTO = 0, ON = 1, OFF = 2;
    /** Hide after no touch's choices, in seconds (0: Off) */
    public static final int[] AFTER = {0, 5, 10, 30};

    private boolean padUsed, idle;
    private long last;
    private int down;   // fingers on the screen

    /** Input from a real controller (a button, or a stick pushed past half): Auto hides the controls */
    public void padInput() { padUsed = true; }
    /** The last controller disconnected: Auto shows them again */
    public void padsGone() { padUsed = false; }
    public boolean padUsed() { return padUsed; }
    /** A finger down in this mode: true when it brings the controls back (Auto, hidden by a controller's input), and the touch goes on as any (it presses what it
     *  lands on). A handheld's own controller (the AYN Thor's) never disconnects, so without this they stayed hidden for good after one brush of it */
    public boolean touchAfterPad(int mode) {
        if (mode != AUTO || !padUsed) return false;
        padUsed = false;
        return true;
    }
    /** Hidden after no touch, until the next touch */
    public boolean idle() { return idle; }

    /**
     * A finger down at now (ms); true when it only brings the controls back (they were hidden after no touch), so it goes nowhere else
     */
    public boolean down(long now) {
        last = now; down++;
        if (!idle) return false;
        idle = false;
        return true;
    }

    /** A finger up, or a move of one (now, ms) */
    public void up(long now) { last = now; down = Math.max(0, down - 1); }
    public void moved(long now) { last = now; }
    /** Every finger gone at once (a cancel) */
    public void cancel(long now) { last = now; down = 0; }

    /** Whether the controls hide now: afterMs (0: never) without a touch and no finger down. True only at the change */
    public boolean tick(long now, long afterMs) {
        if (afterMs <= 0 || idle || down > 0 || now - last < afterMs) return false;
        idle = true;
        return true;
    }

    /** When the controls hide with afterMs (uptime, as the touches' times) if nothing touches the screen before */
    public long due(long afterMs) { return last + afterMs; }
    /** A finger is down: they never hide now */
    public boolean fingers() { return down > 0; }

    /** Shown in this mode now (the show / hide button aside) */
    public boolean shown(int mode) { return !idle && (mode == ON || mode == AUTO && !padUsed); }

    /** Back as after a touch (the setting changed, the editor opened) */
    public void wake(long now) { idle = false; last = now; }
}
