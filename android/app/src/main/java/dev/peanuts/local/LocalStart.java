package dev.peanuts.local;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.content.SharedPreferences;
import android.net.wifi.WifiManager;
import android.os.SystemClock;
import android.util.Log;
import android.widget.TextView;
import android.widget.Toast;

import dev.peanuts.mods.ModRuntime;
import dev.peanuts.mods.ModStore;
import dev.peanuts.users.UsersPort;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Peanuts Local's start (CONTRACT C1): "Start game" in the Play together sheet arms a Local start in the launcher ({@link #arm}), the launcher starts the game
 * the usual way (MainActivity.launch, with all its questions), and the game's process writes the start lines where Link Play writes its own: GameActivity's
 * three hooks, {@link #hold} before start() sets anything up, {@link #lines} at the Link Play line and {@link #complete} just before the player's lines join
 * the environment. Without an armed start, a game that gets Play together starts as a ready Local start (LocalGame): the host's lines, so the game's own
 * local play makes or finds rooms with nothing chosen before; Link Play, when set, keeps its lines then.
 * <ul>
 * <li>Local and Link Play never together: a Local start's lines take the place of Link Play's for that start. Online (Nextendo) may share the start: PlayMode
 *     (dev.peanuts.play), the only caller of these hooks, adds its lines on top.</li>
 * <li>The player's typed lines still win: they come after these in the environment.</li>
 * <li>DM_COOP_MODS is known only when the start knows what it runs (its cheats are installed and its variant chosen after the Link Play line), so {@link #lines}
 *     writes a placeholder line object and {@link #complete} puts the value in its place, found by identity (GameActivity.guard keeps the line objects).</li>
 * <li>While a Local run is active the process holds a Wi-Fi lock, WIFI_MODE_FULL_LOW_LATENCY: Wi-Fi power saving gives 100 to 300 ms spikes (DESIGN 3.4), and
 *     this mode is the one that works on every version the app runs on (API 29+; WIFI_MODE_FULL_HIGH_PERF is deprecated from API 34 and turned into it there).
 *     It is in effect only while the device is connected to an access point, the screen is on and the game is in front, which is exactly while a round runs
 *     (a hotspot host is the access point itself: no effect there, and none needed). It needs WAKE_LOCK, which every APK has (src/ondevice/AndroidManifest.xml).
 *     The lock, and the room beacon of a host, end with the game's process: the game's Stop and a failed start both end it (GameActivity.end). Not with its
 *     screen, which the app's icon closes and opens again while the game runs (GameReturn).</li>
 * </ul>
 */
public final class LocalStart {
    private LocalStart() {}

    static final String TAG = "peanuts-local";
    private static final String ARMED = "local/armed";

    // ---- The launcher: arming a start ----

    /** The armed start's file, in the app's own storage */
    static File armedFile(Context c) { return new File(c.getFilesDir(), ARMED); }

    /**
     * Arms a Local start of titleId: as the host (join null) or joining that endpoint. The caller then starts the game the usual way (the sheet: GamePage's
     * play; the adb control: its play). Makes the player ID here, in the launcher, which owns Peanuts' preferences. false when the file could not be written
     */
    public static boolean arm(Context c, String titleId, RoomCode.Endpoint join) {
        playerId(c, PlayerId.FIRST);
        ArmedStart s = join == null ? ArmedStart.host(titleId, SystemClock.elapsedRealtime()) : ArmedStart.join(titleId, join, SystemClock.elapsedRealtime());
        File f = armedFile(c), tmp = new File(f.getPath() + ".tmp");
        try {
            File dir = f.getParentFile();
            if (dir != null && !dir.isDirectory() && !dir.mkdirs()) throw new IOException("cannot create " + dir);
            Files.write(tmp.toPath(), s.text().getBytes(StandardCharsets.UTF_8));
            if (!tmp.renameTo(f)) throw new IOException("cannot write " + f);
            return true;
        } catch (IOException e) {
            Log.w(TAG, "not armed: " + e);
            tmp.delete();
            return false;
        }
    }

    /**
     * MainActivity.launch, before every start: this device's player ID (PlayerId), made once and kept. A ready start (Play alone) is the one that needs it
     * made here: the game's process cannot keep it (see {@link #playerId})
     */
    public static void launching(Context c) { playerId(c, PlayerId.FIRST); }

    /** A plain start: no Local start is armed any more */
    public static void clear(Context c) { armedFile(c).delete(); }

    /**
     * The adb control's Local start (dev.peanuts.ctl): the sheet's own checks and arming, then the control runs its usual play of titleId, which is what the
     * sheet's Start game does after arming. mode "host" or "join"; room: a room code or a.b.c.d[:port], join only. null when armed; else the text the sheet
     * would show
     */
    public static String startForCtl(Context c, String titleId, String mode, String room) {
        if (titleId == null || !titleId.matches("[0-9A-Fa-f]{16}")) return "Pick a game first.";
        RoomCode.Endpoint to = null;
        if ("join".equals(mode)) {
            String error = RoomCode.joinError(room);
            if (error != null) return error;
            to = RoomCode.join(room);
        } else if (!"host".equals(mode)) {
            return "Choose Host a room or Join a room.";
        } else if (hostAddress(c) == null) {
            return NO_WIFI;
        }
        return arm(c, titleId, to) ? null : NOT_ARMED;
    }

    /** No LAN address to host on (C8's reach sentence, said for the host) */
    public static final String NO_WIFI = "Connect to a Wi-Fi network or turn on a phone's hotspot first. Others join you there.";
    static final String NOT_ARMED = "The game was not started. Peanuts could not write to its own storage. Try again.";

    /** The device's LAN IPv4 others reach it at (LanAddress.of), null when there is none */
    public static RoomCode.Endpoint hostAddress(Context c) { return LanAddress.of(c); }

    /** Whether the game's Link Play is set to join (its lines then stay off for a Local start; the sheet says so). LinkPlay is upstream's, package-private */
    public static boolean linkPlaySet(Context c, String titleId) {
        try {
            java.lang.reflect.Method m = Class.forName("dev.nxnative.android.LinkPlay").getDeclaredMethod("env", Context.class, String.class);
            m.setAccessible(true);
            for (Object l : (List<?>) m.invoke(null, c, titleId)) if (String.valueOf(l).startsWith("DM_COOP=join:")) return true;
        } catch (ReflectiveOperationException | RuntimeException e) { Log.w(TAG, "LinkPlay.env: " + e); }
        return false;
    }

    /**
     * The mods value a start of titleId would have (gameDir: its folder or .nup; packDir: its pack, the code mods' build taken when MainActivity.launch would),
     * for the launcher (the rooms list's compatibility): the mods exactly as the start takes them,
     * the cheats as the last start installed them, and no variant (the start chooses it). A forecast: "Different mods" in the list is not final, the module's
     * check at the join (DM_COOP_MODS of both starts) is the exact one. Reads files: not on the main thread. It also fills the hash cache, so the start
     * itself reads no large file again
     */
    public static Mods modsForecast(Context c, String titleId, String gameDir, String packDir) {
        String played = dev.peanuts.settings.ModsSection.packToPlay(c, titleId, gameDir, packDir, null);   // the pack as MainActivity.launch picks it
        File game = new File(gameDir), pack = played == null ? null : new File(played);
        File cheats = new File(new File(c.getFilesDir(), "cheats"), titleId);   // CheatsUi.folder: the merged file the last start installed
        if (!hasTxt(cheats)) cheats = new File(c.getFilesDir(), "mods_stage/" + titleId.toUpperCase(java.util.Locale.ROOT) + "/cheats");   // ModRuntime.cheatsEnv's
        if (!hasTxt(cheats)) cheats = null;
        ModsFingerprint.Hashes h = new ModsFingerprint.Hashes(hashes(c, titleId));
        List<ModStore.Mod> mods = contributing(dev.peanuts.build.NspDirect.gameHome(game), titleId, pack);
        String v = ModsFingerprint.value(ModsFingerprint.lines(mods, cheats, null, h));
        h.save();
        return new Mods(v, mods.size() + ModsFingerprint.cheatsOn(cheats));
    }

    /** A forecast's mods value and how many mods and cheats are on for it (the host page's "None on", "2 on") */
    public static final class Mods {
        public final String value;
        public final int on;
        Mods(String value, int on) { this.value = value; this.on = on; }
    }

    /** A game's file hashes (ModsFingerprint.Hashes): one file per game, so another game's value never drops its entries */
    private static File hashes(Context c, String titleId) { return new File(c.getFilesDir(), "local/hashes-" + titleId.toUpperCase(java.util.Locale.ROOT) + ".tsv"); }

    private static boolean hasTxt(File dir) {
        String[] n = dir.list((d, name) -> name.toLowerCase(java.util.Locale.ROOT).endsWith(".txt"));
        return n != null && n.length > 0;
    }

    /** The mods a start of packDir takes files from, in priority order (as ModRuntime.forStart: a code mod only with its build) */
    private static List<ModStore.Mod> contributing(File gameHome, String titleId, File packDir) {
        List<ModStore.Mod> mods = ModRuntime.mods(gameHome, titleId);
        return ModStore.contributing(mods, ModStore.playsVariant(titleId, ModStore.enabledCodeMods(mods), packDir));
    }

    /**
     * The DM_UID of a start as userUid (PlayerId): for the first user this device's ID from Peanuts' preferences, made and kept when there is none. Only the
     * launcher makes it ({@link #arm}): a write from the game's process would be lost to the launcher's next write of the same preferences file
     */
    static String playerId(Context c, String userUid) {
        SharedPreferences p = c.getSharedPreferences("peanuts", Context.MODE_MULTI_PROCESS);   // the launcher wrote it; this process may hold an older copy
        String stored = p.getString(PlayerId.PREF, null), id = PlayerId.forUser(userUid, stored, new SecureRandom());
        if (!id.equals(userUid) && !id.equals(stored)) {
            if (Application.getProcessName().endsWith(":game")) Log.w(TAG, "[RED] no player ID in the preferences: this start uses a new one, not kept");
            else p.edit().putString(PlayerId.PREF, id).commit();
        }
        return id;
    }

    // ---- The game's process: the start lines ----

    /** What the room beacon announces (CONTRACT C7, pl-rooms' RoomBeacon.start) */
    public static final class Host {
        public final String titleId, build, display, mods, nickname, playerId;   // build: main's, 16 lowercase hex; display: "4.0.1"; each null when unknown
        public Host(String titleId, String build, String display, String mods, String nickname, String playerId) {
            this.titleId = titleId; this.build = build; this.display = display; this.mods = mods; this.nickname = nickname; this.playerId = playerId;
        }
    }

    private static Activity held;              // the game screen whose start hold took the armed start
    private static ArmedStart run;             // its Local start, null for none
    private static List<String> modLines;      // its mods' lines of the mods value (ModsFingerprint.lines), read by hold
    private static String modsLine, uid, startUser;   // the DM_COOP_MODS placeholder (by identity), the start's DM_UID and the user it starts as
    private static WifiManager.WifiLock wifi;
    private static boolean ready;              // its Local start is a ready one: no choice before the start (LocalGame)
    private static String runMods;             // its mods value, once complete settled it (mods())

    /**
     * GameActivity.start's hook before it sets anything up: takes the armed start (read and deleted at once) and, for a Local start, reads its mods' files in
     * the background. true: start() waits, and again (start() once more) runs on the UI thread when they are read. A RomFS mod may be gigabytes; read on the
     * UI thread, Android says the app isn't responding. Nothing for any other start. A shader preparation run (ShaderCapture) is no play session: it leaves
     * the armed start for the play that follows
     */
    public static boolean hold(Activity a, String titleId, TextView note, Runnable again) {
        if (held == a || dev.peanuts.build.ShaderCapture.active(a)) return false;
        held = a;
        modsLine = null;
        run = take(a, titleId);
        ready = run == null && !linkPlaySet(a, titleId);   // no armed start: a ready one if the game gets Play together (read below), unless Link Play is set
        if (ready) run = ArmedStart.host(titleId, SystemClock.elapsedRealtime());   // the host's lines (DM_COOP=auto): the node hosts and finds rooms
        if (run == null) return false;
        File game = new File(a.getIntent().getStringExtra("game")), pack = new File(a.getIntent().getStringExtra("pack"));
        if (!ready) note.setText(a.getIntent().getStringExtra("name") + ": checking its mods…");
        Runnable slow = () -> dev.peanuts.ui.Toasts.makeText(a, LocalText.CHECKING_MODS, Toast.LENGTH_LONG).show();   // the start screen covers the note
        android.os.Handler ui = new android.os.Handler(android.os.Looper.getMainLooper());
        ui.postDelayed(slow, 1500);
        new Thread(() -> {
            List<String> l = null;   // null: a ready start of a game without local play, which starts plainly
            try {
                if (!ready || offered(titleId, pack)) {
                    l = modLines(a, titleId, game, pack);
                }
            } catch (RuntimeException e) {
                Log.w(TAG, "[RED] the mods could not be read: " + e);
                l = Collections.singletonList(ModsFingerprint.UNREADABLE);   // a value no healthy device has: refused rather than let in with a guess
            }
            List<String> read = l;
            ui.post(() -> {
                ui.removeCallbacks(slow);
                if (read == null) { run = null; ready = false; }
                if (a.isFinishing()) return;
                modLines = read;
                again.run();
            });
        }, "peanuts-local-mods").start();
        return true;
    }

    /** The armed start for a start of titleId, read and deleted; null for none */
    private static ArmedStart take(Activity a, String titleId) {
        File f = armedFile(a);
        String text = null;
        try { if (f.isFile()) text = new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8); } catch (IOException e) { Log.w(TAG, "armed start: " + e); }
        if (f.exists() && !f.delete()) Log.w(TAG, "armed start not deleted: " + f);
        ArmedStart s = ArmedStart.take(text, titleId, SystemClock.elapsedRealtime());
        if (s == null && text != null) Log.i(TAG, "an armed start that is not for this start (another game, too old or damaged): plain start");
        return s;
    }

    /** GameActivity.start's hook at the Link Play line: a Local start's lines (C1) in place of linkPlay; for any other start linkPlay itself, untouched */
    public static List<String> lines(Activity a, String titleId, List<String> linkPlay) {
        if (run == null || held != a) return linkPlay;
        startUser = dev.peanuts.users.WhoPlaysActivity.startUser(a, a.getIntent(), UsersPort.defaultUid(a));   // as GameActivity's DM_USER
        uid = playerId(a, startUser);
        modsLine = new String("DM_COOP_MODS=" + ModsFingerprint.NONE);   // its own object: complete finds it by identity
        Log.i(TAG, (ready ? "ready (no room chosen before the start)" : run.host ? "host" : "join " + run.join) + (linkPlay.isEmpty() ? "" : "; Link Play's lines left out for this start"));
        return run.lines(uid, modsLine);
    }

    /**
     * GameActivity.start's hook just before the player's lines join env: a Local start's DM_COOP_MODS from what it runs (its mods for this pack, read by
     * {@link #hold}, its DM_CHEATS folder, its DM_PATCH_VARIANT; a typed line of the player's still wins), its Wi-Fi lock, and a host's room beacon. Nothing
     * for any other start
     */
    public static void complete(Activity a, List<String> env, List<String> user) {
        if (run == null || modsLine == null || held != a) return;
        String titleId = run.titleId;
        List<String> all = new ArrayList<>(env);
        all.addAll(user);
        String variant = ArmedStart.last("DM_PATCH_VARIANT", all), mods = modsValue(modLines, all);
        runMods = mods;
        if (!ArmedStart.settle(user, modsLine, mods)) Log.w(TAG, "[RED] the DM_COOP_MODS line was not found: the start runs with " + ModsFingerprint.NONE);
        modsLine = null;
        Log.i(TAG, "mods " + mods + (variant != null ? " (variant " + variant + ")" : ""));
        String coop = ArmedStart.last("DM_COOP", all);
        if (ready && (coop == null || !coop.startsWith("auto"))) {   // the player's own DM_COOP line (off, or a join of their own) wins over a ready start: no LocalGame, no tab
            Log.i(TAG, "a DM_COOP line of the player's: no ready start");
            run = null;
            ready = false;
            return;
        }
        if (ready) { LocalGame.start(a, new Host(titleId, null, null, mods, nickname(a, startUser), uid)); return; }   // lock and beacon while in a room (LocalGame)
        wifiLock(a);
        if (run.host) beaconStart(a, new Host(titleId, null, null, mods, nickname(a, startUser), uid));
    }

    /** Whether the game gets Play together (LdnGames.offered: reads its main image, off the main thread); false when that cannot be read */
    private static boolean offered(String titleId, File pack) {
        try { return LdnGames.offered(titleId, pack); } catch (IOException | RuntimeException e) { Log.w(TAG, "nn::ldn imports: " + e); return false; }
    }

    /**
     * The mods lines of a start of titleId (ModsFingerprint.lines of the mods it runs from game and pack; its cheats and variant come in {@link #modsValue}).
     * Reads files, a RomFS mod may be gigabytes: never on the main thread. PlayMode's online check reads them when no Local start does
     */
    public static List<String> modLines(Context c, String titleId, File game, File pack) {
        ModsFingerprint.Hashes h = new ModsFingerprint.Hashes(hashes(c, titleId));
        List<String> l = ModsFingerprint.lines(contributing(dev.peanuts.build.NspDirect.gameHome(game), titleId, pack), null, null, h);
        h.save();
        return l;
    }

    /** A start's mods value (DM_COOP_MODS) from its mods lines and what it runs (all: its environment, the player's lines last): its DM_CHEATS folder, its DM_PATCH_VARIANT */
    public static String modsValue(List<String> modLines, List<String> all) {
        String cheats = ArmedStart.last("DM_CHEATS", all), variant = ArmedStart.last("DM_PATCH_VARIANT", all);
        List<String> l = new ArrayList<>(modLines);
        l.addAll(ModsFingerprint.lines(Collections.emptyList(), cheats == null || cheats.isEmpty() ? null : new File(cheats), variant, null));
        return ModsFingerprint.value(l);
    }

    /** This run's mods value as {@link #complete} settled it (ModsFingerprint.NONE: no mods, no cheats); null before that, and in a run without Peanuts Local */
    public static String mods() { return runMods; }

    /** The user's name, the nickname the game shows (DESIGN 5) */
    private static String nickname(Context c, String userUid) {
        for (UsersPort.User u : UsersPort.list(c)) if (u.uid.equals(userUid)) return u.name;
        return "Player";
    }

    /** The room beacon (CONTRACT C3, C7) while this device hosts: main's build and the display version from the library (RoomBrowser.local reads files, so
     *  not on this thread), the exact mods value of this start, the user's nickname */
    private static void beaconStart(Activity a, Host host) {
        Context app = a.getApplicationContext();
        new Thread(() -> {
            RoomCompat.Local here = host.build != null && host.display != null ? null : RoomBrowser.local(app, host.titleId, false);   // build and display only: the start's own mods value is in host
            String build = host.build != null ? host.build : here.build, display = host.display != null ? host.display : here.display;
            RoomBeacon.start(app, host.titleId, build, display, host.mods, host.nickname);
        }, "pn-local-beacon").start();
    }

    static void wifiLock(Context c) {
        WifiManager wm = c.getApplicationContext().getSystemService(WifiManager.class);
        if (wm == null || wifi != null) return;
        try {
            wifi = wm.createWifiLock(WifiManager.WIFI_MODE_FULL_LOW_LATENCY, TAG);
            wifi.setReferenceCounted(false);
            wifi.acquire();
        } catch (RuntimeException e) {   // a refused lock costs latency, never the round
            Log.w(TAG, "Wi-Fi lock: " + e);
            wifi = null;
        }
    }

    static void wifiRelease() {
        if (wifi == null) return;
        try { wifi.release(); } catch (RuntimeException e) { Log.w(TAG, "Wi-Fi lock: " + e); }
        wifi = null;
    }

    /**
     * Whether this process plays in a local room: back from another app the game then goes on at once, since waiting for a tap would cost the room its
     * connection. An armed start counts from its start, a ready one while it is in a room
     */
    public static boolean active() { return run != null && (!ready || dev.peanuts.Bridge.localRoomSafe().inRoom()); }

    /** Whether this run has Peanuts Local (armed or ready): the quick menu shows its Players tab */
    public static boolean on() { return run != null; }

    /** Whether this run's Local start is a ready one (LocalGame) */
    public static boolean ready() { return run != null && ready; }
}
