package dev.peanuts.ctl;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Bundle;
import android.os.FileObserver;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.util.Log;

import dev.peanuts.GameReturn;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * The app's side of the PC link (peanuts-docs/development/CONTROL.md, "A file from the PC"): ctl/pc.json read when it changes (a FileObserver on ctl/) and when the
 * launcher comes to the front, the requests the player's taps add (kept in the app's own files, listed in status.json), and Settings › Library's Ignore PCs
 * and Last PC. While a game runs, while Ignore PCs is on, and once the file is a minute old, there is no PC: {@link #now} is null. Nothing here deletes a file.
 */
public final class PcWatch {
    private static final String PREFS = "peanuts_pc", FILE = "pc.json", REQUESTS = "pc-requests.json";
    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static final List<Runnable> LISTENERS = new ArrayList<>();
    private static final Set<String> ASKED = new HashSet<>();   // the kept requests (and a tap not kept yet), main thread only: their card says the PC is getting them ready
    private static final Object LOCK = new Object();

    private static Context app;
    private static Handler reader;
    private static FileObserver observer;   // kept: a FileObserver that is collected stops watching
    private static volatile PcLink.Pc pc;   // the last file read that could be read; null: none
    private static volatile boolean gameRuns;
    private static String brokenLogged;     // the text of the broken file logged last: logged once
    private static final Runnable STALE = PcWatch::changed;   // the file's minute ends: the bar and the shelf go

    private PcWatch() {}

    /** Library.fill: watching from now on, once a process */
    public static void start(Activity a) {
        if (reader != null) return;   // its own mark: a command can reach status.json (requestList) before Home first fills
        app = a.getApplicationContext();
        HandlerThread t = new HandlerThread("peanuts-pc");
        t.start();
        reader = new Handler(t.getLooper());
        File dir = Status.dir(app);
        if (dir != null) {
            dir.mkdirs();
            observer = new FileObserver(dir, FileObserver.CLOSE_WRITE | FileObserver.MOVED_TO | FileObserver.DELETE | FileObserver.MOVED_FROM) {
                @Override public void onEvent(int event, String path) { if (FILE.equals(path)) read(); }
            };
            observer.startWatching();
        }
        reader.post(() -> { synchronized (LOCK) { mirror(requests(app)); } });   // a request kept from an earlier run: its card goes on saying the PC is getting it ready
        a.getApplication().registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
            @Override public void onActivityResumed(Activity x) { if (Up.isMain(x)) read(); }
            @Override public void onActivityPaused(Activity x) {}
            @Override public void onActivityCreated(Activity x, Bundle b) {}
            @Override public void onActivityStarted(Activity x) {}
            @Override public void onActivityStopped(Activity x) {}
            @Override public void onActivitySaveInstanceState(Activity x, Bundle b) {}
            @Override public void onActivityDestroyed(Activity x) {}
        });
        read();
    }

    /** Reads pc.json again, off the main thread; the listeners hear it on the main thread */
    static void read() {
        Handler h = reader;
        if (h == null) return;
        h.post(() -> {
            gameRuns = gameRuns();
            File dir = Status.dir(app);
            File f = dir == null ? null : new File(dir, FILE);
            PcLink.Pc got = null;
            if (f != null && f.isFile()) {
                String text = null;
                try {
                    text = new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8);
                    got = PcLink.parse(text);
                    brokenLogged = null;
                } catch (IOException | IllegalArgumentException e) {
                    if (text == null || !text.equals(brokenLogged)) Log.w(Ctl.TAG, "pc.json not read, ignored: " + e.getMessage());   // once per broken file
                    brokenLogged = text;
                }
            }
            pc = got;
            long now = System.currentTimeMillis();
            if (got != null && !ignore(app) && got.fresh(now)) {
                app.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putString("last_pc", got.name).putLong("last_at", got.written).apply();
                UI.post(() -> Ctl.pcSeen((Application) app));   // the PC talks to the app over adb: status.json from now on, so it sees the requests
                if (!got.handled.isEmpty()) synchronized (LOCK) {
                    PcLink.Requests r = requests(app);
                    if (r.drop(got.handled, now)) { save(app, r); mirror(r); Ctl.pcRequests(); }
                }
            }
            UI.post(PcWatch::changed);
        });
    }

    private static boolean gameRuns() {
        int pid = ExitRecord.pid(Status.record(app));
        return pid > 0 && GameReturn.processAlive(app, ":game", pid);
    }

    private static void changed() {
        UI.removeCallbacks(STALE);
        PcLink.Pc p = pc;
        if (p != null && p.fresh(System.currentTimeMillis())) UI.postDelayed(STALE, Math.max(0, p.written + PcLink.FRESH_MS - System.currentTimeMillis()) + 100);
        for (Runnable r : new ArrayList<>(LISTENERS)) r.run();
    }

    /** The PC as the app shows it: null while there is none, a game runs, Ignore PCs is on, or the file is a minute old */
    public static PcLink.Pc now() {
        PcLink.Pc p = pc;
        if (p == null || gameRuns || app == null || ignore(app) || !p.fresh(System.currentTimeMillis())) return null;
        return p;
    }

    /** r runs on the main thread at every change of {@link #now} */
    public static void listen(Runnable r) { if (!LISTENERS.contains(r)) LISTENERS.add(r); }
    public static void unlisten(Runnable r) { LISTENERS.remove(r); }

    // ---- Requests ----

    /** Get it (want copy) or Get the update from the PC (want update): a request in status.json for the PC to take */
    public static void request(Context c, String titleId, String want) {
        ASKED.add(titleId.toUpperCase(java.util.Locale.ROOT) + want);
        if (reader == null) return;
        reader.post(() -> {
            synchronized (LOCK) {
                PcLink.Requests r = requests(app);
                String id = r.add(titleId, want, System.currentTimeMillis());
                save(app, r);
                mirror(r);
                Log.i(Ctl.TAG, "pc request " + id + " " + want + " " + titleId);
            }
            Ctl.pcRequests();
        });
    }

    /** Whether a request for this game waits: Get it (or the update's button) was tapped and the PC has not listed it in handled yet */
    public static boolean asked(String titleId, String want) { return ASKED.contains(titleId.toUpperCase(java.util.Locale.ROOT) + want); }

    /** The cards follow the kept requests: one the PC handled, or one dropped after a day or past the 20, gives its card Get it again */
    private static void mirror(PcLink.Requests r) {
        java.util.Set<String> kept = r.asked();
        UI.post(() -> { ASKED.clear(); ASKED.addAll(kept); changed(); });
    }

    /** status.json's pc_requests (Status, the control interface's thread): those older than a day are left out */
    static List<Map<String, Object>> requestList(Context c) {
        Context a = c.getApplicationContext();   // not kept: start() alone sets up the watching
        synchronized (LOCK) {
            PcLink.Requests r = requests(a);
            if (r.drop(java.util.Collections.<String>emptyList(), System.currentTimeMillis())) { save(a, r); mirror(r); }
            return r.list();
        }
    }

    private static PcLink.Requests requests(Context c) {
        File f = new File(c.getFilesDir(), REQUESTS);
        try { return PcLink.Requests.of(f.isFile() ? new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8) : null); }
        catch (IOException e) { return PcLink.Requests.of(null); }
    }

    /** Written whole, to a temporary file renamed over the old one */
    private static void save(Context c, PcLink.Requests r) {
        File f = new File(c.getFilesDir(), REQUESTS), tmp = new File(c.getFilesDir(), REQUESTS + ".tmp");
        try {
            try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(r.text().getBytes(StandardCharsets.UTF_8)); o.getFD().sync(); }
            if (!tmp.renameTo(f)) throw new IOException("rename to " + f.getName());
        } catch (IOException e) {
            Log.w(Ctl.TAG, "pc requests not kept: " + e);
        }
    }

    // ---- Settings › Library ----

    public static boolean ignore(Context c) { return c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getBoolean("ignore", false); }

    public static void ignore(Context c, boolean on) {
        c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putBoolean("ignore", on).apply();
        read();
        if (reader != null) reader.post(Ctl::pcRequests);   // status.json's pc_ignored at once, so the PC stops (or starts) writing
    }

    /** The PC whose file counted last and when it wrote it ({name, ms}), null before the first */
    public static Object[] last(Context c) {
        SharedPreferences p = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        String name = p.getString("last_pc", null);
        return name == null ? null : new Object[] {name, p.getLong("last_at", 0)};
    }
}
