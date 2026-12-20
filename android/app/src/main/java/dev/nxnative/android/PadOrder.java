package dev.nxnative.android;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.LongSupplier;

/**
 * Which gamepad is player 1 (GameActivity's input devices; pure Java, so PadOrderJvmTest checks it on the JVM). Android reports more than controllers as gamepads:
 * a phone's own input devices (Xiaomi and POCO phones have "uinput-xiaomi", which is neither virtual nor silent about gamepad sources) took player 1 by connecting
 * first, and a game that reads only player 1 ignored the real controller on player 2 (issues #42, #62). What Android reports decides, never the device's name,
 * save one case: on the AYN Thor AYN's key mapping service sends every controller on under AYN's own vendor ID, and only the name tells the Thor's own
 * controls from a friend's controller (PadKind.aynOwn):
 * <ul>
 * <li>A device's rank (rank()): the device chosen as player 1 (the in-game panel's Player 1, by its descriptor); in the hands, the handheld's own controls (own());
 *     then an external device (USB, Bluetooth: InputDevice.isExternal) with gamepad buttons and a stick; another external gamepad; at a TV or monitor, the handheld's
 *     own controls; the rest.</li>
 * <li>External devices and the chosen one get a player when they connect, best rank first (at the start the order of ids within a rank). The others get one only
 *     from their first input (a gamepad button, or a stick or trigger pushed past half: wakes()), so a device that never sends any takes no player and does not hide
 *     the on-screen controls. A built-in controller (a handheld's) gets its player from its first press, and so do AYN's own controls, which say they are external,
 *     while the game is on a TV or monitor and a controller is connected.</li>
 * <li>A device that gets a player takes player 1 when player 1 is free or held by a device of a worse rank (Host.first: they trade players); one that gets it by
 *     its input also when player 1's device is of the same rank and no controller (BUILT_IN, OTHER): the device the player uses wins over one that woke by itself.</li>
 * <li>A TV or monitor (tv()): at the TV the controllers are the players, and the handheld's own controls let their player go when a controller is connected
 *     (docking with one, or the first one connecting, unless they were just used: used()); in the hands the handheld's own controls are player 1 (a friend's
 *     controller is player 2), from their first press after a TV.</li>
 * </ul>
 */
final class PadOrder {
    /** What Android reports of an input device (InputDevice): its id, descriptor (stable across reconnects and restarts), name, isExternal, gamepad buttons plus X / Y axes, vendor ID */
    static final class Pad {
        final int id; final String key, name; final boolean external, full; final int vendor;
        Pad(int id, String key, String name, boolean external, boolean full, int vendor) {
            this.id = id; this.key = key == null ? "" : key; this.name = name == null ? "" : name; this.external = external; this.full = full; this.vendor = vendor;
        }
    }

    /** The host's players (Native.deviceAdded / deviceFirst / devicePlayer) */
    interface Host {
        int add(Pad p);     // the player it gets (0..7), -1 with every player taken
        int first(Pad p);   // it becomes player 1 (player 1's device takes its old player): 0, or -1
        int player(int id); // -1: none
        void release(int id);   // it lets its player go (it gets one again from its next input)
    }

    static final int CHOSEN = 0, OWN = 1, CONTROLLER = 2, EXTERNAL = 3, BUILT_IN = 4, OTHER = 5;
    static final int AYN = 0x2020;   // the AYN Thor's own "Odin Controller" is a USB device that says it is external

    /** The handheld's own controls: a built-in gamepad with buttons, a stick and a vendor ID, or AYN's own (not a controller AYN's mapping service sent on) */
    static boolean own(Pad p) { return p.full && p.vendor != 0 && (!p.external || p.vendor == AYN && dev.peanuts.controllers.PadKind.aynOwn(p.name)); }

    /** tv: the game is on a TV or monitor, or one is connected */
    static int rank(Pad p, String chosen, boolean tv) {
        if (chosen != null && !chosen.isEmpty() && chosen.equals(p.key)) return CHOSEN;
        if (own(p)) return tv ? BUILT_IN : OWN;
        if (p.external) return p.full ? CONTROLLER : EXTERNAL;
        return OTHER;
    }

    /** Gets a player when it connects (else from its first input) */
    static boolean atConnect(Pad p, String chosen, boolean tv) { int r = rank(p, chosen, tv); return r == CHOSEN || p.external && r != BUILT_IN; }

    /** One joystick event's values: true when one is pushed past half (a stick, trigger or hat), not a resting stick's noise */
    static boolean wakes(float[] values, int n) {
        for (int i = 0; i < n; i++) if (Math.abs(values[i]) > 0.5f) return true;
        return false;
    }

    private final Host host;
    private final Map<Integer, Pad> pads = new LinkedHashMap<>();   // gamepad-like devices connected
    private final Set<Integer> playing = new LinkedHashSet<>();   // those that have a player
    private String chosen;
    private boolean tv;
    private final LongSupplier clock;   // milliseconds, only going forward
    private final Map<Integer, Long> used = new HashMap<>();   // each device's last press (clock)
    static final long USED_MS = 30_000;   // "just used": a press in the last 30 s, as the Players window keeps player 1 (input_android.c KEEP_NS)

    PadOrder(Host host, String chosen, boolean tv) { this(host, chosen, tv, () -> System.nanoTime() / 1_000_000); }
    PadOrder(Host host, String chosen, boolean tv, LongSupplier clock) { this.host = host; this.chosen = chosen == null ? "" : chosen; this.tv = tv; this.clock = clock; }

    /** A press of a device that plays (GameActivity's pad keys) */
    void used(int id) { used.put(id, clock.getAsLong()); }

    /**
     * The game went to a TV or monitor (one was connected, docking), or back into the hands. At the TV the handheld's own controls let their player go when a
     * controller is connected, and player 1 goes to the best-ranked one (they get a player again from their next press, after the controllers). Back in the hands
     * nothing moves until someone presses on them: that press makes them player 1
     */
    void tv(boolean on) {
        if (tv == on) return;
        tv = on;
        if (!on) return;
        if (!controller()) return;
        for (Pad p : new ArrayList<>(pads.values())) if (rank(p, chosen, true) == BUILT_IN && playing.remove(p.id)) host.release(p.id);
        choose(chosen);
    }

    /** An external controller is connected (gamepad buttons and a stick) */
    private boolean controller() { for (Pad p : pads.values()) if (rank(p, chosen, tv) == CONTROLLER) return true; return false; }

    /** The first controller at a TV: the handheld's own controls, which played for want of one, let their player go to it, unless someone just pressed them */
    private void forFirstController() {
        long now = clock.getAsLong();
        for (Pad p : new ArrayList<>(pads.values())) {
            Long at = used.get(p.id);
            if (rank(p, chosen, true) == BUILT_IN && (at == null || now - at >= USED_MS) && playing.remove(p.id)) host.release(p.id);
        }
    }

    /** The devices connected at the start: best rank first, then by id */
    void start(List<Pad> list) {
        List<Pad> l = new ArrayList<>(list);
        l.sort(Comparator.<Pad>comparingInt(p -> rank(p, chosen, tv)).thenComparingInt(p -> p.id));
        for (Pad p : l) connected(p);
    }

    /** A gamepad-like device connected; true when it has a player now. At a TV AYN's own controls, which say they are external, take one only with no controller
     *  connected: there is nothing else to play with, and the on-screen controls stay hidden as before; the first controller then takes it (forFirstController) */
    boolean connected(Pad p) {
        if (pads.containsKey(p.id) && playing.contains(p.id)) return true;
        boolean first = tv && rank(p, chosen, tv) == CONTROLLER && !controller();
        pads.put(p.id, p);
        if (first) forFirstController();
        return (atConnect(p, chosen, tv) || p.external && rank(p, chosen, tv) == BUILT_IN && !controller()) && join(p, false);
    }

    void removed(int id) { pads.remove(id); playing.remove(id); used.remove(id); }

    /** Whether the device's events go to the host: it has a player */
    boolean plays(int id) { return playing.contains(id); }

    /** Input from a gamepad-like device (a pad button, or wakes()): it gets a player if it had none. True when it has one */
    boolean active(Pad p) {
        if (playing.contains(p.id)) return true;
        pads.put(p.id, p);
        return join(p, true);
    }

    private boolean join(Pad p, boolean byInput) {
        if (host.add(p) < 0) return false;
        playing.add(p.id);
        takeFirst(p, byInput);
        return true;
    }

    /** Player 1 for p when it is free or its device ranks worse; joining by its input, also when player 1's device is no controller (BUILT_IN or OTHER) */
    private void takeFirst(Pad p, boolean byInput) {
        if (host.player(p.id) == 0) return;
        Pad one = holderOfFirst();
        int r1 = one == null ? Integer.MAX_VALUE : rank(one, chosen, tv), r = rank(p, chosen, tv);
        if (r1 > r || byInput && r1 >= BUILT_IN && r1 == r) host.first(p);
    }

    private Pad holderOfFirst() {
        for (int id : playing) if (host.player(id) == 0) return pads.get(id);
        return null;
    }

    /** The gamepad-like devices connected, for the Player 1 choice */
    List<Pad> known() { return new ArrayList<>(pads.values()); }

    /** The device on player 1, null for none */
    Pad first() { return holderOfFirst(); }

    /** The Player 1 choice: a descriptor ("" = automatic). The chosen device, if it is connected, becomes player 1; automatic gives it to the best-ranked one */
    void choose(String key) {
        chosen = key == null ? "" : key;
        Pad best = null;
        for (Pad p : pads.values()) {
            if (!playing.contains(p.id) && !atConnect(p, chosen, tv)) continue;
            if (best == null || rank(p, chosen, tv) < rank(best, chosen, tv)) best = p;
        }
        if (best == null) return;
        if (!playing.contains(best.id)) join(best, false); else takeFirst(best, false);
    }
}
