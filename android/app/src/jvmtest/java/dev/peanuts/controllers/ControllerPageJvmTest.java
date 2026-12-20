package dev.peanuts.controllers;

import java.util.Map;

/** The Controllers page's plain parts on the JVM: layouts, where the face buttons sit, the Buttons list's swaps, the set-up's steps (no argument; prints "ok" or throws) */
public final class ControllerPageJvmTest {
    private static void eq(Object got, Object want, String what) {
        if (got == null ? want != null : !got.equals(want)) throw new AssertionError(what + ": got " + got + ", want " + want);
    }

    private static final String PEANUTS = "BUTTON_A=A,BUTTON_B=B,BUTTON_X=X,BUTTON_Y=Y";   // the app's own default Button mapping: the face buttons by letter

    public static void main(String[] args) {
        // The Thor's own controls: Nintendo's letters, sent by letter (its A on the right is BUTTON_A)
        eq(PadSetup.layoutOf(PadKind.HANDHELD, true), PadSetup.NINTENDO, "the Thor: X on top, A on the right");
        eq(PadSetup.layoutOf(PadKind.HANDHELD, false), PadSetup.XBOX, "another handheld: Android's names");
        eq(PadSetup.layoutOf(PadKind.HANDHELD), PadSetup.XBOX, "no Thor");
        Map<String, String> thor = PadSetup.parts("thor", "");
        eq(thor.get("BUTTON_A"), "east", "the Thor's A on the right"); eq(thor.get("BUTTON_X"), "north", "its X on top");
        eq(thor.get("BUTTON_B"), "south", "its B at the bottom"); eq(thor.get("BUTTON_L1"), "l", "the rest by Android's places");
        Map<String, String> pad = PadSetup.parts("xbox", "");
        eq(pad.get("BUTTON_A"), "south", "Android's positions"); eq(pad.get("BUTTON_X"), "west", "X on the left");
        eq(PadSetup.parts("pro", "BUTTON_A=east,BUTTON_B=south").get("BUTTON_A"), "east", "what the set-up found wins");
        eq(PadSetup.parts("pro", 0x057e, 0x2009, "").get("BUTTON_A"), "east", "a Switch Pro sends by letter (Android's key layout for it)");
        eq(PadSetup.parts("pro", 0x2dc8, 0x6006, "").get("BUTTON_A"), "south", "another Nintendo-style pad: Android's positions until set up");

        // AYN's mapping service re-sends the Thor's first external pad under AYN's IDs, with the pad's own name: by the name then, not the Thor's controls
        eq(PadKind.of(0x2020, 0x0111, "Odin Controller", true), PadKind.HANDHELD, "the Thor's own controls");
        eq(PadKind.of(0x2020, 0x0111, "Xbox Wireless Controller", true), PadKind.XBOX_ONE, "a re-sent Xbox pad is an Xbox pad");
        eq(PadKind.of(0x2020, 0x0111, "Nintendo Switch Pro Controller", true), PadKind.SWITCH_PRO, "a re-sent Switch Pro");
        eq(PadSetup.layoutOf(PadKind.of(0x2020, 0x0111, "Xbox Wireless Controller", true), true), PadSetup.XBOX, "its own layout on the Thor");
        eq(PadSetup.parts("pro", 0x2020, 0x0111, "").get("BUTTON_A"), "east", "a re-sent Pro sends by letter (its A as BTN_SOUTH, BUTTON_A): A on the right");
        eq(PadSetup.parts("xbox", 0x2020, 0x0111, "").get("BUTTON_A"), "south", "a re-sent Xbox pad: by letter is Android's positions");
        eq(PadSetup.key(0x2020, 0x0111, "Xbox Wireless Controller"), PadSetup.sentKey("Xbox Wireless Controller"), "re-sent: by its name, where the direct one keeps a copy (PadPrefs)");
        eq(PadSetup.key(0x057e, 0x2009, "Pro Controller").equals(PadSetup.key(0x0f0d, 0x00c1, "Pro Controller")), false, "a genuine Switch Pro and a clone of the same name: two setups");
        eq(PadSetup.key(0x057e, 0x2009, " Pro Controller "), "057e:2009:Pro Controller", "vendor, product and name");
        eq(PadSetup.oldKey(0x057e, 0x2009, "Pro Controller"), "Pro Controller", "the old key, still read");
        eq(PadSetup.key(0x2020, 0x0111, "Odin Controller"), "2020:0111:Odin Controller", "the Thor's own controls are no re-sent pad");
        eq(PadSetup.key(0x0079, 0x0006, "  "), "0079:0006", "a pad without a name: its IDs");

        // The Buttons list: the host's default by position, the app's map over it, the controller's own over both
        Map<String, String> eff = PadSetup.effective(PEANUTS, "");
        eq(PadSetup.sourceOf(eff, "A"), "BUTTON_A", "A by letter"); eq(PadSetup.sourceOf(eff, "ZL"), "BUTTON_L2", "ZL on the left trigger");
        eq(PadSetup.sourceOf(PadSetup.effective("", ""), "A"), "BUTTON_B", "no map: by position, Android's right one is the Switch's A");
        eq(PadSetup.effective(PEANUTS, "BUTTON_C=PLUS").get("BUTTON_C"), "PLUS", "a key with nothing by default");
        String own = PadSetup.change(PEANUTS, "", "ZL", "BUTTON_L1");
        eq(own, "BUTTON_L1=ZL,BUTTON_L2=L", "ZL on L1: L2 takes L1's L");
        eq(PadSetup.change(PEANUTS, own, "ZL", "BUTTON_L2"), "", "and back: nothing of its own");
        eq(PadSetup.change(PEANUTS, "", "A", "BUTTON_A"), "", "the button it has: no change");
        eq(PadSetup.change(PEANUTS, "", "A", "BUTTON_MODE"), "", "a key no map can name");
        eq(PadSetup.swapFaces(PEANUTS, ""), "BUTTON_A=B,BUTTON_B=A,BUTTON_X=Y,BUTTON_Y=X", "A is the right one, like a Switch");
        eq(PadSetup.swapFaces(PEANUTS, PadSetup.swapFaces(PEANUTS, "")), "", "and back to the letters");
        eq(PadSetup.swapFaces(PEANUTS, "BUTTON_L1=ZL,BUTTON_L2=L"), "BUTTON_A=B,BUTTON_B=A,BUTTON_X=Y,BUTTON_Y=X,BUTTON_L1=ZL,BUTTON_L2=L", "the rest stays");
        eq(PadSetup.partName("east", PadSetup.NINTENDO, "pro"), "A", "Nintendo's right one");
        eq(PadSetup.partName("south", PadSetup.XBOX, "xbox"), "A", "Xbox's bottom one");
        eq(PadSetup.partName("south", PadSetup.PLAYSTATION, "ps"), "Cross", "PlayStation's bottom one");
        eq(PadSetup.partName("zl", PadSetup.NINTENDO, "thor"), "L2", "the Thor's own names");
        eq(PadSetup.partName("west", PadSetup.UNKNOWN, "generic"), "Left button", "no letters known");
        eq(PadSetup.switchName("MINUS"), "−", "minus sign");

        // The set-up on the Thor: by position, then "press A" on the right finds Nintendo; the map and the places it keeps
        SetupSteps t = new SetupSteps();
        eq(t.group(), 0, "face buttons first");
        for (String k : new String[] {"BUTTON_B", "BUTTON_A", "BUTTON_Y", "BUTTON_X"}) eq(t.take(k), null, k);   // bottom, right, left, top
        eq(t.group(), 1, "then the layout"); eq(t.doneIn(0), 4, "four behind");
        eq(t.take("BUTTON_A"), null, "A on the right"); eq(t.layout(), PadSetup.NINTENDO, "Nintendo");
        eq(t.groupName(2), "L, R, ZL, ZR", "Nintendo's words");
        t.thor = true; eq(t.prompt(), "Press L1, the left shoulder button", "the Thor's own words"); eq(t.groupName(2), "L1, R1, L2, R2", "in the list too"); t.thor = false;
        eq(t.map(true), "BUTTON_X=X,BUTTON_A=A,BUTTON_B=B,BUTTON_Y=Y", "the face buttons as they are labelled");
        eq(t.parts(), "BUTTON_B=south,BUTTON_A=east,BUTTON_Y=west,BUTTON_X=north", "where each sits");
        for (String k : new String[] {"BUTTON_L1", "BUTTON_R1", "BUTTON_L2", "BUTTON_R2"}) t.take(k);
        eq(t.step().part, "ls-right", "the drawing lights the arrow");
        eq(t.take("AXIS_Z+"), "That is the right stick. Move the left one.", "the other stick");
        eq(t.take("AXIS_Y+"), "Push it to the right.", "down, not right");
        eq(t.take("AXIS_X+"), null, "right"); eq(t.step().part, "ls-down", "then down");
        eq(t.take("AXIS_Y-"), null, "either way along the axis"); eq(t.step().part, "rs-right", "the right stick");
        eq(t.take("AXIS_X+"), "That is the left stick. Move the right one.", "the other stick again");
        eq(t.take("AXIS_RX+"), null, "a generic pad's right stick"); eq(t.take("AXIS_RZ+"), null, "down on Z / RZ");
        eq(t.group(), 5, "stick presses");
        t.skip(); t.skip();
        for (String k : new String[] {"DPAD_UP", "DPAD_RIGHT", "BUTTON_START", "BUTTON_SELECT"}) t.take(k);
        eq(t.done(), true, "done");
        eq(t.buttons(), 14, "14 buttons looked for");
        eq(t.buttonsFound(), 12, "two stick presses skipped");
        eq(t.foundIn(9, 13), 4, "both sticks");
        // What the set-up keeps: only what differs from the app's default mapping, so Settings' mapping, a game's own and a profile's face map still apply
        String found = t.map(true);
        eq(PadSetup.afterSetup(PEANUTS, PEANUTS, "", null, found), "", "the Thor's own controls press what the app's mapping says: nothing of their own");
        String swappedAB = "BUTTON_A=B,BUTTON_B=A,BUTTON_X=X,BUTTON_Y=Y";   // Settings: A and B swapped by the player
        eq(PadSetup.afterSetup(swappedAB, PEANUTS, "", null, found), "", "the Thor under a Settings swap: nothing of its own, the swap applies");
        eq(PadSetup.setupMap(t.parts(), PadSetup.NINTENDO, true), "BUTTON_X=X,BUTTON_A=A,BUTTON_B=B,BUTTON_Y=Y,BUTTON_L1=L,BUTTON_R1=R,BUTTON_L2=ZL,BUTTON_R2=ZR,DPAD_UP=UP,DPAD_RIGHT=RIGHT,BUTTON_START=PLUS,BUTTON_SELECT=MINUS", "the set-up's map again from the parts it kept");
        eq(PadSetup.effective(PEANUTS, PadSetup.setupMap(t.parts(), PadSetup.NINTENDO, true)), PadSetup.effective(PEANUTS, found), "the same map");
        String moved = PadSetup.change(PEANUTS, "", "ZL", "BUTTON_L1");   // then ZL moved to L1 in the Buttons list
        eq(PadSetup.afterSetup(PEANUTS, PEANUTS, moved, PadSetup.setupMap(t.parts(), PadSetup.NINTENDO, true), found), moved, "the set-up run again keeps the move");
        eq(PadSetup.afterSetup(PEANUTS, PEANUTS, "BUTTON_C=PLUS", null, found), "BUTTON_C=PLUS", "a key the set-up did not find keeps its button");
        eq(PadSetup.afterSetup(PEANUTS, PEANUTS, "BUTTON_A=B,BUTTON_B=A", null, found), "", "before any set-up the face buttons are the set-up's to find");
        String xbox = "BUTTON_Y=Y,BUTTON_B=B,BUTTON_A=A,BUTTON_X=X,BUTTON_L1=L";
        eq(PadSetup.afterSetup("", PEANUTS, "", null, xbox), "", "an Xbox pad by label under Settings by position: the app's default, nothing of its own");
        String right = "BUTTON_Y=X,BUTTON_B=A,BUTTON_A=B,BUTTON_X=Y,BUTTON_L1=L";   // the player chose "A is the right one, like a Switch"
        eq(PadSetup.afterSetup(PEANUTS, PEANUTS, "", null, right), "BUTTON_A=B,BUTTON_B=A,BUTTON_X=Y,BUTTON_Y=X", "that choice is its own");
        eq(PadSetup.afterSetup("", PEANUTS, "", null, right), "BUTTON_A=B,BUTTON_B=A,BUTTON_X=Y,BUTTON_Y=X", "also under Settings by position");
        String swapped = PadSetup.swapFaces(PEANUTS, PadSetup.afterSetup(PEANUTS, PEANUTS, "", null, xbox));   // a face swap in the list, then the set-up again
        eq(PadSetup.afterSetup(PEANUTS, PEANUTS, swapped, xbox, xbox), swapped, "a face swap made in the list stays");
        // "Press A" skipped: the layout the controller had builds the face buttons, as setupMap does later, so the same set-up again gives the same map
        SetupSteps sk = new SetupSteps();
        for (String key : new String[] {"BUTTON_A", "BUTTON_B", "BUTTON_X", "BUTTON_Y"}) sk.take(key);
        sk.skip();
        eq(sk.layout(), PadSetup.UNKNOWN, "no layout found");
        eq(PadSetup.effective(PEANUTS, sk.map(true, PadSetup.XBOX)), PadSetup.effective(PEANUTS, PadSetup.setupMap(sk.parts(), PadSetup.XBOX, true)), "the kept layout, by label");
        eq(PadSetup.afterSetup(PEANUTS, PEANUTS, "", PadSetup.setupMap(sk.parts(), PadSetup.XBOX, true), sk.map(true, PadSetup.XBOX)), "", "run again: nothing flips");

        // An Xbox-layout pad: A at the bottom, the controller's words for the shoulders
        SetupSteps x = new SetupSteps();
        for (String k : new String[] {"BUTTON_A", "BUTTON_B", "BUTTON_X", "BUTTON_Y"}) x.take(k);
        x.take("BUTTON_A");
        eq(x.groupName(2), "LB, RB, LT, RT", "Xbox's words");
        x.thor = true; eq(x.prompt(), "Press LB, the left shoulder button", "the Thor's names only on its own Nintendo layout"); x.thor = false;
        eq(x.map(true).startsWith("BUTTON_Y=Y,BUTTON_B=B,BUTTON_A=A,BUTTON_X=X"), true, "by label");
        System.out.println("ok");
    }
}
