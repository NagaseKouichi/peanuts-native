package dev.peanuts.touch;

/** AutoHide on the JVM (no argument; prints "ok" or throws): Auto at a controller's first input and its disconnect, On and Off, Hide after no touch with a
 *  finger down, the touch that only brings the controls back, and the settings' choices. */
public final class AutoHideJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    public static void main(String[] args) {
        // ---- Auto: shown with a controller connected until it is used; hidden from its first input until the last controller disconnects
        AutoHide a = new AutoHide();
        check(a.shown(AutoHide.AUTO) && a.shown(AutoHide.ON) && !a.shown(AutoHide.OFF), "at the start: Auto and On show, Off never");
        a.padInput();
        check(!a.shown(AutoHide.AUTO) && a.shown(AutoHide.ON) && a.padUsed(), "a controller used: Auto hides, On stays");
        a.down(100); a.up(150);
        check(!a.shown(AutoHide.AUTO), "a finger's down alone does not bring Auto back (the view asks touchAfterPad first)");
        a.padsGone();
        check(a.shown(AutoHide.AUTO), "the last controller gone: back");
        // ---- Auto after a controller: a touch brings them back at once and counts (the AYN Thor's own controller never disconnects)
        AutoHide t = new AutoHide();
        t.padInput();
        check(!t.shown(AutoHide.AUTO), "a controller's press hides them");
        check(t.touchAfterPad(AutoHide.AUTO) && t.shown(AutoHide.AUTO) && !t.padUsed(), "a touch brings them back: true, and they show");
        check(!t.down(200), "and the same touch goes on as any (down: not only a waking touch)");
        check(!t.touchAfterPad(AutoHide.AUTO), "shown already: a touch changes nothing");
        t.up(300); t.padInput();
        check(!t.shown(AutoHide.AUTO), "the controller's next press hides them again");
        AutoHide on = new AutoHide();
        on.padInput();
        check(!on.touchAfterPad(AutoHide.ON) && on.shown(AutoHide.ON) && !on.touchAfterPad(AutoHide.OFF) && !on.shown(AutoHide.OFF), "On and Off: a touch never changes them");

        // ---- Hide after no touch (5 s): never while a finger is down; the next touch only brings them back
        AutoHide h = new AutoHide();
        h.down(0); h.up(1000);
        check(!h.tick(5999, 5000) && h.shown(AutoHide.ON), "4.999 s after the last touch: shown");
        check(h.tick(6000, 5000) && !h.shown(AutoHide.ON) && !h.shown(AutoHide.AUTO) && h.idle(), "5 s: hidden, in On and Auto");
        check(!h.tick(7000, 5000), "a hide is told once");
        check(h.down(8000), "the next touch only brings them back");
        check(h.shown(AutoHide.ON) && !h.idle(), "shown again");
        check(!h.down(8100), "a second finger is a normal touch");
        check(!h.tick(20000, 5000), "two fingers held still for long: never hidden");
        h.up(20000); h.up(20000);
        check(!h.tick(24999, 5000) && h.tick(25000, 5000), "5 s after the last finger lifted: hidden");
        h.wake(26000);
        check(h.shown(AutoHide.ON) && !h.tick(30999, 5000) && h.tick(31000, 5000), "wake: shown, and counts from then");
        AutoHide m = new AutoHide();
        m.down(0); m.moved(4000);
        check(!m.tick(8000, 5000), "a finger moving counts as a touch (and it is still down)");
        m.cancel(9000);
        check(!m.tick(13999, 5000) && m.tick(14000, 5000), "a cancel lifts every finger");
        AutoHide off = new AutoHide();
        check(!off.tick(1_000_000, 0) && off.shown(AutoHide.ON), "Off: never hidden");
        check(AutoHide.AFTER.length == 4 && AutoHide.AFTER[0] == 0 && AutoHide.AFTER[3] == 30, "the choices: Off, 5, 10, 30 s");
        System.out.println("ok");
    }
}
