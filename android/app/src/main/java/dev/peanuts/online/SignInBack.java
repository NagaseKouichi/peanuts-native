package dev.peanuts.online;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.util.Log;

/**
 * The sign-in page's Back to Peanuts (Nextendo.page). A browser opens a link only in an activity that allows it (BROWSABLE), and MainActivity takes commands
 * in its extras, so this one stands between them: it brings Peanuts to the front with a plain intent and passes nothing of the link on.
 */
public final class SignInBack extends Activity {
    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        try { startActivity(new Intent(this, dev.nxnative.android.MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_REORDER_TO_FRONT)); }
        catch (RuntimeException e) { Log.w(Nextendo.TAG, "back to the app: " + e.getClass().getSimpleName()); }
        finish();
    }
}
