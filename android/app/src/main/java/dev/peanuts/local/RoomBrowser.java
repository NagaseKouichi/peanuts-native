package dev.peanuts.local;

import android.content.Context;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.os.ext.SdkExtensions;
import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.NetworkInterface;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.function.Consumer;

/**
 * Peanuts Local: the rooms on this network (CONTRACT C3), in the launcher process while "Join a room" shows. NsdManager browses _peanuts-local._tcp and
 * resolves each room: from Android 14 (API 34) with registerServiceInfoCallback, which keeps the room up to date; before it with resolveService, one at a
 * time (Android 13's NsdService keeps one resolve per app and answers a second with FAILURE_ALREADY_ACTIVE, so a busy one is tried again shortly after).
 * A room is listed when its record fits (RoomTxt.decode), its address is IPv4 in the module's LAN scope, and it is not this device's own room (its
 * address is one of this device's); a lost room leaves the list after LOST_GRACE_MS, unless it comes back by then (the beacon re-registers under the
 * same name when its player count changes: the row stays and the room is resolved again). All state lives on the main thread; the listener is called
 * there. Log tag pn-local-rooms: one line per room found (with why it is not listed, if so), back, or lost.
 */
public final class RoomBrowser {
    static final String TAG = "pn-local-rooms";
    private static final int PROBE_MS = 1500, RETRY_MS = 500, ATTEMPTS = 3;
    /** A lost room stays listed this long: the beacon re-registers under the same name when its player count changes, and the row should not blink */
    static final int LOST_GRACE_MS = 2000;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());

    /** A room found and resolved */
    public static final class Found {
        public final String service;   // the DNS-SD service name
        public final String host;      // IPv4, LAN scope
        public final RoomTxt txt;
        public final long foundMs, resolveMs;   // found after browsing started; resolved after its resolve started

        Found(String service, String host, RoomTxt txt, long foundMs, long resolveMs) {
            this.service = service; this.host = host; this.txt = txt; this.foundMs = foundMs; this.resolveMs = resolveMs;
        }
    }

    /** Gets the listed rooms, in the order they were found, each time the list changes (main thread) */
    public interface Listener { void changed(List<Found> rooms); }

    private static final class Entry {
        final NsdServiceInfo info;
        final long foundMs;
        long resolveStart;
        int attempts;
        Found found;              // listed when not null
        Object callback;          // API 34+: its NsdManager.ServiceInfoCallback
        Runnable loss;            // pending removal after onServiceLost (LOST_GRACE_MS), null when none

        Entry(NsdServiceInfo info, long foundMs) { this.info = info; this.foundMs = foundMs; }
    }

    private final Context app;
    private final NsdManager nsd;
    private final Listener listener;
    private final Map<String, Entry> rooms = new LinkedHashMap<>();   // by service name
    private final ArrayDeque<String> queue = new ArrayDeque<>();      // before API 34: rooms waiting for their resolve
    private boolean running, resolving;
    private long started;
    private NsdManager.DiscoveryListener discovery;
    private WifiManager.MulticastLock lock;

    public RoomBrowser(Context c, Listener listener) {
        this.app = c.getApplicationContext();
        this.nsd = app.getSystemService(NsdManager.class);
        this.listener = listener;
    }

    /** Starts browsing (main thread); a second start without stop does nothing */
    public void start() {
        if (running) return;
        running = true;
        started = SystemClock.elapsedRealtime();
        lock = multicastLock(app, TAG);
        discovery = new NsdManager.DiscoveryListener() {
            @Override public void onStartDiscoveryFailed(String type, int error) { Log.w(TAG, "browsing failed to start: " + error); }
            @Override public void onStopDiscoveryFailed(String type, int error) { Log.w(TAG, "browsing failed to stop: " + error); }
            @Override public void onDiscoveryStarted(String type) { }
            @Override public void onDiscoveryStopped(String type) { }
            @Override public void onServiceFound(NsdServiceInfo s) { MAIN.post(() -> found(this, s)); }
            @Override public void onServiceLost(NsdServiceInfo s) { MAIN.post(() -> lost(this, s.getServiceName())); }
        };
        try {
            nsd.discoverServices(RoomTxt.TYPE, NsdManager.PROTOCOL_DNS_SD, discovery);
        } catch (RuntimeException e) {
            Log.w(TAG, "browsing failed to start: " + e);
        }
    }

    /** Stops browsing and forgets every room (main thread); safe to call twice */
    public void stop() {
        if (!running) return;
        running = false;
        try { nsd.stopServiceDiscovery(discovery); } catch (RuntimeException e) { /* never started, or already stopped */ }
        for (Entry e : rooms.values()) { cancelLoss(e); forget(e); }
        rooms.clear();
        queue.clear();
        resolving = false;
        if (lock != null) { lock.release(); lock = null; }
    }

    /** The listed rooms now, in the order they were found */
    public List<Found> rooms() {
        List<Found> out = new ArrayList<>();
        for (Entry e : rooms.values()) if (e.found != null) out.add(e.found);
        return out;
    }

    private void found(NsdManager.DiscoveryListener from, NsdServiceInfo s) {
        String name = s.getServiceName();
        if (!running || from != discovery || name == null) return;
        Entry was = rooms.get(name);
        if (was != null) {   // the same room seen on a second network is one room; back within the grace: a re-registration, resolve it again
            if (was.loss == null) return;
            cancelLoss(was);
            Log.i(TAG, "\"" + name + "\" back: resolved again");
            forget(was);
            was.attempts = 0;
            if (Build.VERSION.SDK_INT >= 34) follow(was);
            else { queue.add(name); next(); }
            return;
        }
        Entry e = new Entry(s, SystemClock.elapsedRealtime() - started);
        rooms.put(name, e);
        if (Build.VERSION.SDK_INT >= 34) follow(e);
        else { queue.add(name); next(); }
    }

    private void lost(NsdManager.DiscoveryListener from, String name) {
        if (!running || from != discovery) return;
        Entry e = rooms.get(name);
        if (e == null || e.loss != null) return;
        e.loss = () -> {
            if (!running || rooms.get(name) != e || e.loss == null) return;
            e.loss = null;
            rooms.remove(name);
            Log.i(TAG, "lost \"" + name + "\"");
            forget(e);
            if (e.found != null) changed();
        };
        MAIN.postDelayed(e.loss, LOST_GRACE_MS);
    }

    private static void cancelLoss(Entry e) {
        if (e.loss == null) return;
        MAIN.removeCallbacks(e.loss);
        e.loss = null;
    }

    private void forget(Entry e) {
        if (Build.VERSION.SDK_INT >= 34 && e.callback != null) {
            try { nsd.unregisterServiceInfoCallback((NsdManager.ServiceInfoCallback) e.callback); } catch (RuntimeException x) { /* already gone */ }
            e.callback = null;
        }
    }

    /** API 34+: follows a room; its first update is the resolve, later ones keep it current */
    private void follow(Entry e) {
        if (Build.VERSION.SDK_INT < 34) return;   // found() calls it only from 34; the guard here is what lint reads
        e.resolveStart = SystemClock.elapsedRealtime();
        NsdManager.ServiceInfoCallback cb = new NsdManager.ServiceInfoCallback() {
            @Override public void onServiceInfoCallbackRegistrationFailed(int error) { Log.w(TAG, "\"" + e.info.getServiceName() + "\" not resolved: " + error); }
            @Override public void onServiceUpdated(NsdServiceInfo s) {
                if (rooms.get(e.info.getServiceName()) != e) return;
                InetAddress a = null;
                for (InetAddress x : s.getHostAddresses()) if (RoomTxt.lanHost(x) != null) { a = x; break; }
                resolved(e, a, s.getAttributes());
            }
            @Override public void onServiceLost() { }   // the browser's onServiceLost takes it off the list
            @Override public void onServiceInfoCallbackUnregistered() { }
        };
        e.callback = cb;
        try {
            nsd.registerServiceInfoCallback(e.info, app.getMainExecutor(), cb);
        } catch (RuntimeException x) {
            e.callback = null;
            Log.w(TAG, "\"" + e.info.getServiceName() + "\" not resolved: " + x);
        }
    }

    /** Before API 34: the next room's resolve, one at a time */
    @SuppressWarnings("deprecation")   // resolveService and getHost: deprecated from API 34, which takes follow() instead
    private void next() {
        if (resolving || !running) return;
        String name = queue.poll();
        if (name == null) return;
        Entry e = rooms.get(name);
        if (e == null) { next(); return; }
        resolving = true;
        e.attempts++;
        e.resolveStart = SystemClock.elapsedRealtime();
        NsdManager.ResolveListener l = new NsdManager.ResolveListener() {
            @Override public void onResolveFailed(NsdServiceInfo s, int error) {
                MAIN.post(() -> {
                    if (!running) return;
                    resolving = false;
                    if (rooms.get(name) == e && e.attempts < ATTEMPTS) {
                        queue.add(name);   // FAILURE_ALREADY_ACTIVE (another resolve of this app still runs) or a passing failure: once more, shortly after
                        MAIN.postDelayed(RoomBrowser.this::next, RETRY_MS);
                    } else {
                        if (rooms.get(name) == e) Log.w(TAG, "\"" + name + "\" not resolved: " + error);
                        next();
                    }
                });
            }
            @Override public void onServiceResolved(NsdServiceInfo s) {
                MAIN.post(() -> {
                    if (!running) return;
                    resolving = false;
                    if (rooms.get(name) == e) resolved(e, s.getHost(), s.getAttributes());
                    next();
                });
            }
        };
        try {
            nsd.resolveService(e.info, l);
        } catch (RuntimeException x) {
            resolving = false;
            Log.w(TAG, "\"" + name + "\" not resolved: " + x);
            next();
        }
    }

    private void resolved(Entry e, InetAddress address, Map<String, byte[]> attrs) {
        String name = e.info.getServiceName(), host = RoomTxt.lanHost(address);
        RoomTxt txt = RoomTxt.decode(attrs);
        long ms = SystemClock.elapsedRealtime() - e.resolveStart;
        String why = txt == null ? "its record does not fit" : host == null ? "no LAN IPv4 address" : own(host) ? "this device's own room" : null;
        Found was = e.found;
        e.found = why == null ? new Found(name, host, txt, e.foundMs, ms) : null;
        if (was == null) Log.i(TAG, "found \"" + name + "\" after " + e.foundMs + " ms, resolved in " + ms + " ms: "
                + (why != null ? "not listed, " + why : txt.name + " " + host + ":" + txt.port + " t=" + txt.titleId + " v=" + txt.version
                + " c=" + (txt.open() ? txt.count + "/" + txt.max : "-")));
        if (was != null || e.found != null) changed();
    }

    private void changed() {
        List<Found> now = rooms();
        listener.changed(Collections.unmodifiableList(now));
    }

    /** Whether the address is one of this device's own (the room this device hosts: it finds itself) */
    private static boolean own(String host) {
        Set<String> mine = new HashSet<>();
        try {
            for (NetworkInterface i : Collections.list(NetworkInterface.getNetworkInterfaces()))
                for (InetAddress a : Collections.list(i.getInetAddresses())) mine.add(a.getHostAddress());
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "own addresses unreadable: " + e);
        }
        return mine.contains(host) || host.startsWith("127.");
    }

    // ---- For the others ----

    /** Whether the room answers on its control port (TCP, at most 1.5 s; blocks: never on the main thread). The beacon may be stale; a start probes first */
    public static boolean reachable(String host, int port) {
        try (Socket s = new Socket()) {
            s.connect(new InetSocketAddress(host, port), PROBE_MS);
            return true;
        } catch (IOException | RuntimeException e) {
            return false;
        }
    }

    /** One game of the launcher's library: upstream's Game entry (package-private: read through reflection as dev.peanuts.Games does) */
    private static final class Game {
        final String titleId, name, gameDir, packDir;
        final long used;   // when Play last started it (ms), 0: never

        Game(String titleId, String name, String gameDir, String packDir, long used) {
            this.titleId = titleId; this.name = name; this.gameDir = gameDir; this.packDir = packDir; this.used = used;
        }
    }

    private static List<Game> games(Context c) {
        List<Game> out = new ArrayList<>();
        try {
            Class<?> game = Class.forName("dev.nxnative.android.Game");
            Method load = game.getDeclaredMethod("load", Context.class);
            load.setAccessible(true);
            Field id = game.getDeclaredField("titleId"), name = game.getDeclaredField("name"), from = game.getDeclaredField("gameDir"),
                    dir = game.getDeclaredField("packDir"), used = game.getDeclaredField("used");
            for (Field f : new Field[] {id, name, from, dir, used}) f.setAccessible(true);
            for (Object g : (List<?>) load.invoke(null, c))
                out.add(new Game(String.valueOf(id.get(g)), String.valueOf(name.get(g)), (String) from.get(g), (String) dir.get(g), used.getLong(g)));
        } catch (ReflectiveOperationException | RuntimeException e) {
            Log.w(TAG, "game list unreadable: " + e);
        }
        return out;
    }

    /** The library's games, title ID (upper case) to name: the app's own list, and the games Home's scan of the game folder found (ScannedGames),
     *  which are in no other list (a game in the folder Home shows, never added through the app). Reads the app's preferences: never on the main thread */
    public static Map<String, String> library(Context c) {
        Map<String, String> out = new LinkedHashMap<>();
        for (Game g : games(c)) out.put(g.titleId.toUpperCase(Locale.ROOT), g.name);
        for (Map.Entry<String, String> e : ScannedGames.names().entrySet()) out.putIfAbsent(e.getKey(), e.getValue());
        return out;
    }

    /** The library's built games (a pack with its pack.tsv: the game page's rule), title ID upper case: the app's own list and Home's scan, as library.
     *  Reads files: never on the main thread */
    static Set<String> built(Context c) {
        Set<String> out = new HashSet<>();
        for (Game g : games(c)) if (g.packDir != null && !g.packDir.isEmpty() && new File(g.packDir, "pack.tsv").isFile()) out.add(g.titleId.toUpperCase(Locale.ROOT));
        out.addAll(ScannedGames.built());
        return out;
    }

    /** A game's name from this APK's profiles (upstream's Profile, package-private: read through reflection as LibraryScanner does), null when none */
    static String profileName(String titleId) {
        try {
            Class<?> profile = Class.forName("dev.nxnative.android.Profile");
            Method of = profile.getDeclaredMethod("of", String.class);
            of.setAccessible(true);
            Object p = of.invoke(null, titleId);
            if (p == null) return null;
            Field name = profile.getDeclaredField("name");
            name.setAccessible(true);
            Object n = name.get(p);
            return n == null || n.toString().isEmpty() ? null : n.toString();
        } catch (ReflectiveOperationException | RuntimeException e) {
            Log.w(TAG, "profile name " + titleId + ": " + e);
            return null;
        }
    }

    /**
     * How many rooms of this title the list has, whatever their version, mods or players (Play together's "1 room nearby"; a tap in the list says why one
     * cannot be joined): records of protocol 1 with this title ID. Reads nothing
     */
    public static int nearby(List<Found> rooms, String titleId) {
        int n = 0;
        for (Found f : rooms) if (f.txt.version == RoomTxt.VERSION && f.txt.titleId != null && f.txt.titleId.equalsIgnoreCase(titleId)) n++;
        return n;
    }

    /**
     * The local game for the compatibility check and the host's beacon, from the library entry of this title played last (as GameSettings.mainBuild picks
     * it): built when its pack has a pack.tsv (the game page's rule), main's build from the pack's rows, the display version from the pack's own game.tsv,
     * the mods forecast and how many are on. Reads files: never on the main thread.
     */
    public static RoomCompat.Local local(Context c, String titleId) { return local(c, titleId, true); }

    /** withMods false: without the mods forecast (no mods, none on), for the host page's version row at once; the forecast's first run hashes a large RomFS mod */
    public static RoomCompat.Local local(Context c, String titleId, boolean withMods) {
        Game hit = null;
        for (Game g : games(c)) if (g.titleId.equalsIgnoreCase(titleId) && (hit == null || g.used > hit.used)) hit = g;
        File tsv = hit == null || hit.packDir == null || hit.packDir.isEmpty() ? null : new File(hit.packDir, "pack.tsv");
        String build = null, display = null;
        boolean built = tsv != null && tsv.isFile();
        if (built) {
            List<String> pack = null;
            try { pack = Files.readAllLines(tsv.toPath(), StandardCharsets.UTF_8); build = RoomCompat.Local.mainBuild(pack); } catch (IOException e) { built = false; }
            File profile = new File(hit.packDir, "game.tsv");
            if (pack != null && profile.isFile()) {   // a profile that does not read leaves the version unknown, never the game unbuilt
                try { display = RoomCompat.Local.display(pack, Files.readAllLines(profile.toPath(), StandardCharsets.UTF_8)); } catch (IOException e) { Log.w(TAG, "game.tsv: " + e); }
            }
        }
        LocalStart.Mods mods = null;   // C6: the forecast of this title's next start (LocalStart.modsForecast); the module's check at the join is the exact one
        if (withMods && built && hit.gameDir != null && !hit.gameDir.isEmpty()) {
            try { mods = LocalStart.modsForecast(c, titleId, hit.gameDir, hit.packDir); } catch (RuntimeException e) { Log.w(TAG, "mods forecast: " + e); }
        }
        return new RoomCompat.Local(titleId, build, display, mods == null ? RoomTxt.NO_MODS : mods.value, mods == null ? 0 : mods.on, built);
    }

    /**
     * Which rooms "Rooms nearby" would show, for the test control (dev.peanuts.ctl): browses for that many seconds (1 to 60), then hands over one map per
     * listed room with name, host, port, count, max, compat, display ("-" unknown), found_ms and resolve_ms. done runs on the main thread.
     */
    public static void snapshotForCtl(Context c, String titleId, int seconds, Consumer<List<Map<String, Object>>> done) {
        Context app = c.getApplicationContext();
        long wait = Math.max(1, Math.min(60, seconds)) * 1000L;
        new Thread(() -> {
            RoomCompat.Local here = local(app, titleId);
            MAIN.post(() -> {
                RoomBrowser b = new RoomBrowser(app, rooms -> { });
                b.start();
                MAIN.postDelayed(() -> {
                    List<Map<String, Object>> out = new ArrayList<>();
                    for (Found f : b.rooms()) {
                        Map<String, Object> m = new LinkedHashMap<>();
                        m.put("name", f.txt.name);
                        m.put("host", f.host);
                        m.put("port", f.txt.port);
                        m.put("count", f.txt.count);
                        m.put("max", f.txt.max);
                        m.put("compat", RoomCompat.of(f.txt, here).name());
                        m.put("display", f.txt.display == null ? "-" : f.txt.display);
                        m.put("found_ms", f.foundMs);
                        m.put("resolve_ms", f.resolveMs);
                        out.add(m);
                    }
                    b.stop();
                    done.accept(out);
                }, wait);
            });
        }, "peanuts-rooms-ctl").start();
    }

    /**
     * A multicast lock while mDNS runs, where the system does not take one for the app (RoomTxt.needsMulticastLock: Android 12, and Android 13 before
     * T extensions 7), or null. Without CHANGE_WIFI_MULTICAST_STATE it is null and NSD runs without it.
     */
    static WifiManager.MulticastLock multicastLock(Context app, String tag) {
        int ext = Build.VERSION.SDK_INT >= 33 ? SdkExtensions.getExtensionVersion(Build.VERSION_CODES.TIRAMISU) : 0;   // asked only where T exists
        if (!RoomTxt.needsMulticastLock(Build.VERSION.SDK_INT, ext)) return null;
        try {
            WifiManager.MulticastLock l = app.getSystemService(WifiManager.class).createMulticastLock(tag);
            l.setReferenceCounted(false);
            l.acquire();
            return l;
        } catch (RuntimeException e) {   // SecurityException without the permission, or no Wi-Fi service
            Log.w(TAG, "no multicast lock: " + e);
            return null;
        }
    }
}
