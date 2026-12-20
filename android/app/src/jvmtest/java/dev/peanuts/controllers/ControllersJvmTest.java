package dev.peanuts.controllers;

/** JoinState and PadKind on the JVM (no argument; prints "ok" or throws) */
public final class ControllersJvmTest {
    private static void eq(Object got, Object want, String what) {
        if (got == null ? want != null : !got.equals(want)) throw new AssertionError(what + ": got " + got + ", want " + want);
    }

    public static void main(String[] args) {
        // Mario Kart 8 Deluxe's 2P: 2 to 4 players, the Thor's controls on player 1, a controller on player 2
        JoinState s = JoinState.parse("open\t2\t4\t0\t1\t0\n1\t5\tAYN Thor\t-\t\n2\t12\t8BitDo Pro 2\t-\t\n3\t-1\t\t-\t\n4\t-1\t\t-\t\n");
        eq(s.min, 2, "min"); eq(s.max, 4, "max"); eq(s.canEnd, true, "can end"); eq(s.touchFree, false, "touch");
        eq(s.slots.size(), 4, "a place per player");
        eq(s.joined(), 2, "joined");
        eq(s.wants("Mario Kart 8 Deluxe"), "Mario Kart 8 Deluxe wants 2 to 4 players", "wants");
        eq(s.missing(), null, "enough");
        eq(JoinState.status(s.slots.get(0)), "Ready", "joined status");
        eq(JoinState.status(s.slots.get(2)), "Press L + R", "open status");
        eq(s.tag(0), null, "no tag on a joined place");
        eq(s.tag(2), "Optional", "above the minimum");
        eq(s.slots.get(1).name, "8BitDo Pro 2", "name");

        // Too few, a game colour and text, the on-screen controls free
        s = JoinState.parse("open\t2\t2\t0\t0\t1\n1\t-1\t\tff3020ff\tTeam Red\n2\t-1\t\t2040ffff\tTeam Blue\n");
        eq(s.wants(null), "This game wants 2 players", "no name");
        eq(s.missing(), "2 more players needed", "two missing");
        eq(s.tag(0), "Needed", "needed");
        eq(s.slots.get(0).colour, 0xFFFF3020, "colour, alpha dropped");
        eq(s.slots.get(1).text, "Team Blue", "the game's text");
        eq(s.touchFree, true, "touch can join");

        // One player, the on-screen controls joined
        s = JoinState.parse("open\t1\t1\t1\t1\t0\n1\t-2\tOn-screen controls\t-\t\n");
        eq(s.wants("Pikmin 4"), "Pikmin 4 wants 1 player", "one");
        eq(s.slots.get(0).onScreen(), true, "on-screen controls");
        eq(s.how(), "Press L and R together on the controller you want to play with.", "how, one");
        eq(JoinState.parse("open\t0\t4\t0\t0\t0\n").wants("Wonder"), "Wonder wants up to 4 players", "up to");
        eq(JoinState.parse("open\t0\t4\t0\t0\t0\n").missing(), "1 more player needed", "at least one");

        // A phone: a controller taken over on player 1, the on-screen controls may still take it (Play with touch over it)
        s = JoinState.parse("open\t2\t4\t0\t0\t1\n1\t12\tXbox Wireless Controller\t-\t\n2\t-1\t\t-\t\n3\t-1\t\t-\t\n4\t-1\t\t-\t\n");
        eq(s.touchFree && s.slots.get(0).joined(), true, "touch over a taken-over controller");
        eq(s.again, false, "an older host's header: not asked again");
        eq(JoinState.parse("open\t2\t4\t0\t1\t0\t1\n1\t5\tAYN Thor\t-\t\n").again, true, "asked again in handheld mode");

        // How the last window ended (the host's closed line)
        eq(java.util.Arrays.toString(JoinState.ended("closed\t1\t2\t0\n")), "[1, 2, 0]", "OK with two");
        eq(java.util.Arrays.toString(JoinState.ended("closed\t1\t2\t1\n")), "[1, 2, 1]", "OK, the on-screen controls player 1");
        eq(java.util.Arrays.toString(JoinState.ended("closed\t-1\t0\t0")), "[-1, 0, 0]", "canceled");
        eq(JoinState.ended("closed\n"), null, "an old host's closed line");
        eq(JoinState.ended("open\t2\t4\t0\t0\t0\n"), null, "open");
        eq(JoinState.ended(null), null, "null");

        // Closed, broken
        eq(JoinState.parse("closed\n"), null, "closed");
        eq(JoinState.parse("closed\t1\t2\t0\n"), null, "closed with its end");
        eq(JoinState.parse(null), null, "null");
        eq(JoinState.parse("open\t2\n"), null, "short header");

        // Lights as on the console
        eq(java.util.Arrays.toString(JoinState.lights(1)), "[true, false, false, false]", "player 1");
        eq(java.util.Arrays.toString(JoinState.lights(4)), "[true, true, true, true]", "player 4");
        eq(java.util.Arrays.toString(JoinState.lights(8)), "[false, true, true, false]", "player 8");

        // Kinds
        eq(PadKind.of(0x045e, 0x0b13, "Xbox Wireless Controller", true), PadKind.XBOX_SERIES, "Xbox Series");
        eq(PadKind.of(0x045e, 0x028e, "Generic X-Box pad", true), PadKind.XBOX_360, "X-input pads");
        eq(PadKind.of(0x045e, 0x02fd, "Xbox Wireless Controller", true), PadKind.XBOX_ONE, "Xbox One");
        eq(PadKind.of(0x054c, 0x0ce6, "DualSense Wireless Controller", true), PadKind.PS5, "DualSense");
        eq(PadKind.of(0x054c, 0x09cc, "Wireless Controller", true), PadKind.PS4, "DualShock 4");
        eq(PadKind.of(0x057e, 0x2009, "Pro Controller", true), PadKind.SWITCH_PRO, "Pro Controller");
        eq(PadKind.of(0x057e, 0x2006, "Joy-Con (L)", true), PadKind.JOYCON, "Joy-Con");
        eq(PadKind.of(0x2dc8, 0x6006, "8BitDo Pro 2", true), PadKind.SWITCH_PRO, "8BitDo");
        eq(PadKind.of(0x28de, 0x1205, "Steam Deck", true), PadKind.STEAM_DECK, "Steam Deck");
        eq(PadKind.of(0x1234, 0x5678, "Xbox Controller clone", true), PadKind.XBOX_ONE, "by name");
        eq(PadKind.of(0x1234, 0x5678, "GameSir G8", true), PadKind.GENERIC, "unknown");
        eq(PadKind.of(0x045e, 0x028e, "Xbox Wireless Controller", false), PadKind.HANDHELD, "built in");
        eq(PadKind.of(0x2020, 0x0111, "Odin Controller", true), PadKind.HANDHELD, "the AYN Thor's own controls say they are external");
        // AYN's key mapping service sends every controller on as 2020:0111 with its name (seen on the Thor, 2026-12-05)
        eq(PadKind.of(0x2020, 0x0111, "Xbox Wireless Controller", true), PadKind.XBOX_ONE, "an Xbox controller sent on by AYN's service");
        eq(PadKind.of(0x2020, 0x0111, "DualSense Wireless Controller", true), PadKind.PS5, "a DualSense sent on");
        eq(PadKind.of(0x2020, 0x0111, "Nintendo Switch Pro Controller", true), PadKind.SWITCH_PRO, "a Pro Controller sent on");
        eq(PadKind.of(0x2020, 0x0111, "Wireless Controller", true), PadKind.GENERIC, "a controller with a plain name sent on: a controller, not the handheld");
        eq(PadKind.aynOwn("Odin Controller") && !PadKind.aynOwn("Xbox Wireless Controller") && !PadKind.aynOwn(null), true, "AYN's own by name");
        // A model's own setup
        eq(PadSetup.key(0x2dc8, 0x6006, " 8BitDo Pro 2 "), "2dc8:6006:8BitDo Pro 2", "model key: vendor, product and name");
        eq(PadSetup.layoutOf(PadKind.PS5), PadSetup.PLAYSTATION, "PlayStation layout");
        eq(PadSetup.layoutOf(PadKind.SWITCH_PRO), PadSetup.NINTENDO, "Nintendo layout");
        eq(PadSetup.layoutOf(PadKind.GENERIC), PadSetup.XBOX, "Android's names are Xbox positions");
        String[] pos = {"BUTTON_Y", "BUTTON_B", "BUTTON_A", "BUTTON_X"};   // an Xbox pad: top Y, right B, bottom A, left X
        eq(PadSetup.faceMap(pos, PadSetup.XBOX, true), "BUTTON_Y=Y,BUTTON_B=B,BUTTON_A=A,BUTTON_X=X", "Xbox by label");
        eq(PadSetup.faceMap(pos, PadSetup.XBOX, false), "BUTTON_Y=X,BUTTON_B=A,BUTTON_A=B,BUTTON_X=Y", "Xbox by position, as on a Switch");
        String[] nin = {"BUTTON_Y", "BUTTON_B", "BUTTON_A", "BUTTON_X"};   // a Nintendo pad Android reports by position: the same keys, other labels
        eq(PadSetup.faceMap(nin, PadSetup.NINTENDO, true), "BUTTON_Y=X,BUTTON_B=A,BUTTON_A=B,BUTTON_X=Y", "Nintendo: labels are positions");
        eq(PadSetup.layoutFromA(PadSetup.BOTTOM), PadSetup.XBOX, "A at the bottom");
        eq(PadSetup.layoutFromA(PadSetup.RIGHT), PadSetup.NINTENDO, "A on the right");
        PadSetup ps = new PadSetup(); ps.layout = PadSetup.NINTENDO; ps.dzLeft = 0.08f; ps.rangeRight = 0.9f; ps.rumble = 3; ps.setUp = true; ps.map = "BUTTON_A=B,BUTTON_B=A";
        PadSetup back = PadSetup.decode(ps.encode());
        eq(back.encode(), ps.encode(), "round trip");
        eq(back.map, "BUTTON_A=B,BUTTON_B=A", "map kept");
        eq(PadSetup.decode("garbage").rumble, 2, "defaults for a broken entry");
        eq(PadSetup.decode("v1;2;1;5;-3;9;0.1;7;1;").dzLeft, 0.9f, "dead zone at most 0.9");
        eq(PadSetup.decode("v1;2;1;5;-3;9;0.1;7;1;").rangeRight, 0.5f, "range at least 0.5");
        eq(PadSetup.decode("v1;2;1;5;-3;9;0.1;7;1;").rumble, 3, "rumble at most strong");
        eq(PadSetup.percent(-1), "10 %", "default dead zone");
        // The set-up: an Xbox-layout pad Android reports by position
        SetupSteps w = new SetupSteps();
        eq(w.count(), 19, "19 steps");
        eq(w.step().part, "south", "first the bottom button");
        eq(w.take("AXIS_X+"), "Press a button, not a stick.", "a stick on a button step");
        eq(w.take("BUTTON_A"), null, "bottom"); eq(w.take("BUTTON_B"), null, "right"); eq(w.take("BUTTON_X"), null, "left");
        eq(w.take("BUTTON_X"), "That one is already set. Press another, or Skip.", "the same button twice");
        eq(w.take("BUTTON_Y"), null, "top");
        eq(w.prompt(), "Press the button with the letter A", "layout step");
        eq(w.take("BUTTON_L1"), "Press one of the four buttons on the right.", "not a face button");
        eq(w.take("BUTTON_A"), null, "A is the bottom one");
        eq(w.layout(), PadSetup.XBOX, "Xbox layout found");
        eq(w.prompt(), "Press LB, the left shoulder button", "the controller's own words");
        for (String k : new String[] {"BUTTON_L1", "BUTTON_R1", "BUTTON_L2", "BUTTON_R2"}) eq(w.take(k), null, k);
        eq(w.take("BUTTON_THUMBL"), "Move the stick, not a button.", "a button on a stick step");
        for (String k : new String[] {"AXIS_X+", "AXIS_Y+", "AXIS_Z+", "AXIS_RZ+"}) eq(w.take(k), null, k);
        eq(w.take("BUTTON_THUMBL"), null, "LS"); w.skip();
        eq(w.take("BUTTON_99"), "Peanuts cannot use this button yet. Skip it.", "a key the host cannot map");
        eq(w.take("DPAD_UP"), null, "up"); eq(w.take("DPAD_RIGHT"), null, "right"); eq(w.take("BUTTON_START"), null, "+"); eq(w.take("BUTTON_SELECT"), null, "-");
        eq(w.done(), true, "done");
        eq(w.found(), 18, "one skipped");
        eq(w.map(true), "BUTTON_Y=Y,BUTTON_B=B,BUTTON_A=A,BUTTON_X=X,BUTTON_L1=L,BUTTON_R1=R,BUTTON_L2=ZL,BUTTON_R2=ZR,BUTTON_THUMBL=LS,DPAD_UP=UP,DPAD_RIGHT=RIGHT,BUTTON_START=PLUS,BUTTON_SELECT=MINUS", "map by label");
        eq(w.map(false).startsWith("BUTTON_Y=X,BUTTON_B=A,BUTTON_A=B,BUTTON_X=Y,"), true, "map by position");
        eq(w.parts().startsWith("BUTTON_A=south,BUTTON_B=east,BUTTON_X=west,BUTTON_Y=north,BUTTON_L1=l"), true, "parts");
        // A Nintendo pad: A on the right; back undoes the layout
        SetupSteps n = new SetupSteps();
        for (String k : new String[] {"BUTTON_A", "BUTTON_B", "BUTTON_X", "BUTTON_Y"}) n.take(k);
        eq(n.take("BUTTON_B"), null, "A is the right one"); eq(n.layout(), PadSetup.NINTENDO, "Nintendo layout");
        n.back(); eq(n.layout(), PadSetup.UNKNOWN, "back undoes it");
        n.symbols(); eq(n.layout(), PadSetup.PLAYSTATION, "symbols");
        eq(n.prompt(), "Press L1, the left shoulder button", "PlayStation words");
        System.out.println("ok");
    }
}
