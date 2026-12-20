package dev.peanuts.ui;

import android.app.Activity;
import android.app.Application;
import android.content.res.Configuration;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

/**
 * Android's status and navigation bars on the launcher's windows: hidden in landscape as a game hides them (GameActivity.immersive), a swipe from the
 * screen's edge shows them for a moment; kept in portrait. A window is fitted when it is made, again when it gets the focus back (a dialog, the keyboard
 * or the notification shade may have shown them) and when it turns or is resized. The pages keep clear of a display cutout themselves (PUi.page and the
 * pages' own insets listeners take displayCutout with systemBars), so without the bars only the status bar's room goes.
 */
public final class SystemBars {
    private SystemBars() {}

    /** NxApp.onCreate, every process: every activity of the launcher, the readiness check and the selftest; a game's windows hide their bars themselves */
    public static void install(Application app) {
        String p = Application.getProcessName();
        if (p != null && p.endsWith(":game")) return;
        app.registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
            @Override public void onActivityPostCreated(Activity a, Bundle b) { watch(a.getWindow()); }   // after setContentView: the window has its decor view
            @Override public void onActivityCreated(Activity a, Bundle b) {}
            @Override public void onActivityStarted(Activity a) {}
            @Override public void onActivityResumed(Activity a) {}
            @Override public void onActivityPaused(Activity a) {}
            @Override public void onActivityStopped(Activity a) {}
            @Override public void onActivitySaveInstanceState(Activity a, Bundle b) {}
            @Override public void onActivityDestroyed(Activity a) {}
        });
    }

    /** A launcher window (an activity's, or a page's own as Play together's LocalPage), after its setContentView: fitted now and kept so. One that draws nothing is left alone */
    public static void watch(Window w) {
        View d = w == null ? null : w.peekDecorView();
        if (d == null) return;
        fit(w);
        d.getViewTreeObserver().addOnWindowFocusChangeListener(focus -> { if (focus) fit(w); });
        d.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> { if (r - l != or - ol || b - t != ob - ot) fit(w); });   // a turn, a fold, a window resized
    }

    static void fit(Window w) {
        WindowInsetsController c = w.getInsetsController();
        if (c == null) return;
        if (w.getContext().getResources().getConfiguration().orientation == Configuration.ORIENTATION_LANDSCAPE) {
            c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            c.hide(WindowInsets.Type.systemBars());
        } else {
            c.show(WindowInsets.Type.systemBars());
        }
    }
}
