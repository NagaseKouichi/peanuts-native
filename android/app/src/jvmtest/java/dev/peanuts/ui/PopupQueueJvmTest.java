// PEANUTS: PopupQueue on the JVM (peanuts/tests/test_popups.py); prints "ok" or throws
package dev.peanuts.ui;

import dev.peanuts.ui.PopupQueue.Item;
import dev.peanuts.ui.PopupQueue.Kind;
import dev.peanuts.ui.PopupQueue.Step;

public final class PopupQueueJvmTest {
    private static void eq(Object want, Object got) {
        if (!String.valueOf(want).equals(String.valueOf(got))) throw new AssertionError("\nwant: " + want + "\n got: " + got);
    }

    private static void yes(boolean b, String what) { if (!b) throw new AssertionError(what); }

    private static final int M = PopupQueue.MOVE_MS;

    public static void main(String[] a) {
        // one pop-up: it comes in, nothing else moves until the move ended, and it goes after its time and its two moves
        PopupQueue q = new PopupQueue();
        eq(null, q.push(Kind.INFO, "Second screen hidden", "screen", 3000, 0));
        Step s = q.next(0, 4);
        yes(s != null && s.in && s.item.text.equals("Second screen hidden"), "it comes in");
        eq(null, q.next(0, 4));
        q.still();
        eq(3000 + 2 * M, q.wake());
        eq(null, q.next(3000 + 2 * M - 1, 4));
        s = q.next(3000 + 2 * M, 4);
        yes(s != null && !s.in && s.item.leaving(), "its time is up: it goes");
        eq(Long.MAX_VALUE, q.wake());
        eq(1, q.shown().size());   // still on screen while it goes
        q.gone(s.item);
        q.still();
        yes(q.idle(), "nothing left");

        // the same key on screen takes its place: new text, its time starts again, nothing more comes in
        q = new PopupQueue();
        q.push(Kind.INFO, "Second screen hidden", "screen", 3000, 0);
        q.next(0, 4);
        q.still();
        Item same = q.push(Kind.INFO, "Second screen back", "screen", 3000, 2000);
        yes(same != null && same.text.equals("Second screen back"), "the one on screen shows the new text");
        eq(2000 + 3000 + 2 * M, q.wake());
        eq(0, q.waiting());
        eq(null, q.next(4000, 4));
        // a key waiting takes the waiting one's place
        q.push(Kind.INFO, "amiibo set: Mario", "amiibo", 3000, 4000);
        eq(null, q.push(Kind.SUCCESS, "amiibo set: Link", "amiibo", 3000, 4000));
        eq(1, q.waiting());
        s = q.next(4000, 4);
        eq("amiibo set: Link", s.item.text);
        eq(Kind.SUCCESS, s.item.kind);
        q.still();
        // no key: each its own
        q.push(Kind.INFO, "Mia joined", null, 3000, 4000);
        q.push(Kind.INFO, "Mia joined", null, 3000, 4000);
        eq(2, q.waiting());

        // up to four on screen, one at a time; a fifth waits until one went
        q = new PopupQueue();
        for (int i = 1; i <= 5; i++) q.push(Kind.INFO, "n" + i, null, 3000, 0);
        long t = 0;
        for (int i = 1; i <= 4; i++) {
            s = q.next(t, PopupQueue.ON_SCREEN);
            eq("n" + i, s.item.text);
            t += M;
            q.still();
        }
        eq(null, q.next(t, PopupQueue.ON_SCREEN));
        eq(1, q.waiting());
        s = q.next(3000 + 2 * M, PopupQueue.ON_SCREEN);
        eq("n1", s.item.text);   // the oldest goes first
        yes(!s.in, "it goes");
        eq(null, q.next(3000 + 2 * M, PopupQueue.ON_SCREEN));   // while it goes, nothing comes in
        q.gone(s.item);
        q.still();
        s = q.next(3000 + 3 * M, PopupQueue.ON_SCREEN);
        yes(s.in && s.item.text.equals("n5"), "then the fifth comes in");
        q.still();

        // One at a time (the setting): the second waits for the first to go
        q = new PopupQueue();
        q.push(Kind.INFO, "a", null, 2000, 0);
        q.push(Kind.INFO, "b", null, 2000, 0);
        q.next(0, 1);
        q.still();
        eq(null, q.next(100, 1));
        s = q.next(2000 + 2 * M, 1);
        yes(!s.in && s.item.text.equals("a"), "a goes");
        q.gone(s.item);
        q.still();
        eq("b", q.next(2000 + 3 * M, 1).item.text);

        // 32 waiting, a 33rd is left out
        q = new PopupQueue();
        for (int i = 0; i < 40; i++) q.push(Kind.INFO, "x" + i, null, 3000, 0);
        eq(PopupQueue.WAITING, q.waiting());

        // places: the newest at the edge (0), each older one past the newer ones and a gap; one going keeps its place and the others close up after it
        q = new PopupQueue();
        q.push(Kind.INFO, "old", null, 1000, 0);
        q.push(Kind.INFO, "two lines\nof text", null, 5000, 0);
        q.push(Kind.INFO, "new", null, 5000, 0);
        for (int i = 0; i < 3; i++) { q.next(0, 4); q.still(); }
        java.util.List<Item> on = q.shown();
        java.util.function.ToDoubleFunction<Item> h = i -> i.text.contains("\n") ? 64 : 32;
        eq(0.0, q.offset(on.get(2), h, 1));
        eq(33.0, q.offset(on.get(1), h, 1));
        eq(98.0, q.offset(on.get(0), h, 1));
        s = q.next(1000 + 2 * M, 4);
        eq("old", s.item.text);
        eq(98.0, q.offset(on.get(0), h, 1));
        s = q.next(5000 + 2 * M, 4);
        eq(null, s);   // nothing goes while one goes
        q.gone(on.get(0));
        q.still();
        s = q.next(5000 + 2 * M, 4);
        eq("two lines\nof text", s.item.text);   // the next oldest
        eq(0.0, q.offset(on.get(2), h, 1));   // the newest keeps the edge
        eq(33.0, q.offset(on.get(1), h, 1));   // one going keeps its place

        // two lines only when the text is wider than the room, never a stub of a second line
        java.util.function.ToDoubleFunction<String> w = x -> x.length() * 10.0;
        eq("Second screen hidden", PopupQueue.wrap("Second screen hidden", 400, w));
        eq("Second screen hidden. Four-finger\ntap to show it.", PopupQueue.wrap("Second screen hidden. Four-finger tap to show it.", 400, w));
        String two = PopupQueue.wrap("Second screen hidden. Four-finger tap to show it.", 1000 * 10, w);
        eq("Second screen hidden. Four-finger tap to show it.", two);
        String nar = PopupQueue.wrap("aaaa bbbb cccc dddd eeee ffff gggg hhhh", 380, w);   // 390 wide: the first line at most three quarters
        yes(nar.indexOf('\n') * 10 <= 390 * 0.75 && nar.length() - nar.indexOf('\n') - 1 >= 39 / 4, nar);
        eq("Supercalifragilistic", PopupQueue.wrap("Supercalifragilistic", 100, w));   // no space: the view breaks it

        // a second line comes along, and the same key takes both: no second line left over
        q = new PopupQueue();
        q.push(Kind.INFO, "Kai joined", "4 of 8 players in your room", "room", 3000, false, 0);
        s = q.next(0, 4);
        eq("4 of 8 players in your room", s.item.line);
        q.still();
        same = q.push(Kind.INFO, "Kai left", null, "room", 3000, false, 1000);
        yes(same == s.item && same.line == null && same.text.equals("Kai left"), "the line goes with the text it belonged to");

        // held: it stays past any time until it is ended, then goes at once; a held one waiting does not come once it is ended
        q = new PopupQueue();
        q.push(Kind.WARNING, "Connection lost", "Getting back into Lena's room", "link", 4500, true, 0);
        s = q.next(0, 4);
        yes(s.item.held(), "held");
        q.still();
        eq(null, q.next(4500 + 2 * M, 4));
        eq(PopupQueue.HOLD_MS + 2 * M, q.wake());   // a minute at the latest
        yes(q.end("link", 8000), "ended");
        s = q.next(8000, 4);
        yes(!s.in && s.item.text.equals("Connection lost") && !s.item.held(), "it goes now");
        q.gone(s.item);
        q.still();
        yes(q.idle(), "nothing left");
        q.push(Kind.INFO, "first", null, "x", 3000, false, 0);
        q.push(Kind.WARNING, "Connection lost", null, "link", 0, true, 0);
        q.next(0, 1);
        q.still();
        yes(q.end("link", 100), "ended while waiting");
        eq(0, q.waiting());
        yes(!q.end("nothing", 100), "no pop-up with that key");

        // held, then a timed one with the same key takes its place and goes after its own time
        q = new PopupQueue();
        q.push(Kind.WARNING, "Connection lost", "Getting back into Lena's room", "link", 0, true, 0);
        q.next(0, 4);
        q.still();
        same = q.push(Kind.SUCCESS, "Back in Lena's room", null, "link", 3000, false, 7000);
        yes(same != null && !same.held() && same.kind == Kind.SUCCESS && same.line == null, "turned into the timed one");
        eq(7000 + 3000 + 2 * M, q.wake());
        // only small ones stack: a big one (a second line) comes in over the ones on screen, and the next one comes in over it
        q = new PopupQueue();
        q.push(Kind.INFO, "a", null, 3000, 0);
        q.push(Kind.INFO, "b", null, 3000, 0);
        for (int i = 0; i < 2; i++) { yes(q.next(0, 4).covers.isEmpty(), "small ones stack"); q.still(); }
        q.push(Kind.INFO, "Kai joined", "4 of 8 players in your room", "room", 3000, false, 1000);
        s = q.next(1000, 4);
        yes(s.in && s.item.text.equals("Kai joined") && s.covers.size() == 2 && s.covers.get(0).leaving() && s.covers.get(1).leaving(), "over both");
        eq(3, q.shown().size());   // the covered ones stay while they fade under it
        for (Item c : s.covers) q.gone(c);
        q.still();
        q.push(Kind.INFO, "c", null, 3000, 1500);
        s = q.next(1500, 4);
        yes(s.in && s.covers.size() == 1 && s.covers.get(0).text.equals("Kai joined"), "a small one comes in over the big one too");
        // One at a time: a big one waits like every other
        q = new PopupQueue();
        q.push(Kind.INFO, "a", null, 3000, 0);
        q.push(Kind.INFO, "Kai joined", "4 of 8 players in your room", null, 3000, false, 0);
        q.next(0, 1);
        q.still();
        eq(null, q.next(100, 1));
        // a key gives a small one in a stack a second line: the others go
        q = new PopupQueue();
        q.push(Kind.INFO, "a", null, 3000, 0);
        q.push(Kind.INFO, "Kai joined", "room", 3000, 0);
        for (int i = 0; i < 2; i++) { q.next(0, 4); q.still(); }
        yes(q.push(Kind.INFO, "Kai joined", "4 of 8 players in your room", "room", 3000, false, 500) != null, "on screen");
        s = q.next(500, 4);
        yes(!s.in && s.item.text.equals("a"), "the other one goes");

        // a held one that was covered comes back once the screen is free, with what was left of its minute; never over the one that covered it
        q = new PopupQueue();
        q.push(Kind.WARNING, "Connection lost", "Getting back into Lena's room", "link", 0, true, 0);
        q.next(0, 4);
        q.still();
        q.push(Kind.INFO, "Kai left", "3 of 8 players in your room", "room", 3000, false, 1000);
        s = q.next(1000, 4);
        eq(1, s.covers.size());
        eq(1, q.waiting());
        q.gone(s.covers.get(0));
        q.still();
        eq(null, q.next(2000, 4));
        s = q.next(4000 + 2 * M, 4);
        yes(!s.in && s.item.text.equals("Kai left"), "the one over it goes after its time");
        q.gone(s.item);
        q.still();
        s = q.next(4000 + 3 * M, 4);
        yes(s.in && s.item.text.equals("Connection lost") && s.item.held() && s.covers.isEmpty(), "back");
        q.still();
        eq(4000 + 3 * M + PopupQueue.HOLD_MS - 1000 + 2 * M, q.wake());
        // its result does not wait: the same key comes in at once, over the one on screen
        q = new PopupQueue();
        q.push(Kind.WARNING, "Connection lost", "Getting back into Lena's room", "link", 0, true, 0);
        q.next(0, 4);
        q.still();
        q.push(Kind.INFO, "Kai left", "3 of 8 players in your room", "room", 3000, false, 1000);
        s = q.next(1000, 4);
        q.gone(s.covers.get(0));
        q.still();
        eq(null, q.push(Kind.SUCCESS, "Back in Lena's room", null, "link", 3000, false, 2000));
        s = q.next(2000, 4);
        yes(s.in && s.item.text.equals("Back in Lena's room") && !s.item.held() && s.covers.size() == 1, "the result comes in over Kai left");
        // ended while it waits to come back: it does not come
        q = new PopupQueue();
        q.push(Kind.WARNING, "Connection lost", "Getting back into Lena's room", "link", 0, true, 0);
        q.next(0, 4);
        q.still();
        q.push(Kind.INFO, "Kai left", "3 of 8 players in your room", "room", 3000, false, 1000);
        s = q.next(1000, 4);
        q.gone(s.covers.get(0));
        q.still();
        yes(q.end("link", 1500), "ended");
        eq(0, q.waiting());
        // Settings' samples: one at a time plays one; more at once plays that many and one more, which waits its turn
        eq(1, PopupQueue.samples(1, 4));
        eq(3, PopupQueue.samples(2, 4));
        eq(5, PopupQueue.samples(4, 4));
        eq(5, PopupQueue.samples(6, 4));
        q = new PopupQueue();
        for (int i = 0; i < PopupQueue.samples(2, 4); i++) q.push(Kind.INFO, "s" + i, "sample" + i, 3000, 0);
        for (int i = 0; i < 2; i++) { s = q.next(0, 2, x -> false); yes(s != null && s.in, "sample " + i + " comes in"); q.still(); }
        eq(null, q.next(0, 2, x -> false));
        eq(1, q.waiting());
        System.out.println("ok");
    }
}
