package dev.peanuts.online;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.Process;

/**
 * The launcher's process answers the game's process here (not exported: only this app's own processes reach it): a running online game's beats
 * (OnlineBeat) are made where the account lives, so every refresh of a sign-in stays in one process and two processes never spend the same refresh token.
 * call("beat", title ID, {uid, given}) and call("end", title ID, {uid}), answered at once ("OK"): the game's process ends right after it, so the offline goes
 * from a thread of this process; the answer's "outcome" is NextendoAccount.Outcome's name, a beat's "nx2" the
 * kept game token when it is not the one the running host was given. call("token", scope, {uid, rejected}): an access token for another part of Peanuts (Nextendo.accessToken), "token".
 */
public final class NextendoProvider extends ContentProvider {
    static final String BEAT = "beat", END = "end", TOKEN = "token", UID = "uid", OUTCOME = "outcome", NX2 = "nx2", REJECTED = "rejected", GIVEN = "given";

    /** Its address for this app */
    static Uri uri(android.content.Context c) { return Uri.parse("content://" + c.getPackageName() + ".nextendo"); }

    @Override public boolean onCreate() { return true; }

    @Override public Bundle call(String method, String arg, Bundle extras) {
        if (Binder.getCallingUid() != Process.myUid()) return null;   // this app's own processes only
        try { return answer(method, arg, extras); }
        catch (RuntimeException e) { android.util.Log.w("peanuts-online", "provider " + method + ": " + e.getClass().getSimpleName()); return null; }   // never its message: Android would log it with the call
    }

    private Bundle answer(String method, String arg, Bundle extras) {
        String uid = extras == null ? null : extras.getString(UID);
        if (!Nextendo.user(uid) || getContext() == null) return null;
        NextendoAccount a = Nextendo.core(getContext());
        Bundle b = new Bundle();
        if (BEAT.equals(method)) {
            NextendoSession.Beat beat = NextendoSession.beat(a, uid, arg, extras.getString(GIVEN), Nextendo.showPlaying(getContext(), uid));
            b.putString(OUTCOME, beat.outcome.name());
            if (beat.renewed != null) b.putString(NX2, beat.renewed);
        } else if (END.equals(method)) {
            new Thread(() -> {
                NextendoAccount.Outcome o = NextendoSession.end(a, uid);   // after a beat still under way (NextendoSession's lock): offline is the last word
                if (o != NextendoAccount.Outcome.OK) android.util.Log.i("peanuts-online", "end: " + o);
            }, "nextendo-end").start();
            b.putString(OUTCOME, NextendoAccount.Outcome.OK.name());
        } else if (TOKEN.equals(method)) b.putString(TOKEN, Nextendo.accessTokenHere(getContext(), uid, arg, extras.getString(REJECTED)));
        else return null;
        return b;
    }

    @Override public Cursor query(Uri uri, String[] projection, String selection, String[] args, String sort) { return null; }
    @Override public String getType(Uri uri) { return null; }
    @Override public Uri insert(Uri uri, ContentValues values) { return null; }
    @Override public int delete(Uri uri, String selection, String[] args) { return 0; }
    @Override public int update(Uri uri, ContentValues values, String selection, String[] args) { return 0; }
}
