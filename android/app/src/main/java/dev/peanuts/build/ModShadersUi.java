package dev.peanuts.build;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ComponentName;
import android.content.Context;
import android.content.ServiceConnection;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.Messenger;
import android.os.RemoteException;
import android.util.Log;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;

import dev.peanuts.mods.ModShaders;
import dev.peanuts.mods.ModStore;
import dev.peanuts.ui.PUi;
import dev.peanuts.ui.Sheet;

/**
 * The launcher's side of a files mod's shaders (dev.peanuts.mods.ModShaders): before a game starts (MainActivity.launch, after the shader upgrade) and after a
 * mod's install (ModsSection), the mods whose files the packer has not looked at for this app's shader version are sent to it (PackService MSG_MOD_SHADERS)
 * behind a wait dialog with the progress, "Translating mod shaders", and then the game starts (play) or nothing more happens. "Play without them" / "Not now"
 * stops the packer's tool: the game then starts without the mods' new shaders (their models' draws are left out, as before), and the next start asks again.
 * A tool that failed is not asked again in this process (its log says why); the packer busy with a build or a check: the start goes on, and asks next time.
 */
public final class ModShadersUi {
    private ModShadersUi() {}

    private static final String TAG = "peanuts";
    private static final long WAIT_MS = 30 * 60_000, POLL_MS = 300;
    /** Mod folders whose tool failed in this process: asked again only in the next one */
    private static final Set<String> failed = new HashSet<>();
    private static boolean running;

    /** Whether a translation runs now: before() drops a second request without its then */
    public static boolean running() { return running; }

    /**
     * Before titleId's game starts with packDir (play: true) or after a mod's install (false): true when the packer was asked (then runs on the main thread once
     * it has answered, however it ended), or it runs already (this request is dropped, as a second Play under the dialog must not start a second game); false
     * when no mod needs it (the caller goes on at once). gameHome: where the game's mods are (ModRuntime.home). Main thread
     */
    public static boolean before(Activity a, String titleId, File packDir, File gameHome, boolean play, Runnable then) {
        if (running) { Log.i(TAG, "mod shaders: " + titleId + ": another start while they are being translated: dropped"); return true; }
        if (titleId == null || packDir == null || gameHome == null) return false;
        List<ModStore.Mod> todo = dev.peanuts.mods.ModRuntime.shadersTodo(gameHome, titleId, packDir, dev.nxnative.android.BuildConfig.NX_DMSH_VK_CHAIN);
        ArrayList<String> ask = new ArrayList<>();
        for (ModStore.Mod m : todo) if (!failed.contains(m.dir.getPath())) ask.add(m.dir.getPath());
        if (ask.isEmpty()) return false;
        Context app = a.getApplicationContext();
        File log = ModShaders.logFile(app.getFilesDir(), titleId);
        Handler ui = new Handler(Looper.getMainLooper());
        AtomicBoolean ended = new AtomicBoolean();
        Messenger[] service = new Messenger[1];

        Sheet.Body box = new Sheet.Body(a);
        TextView text = box.text(ModShaders.progressText(null));
        box.note(ModShaders.waitText(play));
        android.widget.ProgressBar bar = PUi.progress(a);
        bar.setIndeterminate(true);
        bar.setMax(1000);
        box.group(bar);
        AlertDialog wait = PUi.sheet(a, "Translating mod shaders", box).setCancelable(false)
                .setNegativeButton(play ? "Play without them" : "Not now", (d, w) -> {
                    try { if (service[0] != null) service[0].send(Message.obtain(null, 8)); } catch (RemoteException e) { /* the packer is gone: its answer ends the wait */ }   // PackService.MSG_MOD_SHADERS_STOP
                }).create();

        ServiceConnection[] conn = new ServiceConnection[1];
        // the end, once: the dialog goes, the binding goes, the caller goes on
        java.util.function.BiConsumer<Integer, String> end = (code, line) -> {
            if (!ended.compareAndSet(false, true)) return;
            running = false;
            ui.removeCallbacksAndMessages(null);
            try { wait.dismiss(); } catch (RuntimeException e) { /* its activity is gone */ }
            try { if (conn[0] != null) app.unbindService(conn[0]); } catch (RuntimeException e) { /* not bound */ }
            if (code == ModShaders.DONE) Log.i(TAG, "mod shaders: " + titleId + ": " + line);
            else Log.w(TAG, "mod shaders: " + titleId + ": not translated (" + (code == ModShaders.BUSY ? "the packer is busy" : code == ModShaders.STOPPED ? "stopped" : "error, code " + code)
                    + "): " + line + "; the game goes on without them (log " + log + ")");
            if (code != ModShaders.DONE && code != ModShaders.BUSY && code != ModShaders.STOPPED) failed.addAll(ask);
            if (then != null) then.run();
        };
        Messenger reply = new Messenger(new Handler(Looper.getMainLooper(), m -> {
            if (m.what != 7) return false;   // PackService.MSG_MOD_SHADERS_DONE
            Bundle d = m.getData();
            end.accept(d.getInt(ModShaders.KEY_CODE, ModShaders.FAILED), d.getString(ModShaders.KEY_LINE, ""));
            return true;
        }));
        conn[0] = new ServiceConnection() {
            @Override public void onServiceConnected(ComponentName n, IBinder b) {
                service[0] = new Messenger(b);
                Message m = Message.obtain(null, 6);   // PackService.MSG_MOD_SHADERS
                Bundle d = new Bundle();
                d.putString(ModShaders.KEY_TITLE, titleId);
                d.putString(ModShaders.KEY_PACK, packDir.getPath());
                d.putStringArrayList(ModShaders.KEY_MODS, ask);
                m.setData(d);
                m.replyTo = reply;
                try { service[0].send(m); } catch (RemoteException e) { end.accept(ModShaders.BUSY, "the packer could not be asked: " + e); }
            }
            @Override public void onServiceDisconnected(ComponentName n) { end.accept(ModShaders.FAILED, "the packer's process ended"); }
        };
        boolean bound;
        try { bound = app.bindService(Upstream.packBind(app), conn[0], Context.BIND_AUTO_CREATE); }
        catch (ClassNotFoundException | RuntimeException e) { Log.w(TAG, "mod shaders: " + e); bound = false; }
        if (!bound) {
            try { app.unbindService(conn[0]); } catch (RuntimeException e) { /* not bound */ }
            return false;
        }
        running = true;
        wait.show();
        long t0 = System.currentTimeMillis();
        Runnable poll = new Runnable() {
            @Override public void run() {
                if (ended.get()) return;
                if (System.currentTimeMillis() - t0 > WAIT_MS) {   // a tool that never answers: stopped, and the start goes on
                    try { if (service[0] != null) service[0].send(Message.obtain(null, 8)); } catch (RemoteException e) { /* gone */ }
                    end.accept(ModShaders.STOPPED, "no answer within " + WAIT_MS / 60_000 + " min");
                    return;
                }
                String t = log.lastModified() >= t0 - 1000 ? ShaderUpgrade.read(log) : null;
                long[] p = ShaderUpgrade.progress(t);
                if (p != null && p[1] > 0) { bar.setIndeterminate(false); bar.setProgress((int) Math.min(1000, p[0] * 1000 / p[1])); }
                text.setText(ModShaders.progressText(t));
                ui.postDelayed(this, POLL_MS);
            }
        };
        ui.postDelayed(poll, POLL_MS);
        return true;
    }
}
