package dev.peanuts.touch;

import java.util.ArrayDeque;
import java.util.Deque;
import java.util.List;

/**
 * The layout editor's state for one screen, without any View: the controls being edited (centres as fractions of the view), Undo for the whole session,
 * and the control bar's session (Cancel puts back everything done since the bar opened, OK keeps it as one Undo step). Moving snaps the centre to the
 * grid when Grid is on. Pure Java: checked on the JVM (EditorModelJvmTest).
 */
public final class EditorModel {
    private List<ControlsDoc.Control> controls;
    private final Deque<List<ControlsDoc.Control>> undo = new ArrayDeque<>();
    private List<ControlsDoc.Control> barStart;   // the controls when the bar opened, null while it is closed
    private int selected = -1;
    private boolean changed;
    public boolean grid;
    /** The bottom band of a landscape view the default takes (Defaults.band), 1 = the whole view */
    public float defaultBand = 1f;

    public EditorModel(List<ControlsDoc.Control> start, boolean grid) {
        controls = ControlsDoc.copy(start);
        this.grid = grid;
    }

    public List<ControlsDoc.Control> controls() { return controls; }
    public ControlsDoc.Control get(int i) { return controls.get(i); }
    public int index(String id) { for (int i = 0; i < controls.size(); i++) if (controls.get(i).id.equals(id)) return i; return -1; }
    /** Whether anything was changed since the editor opened (Undo back to the start included: it was edited) */
    public boolean changed() { return changed; }
    public boolean canUndo() { return !undo.isEmpty() && barStart == null; }
    public int selected() { return selected; }
    public boolean barOpen() { return barStart != null; }

    /** Before a change outside the bar (a drag, a pinch, the Buttons list, Reset): one Undo step. Inside the bar its opening is the step */
    public void begin() {
        if (barStart == null) undo.push(ControlsDoc.copy(controls));
        changed = true;
    }

    public boolean undo() {
        if (!canUndo()) return false;
        controls = undo.pop();
        selected = -1;
        return true;
    }

    // ---- The control bar ----
    public void openBar(int i) {
        if (barStart != null) okBar();
        selected = i;
        barStart = ControlsDoc.copy(controls);
    }

    /** OK: the bar's changes stay, as one Undo step when there were any */
    public void okBar() {
        if (barStart == null) return;
        if (!barStart.equals(controls)) { undo.push(barStart); changed = true; }
        barStart = null;
        selected = -1;
    }

    /** Cancel: everything done since the bar opened is put back */
    public void cancelBar() {
        if (barStart == null) return;
        controls = barStart;
        barStart = null;
        selected = -1;
    }

    // ---- Changes ----
    /**
     * Puts control i's centre at (x, y), fractions of a w x h view, kept inside it; with Grid on the centre snaps to the nearest grid line, grid pixels apart
     */
    public void moveTo(int i, float x, float y, int w, int h, float gridPx) {
        ControlsDoc.Control c = controls.get(i);
        float px = x * w, py = y * h;
        if (grid && gridPx > 0) { px = Math.round(px / gridPx) * gridPx; py = Math.round(py / gridPx) * gridPx; }
        c.x = clamp01(px / w); c.y = clamp01(py / h);
    }

    /** Control i's size, 0.5 to 4.0 in steps of 0.1 */
    public void setSize(int i, float size) {
        controls.get(i).size = Math.max(ControlsDoc.SIZE_MIN, Math.min(ControlsDoc.SIZE_MAX, Math.round(size * 10) / 10f));
    }

    public void setShown(int i, boolean on) { controls.get(i).shown = on; }

    /** A stick's next mode in the format's order (fixed, floating, hidden, swipe; swipe for the right stick only); nothing for another control */
    public void nextMode(int i) {
        ControlsDoc.Control c = controls.get(i);
        if (!ControlsDoc.STICK.equals(c.kind)) return;
        int k = java.util.Arrays.asList(ControlsDoc.MODES).indexOf(c.mode);
        do k = (k + 1) % ControlsDoc.MODES.length; while (ControlsDoc.MODES[k].equals("swipe") && !c.id.equals("stick_r"));
        c.mode = ControlsDoc.MODES[k];
    }

    /** The D-pad's other style: round becomes a cross, a cross round; nothing for another control */
    public void nextStyle(int i) {
        ControlsDoc.Control c = controls.get(i);
        if (ControlsDoc.DPAD.equals(c.kind)) c.style = ControlsDoc.CROSS.equals(c.style) ? ControlsDoc.ROUND : ControlsDoc.CROSS;
    }

    /** Control i's own colour (#RRGGBB), or null: as the others; anything that is not a colour changes nothing */
    public void setColor(int i, String color) {
        if (color == null || ControlsDoc.isColor(color)) controls.get(i).color = color;
    }

    /** Control i's own opacity, 0.1 to 1 in steps of 0.05; NaN: the overall opacity, as the others */
    public void setOpacity(int i, float opacity) {
        controls.get(i).opacity = Float.isNaN(opacity) ? Float.NaN : Math.max(ControlsDoc.OPACITY_MIN, Math.min(1f, Math.round(opacity * 20) / 20f));
    }

    /** Every control the editor lists shown again; Home and Capture keep their own switches (off by default, so a stray touch never opens the menu) */
    public void showAll() { for (ControlsDoc.Control c : controls) if (c.host()) c.shown = true; }

    /** The controls that go to the host (Home and Capture stay in the launcher): at most ControlsDoc.HOST_MAX on a screen */
    public int hostCount() {
        int k = 0;
        for (ControlsDoc.Control c : controls) if (c.host()) k++;
        return k;
    }

    /** A button of the player's own (extra1, extra2 ...) pressing presses, at (x, y); its index, or -1 at the host's limit or with nothing to press */
    public int add(java.util.List<String> presses, float x, float y) {
        if (presses == null || presses.isEmpty() || hostCount() >= ControlsDoc.HOST_MAX) return -1;
        int k = 1;
        while (index("extra" + k) >= 0) k++;
        ControlsDoc.Control c = ControlsDoc.control("extra" + k, clamp01(x), clamp01(y));
        c.presses = new java.util.ArrayList<>(presses);
        controls.add(c);
        return controls.size() - 1;
    }

    /** An added button removed (the others are hidden, never removed); false for any other */
    public boolean remove(int i) {
        if (!controls.get(i).id.startsWith("extra")) return false;
        controls.remove(i);
        if (selected == i) selected = -1;
        return true;
    }

    /** What button i presses: one or more Switch buttons (their bits are ORed); nothing to press changes nothing */
    public void setPresses(int i, java.util.List<String> presses) {
        ControlsDoc.Control c = controls.get(i);
        if (!ControlsDoc.BUTTON.equals(c.kind) || presses == null || presses.isEmpty()) return;
        c.presses = new java.util.ArrayList<>(presses);
    }

    /** Control i as the default has it (its place, size, presses and mode, shown); an added button keeps its place at size 1 */
    public void reset(int i, boolean landscape) {
        ControlsDoc.Control c = controls.get(i), d = Defaults.control(c.id, landscape, defaultBand);
        if (d == null) { c.size = 1; c.shown = true; return; }
        controls.set(i, d);
    }

    /** Every control as the default has it */
    public void resetAll(boolean landscape) {
        controls = Defaults.controls(landscape, defaultBand);
        selected = -1;
    }

    private static float clamp01(float v) { return Math.max(0, Math.min(1, v)); }

    /**
     * Which drawn control a touch at (x, y) is on: within its radius plus pad pixels, the nearest relative to its size, as the host picks (input_map.c
     * hit); -1 for none. Looks at the first n; r = 0 is not drawn
     */
    public static int hit(float[] cx, float[] cy, float[] r, int n, float x, float y, float pad) {
        int best = -1;
        float bestQ = Float.MAX_VALUE;
        for (int i = 0; i < n; i++) {
            if (r[i] <= 0) continue;
            float dx = x - cx[i], dy = y - cy[i], reach = r[i] + pad, dd = dx * dx + dy * dy;
            if (dd > reach * reach) continue;
            float q = (float) Math.sqrt(dd) / r[i];
            if (q < bestQ) { bestQ = q; best = i; }
        }
        return best;
    }
}
