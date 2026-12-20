package dev.peanuts.controllers;

import android.content.Context;
import android.content.SharedPreferences;
import android.view.InputDevice;

/**
 * Where each controller model's PadSetup is kept: the shared preferences "controllers", read again in the game's process when the file changed
 * (MODE_MULTI_PROCESS, as the launcher's own prefs), so a change on the Controllers page reaches a running game when it comes back to the screen.
 */
public final class PadPrefs {
    private PadPrefs() {}

    private static SharedPreferences of(Context c) {
        @SuppressWarnings("deprecation") int mode = Context.MODE_MULTI_PROCESS;
        return c.getSharedPreferences("controllers", mode);
    }

    /** The model's key (PadSetup.key: vendor, product and name; a pad AYN's mapping service re-sends, its name) */
    public static String key(InputDevice d) { return PadSetup.key(d.getVendorId(), d.getProductId(), d.getName()); }

    /**
     * What is kept for the device's model (what: "setup:" or "parts:"): a pad as it comes direct takes the copy its re-sent self (AYN's mapping service)
     * changed last; else its own; else what was kept under the old key (the name alone), so no setup saved before is lost
     */
    private static String read(Context c, String what, InputDevice d) {
        SharedPreferences p = of(c);
        String own = key(d), sent = PadSetup.sentKey(d.getName()), s = null;
        String by = sent == null ? null : p.getString("by:" + what + sent, null);   // the model that came direct last: a re-sent copy's change is taken to be its
        if (sent != null && !own.equals(sent) && "sent".equals(p.getString("last:" + what + sent, null)) && (by == null || by.equals(own))) s = p.getString(what + sent, null);
        if (s == null) s = p.getString(what + own, null);
        if (s == null) s = p.getString(what + PadSetup.oldKey(d.getVendorId(), d.getProductId(), d.getName()), null);
        return s;
    }

    /** Kept for the model, and for its name as AYN's mapping service re-sends it (sentKey), with which of the two changed it last */
    private static void write(Context c, String what, InputDevice d, String v) {
        String own = key(d), sent = PadSetup.sentKey(d.getName());
        SharedPreferences.Editor e = of(c).edit().putString(what + own, v);
        if (sent != null) e.putString(what + sent, v).putString("last:" + what + sent, own.equals(sent) ? "sent" : "direct");
        if (sent != null && !own.equals(sent)) e.putString("by:" + what + sent, own);   // a genuine Pro and a clone of one name: only the one that came direct last takes the re-sent copy's changes
        e.commit();
    }

    public static PadKind kind(InputDevice d) { return PadKind.of(d.getVendorId(), d.getProductId(), d.getName(), d.isExternal()); }

    /** The model's setup, or the defaults for its kind */
    public static PadSetup get(Context c, InputDevice d) {
        String s = read(c, "setup:", d);
        return s == null ? fresh(d) : PadSetup.decode(s);
    }

    /** The defaults for its kind: its layout (the Thor's own controls Nintendo's), nothing else changed */
    public static PadSetup fresh(InputDevice d) {
        PadSetup p = new PadSetup();
        p.layout = PadSetup.layoutOf(kind(d), PadView.kind(kind(d)).equals("thor"));
        return p;
    }

    public static void put(Context c, InputDevice d, PadSetup p) { write(c, "setup:", d, p.encode()); }

    /** Back to the defaults for its kind: kept as such, so neither the copy for AYN's service nor an old key's setup comes back */
    public static void reset(Context c, InputDevice d) { put(c, d, fresh(d)); }

    /** The parts the set-up found (keycode name to part), "" for the drawing's own (PadSetup.parts) */
    public static String parts(Context c, InputDevice d) { String s = read(c, "parts:", d); return s == null ? "" : s; }
    public static void parts(Context c, InputDevice d, String s) { write(c, "parts:", d, s); }

    /**
     * When the Controllers page last went to the background without being closed (SystemClock.elapsedRealtime): the game, in its own process, then pauses on
     * its return as after any trip to the background (GameActivity.controllersOpened)
     */
    public static void pageLeft(Context c) { of(c).edit().putLong("page_left", android.os.SystemClock.elapsedRealtime()).commit(); }
    public static long pageLeftAt(Context c) { return of(c).getLong("page_left", 0); }

    /** Whether a device is a controller: gamepad buttons, or a joystick with a stick */
    public static boolean gamepad(InputDevice d) {
        if (d == null || d.isVirtual()) return false;
        int s = d.getSources();
        return (s & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (s & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }
}
