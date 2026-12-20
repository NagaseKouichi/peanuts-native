package dev.peanuts.display;

import android.app.Activity;
import android.content.Context;
import android.view.Display;
import android.view.WindowManager;

/**
 * The running game's display mode request: frame generation's output rate when it is on (RunningDisplayPolicy.framegenMode), 60 Hz for a held 30 fps cap
 * (RunningDisplayPolicy.mode), else on the device's own screen a mode the game's frame rate falls on evenly (even, RunningDisplayPolicy.evenMode), else on a
 * TV or monitor 60 Hz when it runs 30 or 50 Hz (tv).
 */
public final class RunningDisplayMode {
    public void update(Activity activity, String status, int frameGenerationEnabled) {
        update(activity, status, frameGenerationEnabled, 0, 0);
    }

    /** target / mult: frame generation's target rate (0: a fixed multiplier) and multiplier, the rate the window shows then (RunningDisplayPolicy.shownRate) */
    public void update(Activity activity, String status, int frameGenerationEnabled, int target, int mult) {
        Display display = activity.getDisplay();
        int selected = 0;
        if (display != null) {
            Display.Mode current = display.getMode();
            Display.Mode[] supported = display.getSupportedModes();
            RunningDisplayPolicy.Mode[] modes = new RunningDisplayPolicy.Mode[supported.length];
            for (int i = 0; i < supported.length; i++) {
                Display.Mode mode = supported[i];
                modes[i] = new RunningDisplayPolicy.Mode(mode.getModeId(), mode.getPhysicalWidth(), mode.getPhysicalHeight(), mode.getRefreshRate());
            }
            int cap = RunningDisplayPolicy.effectiveCap(status);
            selected = RunningDisplayPolicy.mode(cap, frameGenerationEnabled, current.getPhysicalWidth(), current.getPhysicalHeight(), modes);
            if (selected == 0 && !dev.peanuts.Screens.onTv(activity)) {   // a TV keeps its own rule: its mode switches are slow and each is a moment of black
                if (frameGenerationEnabled != 0)
                    selected = RunningDisplayPolicy.framegenMode(RunningDisplayPolicy.shownRate(RunningDisplayPolicy.contentRate(status), frameGenerationEnabled, mult, target),
                            activity.getWindow().getAttributes().preferredDisplayModeId, current.getPhysicalWidth(), current.getPhysicalHeight(), current.getRefreshRate(), modes);
                else
                    selected = even(RunningDisplayPolicy.contentRate(status), frameGenerationEnabled, current, activity.getWindow().getAttributes().preferredDisplayModeId, modes);
            }
            if (selected == 0 && frameGenerationEnabled == 0) selected = tv(activity, display, modes);
        }
        apply(activity, selected);
    }

    /** Below this rate (0: none) the even mode is looked for: the rate of an even mode the display did not take within WAIT updates of the request */
    private float ceiling;
    private int waited, rate, sinceCeiling, retryAfter = RETRY;
    private static final int WAIT = 4;   // updates (500 ms each, GameActivity.fpsTick): a mode switch takes well under a second
    private static final int RETRY = 60, RETRY_MAX = 480;   // updates: a ceiling is dropped after 30 s, then after twice as long each time, at most 4 minutes

    /**
     * The even mode for the game's rate (RunningDisplayPolicy.evenMode). A request the display has not followed after WAIT updates (a user's peak refresh rate below it
     * outranks a window's request) gives way to the next slower even mode, so a 60 fps game under a 90 Hz limit gets 60 Hz instead of staying on 90.
     */
    private int even(int rate, int frameGenerationEnabled, Display.Mode current, int requested, RunningDisplayPolicy.Mode[] modes) {
        // A refusal need not last (a slow switch, battery saver, a thermal limit): a new rate starts from the fastest even mode again, and a ceiling is dropped after
        // RETRY updates, then after twice as long each time, so a display that keeps refusing is not asked every 30 s. The retry asks the fastest even mode whatever
        // the step-down left: neither the slower mode it asked nor an even rate the panel runs keeps it (evenMode would keep both)
        boolean retry = false;
        if (rate != this.rate) { this.rate = rate; ceiling = 0; waited = 0; sinceCeiling = 0; retryAfter = RETRY; }
        else if (ceiling > 0 && ++sinceCeiling >= retryAfter) { ceiling = 0; sinceCeiling = 0; retryAfter = Math.min(retryAfter * 2, RETRY_MAX); retry = true; }
        int id = RunningDisplayPolicy.evenMode(rate, frameGenerationEnabled, current.getPhysicalWidth(), current.getPhysicalHeight(), retry ? 0 : current.getRefreshRate(), retry ? 0 : requested, ceiling, modes);
        if (id == 0 || id != requested || RunningDisplayPolicy.evenFor(current.getRefreshRate(), rate)) { waited = 0; return id; }
        if (++waited < WAIT) return id;
        waited = 0;
        for (RunningDisplayPolicy.Mode m : modes) if (m.id == id) ceiling = m.hz;
        sinceCeiling = 0;
        int lower = RunningDisplayPolicy.evenMode(rate, frameGenerationEnabled, current.getPhysicalWidth(), current.getPhysicalHeight(), current.getRefreshRate(), requested, ceiling, modes);
        return lower;
    }

    /** Released while the game is paused or in the background; on a TV the 60 Hz request stays, so the TV does not switch its mode back and forth (each switch is a moment of black) */
    public void clear(Activity activity) {
        ceiling = 0; waited = 0; rate = 0; sinceCeiling = 0; retryAfter = RETRY;   // the next start asks the fastest even mode again
        Display display = activity.getDisplay();
        apply(activity, display == null || activity.isFinishing() ? 0 : tv(activity, display, null));
    }

    /** Play on the TV (#358): 60 Hz on a TV or monitor that runs 30 or 50 Hz (RunningDisplayPolicy.tvMode); 0 elsewhere */
    private static int tv(Activity activity, Display display, RunningDisplayPolicy.Mode[] modes) {
        if (!dev.peanuts.Screens.onTv(activity)) return 0;
        Display.Mode current = display.getMode();
        if (modes == null) {
            Display.Mode[] supported = display.getSupportedModes();
            modes = new RunningDisplayPolicy.Mode[supported.length];
            for (int i = 0; i < supported.length; i++) modes[i] = new RunningDisplayPolicy.Mode(supported[i].getModeId(), supported[i].getPhysicalWidth(), supported[i].getPhysicalHeight(), supported[i].getRefreshRate());
        }
        int requested = activity.getWindow().getAttributes().preferredDisplayModeId;
        if (requested != 0) for (RunningDisplayPolicy.Mode m : modes) if (m.id == requested && RunningDisplayPolicy.evenFor60(m.hz)) return requested;   // the display already runs what was asked
        return RunningDisplayPolicy.tvMode(current.getPhysicalWidth(), current.getPhysicalHeight(), current.getRefreshRate(), modes);
    }

    /** Release the window request before an in-app FG enable; the display switch itself is asynchronous. */
    public static void beforeFrameGeneration(Context context, boolean enabled) {
        if (enabled && context instanceof Activity) apply((Activity) context, 0);
    }

    private static void apply(Activity activity, int mode) {
        WindowManager.LayoutParams attributes = activity.getWindow().getAttributes();
        if (attributes.preferredDisplayModeId == mode) return;
        attributes.preferredDisplayModeId = mode;
        activity.getWindow().setAttributes(attributes);
    }
}
