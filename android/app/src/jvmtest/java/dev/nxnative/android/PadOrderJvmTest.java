package dev.nxnative.android;

import java.util.Arrays;

/**
 * PadOrder on the JVM (dm/tools/tests/test_android_padorder.py) against a stand-in for the host's players (pad_slots.h: the lowest free player on connecting,
 * pad_slot_first trading player 1). Devices as a POCO F7 Ultra with a GameSir X3 Pro (issues #42, #62; the ids from its log, uinput-xiaomi's other facts
 * assumed both ways), a handheld's built-in pad, the AYN Thor's own controls (external, AYN's vendor ID) in the hands and at a TV, and others. Prints "ok" or throws
 */
public final class PadOrderJvmTest {
    private static void check(boolean c, String what) { if (!c) throw new AssertionError(what); }

    /** The host's players: owner[p] is the device id on player p + 1, -1 for none */
    static final class Slots implements PadOrder.Host {
        final int[] owner = new int[8];
        int firsts, releases;
        Slots() { Arrays.fill(owner, -1); }
        @Override public void release(int id) { int p = player(id); if (p >= 0) owner[p] = -1; releases++; }
        @Override public int add(PadOrder.Pad p) {
            int had = player(p.id); if (had >= 0) return had;
            for (int i = 0; i < owner.length; i++) if (owner[i] < 0) { owner[i] = p.id; return i; }
            return -1;
        }
        @Override public int first(PadOrder.Pad p) {
            int at = add(p); if (at < 0) return -1;
            firsts++;
            owner[at] = owner[0]; owner[0] = p.id;
            return 0;
        }
        @Override public int player(int id) { for (int i = 0; i < owner.length; i++) if (owner[i] == id) return i; return -1; }
    }

    static final PadOrder.Pad XIAOMI = new PadOrder.Pad(3, "d-uinput", "uinput-xiaomi", false, false, 0),            // the phone's own: built in, no vendor
            XIAOMI_FULL = new PadOrder.Pad(3, "d-uinput", "uinput-xiaomi", false, true, 0),                            // the same, should it report buttons and a stick
            GAMESIR = new PadOrder.Pad(22, "d-gamesir", "Sony Computer Entertainment GameSir-X3 Pro", true, true, 0x054c),
            XBOX = new PadOrder.Pad(30, "d-xbox", "Xbox Wireless Controller", true, true, 0x045e),
            BUILT_IN = new PadOrder.Pad(5, "d-builtin", "Handheld Controller", false, true, 0x2020),
            ODIN = new PadOrder.Pad(41, "d-odin", "Odin Controller", true, true, PadOrder.AYN),                          // the Thor's own: says external, a higher id here
            XBOX_AYN = new PadOrder.Pad(31, "d-xbox-ayn", "Xbox Wireless Controller", true, true, PadOrder.AYN),          // an Xbox controller as AYN's mapping service sends it on
            KEYBOARD = new PadOrder.Pad(40, "d-kbd", "Bluetooth keyboard", true, false, 0x05ac);

    public static void main(String[] args) {
        check(PadOrder.rank(GAMESIR, "", false) == PadOrder.CONTROLLER && PadOrder.rank(XIAOMI, "", false) == PadOrder.OTHER && PadOrder.rank(XIAOMI_FULL, "", false) == PadOrder.OTHER, "ranks");
        check(PadOrder.rank(BUILT_IN, "", false) == PadOrder.OWN && PadOrder.rank(KEYBOARD, "", false) == PadOrder.EXTERNAL && PadOrder.rank(XIAOMI, "d-uinput", false) == PadOrder.CHOSEN, "ranks 2");
        check(PadOrder.own(ODIN) && PadOrder.own(BUILT_IN) && !PadOrder.own(GAMESIR) && !PadOrder.own(XIAOMI_FULL) && !PadOrder.own(KEYBOARD), "own: built in, or AYN's");
        check(!PadOrder.own(XBOX_AYN) && PadOrder.rank(XBOX_AYN, "", false) == PadOrder.CONTROLLER && PadOrder.rank(XBOX_AYN, "", true) == PadOrder.CONTROLLER,
                "a controller AYN's mapping service sends on under AYN's ID is a controller, in the hands and at a TV");
        check(PadOrder.rank(ODIN, "", false) == PadOrder.OWN && PadOrder.rank(ODIN, "", true) == PadOrder.BUILT_IN && PadOrder.rank(BUILT_IN, "", true) == PadOrder.BUILT_IN
                && PadOrder.rank(ODIN, "d-odin", true) == PadOrder.CHOSEN && PadOrder.rank(GAMESIR, "", true) == PadOrder.CONTROLLER, "ranks in the hands and at a TV");
        check(PadOrder.atConnect(ODIN, "", false) && !PadOrder.atConnect(ODIN, "", true) && !PadOrder.atConnect(BUILT_IN, "", false) && PadOrder.atConnect(GAMESIR, "", true)
                && PadOrder.atConnect(ODIN, "d-odin", true), "at connect: the Thor's own in the hands, not at a TV; built-in pads from a press, as before");
        check(!PadOrder.wakes(new float[]{0.1f, -0.2f, 0.5f}, 3) && PadOrder.wakes(new float[]{0f, -0.8f}, 2) && !PadOrder.wakes(new float[]{0f, 0.9f}, 1), "wakes");

        // #42 / #62: the phone's device has the lower id and was player 1; now the controller is, and the phone's device has no player until it sends input
        Slots h = new Slots(); PadOrder o = new PadOrder(h, "", false);
        o.start(Arrays.asList(XIAOMI, GAMESIR));
        check(h.player(22) == 0 && h.player(3) == -1 && !o.plays(3) && o.plays(22), "the controller is player 1, the phone's device none");
        check(o.first() == GAMESIR && o.known().size() == 2, "first, known");
        check(o.active(XIAOMI) && h.player(3) == 1 && h.player(22) == 0, "the phone's device sending input: player 2, the controller stays player 1");

        h = new Slots(); o = new PadOrder(h, "", false);   // the same if it reports buttons and a stick
        o.start(Arrays.asList(XIAOMI_FULL, GAMESIR));
        check(h.player(22) == 0 && h.player(3) == -1, "full uinput: the controller is player 1");

        // No controller: the phone's device woke, then a controller connects: it takes player 1
        h = new Slots(); o = new PadOrder(h, "", false);
        o.start(Arrays.asList(XIAOMI));
        check(h.player(3) == -1, "alone, silent: no player");
        o.active(XIAOMI);
        check(h.player(3) == 0, "alone, input: player 1");
        o.connected(GAMESIR);
        check(h.player(22) == 0 && h.player(3) == 1, "a controller connecting takes player 1 from it");
        o.connected(XBOX);
        check(h.player(30) == 2 && h.player(22) == 0, "a second controller is player 3, not player 1");
        o.removed(22); h.owner[0] = -1;   // the host frees its player (nxhost_input_device_removed)
        o.connected(GAMESIR);
        check(h.player(22) == 0, "back: player 1 free again");

        // Two external controllers at the start: the order of their ids
        h = new Slots(); o = new PadOrder(h, "", false);
        o.start(Arrays.asList(XBOX, KEYBOARD, GAMESIR, XIAOMI));
        check(h.player(22) == 0 && h.player(30) == 1 && h.player(40) == 2 && h.player(3) == -1, "controllers by id, then other external devices");
        check(h.firsts == 0, "nothing traded at the start in rank order");

        // A handheld: its built-in pad gets player 1 from its first press, also over the phone's device that woke first
        h = new Slots(); o = new PadOrder(h, "", false);
        o.start(Arrays.asList(BUILT_IN, XIAOMI));
        check(h.player(5) == -1 && h.player(3) == -1, "built in: no player before input");
        o.active(XIAOMI); o.active(BUILT_IN);
        check(h.player(5) == 0 && h.player(3) == 1, "the built-in pad takes player 1 from the phone's device");
        o.connected(GAMESIR);
        check(h.player(5) == 0 && h.player(22) == 2, "in the hands a friend's controller is the next player, the built-in pad stays player 1");
        // ... the friend's controller was there first (a single player game with it): the built-in pad's first press makes it player 1, as it is in someone's hands
        h = new Slots(); o = new PadOrder(h, "", false);
        o.start(Arrays.asList(BUILT_IN, GAMESIR));
        check(h.player(22) == 0 && h.player(5) == -1, "only the controller used: it is player 1");
        o.active(BUILT_IN);
        check(h.player(5) == 0 && h.player(22) == 1, "the built-in pad pressed: player 1, the controller player 2");
        // ... at a TV: the controllers come first, the built-in pad pressed is the next player
        h = new Slots(); o = new PadOrder(h, "", true);
        o.start(Arrays.asList(BUILT_IN, GAMESIR));
        o.active(BUILT_IN);
        check(h.player(22) == 0 && h.player(5) == 1, "at a TV: the built-in pad pressed is player 2");

        // The AYN Thor (its own controls say they are external) in the hands: they are player 1 at the start, whatever the ids; a friend's controller player 2
        h = new Slots(); o = new PadOrder(h, "", false);
        o.start(Arrays.asList(XBOX, ODIN));
        check(h.player(41) == 0 && h.player(30) == 1 && h.firsts == 0, "Thor in the hands: its own controls player 1, the Xbox controller player 2");
        o.connected(GAMESIR);
        check(h.player(41) == 0 && h.player(22) == 2, "another controller: player 3");
        // ... docked: the controllers are players 1 and 2, the Thor's own controls let theirs go, and pressed again they are the next player
        o.tv(true);
        check(h.player(41) == -1 && !o.plays(41) && h.releases == 1 && h.player(30) == 0 && h.player(22) == 2, "docked: the first controller is player 1, the Thor's controls have none");
        check(o.first() != ODIN && o.first() != null, "player 1 is a controller");
        o.active(ODIN);
        check(h.player(41) > 0, "the Thor pressed at the TV: a player after the controllers");
        o.tv(true);
        check(h.releases == 1, "the same TV again: nothing moves");
        // ... undocked: nothing moves until the Thor's controls are pressed; their first press makes them player 1
        h = new Slots(); o = new PadOrder(h, "", true);
        o.start(Arrays.asList(ODIN, XBOX));
        check(h.player(30) == 0 && h.player(41) == -1, "started at a TV: the Xbox controller player 1, the Thor none");
        o.tv(false);
        check(h.player(30) == 0 && h.player(41) == -1, "undocked: nothing moves by itself");
        o.active(ODIN);
        check(h.player(41) == 0 && h.player(30) == 1, "the Thor pressed in the hands: player 1, the controller player 2");
        // ... docked with no controller: the Thor's controls keep their player (nothing better to play with)
        h = new Slots(); o = new PadOrder(h, "", false);
        o.start(Arrays.asList(ODIN));
        o.tv(true);
        check(h.player(41) == 0 && h.releases == 0, "docked alone: the Thor keeps player 1");
        // ... started at a TV with no controller: the Thor's controls play (nothing else to play with); the first controller takes their player, the second is player 2
        long[] t = {0};
        h = new Slots(); o = new PadOrder(h, "", true, () -> t[0]);
        o.start(Arrays.asList(ODIN));
        check(h.player(41) == 0 && o.plays(41), "at a TV alone: the Thor is player 1");
        t[0] = 60_000; o.connected(XBOX);
        check(h.player(30) == 0 && h.player(41) == -1 && !o.plays(41) && h.releases == 1, "the first controller at the TV: player 1, the Thor lets its player go");
        o.connected(GAMESIR);
        check(h.player(22) == 1, "the second controller: player 2, so a game reading players 1 and 2 has both");
        o.active(ODIN);
        check(h.player(41) == 2, "the Thor pressed: the next player");
        // ... the same, but the Thor was just pressed: it keeps its player, the controller is player 1 and the Thor player 2
        t[0] = 0; h = new Slots(); o = new PadOrder(h, "", true, () -> t[0]);
        o.start(Arrays.asList(ODIN));
        o.used(41); t[0] = 10_000; o.connected(XBOX);
        check(h.player(30) == 0 && h.player(41) == 1 && h.releases == 0, "the Thor just used: it keeps a player, after the controller");
        o.connected(GAMESIR);
        check(h.player(22) == 2 && h.releases == 0, "a second controller: player 3, the first one only frees the Thor's player");
        // ... in the hands nothing is let go: a friend's controller is player 2
        h = new Slots(); o = new PadOrder(h, "", false, () -> t[0]);
        o.start(Arrays.asList(ODIN));
        o.connected(XBOX);
        check(h.player(41) == 0 && h.player(30) == 1 && h.releases == 0, "in the hands: the Thor stays player 1");
        // ... the same with the controllers as the Thor really reports them: AYN's mapping service sends each on under AYN's vendor ID
        h = new Slots(); o = new PadOrder(h, "", false, () -> t[0]);
        o.start(Arrays.asList(XBOX_AYN, ODIN));
        check(h.player(41) == 0 && h.player(31) == 1, "in the hands: the Thor player 1, the Xbox controller sent on by AYN player 2");
        o.tv(true);
        check(h.player(31) == 0 && h.player(41) == -1 && h.releases == 1, "docked: the Xbox controller sent on by AYN is player 1, the Thor lets its player go");
        t[0] = 0; h = new Slots(); o = new PadOrder(h, "", true, () -> t[0]);
        o.start(Arrays.asList(ODIN));
        t[0] = 60_000; o.connected(XBOX_AYN);
        check(h.player(31) == 0 && h.player(41) == -1 && h.releases == 1, "at a TV alone, then a controller sent on by AYN: it takes the Thor's player");
        // ... chosen as player 1 in the in-game panel: it stays at the TV too
        h = new Slots(); o = new PadOrder(h, "d-odin", false);
        o.start(Arrays.asList(XBOX, ODIN));
        o.tv(true);
        check(h.player(41) == 0 && h.releases == 0, "the Thor chosen as player 1: kept at the TV");

        // Two devices that are no controller: the one used second takes player 1 (no controller on player 1)
        PadOrder.Pad other = new PadOrder.Pad(9, "d-other", "Other", false, false, 0);
        h = new Slots(); o = new PadOrder(h, "", false);
        o.start(Arrays.asList(XIAOMI, other));
        o.active(XIAOMI); o.active(other);
        check(h.player(9) == 0 && h.player(3) == 1, "used by the player: player 1");

        // The Player 1 choice: by descriptor, at the start and at once; automatic again leaves a controller where it is
        h = new Slots(); o = new PadOrder(h, "d-xbox", false);
        o.start(Arrays.asList(GAMESIR, XBOX));
        check(h.player(30) == 0 && h.player(22) == 1, "chosen: player 1 at the start");
        o.choose("d-gamesir");
        check(h.player(22) == 0 && h.player(30) == 1, "chosen now: they trade");
        o.choose("");
        check(h.player(22) == 0, "automatic: two controllers, nothing moves");
        o.choose("d-uinput");   // not connected: nothing changes
        check(h.player(22) == 0, "a chosen device not connected");
        o.connected(XIAOMI);
        check(h.player(3) == 0 && h.player(22) == 2, "the chosen device connects: player 1, even built in");
        o.choose("");
        check(h.player(22) == 0 || h.player(30) == 0, "automatic again: a controller on player 1");

        h = new Slots(); o = new PadOrder(h, "", false);   // choosing a silent device gives it a player
        o.start(Arrays.asList(XIAOMI, GAMESIR));
        o.choose("d-uinput");
        check(h.player(3) == 0 && h.player(22) == 1 && o.plays(3), "a silent device chosen: player 1");
        System.out.println("ok");
    }
}
