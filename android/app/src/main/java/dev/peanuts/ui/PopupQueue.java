package dev.peanuts.ui;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.function.Predicate;
import java.util.function.ToDoubleFunction;

/**
 * The pop-ups' queue ({@link Popups} shows them): up to four on screen (Settings › App › Pop-ups at once can make it two or one), the newest nearest the
 * screen's edge, up to 32 waiting, a 33rd left out. One comes in or one goes at a time, and only while nothing moves, so every move plays out (MOVE_MS).
 * Each stays its time plus the time of its two moves. A pop-up with a key takes the place of the one with the same key, on screen or waiting: its text,
 * and its time starts again. A held pop-up stays until {@link #end} or until a timed one with its key takes its place, and goes by itself after HOLD_MS
 * at the latest. Only small pop-ups stack (one line): a big one (two lines) shows alone, it comes in over the ones on screen and the next one comes in
 * over it; a held one it covered comes back once the screen is free. Plain Java, no Android: peanuts/tests/test_popups.py runs PopupQueueJvmTest on it.
 */
public final class PopupQueue {
    public static final int MOVE_MS = 330, ON_SCREEN = 4, WAITING = 32, HOLD_MS = 60_000;

    public enum Kind { INFO, SUCCESS, WARNING }

    public static final class Item {
        public Kind kind;
        public String text, line;   // line: the quieter second line under the text, null for none
        public final String key;
        long ms, until;   // its time on screen; when it is up, once it came in
        boolean leaving, held, back;   // back: a held one that was covered, it comes back once the screen is free
        Item(Kind kind, String text, String line, String key, long ms, boolean held) {
            this.kind = kind; this.text = text; this.line = line; this.key = key; this.ms = ms; this.held = held;
        }
        public boolean leaving() { return leaving; }
        /** It stays until it is ended (its time is HOLD_MS) */
        public boolean held() { return held; }
        void set(Kind kind, String text, String line, long ms, boolean held) {
            this.kind = kind; this.text = text; this.line = line; this.ms = ms; this.held = held; back = false;
        }
    }

    /** A move: a pop-up comes in (in) or goes; covers: the ones on screen it comes in over, they go under it at once */
    public static final class Step {
        public final Item item;
        public final boolean in;
        public final List<Item> covers;
        Step(Item item, boolean in, List<Item> covers) { this.item = item; this.in = in; this.covers = covers; }
    }

    private final List<Item> shown = new ArrayList<>();   // oldest first
    private final ArrayDeque<Item> waiting = new ArrayDeque<>();
    private boolean moving;

    /**
     * A new pop-up for ms on screen. Returns the pop-up on screen whose text it took (same key: the caller shows the new text, its time starts again);
     * null when it waits, took a waiting one's place, or was left out (32 waiting)
     */
    public Item push(Kind kind, String text, String key, long ms, long now) { return push(kind, text, null, key, ms, false, now); }

    /** The same with a second line (null for none); held: it stays until {@link #end}, HOLD_MS at the most (ms is not used) */
    public Item push(Kind kind, String text, String line, String key, long ms, boolean held, long now) {
        if (held) ms = HOLD_MS;
        if (key != null) {
            for (Item i : shown) if (!i.leaving && key.equals(i.key)) { i.set(kind, text, line, ms, held); i.until = now + ms + 2L * MOVE_MS; return i; }
            for (Item i : waiting) if (key.equals(i.key)) { i.set(kind, text, line, ms, held); return null; }
        }
        if (waiting.size() < WAITING) waiting.add(new Item(kind, text, line, key, ms, held));
        return null;
    }

    /** The pop-up with this key goes: on screen its time is up now, waiting it does not come. Whether there was one */
    public boolean end(String key, long now) {
        for (Item i : shown) if (!i.leaving && key.equals(i.key)) { i.held = false; i.until = now; return true; }
        for (Item i : waiting) if (key.equals(i.key)) { waiting.remove(i); return true; }
        return false;
    }

    /** The next move, a pop-up with a second line counting as big */
    public Step next(long now, int max) { return next(now, max, i -> i.line != null); }

    /**
     * The next move, null for none: while nothing moves, a waiting one comes in when there is room for it (max on screen), over the ones on screen when
     * it or one of them is big; a big one among others (a key gave it two lines) has the others go; else the first one whose time is up goes. Then
     * nothing else moves until {@link #still}
     */
    public Step next(long now, int max, Predicate<Item> big) {
        if (moving) return null;
        List<Item> on = new ArrayList<>();
        for (Item i : shown) if (!i.leaving) on.add(i);
        for (Item i : waiting) {
            if (i.back && !on.isEmpty()) continue;
            if (on.size() >= max) break;
            boolean alone = big.test(i);
            for (Item o : on) alone |= big.test(o);
            waiting.remove(i);
            List<Item> covers = alone ? on : Collections.<Item>emptyList();
            for (Item o : covers) {
                o.leaving = true;
                if (o.held && waiting.size() < WAITING) {   // what is left of its minute, once the screen is free
                    Item b = new Item(o.kind, o.text, o.line, o.key, Math.max(0, o.until - now - 2L * MOVE_MS), true);
                    b.back = true;
                    waiting.addFirst(b);
                }
            }
            i.until = now + i.ms + 2L * MOVE_MS;
            shown.add(i);
            moving = true;
            return new Step(i, true, covers);
        }
        Item lone = null;
        for (Item i : on) if (big.test(i)) lone = i;
        if (lone != null && on.size() > 1)
            for (Item i : on) if (i != lone) { i.leaving = true; moving = true; return new Step(i, false, Collections.emptyList()); }
        for (Item i : shown) if (!i.leaving && now >= i.until) { i.leaving = true; moving = true; return new Step(i, false, Collections.emptyList()); }
        return null;
    }

    /** A pop-up that went is off the screen: the others close up */
    public void gone(Item i) { shown.remove(i); }

    /** The moves ended */
    public void still() { moving = false; }

    public boolean moving() { return moving; }

    /** When the next one's time is up, Long.MAX_VALUE when none is on screen */
    public long wake() {
        long w = Long.MAX_VALUE;
        for (Item i : shown) if (!i.leaving) w = Math.min(w, i.until);
        return w;
    }

    /** The pop-ups on screen, oldest first (one going among them) */
    public List<Item> shown() { return new ArrayList<>(shown); }

    public int waiting() { return waiting.size(); }

    public boolean idle() { return shown.isEmpty() && waiting.isEmpty(); }

    /**
     * How far a pop-up on screen sits from the first place at the edge: the heights of the newer ones (height: a pop-up's height) and gap between each.
     * One going keeps its place, and the others do not count it
     */
    public float offset(Item it, ToDoubleFunction<Item> height, float gap) {
        float y = 0;
        for (int k = shown.size() - 1; k >= 0; k--) {
            Item i = shown.get(k);
            if (i == it) return y;
            if (!i.leaving) y += (float) height.applyAsDouble(i) + gap;
        }
        return y;
    }

    /** How many samples Settings › App › Pop-ups plays: one when pop-ups come one at a time, else as many as come at once (at most kinds) and one more that waits its turn */
    public static int samples(int atOnce, int kinds) { return atOnce <= 1 ? 1 : Math.min(atOnce, kinds) + 1; }

    /**
     * The text on two lines when it is wider than room (width: a text's width): it breaks at the last space that leaves the first line at most three
     * quarters of the text's width, so the second line is never a stub. Text with no space stays as it is (the view breaks it)
     */
    public static String wrap(String text, float room, ToDoubleFunction<String> width) {
        double all = width.applyAsDouble(text);
        if (all <= room) return text;
        double most = Math.min(room, all * 0.75);
        int at = -1;
        for (int s = text.indexOf(' '); s > 0; s = text.indexOf(' ', s + 1)) {
            if (at >= 0 && width.applyAsDouble(text.substring(0, s)) > most) break;
            at = s;
        }
        return at < 0 ? text : text.substring(0, at) + "\n" + text.substring(at + 1);
    }
}
