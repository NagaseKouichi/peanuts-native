package dev.peanuts.update;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.ConnectivityManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.lang.ref.WeakReference;
import java.net.HttpURLConnection;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

import dev.nxnative.android.BuildConfig;

/**
 * The app's own update (peanuts-docs/development/UPDATES.md): the check at a start and on demand (upstream's Updater asks the sources and picks the release), the download
 * (ApkDownload), and the install (Install), as one state the screens draw. The state outlives a screen: a page that is made again finds the download where it
 * is, and a process that is made again finds its files. Nothing is downloaded or installed unless the player asked for it, and no failure is without words
 * (Problem). Main thread, except where a method says otherwise.
 */
public final class Updates {
    private Updates() {}

    private static final String TAG = "nxupdate";
    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static final ExecutorService WORK = Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "app-update"); t.setDaemon(true); return t; });

    public enum Phase { /** nothing newer known */ NONE, CHECKING, /** a newer release, nothing of it asked for */ FOUND, RUNNING, /** stopped by the player */ PAUSED,
        /** downloaded and checked */ READY, /** with Android's installer */ INSTALLING, /** problem says why */ FAILED }

    /** Upstream's updater: the check and the pictures of the notes */
    public interface Source {
        /** The newest release above this app's version, null when there is none (network: off the UI thread) */
        Offer newest() throws IOException;
        /** Whether the sources list this app's own version as a pre-release (a beta), as of the last newest() */
        boolean beta();
        /** The notes of this app's own version, null when the sources do not list it (network: off the UI thread) */
        String notes() throws IOException;
        /** A picture of the notes, from a host the release's source allows; got runs on the main thread, with null when it cannot be had */
        void picture(Context c, String url, int maxEdge, java.util.function.Consumer<android.graphics.Bitmap> got);
    }

    private static Phase phase = Phase.NONE;
    private static Offer offer;
    private static Problem problem;
    private static long done, total, started, startedAt;
    private static Phase failedIn = Phase.NONE;   // what a FAILED state was doing: CHECKING, RUNNING or INSTALLING
    private static Intent confirm;                // Android's question, not yet shown or closed without an answer
    private static AtomicBoolean job = new AtomicBoolean();   // the download's stop, one object each: a stopped one that still ends is known by it
    private static boolean checkedThisStart, askedPermission, resumed;
    private static boolean runningBeta;           // the version that runs is a pre-release (Source.beta at the last check)
    private static boolean again;                 // Beta updates changed while a check ran: one more when it ends
    private static boolean waiting;               // Android's question came while the app was in the background
    private static WeakReference<Activity> front = new WeakReference<>(null);
    private static final CopyOnWriteArrayList<Runnable> LISTENERS = new CopyOnWriteArrayList<>();

    public static Phase phase() { return phase; }
    public static Offer offer() { return offer; }
    /** Why, in FAILED and PAUSED */
    public static Problem problem() { return problem; }
    public static Phase failedIn() { return failedIn; }
    public static long done() { return done; }
    public static long total() { return total; }
    /** Whether the version that runs is a beta (a pre-release), as of the last check */
    public static boolean runningBeta() { return runningBeta; }

    /** Seconds the download still takes at its speed so far, -1 when it is too early to say */
    public static long left() {
        long ms = SystemClock.elapsedRealtime() - startedAt, got = done - started;
        return phase != Phase.RUNNING || ms < 3000 || got < 1 << 20 ? -1 : (total - done) * ms / got / 1000;
    }

    /** r runs at every change, on the main thread */
    public static void listen(Runnable r) { LISTENERS.addIfAbsent(r); }
    public static void unlisten(Runnable r) { LISTENERS.remove(r); }

    private static void set(Phase p, Problem why) {
        phase = p;
        problem = why;
        for (Runnable r : LISTENERS) r.run();
    }

    private static void fail(Phase in, Problem why) {
        Log.w(TAG, "update: " + why.getMessage());
        failedIn = in;
        set(Phase.FAILED, why);
    }

    private static File dir(Context c) { return new File(c.getCacheDir(), "app-update"); }
    private static File notesDir(Context c) { return new File(c.getFilesDir(), "peanuts/update"); }
    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences("peanuts_update", Context.MODE_PRIVATE); }
    private static boolean gone(Activity a) { return a == null || a.isFinishing() || a.isDestroyed(); }

    // ---- The check

    /** Home's start, once a process: leftovers go, then the check; open runs when a newer release should show its page (not one whose page was shown or that was skipped) */
    public static void onStart(Activity a, Source src, boolean available, Runnable open) {
        if (checkedThisStart) return;
        checkedThisStart = true;
        a.getApplication().registerActivityLifecycleCallbacks(FRONT);
        front = new WeakReference<>(a);
        Context app = a.getApplicationContext();
        WORK.execute(() -> {
            try { tidy(app); } catch (RuntimeException e) { Log.w(TAG, "update: " + e); }
            if (!available) return;
            Offer got; boolean own;
            try { got = src.newest(); own = src.beta(); }
            catch (Throwable e) { Log.w(TAG, "update check failed: " + Problem.of(e, true).getMessage()); return; }   // silent: nobody asked
            UI.post(() -> {
                if (phase != Phase.NONE) return;   // the player checked meanwhile
                runningBeta = own;
                found(app, got);
                if (got == null || gone(a) || got.tag.equals(prefs(app).getString("skipped", null)) || got.tag.equals(prefs(app).getString("shown", null))) return;
                if (dev.peanuts.build.ReuseCheck.gameRunning(app)) return;
                open.run();
            });
        });
    }

    /** Settings › App › Updates, About: asks now. CHECKING, then FOUND, NONE or FAILED */
    public static void check(Context c, Source src) { check(c, src, false); }

    /** quiet: nobody asked, so a check that fails leaves the state as it was */
    private static void check(Context c, Source src, boolean quiet) {
        if (phase == Phase.CHECKING || phase == Phase.RUNNING || phase == Phase.INSTALLING) return;
        Context app = c.getApplicationContext();
        Phase before = phase; Problem why = problem;
        set(Phase.CHECKING, null);
        Thread t = new Thread(() -> {   // not WORK: a stopped download may still hold it
            Offer got = null; Problem bad = null; boolean own = runningBeta;
            try { got = src.newest(); own = src.beta(); }
            catch (Throwable e) { bad = Problem.of(e, true); }
            Offer o = got; Problem p = bad; boolean beta = own;
            UI.post(() -> {
                if (phase != Phase.CHECKING) return;
                if (p == null) { runningBeta = beta; found(app, o); }
                else if (quiet) { Log.w(TAG, "update check failed: " + p.getMessage()); if (offer == null) set(Phase.NONE, null); else set(before, why); }   // a beta dropped meanwhile leaves nothing to go back to
                else fail(Phase.CHECKING, p);
                if (again) { again = false; check(app, src, true); }
            });
        }, "app-update-check");
        t.setDaemon(true);
        t.start();
    }

    /** A check's answer: what is in hand of that release decides the state */
    private static void found(Context c, Offer o) {
        if (o != null && o.beta && !dev.peanuts.PeanutsPrefs.betaUpdates(c)) o = null;   // Beta updates went off while the check ran
        offer = o;
        if (o == null) {
            done = total = 0;
            WORK.execute(() -> ApkDownload.clear(dir(c)));   // of a version that is not newer any more
            set(Phase.NONE, null);
            return;
        }
        total = o.apk.size;
        done = o.apk.sha256 == null ? 0 : ApkDownload.have(dir(c), o.apk);
        boolean whole = done == total && ApkDownload.apk(dir(c)).isFile();
        set(whole ? Phase.READY : done > 0 ? Phase.PAUSED : Phase.FOUND, done > 0 && !whole ? new Problem(Problem.Why.CANCELLED, "from an earlier start") : null);
    }

    /**
     * Settings › App › Beta updates changed. Off: a beta on offer goes at once, with what is downloaded of it, unless Android installs it already (the player
     * said yes to it). Then a quiet check, also when it went on: the offer is what the switch says now, not what it said at the start.
     */
    public static void betaChanged(Context c, Source src, boolean on) {
        if (phase == Phase.INSTALLING) return;
        if (!on && offer != null && offer.beta) {
            Context app = c.getApplicationContext();
            job.set(true);   // a download of it stops; its end finds the state changed and leaves it
            WORK.execute(() -> ApkDownload.clear(dir(app)));
            offer = null;
            done = total = 0;
            set(phase == Phase.CHECKING ? Phase.CHECKING : Phase.NONE, null);
        }
        if (phase == Phase.CHECKING) again = true;
        else if (phase != Phase.RUNNING) check(c, src, true);   // a full release that downloads goes on
    }

    /** The page was shown for this release: it does not open by itself again */
    public static void shown(Context c) { if (offer != null) prefs(c).edit().putString("shown", offer.tag).apply(); }

    /** Not this version: no hint of it until the next one; a check on demand still shows it */
    public static void skip(Context c) { if (offer != null) prefs(c).edit().putString("skipped", offer.tag).apply(); }

    /** A newer release the player has not skipped (Home's hint) */
    public static boolean hint(Context c) { return offer != null && phase != Phase.NONE && phase != Phase.CHECKING && !offer.tag.equals(prefs(c).getString("skipped", null)); }

    /** Off the UI thread: what earlier versions and an install that is done left behind */
    private static void tidy(Context c) {
        Install.abandon(c);
        File old = new File(c.getCacheDir(), "updates");   // where 0.1.10 and older kept a download
        File[] l = old.listFiles();
        if (l != null) { for (File f : l) if (!f.delete()) Log.w(TAG, "could not delete " + f); old.delete(); }
        ApkDownload.Want w = ApkDownload.kept(dir(c));
        if (w == null || w.tag.equals(prefs(c).getString("installing", null)) && BuildConfig.VERSION_NAME.equals(prefs(c).getString("installing_version", null))) ApkDownload.clear(dir(c));
    }

    // ---- The download

    /** Downloads the release, or goes on; metered: the player said yes to this network's cost */
    public static void download(Context c, boolean metered) {
        if (offer == null || phase == Phase.RUNNING || phase == Phase.INSTALLING || phase == Phase.CHECKING) return;
        Context app = c.getApplicationContext();
        Offer o = offer;
        AtomicBoolean mine = new AtomicBoolean();
        job = mine;
        started = done;
        startedAt = SystemClock.elapsedRealtime();
        set(Phase.RUNNING, null);
        WORK.execute(() -> {
            Problem bad = null;
            try {
                ApkDownload.run(dir(app), o.apk, o.apkHost, TestRelease.on != null ? TestRelease.on : new HttpWeb(), new Phone(app, metered, mine), (n, all) -> UI.post(() -> {
                    if (phase != Phase.RUNNING || job != mine) return;
                    if (n < done) { started = n; startedAt = SystemClock.elapsedRealtime(); }   // from the start again
                    done = n;
                    for (Runnable r : LISTENERS) r.run();
                }), mine::get);
                Install.check(app, ApkDownload.apk(dir(app)));
            }
            catch (Problem e) { bad = e; }
            catch (RuntimeException e) { bad = Problem.of(e, false); }
            Problem p = bad;
            UI.post(() -> {
                if (job != mine || phase != Phase.RUNNING) return;   // paused, deleted or started again meanwhile
                done = ApkDownload.have(dir(app), o.apk);
                if (p == null) { set(Phase.READY, null); ready(); }
                else if (p.why == Problem.Why.CANCELLED) set(Phase.PAUSED, p);
                else fail(Phase.RUNNING, p);
            });
        });
    }

    /** Stops the download; what came is kept */
    public static void pause() {
        if (phase != Phase.RUNNING) return;
        job.set(true);
        set(Phase.PAUSED, new Problem(Problem.Why.CANCELLED, "by the player"));
    }

    /** Stops and deletes the download */
    public static void discard(Context c) {
        if (phase == Phase.INSTALLING) return;
        Context app = c.getApplicationContext();
        job.set(true);
        WORK.execute(() -> ApkDownload.clear(dir(app)));
        done = 0;
        set(offer == null ? Phase.NONE : Phase.FOUND, null);
    }

    /** A finished download installs at once only when its page is still there; else the player taps Install */
    private static void ready() {
        Activity a = front.get();
        if (!gone(a) && onPage) install(a);
    }

    private static boolean onPage;
    /** The update's page shows (the download's end goes on to Android's question) */
    public static void onPage(boolean on) { onPage = on; }

    private static final class Phone implements ApkDownload.Device {
        private final Context c;
        private final boolean metered;
        private final AtomicBoolean stop;
        Phone(Context c, boolean metered, AtomicBoolean stop) { this.c = c; this.metered = metered; this.stop = stop; }
        @Override public long free() { return c.getCacheDir().getUsableSpace(); }
        @Override public void network() throws Problem {
            ConnectivityManager cm = c.getSystemService(ConnectivityManager.class);
            if (cm == null) return;
            try {
                if (cm.getActiveNetwork() == null && TestRelease.on == null) throw new Problem(Problem.Why.OFFLINE, "no network");
                if (!metered && (cm.isActiveNetworkMetered() || TestRelease.metered())) throw new Problem(Problem.Why.METERED, "");
            } catch (SecurityException e) { Log.w(TAG, "network: " + e); }
        }
        @Override public void sleep(long ms) throws InterruptedException { for (long t = 0; t < ms && !stop.get(); t += 100) Thread.sleep(100); }
        @Override public long nowSeconds() { return System.currentTimeMillis() / 1000; }
    }

    /** The releases list's answer (Updater.open): throws why it is not one */
    public static void listAnswer(HttpURLConnection h) throws IOException {
        int code = h.getResponseCode();
        if (code == 200) return;
        Problem p = code == 403 || code == 429 ? ApkDownload.limited(HttpWeb.answer(h, code), System.currentTimeMillis() / 1000) : new Problem(Problem.Why.SERVER, "HTTP " + code);
        h.disconnect();
        throw p;
    }

    // ---- The install

    /** Hands the download to Android, which asks the player. Says why when something runs, or when installs from this app are not allowed yet */
    public static void install(Activity a) {
        if (offer == null || phase == Phase.RUNNING || phase == Phase.CHECKING) return;
        Context app = a.getApplicationContext();
        if (phase == Phase.INSTALLING) { if (confirm != null) ask(a); return; }
        Offer o = offer;
        try { Install.free(app); } catch (Problem p) { fail(Phase.INSTALLING, p); return; }
        if (!app.getPackageManager().canRequestPackageInstalls()) { fail(Phase.INSTALLING, new Problem(Problem.Why.NOT_ALLOWED, "")); return; }
        set(Phase.INSTALLING, null);
        prefs(app).edit().putString("installing", o.tag).putString("installing_version", o.version).apply();
        keepNotes(app, o);
        WORK.execute(() -> {
            Problem bad = null;
            File apk = ApkDownload.apk(dir(app));
            try {
                if (!apk.isFile() || apk.length() != o.apk.size) throw new Problem(Problem.Why.MISMATCH, "the file is gone");   // Android may empty the cache
                Install.check(app, apk);
                Install.commit(app, apk, o.apk.sha256, TOLD);
            }
            catch (Problem e) { bad = e; }
            catch (RuntimeException e) { bad = new Problem(Problem.Why.INSTALLER, e.toString()); }
            if (bad == null) return;
            if (bad.why == Problem.Why.MISMATCH) ApkDownload.clear(dir(app));
            Problem p = bad;
            UI.post(() -> { if (phase == Phase.INSTALLING) { done = ApkDownload.have(dir(app), o.apk); fail(Phase.INSTALLING, p); } });
        });
    }

    private static final Install.Told TOLD = new Install.Told() {
        @Override public void ask(Intent i) {
            confirm = i;
            Activity a = front.get();
            if (resumed && !gone(a)) Updates.ask(a); else waiting = true;   // when the app is in front again: Android drops a screen opened from the background
        }
        @Override public void done() { confirm = null; Log.i(TAG, "update installed"); }
        @Override public void failed(Problem p) { confirm = null; if (phase == Phase.INSTALLING) fail(Phase.INSTALLING, p); }
    };

    private static void ask(Activity a) {
        try { a.startActivity(confirm); }
        catch (RuntimeException e) { confirm = null; fail(Phase.INSTALLING, new Problem(Problem.Why.INSTALLER, e.toString())); }
    }

    /** Android's question waits for an answer (the page's button shows it again) */
    public static boolean asks() { return phase == Phase.INSTALLING && confirm != null; }

    /** The app's screen in front: Android's question that came while there was none, and the way back from "Install unknown apps" */
    private static final Application.ActivityLifecycleCallbacks FRONT = new Application.ActivityLifecycleCallbacks() {
        @Override public void onActivityResumed(Activity a) {
            front = new WeakReference<>(a);
            resumed = true;
            if (waiting) { waiting = false; if (asks()) ask(a); return; }
            if (!askedPermission) return;
            askedPermission = false;
            if (phase == Phase.FAILED && problem.why == Problem.Why.NOT_ALLOWED && a.getPackageManager().canRequestPackageInstalls()) install(a);
        }
        @Override public void onActivityPaused(Activity a) { resumed = false; }
        @Override public void onActivityCreated(Activity a, Bundle b) { }
        @Override public void onActivityStarted(Activity a) { }
        @Override public void onActivityStopped(Activity a) { }
        @Override public void onActivitySaveInstanceState(Activity a, Bundle b) { }
        @Override public void onActivityDestroyed(Activity a) { }
    };

    /** Android's "Install unknown apps" page for this app; resume goes on */
    public static void openPermission(Activity a) {
        askedPermission = true;
        open(a, new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + a.getPackageName())));
    }

    public static void openStorage(Activity a) { open(a, new Intent(Settings.ACTION_INTERNAL_STORAGE_SETTINGS)); }

    /** The release in the browser */
    public static void openPage(Activity a) { if (offer != null && offer.page != null) open(a, new Intent(Intent.ACTION_VIEW, Uri.parse(offer.page + "/tag/" + Uri.encode(offer.tag)))); }

    private static void open(Activity a, Intent i) {
        try { a.startActivity(i); }
        catch (RuntimeException e) { android.widget.Toast.makeText(a, "This device has no app for that.", android.widget.Toast.LENGTH_LONG).show(); }
    }

    // ---- What's new in the version in hand

    private static void keepNotes(Context c, Offer o) { keepNotes(c, o.version, o.notes); }

    private static void keepNotes(Context c, String version, String notes) {
        try {
            File d = notesDir(c);
            Files.createDirectories(d.toPath());
            Files.write(new File(d, "next.md").toPath(), (version + "\n" + (notes == null ? "" : notes)).getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) { Log.w(TAG, "notes not kept: " + e); }   // only What's new after the update is lost
    }

    /** The notes of the version that runs, kept when it was installed by its update; null when there are none. Reads a file */
    public static String notes(Context c) {
        File f = new File(notesDir(c), "next.md");
        try {
            if (!f.isFile() || f.length() > 1 << 20) return null;
            String s = new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8);
            int n = s.indexOf('\n');
            return n > 0 && s.substring(0, n).equals(BuildConfig.VERSION_NAME) && s.length() > n + 1 ? s.substring(n + 1) : null;
        } catch (IOException e) { return null; }
    }

    /** The changelog of the version that runs */
    public interface Changelog {
        /** On the main thread: its notes (null: the releases do not list this version), or why they did not come */
        void got(String notes, Problem bad);
    }

    /** The notes of the version that runs: those kept, else asked of the sources once and kept (Settings' Changelog: the player asked for it) */
    public static void changelog(Context c, Source src, Changelog then) {
        Context app = c.getApplicationContext();
        Thread t = new Thread(() -> {
            String s = notes(app);
            Problem bad = null;
            if (s == null && src != null) {
                try {
                    s = src.notes();
                    if (s != null && !s.trim().isEmpty()) keepNotes(app, BuildConfig.VERSION_NAME, s);
                } catch (Throwable e) { bad = Problem.of(e, true); Log.w(TAG, "changelog: " + bad.getMessage()); }
            }
            String got = s; Problem p = bad;
            UI.post(() -> then.got(got, p));
        }, "app-update-notes");
        t.setDaemon(true);
        t.start();
    }

    /** Test builds: an offer that did not come from a check (UpdatePage.sample) */
    public static void sample(Offer o) { if (!BuildConfig.NX_RELEASE && phase != Phase.RUNNING && phase != Phase.INSTALLING) { offer = o; done = 0; total = o.apk.size; set(Phase.FOUND, null); } }

    /** True once after an update to the version that runs (its pop-up) */
    public static boolean justUpdated(Context c) {
        String v = prefs(c).getString("running", null);
        if (BuildConfig.VERSION_NAME.equals(v)) return false;
        prefs(c).edit().putString("running", BuildConfig.VERSION_NAME).apply();
        return v != null;
    }
}
