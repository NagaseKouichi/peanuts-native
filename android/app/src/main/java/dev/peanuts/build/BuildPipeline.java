package dev.peanuts.build;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.io.File;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.CopyOnWriteArrayList;

/**
 * The library's Build button (dev.peanuts.ui.BuildPort → here): {@link #start} hands a {@link BuildRequest} to {@link BuildService} (a foreground service in this
 * process) and keeps the sheet's {@link BuildListener} for it; the service reports through {@link #progress}/{@link #finish}, delivered on the main thread. The
 * listener is held weakly in effect: {@link #detach} drops it when the sheet goes away (the notification still shows the build), {@link #attach} binds a new one
 * to a running build (the sheet reopened). One build runs at a time; one asked while another runs or waits goes into the build queue ({@link BuildQueue}, issue
 * #348) and starts when its turn comes. The ids are the queue's, kept in its file, so a screen made after the app's process ended still finds its build.
 * {@link #watch} tells the library of every change of the queue (a game added, started, ended, removed, a wait).
 */
public final class BuildPipeline {
    private static final String TAG = Prepare.TAG;
    private static final Map<Integer, BuildListener> LISTENERS = new ConcurrentHashMap<>();
    private static final List<Runnable> WATCHERS = new CopyOnWriteArrayList<>();
    private static volatile BuildQueue queue;
    private static volatile BuildHistory history;
    private static volatile String waitReason;
    private static volatile int waitingFor;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static volatile int running;
    private static volatile String lastStep = "", lastDetail = "";
    private static volatile int lastPercent;
    // What only a listener knew before: which game the build is for, when it started and how the last one ended (the control interface's status file reads them)
    private static volatile String title = "", name = "", endMessage = "", endCode = "";
    private static volatile long startedAt, endedAt;
    private static volatile Boolean endOk;

    private BuildPipeline() {}

    /** The launch intent's extra that opens the Builds page (a build's notification), its value the tab: "now" or "history" */
    public static final String OPEN_BUILDS = "dev.peanuts.builds";

    /** The running build, or the last one of this process, for dev.peanuts.ctl's status file; null when none was started */
    public static java.util.Map<String, Object> snapshot() {
        if (startedAt == 0) return null;
        java.util.Map<String, Object> m = new java.util.LinkedHashMap<>();
        boolean runs = running != 0;
        m.put("running", runs);
        m.put("title_id", title);
        m.put("name", name);
        m.put("step", lastStep);
        m.put("percent", lastPercent);
        m.put("detail", lastDetail);
        m.put("started", startedAt);
        if (!runs && endOk != null) {
            m.put("ended", endedAt);
            m.put("failed", !endOk);
            if (!endOk) { m.put("error", endMessage); m.put("code", endCode); }
        }
        return m;
    }

    /** The queue for dev.peanuts.ctl's status file: each game with its state and place, and what the queue waits for; null before the queue was read */
    public static Map<String, Object> queueSnapshot() {
        BuildQueue q = queue;
        if (q == null) return null;
        Map<String, Object> m = new java.util.LinkedHashMap<>();
        java.util.List<Map<String, Object>> rows = new java.util.ArrayList<>();
        for (BuildQueue.Item i : q.items()) {
            Map<String, Object> r = new java.util.LinkedHashMap<>();
            r.put("id", i.id);
            r.put("title_id", i.titleId());
            r.put("name", i.name());
            r.put("state", i.state);
            r.put("place", q.place(i));
            r.put("tries", i.tries);
            if (i.stopped()) { r.put("code", i.code); r.put("error", i.message); r.put("step", i.step); }
            rows.add(r);
        }
        m.put("items", rows);
        m.put("total", q.total());
        m.put("waiting_for", waitReason);
        return m;
    }

    /** The queue of this process, read from its file once (a "running" game in it is one the last process did not live to finish: it goes first again) */
    public static BuildQueue queue(Context c) {
        BuildQueue q = queue;
        if (q != null) return q;
        synchronized (BuildPipeline.class) {
            if (history == null) history = new BuildHistory(new File(c.getApplicationContext().getFilesDir(), BuildHistory.FILE));
            if (queue == null) queue = new BuildQueue(new File(c.getApplicationContext().getFilesDir(), BuildQueue.FILE));
            return queue;
        }
    }

    /** The builds that ended on this device (Builds › History, the Build area's time), read from its file once */
    public static BuildHistory history(Context c) {
        BuildHistory h = history;
        if (h != null) return h;
        queue(c);
        return history;
    }

    /** The queue when it was read already, else null (for a caller without a Context) */
    public static BuildQueue queueNow() { return queue; }

    /** Called on the main thread whenever the queue changes (one watcher a screen that shows it; the library's is registered once a process) */
    public static void watch(Runnable r) { if (r != null && !WATCHERS.contains(r)) WATCHERS.add(r); }

    static void changed() {
        // changes that come before the watchers ran are told once: each watcher reads the queue as it is then (Home is drawn again once, not once a change)
        if (TELL.compareAndSet(false, true)) MAIN.post(() -> { TELL.set(false); for (Runnable r : WATCHERS) r.run(); });
        dev.peanuts.ctl.Ctl.progress();
        told();
    }

    // ---- The screens that follow a build as it goes (the Builds page, a game's Build area): its progress and every change, at most four times a second ----

    private static final List<Runnable> OBSERVERS = new CopyOnWriteArrayList<>();
    private static final java.util.concurrent.atomic.AtomicBoolean SEEN = new java.util.concurrent.atomic.AtomicBoolean();

    /** Called on the main thread when the running build moves on or the queue changes (one observer a screen that shows it; unobserve when it goes) */
    public static void observe(Runnable r) { if (r != null && !OBSERVERS.contains(r)) OBSERVERS.add(r); }

    public static void unobserve(Runnable r) { OBSERVERS.remove(r); }

    static void told() {
        if (!OBSERVERS.isEmpty() && SEEN.compareAndSet(false, true)) MAIN.postDelayed(() -> { SEEN.set(false); for (Runnable r : OBSERVERS) r.run(); }, 250);
    }

    // ---- The running build's steps, timed (Builds › Now shows them; BuildHistory keeps them for BuildTime) ----

    private static final Object CLOCK = new Object();
    private static int clockId, stage = -1, lastStage = -1, shaders;
    private static long stageAt, stageDone, stageTotal;
    private static final long[] stageMs = new long[BuildHistory.STEPS];

    /** A build starts: its clock from nothing */
    private static void clockStart(int id) {
        synchronized (CLOCK) {
            clockId = id;
            stage = -1;
            lastStage = -1;
            shaders = 0;
            stageAt = 0;
            stageDone = 0;
            stageTotal = 0;
            java.util.Arrays.fill(stageMs, -1);
        }
    }

    /** The running build is in this step now (BuildHistory's constants); the step before it is timed. A step never goes back */
    private static void clockStage(int s, long done, long total) {
        synchronized (CLOCK) {
            if (s < stage) return;
            long now = android.os.SystemClock.elapsedRealtime();
            if (s != stage) {
                if (stage >= 0 && stageAt > 0) stageMs[stage] = Math.max(0, stageMs[stage]) + (now - stageAt);
                stage = s;
                stageAt = now;
            }
            stageDone = done;
            stageTotal = total;
            lastStage = s;
            if (s == BuildHistory.SHADERS && total > shaders) shaders = (int) Math.min(Integer.MAX_VALUE, total);   // its largest count: the shaders (its last stage counts libraries)
        }
    }

    /**
     * Prepare's step (its STEP_TEXT index: checking the game files, the code, finding the shaders, making them, finishing up) as the running build reports it.
     * Checking the files is timed with the code: it takes seconds
     */
    static void prepareStage(int si, long done, long total) {
        if (running == 0) return;   // a build with mods (Prepare.runModded) is timed apart
        int s = si <= 1 ? BuildHistory.CODE : si == 2 ? BuildHistory.FIND : si == 3 ? BuildHistory.SHADERS : BuildHistory.FINISH;
        clockStage(s, si == 0 ? 0 : done, si == 0 ? 0 : total);
        told();
    }

    /** The step the running build is in (BuildHistory's constants), -1 before the first */
    public static int stage() { synchronized (CLOCK) { return running != 0 && clockId == running ? stage : -1; } }

    /** The running build's percent by time (BuildService hands it over as the build starts): each step's own percent for Builds › Now */
    private static volatile BuildPercent runPercent;

    static void percent(BuildPercent p) { runPercent = p; }

    /** How far the running build is inside its step, 0 to 1, -1 when its step does not say: BuildPercent's step percent, else the step's count */
    public static double stageFraction() {
        BuildPercent p = runPercent;
        int s;
        synchronized (CLOCK) {
            if (running == 0 || clockId != running) return -1;
            s = stage;
            if (p == null || s < 0) return stageTotal > 0 ? Math.min(1.0, stageDone / (double) stageTotal) : -1;
        }
        int sp = p.stepPercent(part(s));
        return sp < 0 ? -1 : sp / 100.0;
    }

    /** The running build's time left in ms, as its percent plans it (BuildPercent), -1 when no build runs or none is planned yet */
    public static long leftMs() {
        BuildPercent p = runPercent;
        synchronized (CLOCK) { if (p == null || running == 0 || clockId != running) return -1; }
        double s = p.secondsLeft();
        return s > 0 && !Double.isInfinite(s) ? Math.round(s * 1000) : -1;
    }

    /** BuildPercent's part for a step of the history (the code is the rewrite: the check of the files before it takes seconds) */
    static int part(int step) {
        switch (step) {
            case BuildHistory.IMPORT: return BuildPercent.IMPORT;
            case BuildHistory.CODE: return BuildPercent.REWRITE;
            case BuildHistory.FIND: return BuildPercent.SPLIT;
            case BuildHistory.SHADERS: return BuildPercent.SHADERS;
            case BuildHistory.FINISH: return BuildPercent.PACK;
            default: return BuildPercent.COMPANION;
        }
    }

    /** How long each step of the running build took (ms), -1 for one not done yet; the step it is in counts up to now */
    public static long[] stageTimes() {
        synchronized (CLOCK) {
            long[] t = stageMs.clone();
            if (running != 0 && clockId == running && stage >= 0 && stageAt > 0) t[stage] = Math.max(0, t[stage]) + (android.os.SystemClock.elapsedRealtime() - stageAt);
            return t;
        }
    }

    /** A build of the queue ended (ready, or stopped for good: not a pause that put it back): into the history, with its steps' times when it ran here */
    private static void record(int id) {
        BuildHistory h = history;
        BuildQueue q = queue;
        BuildQueue.Item it = q == null ? null : q.get(id);
        if (h == null || it == null || !(it.ready() || it.stopped())) return;
        BuildHistory.Record r = new BuildHistory.Record();
        r.id = it.id;
        r.batch = it.batch;
        r.titleId = it.titleId();
        r.name = it.name();
        r.result = it.ready() ? BuildHistory.READY : BuildHistory.STOPPED;
        r.code = it.code;
        r.message = it.message;
        r.started = it.started;
        r.ended = it.ended > 0 ? it.ended : System.currentTimeMillis();
        r.percent = it.ready() ? 100 : lastPercent;
        if (it.request.needsImport()) r.importBytes = importBytes(it.request);
        BuildPercent p = runPercent;
        synchronized (CLOCK) {
            if (clockId == id) {
                int at = lastStage;
                if (stage >= 0 && stageAt > 0) stageMs[stage] = Math.max(0, stageMs[stage]) + (android.os.SystemClock.elapsedRealtime() - stageAt);   // the step it was in, to its end
                System.arraycopy(stageMs, 0, r.ms, 0, BuildHistory.STEPS);
                if (p != null) ran(r, p);
                if (!it.ready() && at >= 0) r.ms[at] = -1;   // a step it did not finish is no time of that step
                r.stage = it.ready() ? -1 : at;
                r.shaders = shaders;
                clockId = 0;
                stage = -1;
                stageAt = 0;
            }
        }
        h.add(r);
        if (h.saveFailed != null) Log.w(TAG, "history: its file could not be written (" + h.saveFailed + ")");
    }

    /**
     * Only what ran in this run is a time of this device (BuildPercent.seconds: a part's seconds while it ran, pauses left out): a step the build found done
     * already (a .nup imported earlier, code rewritten by an earlier run) took no time here and is no time of that step, and an import that did not run
     * measures no bytes. The code step is the check of the files and the rewrite, also where the rewrite ran beside the split
     */
    private static void ran(BuildHistory.Record r, BuildPercent p) {
        for (int s = 0; s < BuildHistory.STEPS; s++) {
            double sec = s == BuildHistory.CODE ? p.seconds(BuildPercent.IDENTIFY) + p.seconds(BuildPercent.REWRITE) : p.seconds(part(s));
            r.ms[s] = sec > 0 ? Math.round(sec * 1000) : -1;
        }
        if (r.ms[BuildHistory.IMPORT] < 0) r.importBytes = 0;
    }

    /** The bytes a build imports (its files as they are on the storage: what BuildTime measures the import by) */
    public static long importBytes(BuildRequest r) {
        long n = 0;
        for (File f : r.inputs()) n += f.length();
        return n;
    }

    /** A build with mods ended (ModBuildPipeline): into the history, untimed */
    static void recordMods(int id, String titleId, String gameName, long started, boolean ok, String message, String code) {
        BuildHistory h = history;
        if (h == null || titleId == null || titleId.isEmpty()) return;
        BuildHistory.Record r = new BuildHistory.Record();
        r.id = id;
        r.titleId = titleId;
        r.name = gameName == null ? "" : gameName;
        r.result = ok ? BuildHistory.READY : BuildHistory.STOPPED;
        r.code = ok ? "" : code == null ? BuildListener.OTHER : code;
        r.message = message == null ? "" : message;
        r.mods = true;
        r.started = started;
        r.ended = System.currentTimeMillis();
        h.add(r);
        changed();
    }

    /** Builds › Up next: Move up (-1) or Move down (+1) a waiting game; false when it cannot */
    public static boolean move(Context ctx, int id, int delta) {
        boolean ok = queue(ctx).move(id, delta);
        if (ok) changed();
        return ok;
    }

    /** Builds › Up next: Build next, right after the game that builds now; false when it cannot */
    public static boolean first(Context ctx, int id) {
        boolean ok = queue(ctx).first(id);
        if (ok) changed();
        return ok;
    }

    /** Builds › History: Dismiss on a stopped build (and its stopped card in the queue, when it still has one) */
    public static void dismiss(Context ctx, BuildHistory.Record r) {
        if (r == null) return;
        history(ctx).remove(r.id, r.ended);
        BuildQueue.Item it = queue(ctx).get(r.id);
        if (it != null && it.stopped() && it.titleId().equalsIgnoreCase(r.titleId)) queue(ctx).remove(r.id);
        changed();
    }
    private static final java.util.concurrent.atomic.AtomicBoolean TELL = new java.util.concurrent.atomic.AtomicBoolean();

    /** Whether a build runs or one waits in the queue: another build (with mods, upstream's own Prepare) waits for this to end */
    public static boolean busy() {
        BuildQueue q = queue;
        return running != 0 || q != null && (q.running() != null || q.next() != null && !q.held());   // a paused queue runs nothing: it holds nobody up
    }

    /** Whether a game builds or waits in the queue, paused or not (the sheet's Build then adds to it) */
    public static boolean queueing() {
        BuildQueue q = queue;
        return running != 0 || q != null && q.active();
    }

    /** What the queue waits for before its next game (BuildQueue.WAIT_*), null when it does not wait */
    public static String waitReason() { return waitReason; }

    // The build card's Go on anyway (GitHub #803): the game whose job waits in a heat pause that Go on anyway lifts (Prepare reads it from job.json), null when none
    private static volatile String heatPaused;

    static void heatPaused(String titleId) {
        String was = heatPaused;
        heatPaused = titleId;
        if (titleId == null ? was != null : !titleId.equals(was)) changed();
    }

    /** Whether the build card of this game offers Go on anyway now */
    public static boolean goOnOffered(String titleId) { String t = heatPaused; return t != null && t.equalsIgnoreCase(titleId); }

    /** The build card's Go on anyway: the packer's heat pause is lifted for this job, as the build notification's Go on anyway does (remembered for the device, #93) */
    public static void goOnAnyway(Context ctx) {
        try { ctx.startService(Upstream.packGoOn(ctx)); }
        catch (ClassNotFoundException | RuntimeException e) { Log.w(TAG, "go on anyway: " + e); }
    }

    /** A setting the queue's wait reads changed (Settings › Library › Builds): a service that waits looks again now, not at its next round; a queue parked for the night starts again */
    public static void lookAgain(Context ctx) {
        if (!BuildService.alive) { resume(ctx); return; }
        try { ctx.startService(BuildService.run(ctx)); }
        catch (RuntimeException e) { Log.w(TAG, "queue: look again: " + e); }
    }

    /** Whether Android lets the app set exact alarms (Alarms & reminders): Overnight's alarm then parks the queue until the night (BuildService.nightAlarm) */
    public static boolean exactAlarms(Context ctx) {
        android.app.AlarmManager am = ctx.getSystemService(android.app.AlarmManager.class);
        return am != null && am.canScheduleExactAlarms();
    }

    /** The game the queue waits to start, 0 when it does not wait */
    public static int waitingFor() { return waitingFor; }

    /** The service: the queue waits for reason before the game of id (null, 0: it waits no more) */
    static void waiting(String reason, int id) {
        String was = waitReason;
        waitReason = reason;
        waitingFor = reason == null ? 0 : id;
        if (reason != null && running == id) running = 0;   // the game start() took for started waits first: it is no build that runs
        if (was == null ? reason != null : !was.equals(reason)) changed();
    }

    /** The service: a game of the queue starts now (its listener, if a screen holds one, hears its progress) */
    static void started(int id, String titleId, String gameName) {
        synchronized (CLOCK) { if (clockId != id) clockStart(id); }
        running = id;
        lastStep = "import"; lastPercent = 0; lastDetail = "Starting";
        title = titleId == null ? "" : titleId; name = gameName == null ? "" : gameName; startedAt = System.currentTimeMillis(); endOk = null;
        changed();
    }

    /** The service could not come to the front (Android refused it in the background): the queue keeps its games, the app's next start goes on with them */
    static void notStarted() {
        running = 0;
        changed();
    }

    /** The app's screen came up: a queue that a killed process left (or that Android did not let start) goes on */
    public static void resume(Context ctx) {
        BuildQueue q = queue(ctx);
        if (BuildService.alive || q.next() == null || q.held()) return;
        Log.i(TAG, "queue: going on with " + q.waiting().size() + " waiting game(s)");
        try { ctx.getApplicationContext().startForegroundService(BuildService.run(ctx)); }
        catch (RuntimeException e) { Log.w(TAG, "queue: the build service did not start: " + e); }
    }

    /** A waiting game leaves the queue, or a stopped game's card goes (Remove, Dismiss); false when it runs or is not there */
    public static boolean remove(Context ctx, int id) {
        boolean ok = queue(ctx).remove(id);
        if (ok) changed();
        if (ok && !BuildService.alive) BuildService.unpark(ctx);   // the last game a queue parked for the night waited with
        return ok;
    }

    /** Pause (the control interface's job pause): the game that builds stops between steps and goes on first at Resume; the queue keeps its games */
    public static void pause(Context ctx) {
        try { ctx.startService(new android.content.Intent(ctx, BuildService.class).setAction(BuildService.ACTION_PAUSE)); }
        catch (RuntimeException e) { Log.w(TAG, "pause: " + e); }
    }

    /** Resume after a pause: the queue goes on with its first game */
    public static void release(Context ctx) {
        BuildQueue q = queue(ctx);
        q.release();
        changed();
        if (q.next() == null) return;
        try { ctx.getApplicationContext().startForegroundService(BuildService.run(ctx)); }   // a service still alive takes it as well: its worker, or a new one
        catch (RuntimeException e) { Log.w(TAG, "queue: the build service did not start: " + e); }
    }

    /**
     * A paused queue whose first game's job runs again in the packer (the Resume of upstream's Prepare card on Home, which starts the packer itself): the queue
     * goes on as well, and its build follows that job (Prepare resumes a running job). Home calls it as it draws, and every 30 s
     */
    public static void followPacker(Context c) {
        BuildQueue q = queue;
        BuildQueue.Item first = q == null || !q.held() ? null : q.next();
        if (first == null) return;
        try {
            File jf = Upstream.jobRemembered(c);
            if (jf == null || !jf.isFile()) return;
            Object j = Upstream.jobRead(jf);
            if (!first.titleId().equalsIgnoreCase(Upstream.jobTitle(j))) return;
            String st = Upstream.jobState(j);
            // it runs again, or it was run to its end after the pause began (a short job ends before the next look)
            boolean on = "running".equals(st) && dev.peanuts.GameReturn.processAlive(c, ":pack", -1) || "done".equals(st) && Upstream.jobUpdated(j) > q.heldAt();
            if (!on) return;
        } catch (ReflectiveOperationException | RuntimeException e) { return; }
        Log.i(TAG, "queue: " + first.name() + "'s job runs again in the packer: the paused queue goes on");
        release(c);
    }

    /**
     * The title IDs of the other programs of a game this app has profiles for ("" for none): SONIC X SHADOW GENERATIONS' Sonic Generations is its program 1.
     * Such a game is never played from its NSP/XCI directly, which reads program 0 only: its build imports one .nup for all of them (BuildService.directTakes, #2603)
     */
    public static String otherPrograms(String titleId) { return Upstream.otherPrograms(titleId); }

    /** Whether a built game's pack fits this app as it is, as its build would find (Build all that need it); off the main thread: it reads the pack and the game's code */
    public static boolean upToDate(Context c, File game, String titleId, File packDir) {
        return new Prepare(c).upToDate(packDir, game, titleId);
    }

    private static PackFits fits;

    private static synchronized PackFits fits(Context c) {
        if (fits == null) fits = new PackFits(new File(c.getApplicationContext().getFilesDir(), "pack-fits.tsv"));
        return fits;
    }

    /**
     * What {@link #upToDate} reads, by path, size and time (PackFits): this APK (version, install time, commit, rewriter and shader chain), the pack folder's
     * files, the game file, the game's build job (and the packer's last job when it is of this pack), the game's build kit and whether a newer one asks for a
     * build (Kits.fix). null when it cannot be told: nothing is kept then
     */
    static String fitsStamp(Context c, File game, String titleId, File packDir) {
        try {
            android.content.pm.PackageInfo i = c.getPackageManager().getPackageInfo(c.getPackageName(), 0);
            List<String> parts = new java.util.ArrayList<>();
            parts.add("app " + i.versionName + " " + i.getLongVersionCode() + " " + i.lastUpdateTime + " " + dev.nxnative.android.BuildConfig.NX_COMMIT + " "
                    + dev.nxnative.android.BuildConfig.NX_DMSH_VK_CHAIN + " " + dev.nxnative.android.BuildConfig.NX_REWRITER);
            parts.add(titleId + " " + packDir.getAbsolutePath());
            String pack = PackFits.tree(packDir, 3, 20000, java.util.Collections.emptySet()), g = PackFits.game(game);
            if (pack == null || g == null) return null;
            parts.add(pack);
            parts.add(g);
            parts.add(PackFits.file(Upstream.jobFileOf(Upstream.workOf(game, titleId))));
            File rem = Upstream.jobRemembered(c);   // PackCheck.rewriting looks at it too: only when it is of this pack
            boolean mine;
            try { mine = rem != null && rem.isFile() && packDir.getAbsolutePath().equals(Upstream.jobPack(Upstream.jobRead(rem)).getAbsolutePath()); }
            catch (ReflectiveOperationException | RuntimeException e) { mine = false; }   // a job that does not read rewrites nothing (PackCheck.rewriting)
            if (mine) parts.add("job " + PackFits.file(rem));
            parts.add("kits " + Kits.remote() + " " + Kits.fix(c, titleId, packDir) + " " + PackFits.file(Kits.kit(c, titleId)));
            return PackFits.digest(parts);
        } catch (Exception e) {
            return null;
        }
    }

    /** {@link #upToDate}'s answer kept from an earlier check (this or an earlier start) for the pack as it is now, null when none (only file times are read) */
    public static Boolean fitsKnown(Context c, File game, String titleId, File packDir) {
        return fits(c).get(packDir.getPath(), fitsStamp(c, game, titleId, packDir));
    }

    /**
     * {@link #upToDate}, kept across starts (PackFits): a pack, game, kit and APK as they were at the last check are not read again. Off the main thread.
     * The answer is kept only when nothing changed while it was read
     */
    public static boolean upToDateKept(Context c, File game, String titleId, File packDir) {
        String st = fitsStamp(c, game, titleId, packDir);
        Boolean k = fits(c).get(packDir.getPath(), st);
        if (k != null) return k;
        boolean r = upToDate(c, game, titleId, packDir);
        if (st != null && st.equals(fitsStamp(c, game, titleId, packDir))) fits(c).put(packDir.getPath(), st, r);
        return r;
    }

    /** Forgets the kept answers of these packs (their build began or ended); off the main thread when one was kept */
    public static void forgetFits(Context c, java.util.Collection<String> packDirs) {
        if (packDirs.isEmpty()) return;
        List<String> ds = new java.util.ArrayList<>(packDirs);
        PackFits f = fits(c);
        new Thread(() -> { for (String d : ds) f.forget(d); }, "peanuts-pack-fits").start();
    }

    /** Whether the queue is paused (it keeps its games and starts none until Resume) */
    public static boolean held() {
        BuildQueue q = queue;
        return q != null && q.held();
    }

    /** Cancel all: the game that builds stops and the waiting ones leave the queue */
    public static void cancelAll(Context ctx) {
        try { ctx.startService(new android.content.Intent(ctx, BuildService.class).setAction(BuildService.ACTION_CANCEL_ALL)); }
        catch (RuntimeException e) {
            Log.w(TAG, "cancel all: " + e);
            if (queue(ctx).removeWaiting() > 0) changed();
        }
    }

    /** The id of the notification channel a build's end is posted on while none of the app's own screens is in front: default importance, vibration on, no sound */
    static final String CHANNEL_DONE = "peanuts_build_done";
    private static volatile boolean front;
    /** The library tells whether one of the app's own screens is resumed (dev.peanuts.ui.Library, activity lifecycle callbacks of this process) */
    public static void front(boolean on) { front = on; }

    /**
     * The channel for a build's end notification. The progress channel is LOW (silent) and its importance cannot be raised once it exists, so a build that
     * ends while the app is not in front goes to a second channel that alerts (the system vibrates for it; the service never calls the vibrator). In front
     * the library itself gives the feedback, and a build the user stopped (Stop on the card, Cancel on the notification) stays silent: both keep the
     * progress channel. A job Android paused on its own has the CANCELLED code too, but nobody asked for that, so it alerts.
     */
    static String endChannel(android.app.NotificationManager nm, String progressChannel, boolean stoppedByUser) {
        if (front || stoppedByUser) return progressChannel;
        android.app.NotificationChannel c = new android.app.NotificationChannel(CHANNEL_DONE, "Build finished", android.app.NotificationManager.IMPORTANCE_DEFAULT);
        c.enableVibration(true);
        c.setSound(null, null);
        nm.createNotificationChannel(c);   // no change when it exists already (the user's own settings for it are kept)
        return CHANNEL_DONE;
    }

    /** Starts the build, or puts it into the queue; returns its id (for {@link #attach}/{@link #cancel}), or 0 when the request is not buildable (the listener is told why) */
    public static int start(Context ctx, BuildRequest req, BuildListener l) { return start(ctx, req, false, l); }

    /**
     * Same, with buildAnyway: the player's explicit "Build anyway" on the sheet's Version row (P1) for a dump whose version is not
     * one of the profile's builds. Without it, a job that turns out to need that relaxation stops and asks instead of trying it on its own (Prepare.run).
     * While another game builds or waits, this one goes into the queue ({@link #queued} says its place): its listener hears it when it starts
     */
    public static int start(Context ctx, BuildRequest req, boolean buildAnyway, BuildListener l) {
        return startAll(ctx, java.util.Collections.singletonList(req), java.util.Collections.singletonList(buildAnyway), java.util.Collections.singletonList(l))[0];
    }

    /**
     * Several games at once (Home's Build all), each as {@link #start} takes one, but as one change: the queue's file written once, the build service asked
     * once, and the library told once. One start a game posted the service's foreground notification, wrote the file and redrew Home 50 times for 50 games,
     * all on the main thread (the lag of Build all). Returns each request's id, in their order (0: not buildable, its listener is told why)
     */
    public static int[] startAll(Context ctx, List<BuildRequest> reqs, List<Boolean> buildAnyway, List<BuildListener> ls) {
        int n = reqs.size();
        int[] ids = new int[n];
        BuildQueue q = queue(ctx);
        List<BuildRequest> go = new java.util.ArrayList<>();
        List<Boolean> anyway = new java.util.ArrayList<>();
        List<Integer> at = new java.util.ArrayList<>();
        java.util.Set<String> there = new java.util.HashSet<>();   // the games that waited before: a refused start keeps their item (with the newer request)
        for (int k = 0; k < n; k++) {
            BuildRequest req = reqs.get(k);
            BuildListener l = ls.get(k);
            String why = check(ctx, req);
            if (why != null) { if (l != null) MAIN.post(() -> l.done(false, why, BuildListener.OTHER)); continue; }
            BuildQueue.Item was = q.of(req.titleId);
            if (was != null && was.waiting()) there.add(req.titleId.toUpperCase(java.util.Locale.ROOT));
            go.add(req); anyway.add(buildAnyway.get(k)); at.add(k);
        }
        if (go.isEmpty()) return ids;
        List<BuildQueue.Item> items = q.addAll(go, anyway, System.currentTimeMillis());
        List<Integer> added = new java.util.ArrayList<>();
        for (int j = 0; j < go.size(); j++) {
            BuildRequest req = go.get(j);
            BuildListener l = ls.get(at.get(j));
            BuildQueue.Item it = items.get(j);
            if (it == null) {   // this very game builds now
                String nm = req.name == null || req.name.isEmpty() ? req.titleId : req.name;
                if (l != null) MAIN.post(() -> l.done(false, nm + " is being built now. Wait for it to finish.", BuildListener.OTHER));
                continue;
            }
            ids[at.get(j)] = it.id;
            if (l != null) LISTENERS.put(it.id, l);
            if (!there.contains(req.titleId.toUpperCase(java.util.Locale.ROOT))) added.add(it.id);
            BuildQueue.Item next = q.next();
            if (q.running() == null && running == 0 && waitReason == null && next != null && next.id == it.id) {   // nothing before it: it starts now, as before the queue
                running = it.id;
                clockStart(it.id);
                lastStep = "import"; lastPercent = 0; lastDetail = "Starting";
                title = req.titleId; name = req.name == null ? "" : req.name; startedAt = System.currentTimeMillis(); endOk = null;
            }
        }
        boolean any = false;
        for (int id : ids) any |= id != 0;
        if (!any) return ids;
        try {
            ctx.getApplicationContext().startForegroundService(BuildService.run(ctx));
        } catch (RuntimeException e) {   // not in the manifest, or Android refused a foreground service from the background
            Log.w(TAG, "BuildService start: " + e);
            q.removeAll(added);
            String refused = "Android did not let the build start. Tap Build again.";   // Android's own words are in the log line above
            for (int k = 0; k < n; k++) {
                int id = ids[k];
                if (id == 0) continue;
                LISTENERS.remove(id);
                if (running == id) running = 0;
                ended(false, refused, BuildListener.OTHER);
                BuildListener l = ls.get(k);
                if (l != null) MAIN.post(() -> l.done(false, refused, BuildListener.OTHER));
                ids[k] = 0;
            }
            changed();
            return ids;
        }
        changed();
        return ids;
    }

    /** The game's waiting item (its place in the queue), null when it does not wait */
    public static BuildQueue.Item queued(String titleId) {
        BuildQueue q = queue;
        BuildQueue.Item i = q == null || titleId == null ? null : q.of(titleId);
        return i != null && i.waiting() ? i : null;
    }

    /** Whether a build is running now (its id), else 0 */
    public static int running() { return running; }

    /** A sheet reopened while a build runs: it gets the latest progress at once and the rest as it comes */
    public static void attach(int id, BuildListener l) {
        if (l == null) return;
        LISTENERS.put(id, l);
        if (running == id) { String s = lastStep, d = lastDetail; int p = lastPercent; MAIN.post(() -> l.progress(s, p, d)); }
    }

    public static void detach(int id) { LISTENERS.remove(id); }

    public static void cancel(Context ctx) {
        try { ctx.startService(new android.content.Intent(ctx, BuildService.class).setAction(BuildService.ACTION_CANCEL)); } catch (RuntimeException e) { Log.w(TAG, "cancel: " + e); }
    }

    private static String check(Context ctx, BuildRequest r) {
        if (r == null) return "Nothing to build.";
        if (r.titleId == null || !r.titleId.matches("[0-9A-Fa-f]{16}")) return "The app cannot tell which game this is. Rescan your games, then build again.";
        if (r.base == null) return "Pick the game's base file first.";
        if (!r.base.exists()) { Log.w(TAG, "check: the base file is missing: " + r.base); return "The game's base file is missing. Open the game page to pick it again."; }
        if (r.needsImport() && r.gameDir == null && r.buildDestination == null && dev.peanuts.PeanutsPrefs.buildDir(ctx) == null)
            return "Add a game folder in Settings › Library, or pick a Build destination, then build.";
        return null;
    }

    private static void ended(boolean ok, String message, String code) {
        endOk = ok; endMessage = message == null ? "" : message; endCode = code == null ? "" : code; endedAt = System.currentTimeMillis();
        dev.peanuts.ctl.Ctl.libraryChanged();   // the status file: the build's end, and the game's row read again
    }

    static void progress(int id, String step, int percent, String detail) {
        if (id == running) {
            lastStep = step; lastPercent = percent; lastDetail = detail; dev.peanuts.ctl.Ctl.progress();
            if ("import".equals(step)) clockStage(BuildHistory.IMPORT, 0, 0);
            else if ("prepare".equals(step)) { synchronized (CLOCK) { if (stage < BuildHistory.CODE) clockStage(BuildHistory.CODE, 0, 0); } }
            else if ("companion".equals(step)) clockStage(BuildHistory.COMPANION, 0, 0);
            told();
        }
        BuildListener l = LISTENERS.get(id);
        if (l != null) MAIN.post(() -> l.progress(step, percent, detail));
    }

    static void finish(int id, boolean ok, String message, String code) {
        record(id);
        if (id == running) { running = 0; ended(ok, message, code); }
        BuildListener l = LISTENERS.remove(id);
        if (l != null) MAIN.post(() -> l.done(ok, message, code));
        changed();
    }
}
