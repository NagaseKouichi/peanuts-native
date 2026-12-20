package dev.peanuts.ui;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.util.Log;

import dev.nxnative.android.DumpLayout;
import dev.peanuts.PeanutsPrefs;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * The library: every game in the roots (the game folder, then the update and DLC folders; each walked two levels deep) as *.nsp, *.xci, *.nsz, *.xcz, *.nup or a dump folder
 * (a version with exefs/main in a layout upstream's DumpLayout reads; mods left out: LibraryWalk), grouped by the base game's title ID, with a status per title.
 * <p>
 * An NSP/XCI's titles come from the importer's probe (ImporterPort.probe: title id, application id, kind, version, name), kept in files/library-cache.json by
 * path+size+mtime+cache version so a scan reads each file once; without the importer the title ID is taken from a [16 hex digits] in the file name (common dump naming) and the kind
 * from its low bits (…000 base, …800 update, else DLC). A .nup's packages come from upstream's Nup reader, a dump's title ID from its main.npdm (Pack.titleIdOf), its
 * updates from updates/&lt;version&gt;. Updates and DLC are listed under the base they name (the probe's application id; for an update without one, the title ID with
 * bit 11 cleared; for a DLC, the title ID minus 0x1000 with its low 12 bits cleared).
 * <p>
 * Status: NO_PROFILE when the APK has no profile for the title (BuildConfig.NX_PROFILES, and a build kit's added games: Upstream.profiles); READY when the game is a dump or .nup and upstream's list has it ready
 * (Game.ready) or a pack.tsv lies in &lt;home&gt;/&lt;title ID&gt;-work/&lt;any&gt;/ (home: the dump folder or the .nup's folder, or that folder's parent); else BUILD.
 * Names: the probe's NACP name, else the catalog's catalog.json name, else the profile's, else the title ID.
 * <p>
 * P1 (version truth): a BUILD title also gets a {@link Title#versionState}, read through upstream's {@code Profile} (reflection, same pattern
 * as {@link Upstream}) rather than a new game.tsv parser. One gap: game.tsv's own "package" line (the version the shipped shader tables were built for) is not
 * exposed by {@code Profile} today, so {@link Title#recommendedVersion} is an approximation — the highest version in the profile's build list — not the real
 * package line. Verified true for all 131 profiles as of the phase-2 review. A round-2 runtime guard for this was removed (found in review: it never
 * actually ran, and even fixed would have decompressed assets/pack/tools.zip once per title on the phone for a check that only needs to run once); the
 * check now lives in {@code peanuts/scripts/check-profiles.sh}, a build-time script, zero runtime cost.
 */
final class LibraryScanner {
    static final int BASE = 0, UPDATE = 1, DLC = 2;
    enum Status { READY, BUILD, NO_PROFILE }
    /** The sub-states a BUILD title can be in (corrected in review): NOT_IN_APP mirrors NO_PROFILE (kept distinct so a
     *  caller that only has a Title, not the Status too, can still tell); FILE_GONE: the base or newest update file the scanner once found no longer resolves;
     *  UNSUPPORTED: the chosen version is not one of the profile's builds at all (today's silent "otherBuild"); SUPPORTED_OTHER: it is a listed build, just not
     *  the one the shipped shader tables were made for (expect a slower first build: a full shader scan); RECOMMENDED: the version Build is tuned for;
     *  UNKNOWN: no profile, or the reflective read of its builds failed (never blocks Build; the sheet just has nothing extra to say) */
    enum VersionState { NOT_IN_APP, FILE_GONE, UNSUPPORTED, SUPPORTED_OTHER, RECOMMENDED, UNKNOWN }
    private static final String PROBE_CACHE_VER = "|v2";   // bump when probe output changes so older cached entries re-probe once after an update
    private static final Pattern HEX16 = Pattern.compile("(?<![0-9A-Fa-f])([0-9A-Fa-f]{16})(?![0-9A-Fa-f])");
    private static final Set<String> EXT = new HashSet<>(Arrays.asList(".nsp", ".xci", ".nsz", ".xcz", ".nup"));   // .nsz / .xcz: compressed with nsz (issue #149)

    /** One title inside a file or folder: a base, an update or a DLC */
    static final class Source {
        final File file; final int kind; final String titleId, appId; final long version; final String name, publisher;
        Source(File file, int kind, String titleId, String appId, long version, String name, String publisher) {
            this.file = file; this.kind = kind; this.titleId = titleId; this.appId = appId; this.version = version; this.name = name == null ? "" : name; this.publisher = publisher == null ? "" : publisher;
        }
        /** From the probe (issue #149): the title's content as the .nup will hold it (the CNMT's sizes; -1 unknown: an older cache entry, no keys, a .nup or
         *  a dump), and of a compressed file what unpacking (solid) and checking (block) it takes */
        long size = -1, unpack, check;
        boolean plainNsp;   // A plaintext NSP verified by the package reader.
        boolean isNup() { return plainNsp || file.getName().toLowerCase(Locale.ROOT).endsWith(".nup"); }
        boolean canReimport() { return !plainNsp && isNup() && file.isFile(); }
        boolean isDump() { return file.isDirectory(); }
        /** Direct NSP/XCI ExeFS folder holding nsp-direct.tsv (zero RomFS copy) */
        boolean isDirect() { return dev.peanuts.build.NspDirect.isDirect(file); }
        /** An NSP, XCI, NSZ or XCZ: the importer makes the .nup or direct folder from it */
        boolean needsImport() { return !isNup() && !isDump(); }
        /** An .nsz or .xcz */
        boolean isCompressed() { return dev.peanuts.build.Compressed.is(file); }
        /** What the .nup gets from it: the probe's size, else the file's own length */
        long importBytes() { return size >= 0 ? size : file.length(); }
    }

    /** A game of the library: its base and what belongs to it, where its files live, its status */
    static final class Title {
        final String titleId;
        String name = "";
        Source base;
        final List<Source> updates = new ArrayList<>(), dlcs = new ArrayList<>();
        /** The original base dumps (NSP/XCI) of a game whose base is a .nup made from them: the game no longer needs them to play or rebuild, only to take a
         *  later update (an update's patch reads the base NCA's raw bytes, which the .nup does not keep). Settings › Library › Free up space offers them */
        final List<Source> originals = new ArrayList<>();
        Status status = Status.BUILD;
        VersionState versionState = VersionState.UNKNOWN;
        /** The profile's builds (game.tsv build rows, via Profile.buildMap/display): version → display ("1.0.1"), null when game.tsv names none. Empty: no
         *  profile, or the reflective read failed */
        Map<Long, String> supportedBuilds = Collections.emptyMap();
        /** The profile's builds as supportedBuilds has them, for every title with a profile, a READY one too (supportedBuilds is a BUILD title's only: its
         *  version state and its sheet read it). What the cover's "update found" question counts (Library.found, UpdateFound): an update the profile knows */
        Map<Long, String> profileBuilds = Collections.emptyMap();
        /** The highest version in supportedBuilds (see the class doc's gap note); -1 without supportedBuilds */
        long recommendedVersion = -1;
        /** The folder that holds (or will hold) the game and its <title ID>-work: the dump folder, the .nup's folder, or <game folder>/<name> for an NSP/XCI */
        File home;
        /** What upstream starts: the dump folder or the .nup (null before the import) */
        File launch;
        /** The pack found for it (null until READY) */
        File packDir;
        Title(String titleId) { this.titleId = titleId; }
        /** The newest update's version, else the base's */
        long version() { long v = base != null ? base.version : 0; for (Source u : updates) v = Math.max(v, u.version); return v; }
        /** The version in words: the Switch form when it is one (upper 16 bits = release), else the number */
        String versionText() { long v = version(); return v <= 0 ? "" : (v & 0xFFFF) == 0 ? "v" + (v >> 16) : "v" + v; }
        File workDir() { return home == null ? null : new File(home, titleId + "-work"); }
        /** Where the title's companions live: <work>/peanuts (beside android-pack) */
        File companionRoot() { return packDir != null ? new File(packDir.getParentFile(), "peanuts") : workDir() == null ? null : new File(workDir(), "peanuts"); }
    }

    private final Context ctx;
    private final ImporterPort importer = ImporterPort.get();
    private final Map<String, JSONArray> cache = new HashMap<>();
    private boolean cacheDirty;

    // Upstream's Add game has already identified these plaintext NSPs as usable in place.
    private final Set<String> directNsps = new HashSet<>();

    LibraryScanner(Context c) { ctx = c.getApplicationContext(); }

    /** The whole library, titles sorted by name (reads files and the network for names: off the main thread) */
    List<Title> scan() {
        loadCache();
        List<Source> sources = new ArrayList<>();
        java.util.Set<String> seen = new java.util.HashSet<>();   // a folder inside another of the lists (Switch and Switch/Updates): each file once
        List<Upstream.Entry> list = Upstream.games(ctx);
        directNsps.clear();
        for (Upstream.Entry entry : list) {
            File game = new File(entry.gameDir);
            if (DumpLayout.plainNsp(game)) directNsps.add(canonical(game.getPath()));
        }
        for (File root : PeanutsPrefs.roots(ctx)) walk(root, sources, seen);
        // the user's own picks (the sheet's Choose… / Add…), probed like the scan's files
        for (Title t : groupPreview(sources)) {
            String up = PeanutsPrefs.chosenUpdate(ctx, t.titleId);
            if (up != null && new File(up).isFile()) sources.addAll(probe(new File(up)));
            for (String d : PeanutsPrefs.chosenDlc(ctx, t.titleId)) if (new File(d).isFile()) sources.addAll(probe(new File(d)));
        }
        saveCache();
        Map<String, Title> titles = group(sources);
        for (Title t : titles.values()) {   // a plaintext NSP builds with its own game version (BuildService.stepImport): only what it holds itself
            if (t.base == null || !t.base.plainNsp) continue;
            t.updates.removeIf(x -> !samePath(x.file.getPath(), t.base.file.getPath()));
            t.dlcs.removeIf(x -> !samePath(x.file.getPath(), t.base.file.getPath()));
        }
        Map<String, String> profiles = Upstream.profiles();
        Map<String, String> catalogNames = CompanionPort.names(ctx);
        for (Title t : titles.values()) {
            // the home folder and what to launch
            if (t.base != null && t.base.isDirect()) { t.home = t.base.file.getParentFile(); t.launch = t.base.file; }
            else if (t.base != null && t.base.isDump()) { t.home = t.base.file; t.launch = t.base.file; }
            else if (t.base != null && t.base.isNup()) { t.home = t.base.file.getParentFile(); t.launch = t.base.file; }
            else {
                String n = !t.base.name.isEmpty() ? t.base.name : catalogNames.getOrDefault(t.titleId, profiles.getOrDefault(t.titleId, t.titleId));
                File home = PeanutsPrefs.homeFor(ctx, t.base.file);   // the game folder that holds the file, else the first (issue #546)
                t.home = home == null ? null : new File(home, safeName(n));
            }
            // the name
            t.name = t.base != null && !t.base.name.isEmpty() ? t.base.name : null;
            if (t.name == null) for (Source u : t.updates) if (!u.name.isEmpty()) { t.name = u.name; break; }
            if (t.name == null) t.name = catalogNames.get(t.titleId);
            if (t.name == null) t.name = profiles.get(t.titleId);
            if (t.name == null) for (Upstream.Entry e : list) if (e.titleId.equals(t.titleId) && !e.name.isEmpty()) { t.name = e.name; break; }
            if (t.name == null || t.name.isEmpty()) t.name = t.titleId;
            // the status
            if (!profiles.containsKey(t.titleId)) t.status = Status.NO_PROFILE;
            else {
                t.packDir = packOf(t, list);
                boolean directMissing = t.base != null && t.base.isDirect() && !dev.peanuts.build.NspDirect.missingFiles(t.base.file).isEmpty();
                t.status = t.launch != null && t.packDir != null && !directMissing ? Status.READY : Status.BUILD;
            }
            Collections.sort(t.updates, (a, b) -> Long.compare(b.version, a.version));
            // P1: the version state (not computed for READY: the pack already fits, and for NO_PROFILE the sheet's Profile.missing sentence is the whole story)
            if (t.status == Status.NO_PROFILE) t.versionState = VersionState.NOT_IN_APP;
            else {
                VersionInfo vi = versionInfo(t.titleId);
                t.profileBuilds = vi.builds;   // a READY title's too: the cover asks about an update the profile knows (issue #120; found in review: it never did)
                if (t.status == Status.BUILD) { t.supportedBuilds = vi.builds; t.recommendedVersion = vi.recommended; t.versionState = versionState(ctx, t); }
            }
        }
        List<Title> out = new ArrayList<>(titles.values());
        Collections.sort(out, (a, b) -> a.name.compareToIgnoreCase(b.name));
        return out;
    }

    /** Only the base titles, before the user's picks are added (to know which titles have picks) */
    private List<Title> groupPreview(List<Source> sources) { return new ArrayList<>(group(sources).values()); }

    /** Sources → titles by application ID; a base that is a dump or .nup wins over an NSP/XCI of the same title (it needs no import), and an uncompressed one
     *  over a compressed one (nothing to unpack); an update or DLC found both ways is listed once, uncompressed */
    private Map<String, Title> group(List<Source> sources) {
        Map<String, Title> titles = new LinkedHashMap<>();
        for (Source s : sources) {
            if (s.kind != BASE) continue;
            Title t = titles.computeIfAbsent(s.appId, Title::new);
            if (t.base == null || (s.isNup() || s.isDump()) && t.base.needsImport() || t.base.isCompressed() && s.needsImport() && !s.isCompressed()) t.base = s;
        }
        for (Source s : sources) {   // a .nup base: the NSPs/XCIs of the same title it was made from (see Title.originals)
            if (s.kind != BASE || !s.needsImport() || !s.file.isFile()) continue;
            Title t = titles.get(s.appId);
            if (t != null && t.base != null && t.base.isNup() && !t.base.plainNsp && t.base.titleId.equals(s.titleId)) t.originals.add(s);
        }
        for (Source s : sources) {
            if (s.kind == BASE) continue;
            Title t = titles.get(s.appId);
            if (t == null) continue;   // an update or DLC without its base: nothing to build
            List<Source> into = s.kind == UPDATE ? t.updates : t.dlcs;
            boolean dup = false; int twin = -1;
            for (int i = 0; i < into.size(); i++) {
                Source x = into.get(i);
                if (x.file.equals(s.file) && x.titleId.equals(s.titleId) && x.version == s.version) dup = true;
                else if (x.needsImport() && s.needsImport() && x.isCompressed() != s.isCompressed() && x.titleId.equals(s.titleId) && x.version == s.version) twin = i;
            }
            if (dup) continue;
            if (twin < 0) into.add(s);   // a .nup's own updates/DLC are listed too: the sheet shows what is inside it
            else if (into.get(twin).isCompressed()) into.set(twin, s);   // the same title as .nsp and .nsz: the uncompressed one
        }
        return titles;
    }

    /** The pack for a title: upstream's list when it has the game ready, else a pack.tsv in <home>/<ID>-work/<any>/ or <home's parent>/<ID>-work/<any>/, else the build folder's own pack when it is complete */
    private File packOf(Title t, List<Upstream.Entry> list) {
        if (t.launch == null) return null;
        for (Upstream.Entry e : list)
            if (e.ready && samePath(e.gameDir, t.launch.getPath()) && !Upstream.otherProgram(e.titleId, t.titleId, e.gameDir)) return new File(e.packDir);   // not another game's of a collection's .nup
        for (File h : new File[] {t.home, t.home == null ? null : t.home.getParentFile()}) {
            if (h == null) continue;
            File[] kids = new File(h, t.titleId + "-work").listFiles(File::isDirectory);
            if (kids != null) for (File k : kids) if (new File(k, "pack.tsv").isFile()) return k;
        }
        // The build folder's own place (<build folder>/<title ID>/pack, where a build with that folder set writes): a pack put there that no finished build
        // listed (copied from a PC, or left when its list entry went) was not seen until it was moved. Taken only when it starts the game as it is (Game.ready,
        // the check Play makes: the title, no unfinished module, the game's build, a shader library), so a pack a build is still writing is not called ready
        for (File dir : PeanutsPrefs.buildGameDirs(ctx, t.titleId)) {
            File built = new File(dir, "pack");
            if (new File(built, "pack.tsv").isFile() && ready(t.titleId, t.launch, built)) return built;
        }
        return null;
    }

    /** Game.ready for a game file and a pack folder that are not in upstream's list (reflection: Game is upstream's); false when it cannot be asked */
    private static boolean ready(String titleId, File game, File pack) {
        try {
            Class<?> k = Class.forName("dev.nxnative.android.Game");
            java.lang.reflect.Constructor<?> ctor = k.getDeclaredConstructor(String.class, String.class, String.class, String.class);
            java.lang.reflect.Method m = k.getDeclaredMethod("ready", k);
            ctor.setAccessible(true); m.setAccessible(true);
            return Boolean.TRUE.equals(m.invoke(null, ctor.newInstance(titleId, "", game.getPath(), pack.getPath())));
        } catch (ReflectiveOperationException | RuntimeException e) {
            return false;
        }
    }

    private static String canonical(String path) {
        try { return new File(path).getCanonicalPath(); } catch (IOException e) { return path; }
    }

    private static boolean samePath(String a, String b) {
        try { return new File(a).getCanonicalPath().equals(new File(b).getCanonicalPath()); } catch (IOException e) { return a.equals(b); }
    }

    // ---- P1: version truth ----

    private static final String NXP = "dev.nxnative.android.";

    /** The update a build of this title takes: the player's choice on its page (its version, else the last entry with its file), else the newest found; null
     *  when there is none, or none goes in (issue #867) */
    static Source update(Context c, Title t) {
        if (t.base != null && t.base.plainNsp) return null;
        long take = takeUpdate(c, t);
        if (take == dev.peanuts.build.FileChoice.NONE) return null;
        String picked = PeanutsPrefs.chosenUpdate(c, t.titleId);
        Source chosen = null, same = null;
        for (Source u : t.updates) {
            if (take > 0 && u.version != take) continue;
            if (picked != null && u.file.getPath().equals(picked)) chosen = u;
            if (take > 0 && same == null) same = u;   // the version picked, in another file now (or inside the .nup)
        }
        if (chosen == null) chosen = same;
        return chosen != null ? chosen : t.updates.isEmpty() ? null : t.updates.get(0);   // sorted newest first
    }

    /** The player's choice of update (PeanutsPrefs.takeUpdate); a version that is not found any more is no choice */
    static long takeUpdate(Context c, Title t) {
        long take = PeanutsPrefs.takeUpdate(c, t.titleId);
        if (take <= 0) return take;
        for (Source u : t.updates) if (u.version == take) return take;
        return dev.peanuts.build.FileChoice.ANY;
    }

    /** The version a build without an update makes: the base's. A .nup whose update carries the whole game has no base of its own: the file it was made from has */
    static long baseVersion(Title t) {
        if (t.base == null) return 0;
        for (Source s : t.originals) if (t.base.isNup()) return s.version;
        return t.base.version;
    }

    /** A BUILD title's version state (class doc): FILE_GONE first (nothing else matters once the file is not where it was found), then whether the version its
     *  build takes ({@link #update}) is in the profile's builds at all, and if so whether it is the one the shipped shader tables were made for. The cover's
     *  mark; {@code GameSheet.chosenVersionState} is the same of the page's own choice, which can be a file that is not scanned yet */
    static VersionState versionState(Context c, Title t) {
        Source up = update(c, t);
        if (fileGone(t.base) || fileGone(up)) return VersionState.FILE_GONE;
        if (t.supportedBuilds.isEmpty()) return VersionState.UNKNOWN;   // no profile builds data (the reflective read failed, or game.tsv names none): never blocks Build
        long v = up != null ? up.version : baseVersion(t);
        if (v < 0) return VersionState.UNKNOWN;   // a version not read (a plaintext NSP's snapshot): as GameSheet.chosenVersionState, never blocks Build
        if (!t.supportedBuilds.containsKey(v)) return VersionState.UNSUPPORTED;
        return v == t.recommendedVersion ? VersionState.RECOMMENDED : VersionState.SUPPORTED_OTHER;
    }

    private static boolean fileGone(Source s) {
        return s != null && (!s.file.exists() || (s.isDirect() && !dev.peanuts.build.NspDirect.missingFiles(s.file).isEmpty()));
    }

    /** The profile's builds (game.tsv build rows) for a title, via upstream's Profile (reflection, Upstream.java's own pattern): version → display, and the
     *  highest version (the class doc's gap note: an approximation of game.tsv's "package" line, which Profile does not expose — checked at build time
     *  instead of at runtime, see the class doc) */
    static final class VersionInfo {
        final Map<Long, String> builds = new LinkedHashMap<>();
        long recommended = -1;
    }

    private static VersionInfo versionInfo(String titleId) {
        VersionInfo info = new VersionInfo();
        try {
            Class<?> profileClass = Class.forName(NXP + "Profile");
            Method of = profileClass.getDeclaredMethod("of", String.class); of.setAccessible(true);
            Object p = of.invoke(null, titleId);
            if (p == null) return info;
            Method buildMap = profileClass.getDeclaredMethod("buildMap"); buildMap.setAccessible(true);
            Method display = profileClass.getDeclaredMethod("display", long.class); display.setAccessible(true);
            Map<?, ?> bm = (Map<?, ?>) buildMap.invoke(p);
            for (Object k : bm.keySet()) {
                long v = (Long) k;
                Object d = display.invoke(p, v);
                info.builds.put(v, d == null ? null : d.toString());
                if (v > info.recommended) info.recommended = v;
            }
        } catch (Throwable t) {
            Log.w("peanuts", "profile builds " + titleId + ": " + t);
        }
        return info;
    }

    // ---- The walk ----

    /** A root's dump folders and game files (LibraryWalk: two levels deep, mods left out); seen: the paths a root before took, which this one leaves */
    private void walk(File root, List<Source> out, java.util.Set<String> seen) {
        LibraryWalk.walk(root, 0, new LibraryWalk.Sink() {
            @Override public void dump(File d) { if (seen.add(d.getAbsolutePath())) out.addAll(LibraryScanner.this.dump(d)); }
            @Override public void file(File f) {
                if (!seen.add(f.getAbsolutePath())) return;
                String l = f.getName().toLowerCase(Locale.ROOT);
                int dot = l.lastIndexOf('.');
                if (dot > 0 && EXT.contains(l.substring(dot))) out.addAll(probe(f));
            }
        });
    }

    /** A dump folder: one base source (its updates are inside it, updates/<version>), version = the newest update's; with no update folder, the version its
     *  main's build is (LibraryWalk.versionOf: a base or one version's folder that holds an update's whole code, GitHub issue #370), else the base's */
    private List<Source> dump(File d) {
        String id = Upstream.titleIdOf(d);
        if (id == null) return Collections.emptyList();
        long v = 0;
        File[] ups = new File(d, "updates").listFiles(File::isDirectory);
        if (ups != null) for (File u : ups) try { v = Math.max(v, Long.parseLong(u.getName())); } catch (NumberFormatException e) { /* not a version */ }
        if (v == 0) v = Math.max(0, LibraryWalk.versionOf(LibraryWalk.mainBuildId(d), profileBuilds(id)));
        return Collections.singletonList(new Source(d, BASE, id, id, v, "", ""));
    }

    /** The profile's builds (game.tsv build rows: version to module to build ID) through upstream's Profile (reflection, as versionInfo); null when it has none */
    private static Map<Long, Map<String, String>> profileBuilds(String titleId) {
        try {
            Class<?> profileClass = Class.forName(NXP + "Profile");
            Method of = profileClass.getDeclaredMethod("of", String.class); of.setAccessible(true);
            Object p = of.invoke(null, titleId);
            if (p == null) return null;
            Method buildMap = profileClass.getDeclaredMethod("buildMap"); buildMap.setAccessible(true);
            @SuppressWarnings("unchecked") Map<Long, Map<String, String>> bm = (Map<Long, Map<String, String>>) buildMap.invoke(p);
            return bm;
        } catch (ReflectiveOperationException | RuntimeException e) {
            Log.w("peanuts", "profile builds " + titleId + ": " + e);
            return null;
        }
    }

    /** Program n &gt; 0's title ID of application app for a base or update package of a .nup (its title ID's low nibble, as Nup.Pkg.program), else null */
    private static String member(String app, Upstream.NupPkg p) {
        if (p.kind != BASE && p.kind != UPDATE) return null;
        try {
            long a = Long.parseUnsignedLong(app, 16), t = Long.parseUnsignedLong(p.titleId, 16);
            int n = (int) (t & 0xF);
            if (n == 0 || (t & ~0x80FL) != (a & ~0x80FL)) return null;
            return String.format(Locale.ROOT, "%016X", (a & ~0xFL) + n);
        } catch (NumberFormatException e) { return null; }
    }

    /** The titles in a file: a .nup's packages, or an NSP/XCI's probe (cached), or its name's title ID */
    List<Source> probe(File f) {
        String l = f.getName().toLowerCase(Locale.ROOT);
        boolean plainNsp = DumpLayout.plainNsp(f) && directNsps.contains(canonical(f.getPath()));
        if (l.endsWith(".nup") || plainNsp) {
            List<Source> out = new ArrayList<>();
            String app = Upstream.titleIdOf(f);
            boolean hasBase = false;
            long standaloneVersion = -1;
            if (plainNsp && app != null) {
                Source snapshot = new Source(f, BASE, app, app, DumpLayout.snapshotBuild(f), "", "");
                snapshot.plainNsp = true;
                return Collections.singletonList(snapshot);
            }
            List<Upstream.NupPkg> pkgs = Upstream.nupPackages(f);
            Map<String, Long> memberStandalone = new LinkedHashMap<>();   // a collection game whose .nup has only a standalone update of it: its version
            for (Upstream.NupPkg p : pkgs) if (p.kind == BASE && app == null) app = p.titleId;
            Map<String, String> profiles = app != null && !Upstream.profiles().containsKey(app) ? Upstream.profiles() : null;   // a collection: program 0 has no profile
            for (Upstream.NupPkg p : pkgs) {
                if (p.kind == BASE) hasBase = true;
                // NUP update flag 1 identifies a complete snapshot that does not need the base.
                if (p.kind == UPDATE && (p.flags & 1) != 0) standaloneVersion = Math.max(standaloneVersion, p.version);
                String owner = app != null ? app : baseOf(p.titleId, p.kind);
                String member = profiles == null ? null : member(app, p);
                if (member != null && profiles.containsKey(member)) owner = member;   // a game of the collection: a title of its own, played from this .nup (Pack.nupMembers)
                out.add(new Source(f, p.kind, member != null && profiles.containsKey(member) && p.kind == BASE ? member : p.titleId, owner, p.version, "", ""));
                // an update that holds its whole program (flag 1) stands for that game's base, as for one application below: the importer keeps no base then
                if (member != null && profiles.containsKey(member) && p.kind == UPDATE && (p.flags & 1) != 0) memberStandalone.merge(member, p.version, Math::max);
            }
            for (Map.Entry<String, Long> m : memberStandalone.entrySet())
                if (out.stream().noneMatch(x -> x.kind == BASE && x.appId.equals(m.getKey()))) { out.add(new Source(f, BASE, m.getKey(), m.getKey(), m.getValue(), "", "")); hasBase = true; }
            final String menu = app;   // a collection whose games have cards: its menu (program 0, no profile) gets none
            if (profiles != null && out.stream().anyMatch(x -> x.kind == BASE && !x.appId.equals(menu))) out.removeIf(x -> x.appId.equals(menu));
            if (app != null && !hasBase && standaloneVersion >= 0) {
                out.add(new Source(f, BASE, app, app, standaloneVersion, "", ""));
            } else if (out.isEmpty() && app != null) {
                out.add(new Source(f, BASE, app, app, 0, "", ""));
            }
            for (Source source : out) source.plainNsp = plainNsp;
            return out;
        }
        String key = f.getPath() + "|" + f.length() + "|" + f.lastModified() + PROBE_CACHE_VER;
        JSONArray a = cache.get(key);
        if (a == null && importer.available() && ImporterPort.ensureKeys(ctx)) {
            String json = importer.probe(f.getPath());
            if (json != null) {
                try { a = new JSONArray(json); cache.put(key, a); cacheDirty = true; } catch (org.json.JSONException e) { Log.w("peanuts", "probe " + f + ": " + e); }
            } else Log.w("peanuts", "probe " + f + ": " + importer.lastError());
        }
        List<Source> out = new ArrayList<>();
        if (a != null) {
            for (int i = 0; i < a.length(); i++) {
                JSONObject o = a.optJSONObject(i);
                if (o == null) continue;
                String id = o.optString("title_id").toUpperCase(Locale.ROOT);
                int kind = o.optInt("kind", BASE);
                String app = o.optString("app_id", "").toUpperCase(Locale.ROOT);
                if (!app.matches("[0-9A-F]{16}")) app = baseOf(id, kind);
                Source s = new Source(f, kind, id, app, o.optLong("version", 0), o.optString("name"), o.optString("publisher"));
                s.size = o.optLong("size", -1); s.unpack = o.optLong("unpack", 0); s.check = o.optLong("check", 0);
                out.add(s);
            }
        }
        if (out.isEmpty()) {   // no importer (or a file it could not read): the name's [title ID], its kind by the low bits
            Matcher m = HEX16.matcher(f.getName());
            if (m.find()) {
                String id = m.group(1).toUpperCase(Locale.ROOT);
                int kind = id.endsWith("000") ? BASE : id.endsWith("800") ? UPDATE : DLC;
                out.add(new Source(f, kind, id, baseOf(id, kind), 0, "", ""));
            }
        }
        collection(out);
        return out;
    }

    /**
     * An NSP/XCI of a collection (its application has no profile, programs n &gt; 0 of it have one, as Pack.nupMembers reads a .nup): its base, updates and
     * add-ons become each game's, so each game is a title of its own with them (an update or add-on in a file of its own too). The probe names the
     * application only; a Build of a game imports the whole application into one .nup (BuildService.importId) and builds its own program from it
     */
    private static void collection(List<Source> out) {
        Map<String, String> profiles = Upstream.profiles();
        Set<String> apps = new HashSet<>();
        for (Source s : out) if (s.appId.startsWith("01") && !profiles.containsKey(s.appId)) apps.add(s.appId);   // a Switch 1 application's, as BuildService.importId (Upstream.collectionApp)
        for (String app : apps) {
            List<String> games = new ArrayList<>();
            try {
                long a = Long.parseUnsignedLong(app, 16) & ~0xFL;
                for (int n = 1; n < 16; n++) { String id = String.format(Locale.ROOT, "%016X", a + n); if (profiles.containsKey(id)) games.add(id); }
            } catch (NumberFormatException e) { continue; }
            if (games.isEmpty()) continue;
            List<Source> add = new ArrayList<>();
            for (java.util.Iterator<Source> it = out.iterator(); it.hasNext(); ) {
                Source s = it.next();
                if (!s.appId.equals(app)) continue;
                it.remove();
                for (String g : games) {
                    Source m = new Source(s.file, s.kind, s.kind == BASE ? g : s.titleId, g, s.version, s.kind == DLC ? s.name : "", s.publisher);   // a base's or update's name is the collection's: the card takes the game's (its profile's)
                    m.size = s.size; m.unpack = s.unpack; m.check = s.check;
                    add.add(m);
                }
            }
            out.addAll(add);
        }
    }

    /** The base title ID an update or DLC belongs to, from its own ID: an update clears bit 11; a DLC is base + 0x1000 + n */
    static String baseOf(String titleId, int kind) {
        try {
            long id = Long.parseUnsignedLong(titleId, 16);
            if (kind == UPDATE) id &= ~0x800L;
            else if (kind == DLC) id = (id - 0x1000L) & ~0xFFFL;
            return String.format(Locale.ROOT, "%016X", id);
        } catch (NumberFormatException e) { return titleId; }
    }

    /** A folder name for a game (the .nup's folder under the game folder): letters, digits, space, - _ . ( ) only */
    static String safeName(String n) {
        String s = n.replaceAll("[^A-Za-z0-9 ._()\\-]", "").trim();
        return s.isEmpty() ? "game" : s;
    }

    // ---- Icons ----

    /** The app's copy of a title's icon: files/icons/&lt;title ID&gt;.png (app storage: Clear data and an uninstall empty it, an update keeps it) */
    private static File iconFile(Context c, Title t) { return new File(PeanutsPrefs.iconsDir(c), t.titleId + ".png"); }

    /**
     * The title's icon as files/icons/&lt;ID&gt;.png, null without one (off the main thread). In order: the one already there; the PNG beside a .nup of the title
     * (the PC builder's, or one {@link #keep} put there); the icon inside a .nup of the title (its meta block: the importer's since #158, the nup packer's); the
     * importer's from an NSP/XCI of the title, the originals of a .nup base among them (before #158 they were not asked, so an original put back did not bring
     * the icon back). A file kept in files/icons is never read again, so every way in writes a whole PNG the decoder reads, or nothing.
     * A title whose base is a .nup without an icon of its own gets the one found here beside it ({@link #keep}).
     */
    static File icon(Context c, Title t) {
        File out = iconFile(c, t);
        if (out.isFile() && out.length() > 0) { keep(c, t); return out; }
        Set<File> nups = new java.util.LinkedHashSet<>();   // a .nup that holds the base and its update is one file
        if (t.base != null && t.base.isNup()) nups.add(t.base.file);
        for (Source s : t.updates) if (s.isNup()) nups.add(s.file);
        for (File f : nups) {
            try { if (NupIcon.copyPng(NupIcon.beside(f), out)) return out; } catch (IOException | RuntimeException e) { Log.w("peanuts", "icon beside " + f.getName() + ": " + e); }
        }
        for (File f : nups) if (fromInside(f, out)) return out;
        ImporterPort imp = ImporterPort.get();
        if (!imp.available() || !ImporterPort.ensureKeys(c)) return null;
        List<Source> all = new ArrayList<>();   // the base, else the NSPs/XCIs a .nup base was made from (Title.originals), then the updates
        if (t.base != null) all.add(t.base);
        all.addAll(t.originals);
        all.addAll(t.updates);
        for (Source s : all) {
            if (!s.needsImport()) continue;
            out.getParentFile().mkdirs();
            if (imp.icon(s.file.getPath(), s.titleId, out.getPath()) == 0 && out.isFile() && out.length() > 0) { keep(c, t); return out; }
            out.delete();
        }
        // Direct NSP/XCI base: extract icon from the original base/update NSP/XCI referenced in nsp-direct.tsv
        if (t.base != null && t.base.isDirect()) {
            try {
                dev.peanuts.build.NspDirect.Manifest m = dev.peanuts.build.NspDirect.read(t.base.file);
                for (File f : new File[] {m.base, m.update}) {
                    if (f == null || !f.isFile()) continue;
                    out.getParentFile().mkdirs();
                    if (imp.icon(f.getPath(), t.titleId, out.getPath()) == 0 && out.isFile() && out.length() > 0) return out;
                    out.delete();
                }
            } catch (IOException | RuntimeException e) { Log.w("peanuts", "icon direct " + t.base.file + ": " + e); }
        }
        return null;
    }

    /** The icon inside a .nup (NupIcon.inside: a JPEG or a PNG) as a PNG at out; false when it carries none, or one the decoder does not read */
    private static boolean fromInside(File nup, File out) {
        byte[] b;
        try { b = NupIcon.inside(nup); } catch (IOException | RuntimeException e) { Log.w("peanuts", "icon inside " + nup.getName() + ": " + e); return false; }
        if (b == null) return false;
        Bitmap bm;
        try {
            BitmapFactory.Options o = new BitmapFactory.Options(); o.inJustDecodeBounds = true;
            BitmapFactory.decodeByteArray(b, 0, b.length, o);
            if (o.outWidth > 2048 || o.outHeight > 2048) { Log.w("peanuts", "icon inside " + nup.getName() + ": " + o.outWidth + "x" + o.outHeight + " is too large, skipped"); return false; }
            bm = BitmapFactory.decodeByteArray(b, 0, b.length);
        } catch (OutOfMemoryError e) { Log.w("peanuts", "icon inside " + nup.getName() + ": out of memory decoding it"); return false; }
        if (bm == null) { Log.w("peanuts", "icon inside " + nup.getName() + ": " + b.length + " bytes the decoder does not read"); return false; }
        File tmp = null;
        try {
            File dir = out.getParentFile();
            if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("cannot create " + dir);
            tmp = File.createTempFile(out.getName() + ".", ".tmp", dir);
            try (FileOutputStream o = new FileOutputStream(tmp)) { if (!bm.compress(Bitmap.CompressFormat.PNG, 100, o)) throw new IOException("the PNG encoder refused it"); }
            if (!tmp.renameTo(out)) throw new IOException("cannot rename " + tmp.getName());
            tmp = null;
            return true;
        } catch (IOException | RuntimeException e) {
            Log.w("peanuts", "icon inside " + nup.getName() + ": " + e);
            return false;
        } finally {
            if (tmp != null) tmp.delete();
            bm.recycle();
        }
    }

    /**
     * A title whose base is a .nup without an icon of its own gets the app's copy of its icon beside it (NupIcon.keep), once that copy is there: its cover then
     * outlives files/icons and the NSP or XCI it came from (issue #158). Library calls it for the icons it already had from files/icons; off the main thread
     */
    static void keep(Context c, Title t) {
        if (t.base == null || !t.base.isNup()) return;
        try { if (NupIcon.keep(t.base.file, GamePictures.gameIcon(c, t.titleId))) Log.i("peanuts", "icon: kept beside " + t.base.file.getName() + " (it carries none)"); }
        catch (IOException | RuntimeException e) { Log.w("peanuts", "icon beside " + t.base.file.getName() + ": " + e); }
    }

    // ---- The probe cache ----

    private File cacheFile() { return new File(ctx.getFilesDir(), "library-cache.json"); }

    private void loadCache() {
        cache.clear(); cacheDirty = false;
        File f = cacheFile();
        if (!f.isFile()) return;
        try {
            JSONObject o = new JSONObject(new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8));
            for (java.util.Iterator<String> it = o.keys(); it.hasNext(); ) {
                String k = it.next();
                if (!k.endsWith(PROBE_CACHE_VER)) { cacheDirty = true; continue; }
                JSONArray a = o.optJSONArray(k);
                if (a != null) cache.put(k, a);
            }
        } catch (Exception e) { Log.w("peanuts", "library cache: " + e); }
    }

    private void saveCache() {
        if (!cacheDirty) return;
        try {
            JSONObject o = new JSONObject();
            for (Map.Entry<String, JSONArray> e : cache.entrySet()) if (new File(e.getKey().substring(0, e.getKey().indexOf('|'))).isFile()) o.put(e.getKey(), e.getValue());   // entries of files that are gone fall out
            // a temp file of its own, then a rename over the cache: a scanner reading at the same time, another one saving, or a kill mid-write never sees half a file
            File tmp = File.createTempFile("library-cache", ".tmp", ctx.getFilesDir());
            try {
                Files.write(tmp.toPath(), o.toString().getBytes(StandardCharsets.UTF_8));
                Files.move(tmp.toPath(), cacheFile().toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING, java.nio.file.StandardCopyOption.ATOMIC_MOVE);
            } finally { tmp.delete(); }
        } catch (Exception e) { Log.w("peanuts", "library cache: " + e); }
        cacheDirty = false;
    }
}
