package dev.nxnative.android;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Bundle;
import android.view.View;
import android.view.WindowManager;

/**
 * Settings › On-screen controller › Edit layout, or a tap on the preview: the layout editor without a game (TouchControls.withoutHost) over a dark grid, full
 * screen and
 * turned as a game's window is (landscape on a phone; on a large screen, or with Screen rotation Automatic, the display as it is), so it edits the layout of
 * the screen shape a game gets (the window reaches under a display cutout, as a game's; Android's bars are the launcher's, hidden in landscape). The layout is
 * the one for all games (touch_controls pref "layout"), each change kept at once. Its Try button lets the controls be pressed and lit instead of moved.
 * Done or Back closes it.
 */
public final class TouchEditor extends Activity {
    private TouchControls controls;

    static void open(Activity a) { open(a, null); }
    /** titleId: a game's page (its own layout, This game / All games along the top), or null for every game */
    static void open(Activity a, String titleId) { a.startActivity(new Intent(a, TouchEditor.class).putExtra("title_id", titleId)); }

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        android.graphics.Rect b = getWindowManager().getMaximumWindowMetrics().getBounds();
        if (!GameOrientation.fixedLandscape(b.width(), b.height(), getResources().getDisplayMetrics().density, Prefs.rotationAuto(this)))
            setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED);   // the manifest's sensorLandscape is for a phone, as GameActivity's
        getWindow().getAttributes().layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        getWindow().setDecorFitsSystemWindows(false);
        controls = TouchControls.withoutHost(this);
        String titleId = getIntent().getStringExtra("title_id");
        if (titleId != null) controls.setGame(titleId);   // a game's page: its own layout first
        controls.setBackdrop(EditorBackdrop.load(this, titleId));   // the game's last frame, or the player's picture, where the game's picture goes
        controls.onEditEnd = this::finish;
        setContentView(controls);
        controls.addOnLayoutChangeListener(new View.OnLayoutChangeListener() {   // the editor opens once the controls are laid out for this window
            @Override public void onLayoutChange(View v, int l, int t, int r, int bm, int ol, int ot, int or, int ob) {
                v.removeOnLayoutChangeListener(this);
                controls.startEditLayout();
            }
        });
    }

    @Override public void onBackPressed() { if (controls.editing()) controls.endEditLayout(); else finish(); }
}
