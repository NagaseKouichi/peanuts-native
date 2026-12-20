package dev.peanuts.controllers;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * The Players window's state (a game's controller applet, the host's nxhost_ctrl_state through Native.ctrlState) and its words. Plain Java, so
 * ControllersJvmTest checks it on the JVM. The host's text: "open\tmin\tmax\tsingle\tcanEnd\ttouch\tagain", then one line per player the game asks for,
 * "player\tdevice\tname\tcolour\ttext" (device -1: nobody yet, -2: the on-screen controls; colour "-" or RRGGBBAA; text the game's own, may be empty).
 */
public final class JoinState {
    public static final int NOBODY = -1, ON_SCREEN = -2;

    /** One player's place in the window */
    public static final class Slot {
        public final int player, device, colour;   // player from 1; colour 0: the game gives none, else opaque ARGB
        public final String name, text;

        Slot(int player, int device, String name, int colour, String text) {
            this.player = player; this.device = device; this.name = name; this.colour = colour; this.text = text;
        }

        public boolean joined() { return device != NOBODY; }
        public boolean onScreen() { return device == ON_SCREEN; }
    }

    public final int min, max;
    public final boolean canEnd, touchFree;   // touchFree: player 1 is open or held by the taken-over players, and the on-screen controls may take it
    public final boolean again;   // the game asked again in handheld mode right after two or more joined (the host's seventh field)
    public final List<Slot> slots;

    private JoinState(int min, int max, boolean canEnd, boolean touchFree, boolean again, List<Slot> slots) {
        this.min = min; this.max = max; this.canEnd = canEnd; this.touchFree = touchFree; this.again = again; this.slots = Collections.unmodifiableList(slots);
    }

    /** The host's text; null while the window is closed (or the text cannot be read) */
    public static JoinState parse(String s) {
        if (s == null) return null;
        String[] lines = s.split("\n");
        String[] h = lines[0].split("\t", -1);
        if (!h[0].equals("open") || h.length < 6) return null;
        List<Slot> slots = new ArrayList<>();
        for (int i = 1; i < lines.length; i++) {
            String[] f = lines[i].split("\t", -1);
            if (f.length < 5) continue;
            slots.add(new Slot(num(f[0], i), num(f[1], NOBODY), f[2], colour(f[3]), f[4].trim()));
        }
        return new JoinState(num(h[1], 0), Math.max(1, num(h[2], 1)), num(h[4], 0) != 0, num(h[5], 0) != 0, h.length > 6 && num(h[6], 0) != 0, slots);
    }

    /** How the last window ended, from the host's text once it closed ("closed\t<1 OK, -1 canceled, 0 none>\t<players>\t<1: the on-screen controls are player 1>"):
     *  {result, players, touch}; null while it is open or the text says nothing */
    public static int[] ended(String s) {
        if (s == null) return null;
        String[] f = s.trim().split("\t", -1);
        return f.length < 4 || !f[0].equals("closed") ? null : new int[] {num(f[1], 0), num(f[2], 0), num(f[3], 0)};
    }

    public int joined() { int n = 0; for (Slot s : slots) if (s.joined()) n++; return n; }

    /** Under the title: what the game asks for */
    public String wants(String game) {
        String g = game == null || game.trim().isEmpty() || game.equals("null") ? "This game" : game.trim();
        if (max == 1) return g + " wants 1 player";
        if (min == max) return g + " wants " + max + " players";
        if (min <= 1) return g + " wants up to " + max + " players";
        return g + " wants " + min + " to " + max + " players";
    }

    /** What is still missing before Continue, null when enough have joined */
    public String missing() {
        int need = Math.max(min, 1) - joined();
        return need <= 0 ? null : need == 1 ? "1 more player needed" : need + " more players needed";
    }

    /** The line under the cards */
    public String how() {
        return max == 1 ? "Press L and R together on the controller you want to play with." : "Each player presses L and R together.";
    }

    public static String status(Slot s) { return s.joined() ? "Ready" : "Press L + R"; }

    /** An open place's tag: the game needs it or not; null for a joined one */
    public String tag(int i) {
        if (i < 0 || i >= slots.size() || slots.get(i).joined()) return null;
        return i < min ? "Needed" : "Optional";
    }

    /** A player's lights, as on the console's controllers: four, from the left (players 1 to 8) */
    public static boolean[] lights(int player) {
        String[] p = {"1000", "1100", "1110", "1111", "1001", "1010", "1011", "0110"};
        String l = player >= 1 && player <= 8 ? p[player - 1] : "0000";
        boolean[] b = new boolean[4];
        for (int i = 0; i < 4; i++) b[i] = l.charAt(i) == '1';
        return b;
    }

    private static int num(String s, int def) { try { return Integer.parseInt(s.trim()); } catch (NumberFormatException e) { return def; } }

    private static int colour(String s) {
        if (s == null || s.length() != 8) return 0;
        try { return (int) (0xFF000000L | (Long.parseLong(s, 16) >>> 8)); } catch (NumberFormatException e) { return 0; }
    }
}
