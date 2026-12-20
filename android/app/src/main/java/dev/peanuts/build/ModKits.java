package dev.peanuts.build;

import android.content.Context;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

import dev.nxnative.android.BuildConfig;
import dev.peanuts.mods.ModPort;
import dev.peanuts.mods.PortInstall;

/**
 * Mod kits (peanuts-docs/development/BUILD-KITS.md, "Mod kits"): the versioned conversion of a whole mod made for another version of a game, such as CTGP Deluxe's. A kit is
 * one recipe ({@link ModPort}), data only: no code, and nothing of the game or the mod. The APK brings the list (modkits.tsv: every version with its notes, and how
 * a mod is known) and, a bundled one, each port's newest kit (assets/kits/mods/); the kits release of the app's line (Kits.tag) has the kits and newer lists, so a fix of a conversion needs no app
 * release. A mod that is added gets its kit then (dev.peanuts.ui.ModKitGet). Fetching, the releases'
 * key, the player's yes and the cache's writes are the build kits' ({@link Kits}); unlike a build kit, a mod kit belongs to no app version but names the port
 * level it needs ({@link ModPort#LEVEL}): an older app keeps the newest one it can run and says that a newer one needs an app update.
 */
public final class ModKits {
    private ModKits() {}

    static final String LIST = "modkits.tsv", BAKED = "kits/mods/", HEAD = "# mod kits\tformat 1";
    static final int MAX_KIT = 1 << 20, MAX_LIST = 1 << 20;
    /** Counts the lists and kits that came in this process: what was read from them before is old then (dev.peanuts.ui.ModKitUi) */
    public static volatile int changes;

    /** Whether this APK may fetch mod kits: it carries the releases' key (build.gradle nxModKits, and every remote APK) */
    public static boolean fetches() { return BuildConfig.NX_MOD_KITS && !BuildConfig.NX_KITS_KEY.isEmpty(); }

    /** A version of a port's kit */
    public static final class Kit {
        public final String titleId, port, version, date, file, sha256;
        public final int needs, size;
        Kit(String titleId, String port, String version, String date, int needs, String file, int size, String sha256) {
            this.titleId = titleId; this.port = port; this.version = version; this.date = date; this.needs = needs; this.file = file; this.size = size; this.sha256 = sha256;
        }
        /** Whether this app can run it; a newer app can */
        public boolean runs() { return needs <= ModPort.LEVEL; }
        @Override public String toString() { return port + " " + version; }
    }

    /** A mod a port is for: its name, and the files it is known by ({@link #in}, {@link #is}), so that it is known before its kit is here */
    public static final class Mod {
        public final String titleId, port, name;
        final List<String> match = new ArrayList<>();
        Mod(String titleId, String port, String name) { this.titleId = titleId; this.port = port; this.name = name; }
        /** Whether a folder that holds a mod's romfs/ and exefs/ is this mod's */
        public boolean is(File root) {
            for (String m : match) if (!new File(root, m).exists()) return false;
            return !match.isEmpty();
        }
        /** The same by the names of a zip's entries, wherever in it the mod's root is */
        public boolean in(java.util.Collection<String> names) {
            for (String m : match) {
                boolean found = false;
                for (String n : names) { String p = "/" + n; if (p.endsWith("/" + m) || p.contains("/" + m + "/")) { found = true; break; } }
                if (!found) return false;
            }
            return !match.isEmpty();
        }
    }

    /** A list: every kit, every mod and every note, in its order */
    static final class Book {
        final List<Kit> kits = new ArrayList<>();
        final List<Mod> mods = new ArrayList<>();
        final List<KitNotes.Note> notes = new ArrayList<>();
        final List<String[]> entries = new ArrayList<>();   // the catalogue's rows (dev.peanuts.mods.ModCatalog), as they are
    }

    /** A list's rows, or null when text is not a format 1 list. A row that is not well formed makes the whole list null: a damaged file is never half used. A later
     *  app's rows do not stop an earlier one, as one list serves all app versions of a line: a row of a kind this app does not know is passed over, a note of a kind it does not know
     *  is kept (What's new shows it without a heading), and a note's further columns are left out */
    static Book parse(String text) {
        if (text == null || !text.startsWith(HEAD + "\n")) return null;
        Book b = new Book();
        for (String l : text.substring(HEAD.length() + 1).split("\n")) {
            String[] c = l.split("\t", -1);
            if (c.length < 4 || !c[0].matches("[a-z]{1,16}") || !c[1].matches("[0-9A-F]{16}") || !c[2].matches("[a-z0-9-]{1,32}") || c[3].isEmpty()) return null;
            if (c[0].equals("mod") && c.length == 4) { b.mods.add(new Mod(c[1], c[2], c[3])); continue; }
            if (c[0].equals("match") && c.length == 4) {
                Mod m = b.mods.isEmpty() ? null : b.mods.get(b.mods.size() - 1);
                if (m == null || !m.titleId.equals(c[1]) || !m.port.equals(c[2]) || c[3].startsWith("/") || c[3].contains("..")) return null;   // a match row belongs to the mod row above it
                m.match.add(c[3]);
                continue;
            }
            if (c[0].equals("entry")) { if (c.length >= 5) b.entries.add(c); continue; }   // the catalogue: an app of 0.1.10 or later passes this kind over
            if (!Arrays.asList("kit", "note", "mod", "match").contains(c[0])) continue;
            if (!KitNotes.VERSION.matcher(c[3]).matches()) return null;
            if (c[0].equals("kit") && c.length == 9) {
                if (!c[4].matches("\\d{4}-\\d{2}-\\d{2}") || !c[5].matches("[1-9]\\d?") || !c[8].matches("[0-9a-f]{64}") || !c[7].matches("[1-9]\\d{0,6}") || Integer.parseInt(c[7]) > MAX_KIT
                        || !c[6].equals("modkit-" + c[1] + "-" + c[2] + "-" + c[8].substring(0, 12) + ".zip")) return null;   // another port's kit, or a download without end
                for (Kit k : b.kits) if (k.titleId.equals(c[1]) && k.port.equals(c[2]) && k.version.equals(c[3])) return null;
                b.kits.add(new Kit(c[1], c[2], c[3], c[4], Integer.parseInt(c[5]), c[6], Integer.parseInt(c[7]), c[8]));
            } else if (c[0].equals("note") && KitNotes.note(c) != null) {
                b.notes.add(KitNotes.note(c));
            } else return null;
        }
        return b;
    }

    /** The APK's list and the fetched one together: what either has, the APK's own where both have a version (its kit is here) */
    static Book book(Context c) {
        Book baked = parse(asset(c, LIST)), fetched = fetched(c);
        if (baked == null) return fetched != null ? fetched : new Book();
        if (fetched == null) return baked;
        Book out = new Book();
        out.kits.addAll(baked.kits);
        for (Kit k : fetched.kits) if (find(baked, k.titleId, k.port, k.version) == null) out.kits.add(k);
        // a mod as the newer list knows it: the fetched one's
        java.util.Set<String> known = new java.util.HashSet<>();
        for (Mod m : fetched.mods) { out.mods.add(m); known.add(m.titleId + m.port); }
        for (Mod m : baked.mods) if (!known.contains(m.titleId + m.port)) out.mods.add(m);
        // a version's notes from one of the two, the fetched list's first: a published text may have been put right
        java.util.Set<String> of = new java.util.HashSet<>();
        for (KitNotes.Note n : fetched.notes) { out.notes.add(n); of.add(n.titleId + n.port + n.version); }
        for (KitNotes.Note n : baked.notes) if (!of.contains(n.titleId + n.port + n.version)) out.notes.add(n);
        // the catalogue as published: an entry taken out of the tree (its makers asked) is gone with the next list, and the APK's copy does not bring it back
        out.entries.addAll(fetched.entries);
        return out;
    }

    /** Whether a list has every version of another (null: none): the releases only ever add, so one that lacks a version is an older one, however well it is signed */
    static boolean covers(Book now, Book had) {
        if (had != null) for (Kit k : had.kits) if (find(now, k.titleId, k.port, k.version) == null) return false;
        return true;
    }

    /** The list that was fetched last; null: none, or a damaged one */
    private static Book fetched(Context c) {
        File f = new File(Kits.dir(c), LIST);
        if (!f.isFile()) return null;
        try { return parse(new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8)); } catch (IOException e) { return null; }
    }

    private static Kit find(Book b, String titleId, String port, String version) {
        for (Kit k : b.kits) if (k.titleId.equals(titleId) && k.port.equals(port) && k.version.equals(version)) return k;
        return null;
    }

    /** A version of a port; null when no list has it */
    public static Kit find(Context c, String titleId, String port, String version) { return find(book(c), titleId, port, version); }

    /** The mods of a game that have a kit */
    public static List<Mod> mods(Context c, String titleId) {
        List<Mod> out = new ArrayList<>();
        for (Mod m : book(c).mods) if (m.titleId.equals(titleId.toUpperCase(Locale.ROOT))) out.add(m);
        return out;
    }

    /** The mod a folder with a mod's romfs/ and exefs/ holds; null: none that has a kit */
    public static Mod of(Context c, String titleId, File root) {
        for (Mod m : mods(c, titleId)) if (m.is(root)) return m;
        return null;
    }

    /** The mod a zip holds, by its entries' names; null: none that has a kit */
    public static Mod of(Context c, String titleId, java.util.Collection<String> names) {
        for (Mod m : mods(c, titleId)) if (m.in(names)) return m;
        return null;
    }

    /** The catalogue's rows: the fetched list's once one was fetched, else the APK's (dev.peanuts.mods.ModCatalog.parse reads them) */
    public static List<String[]> entries(Context c) { return book(c).entries; }

    /** How many kits the lists name */
    public static int count(Context c) { return book(c).kits.size(); }

    /** A port's newest version this app can run (here: only among those whose kit is on this device); null when it has none */
    public static Kit newest(Context c, String titleId, String port, boolean here) {
        Kit out = null;
        for (Kit k : book(c).kits)
            if (k.titleId.equals(titleId) && k.port.equals(port) && k.runs() && (out == null || KitNotes.compare(k.version, out.version) > 0) && (!here || bytes(c, k) != null)) out = k;
        return out;
    }

    /** A port's newest version when it needs a newer app than this one; null when this app can run the newest */
    public static Kit needsApp(Context c, String titleId, String port) {
        Kit out = null;
        for (Kit k : book(c).kits) if (k.titleId.equals(titleId) && k.port.equals(port) && (out == null || KitNotes.compare(k.version, out.version) > 0)) out = k;
        return out == null || out.runs() ? null : out;
    }

    /** A port's notes, newest version first, each version's in the list's order */
    public static List<KitNotes.Note> notes(Context c, String titleId, String port) {
        List<KitNotes.Note> out = new ArrayList<>();
        for (KitNotes.Note n : book(c).notes) if (n.titleId.equals(titleId) && n.port.equals(port)) out.add(n);
        out.sort((x, y) -> KitNotes.compare(y.version, x.version));   // stable: a version's lines keep their order
        return out;
    }

    /** The date of a version, or null */
    public static String date(Context c, String titleId, String port, String version) { Kit k = find(c, titleId, port, version); return k == null ? null : k.date; }

    /** A port for a mod's install: the newest version this app can run whose kit is here and right, read from it; null: none is. A kit that cannot be read (damaged,
     *  or not what its list says) is passed over for the version before it */
    public static ModPort here(Context c, String titleId, String port, Kits.Log log) {
        List<Kit> l = new ArrayList<>();
        for (Kit k : book(c).kits) if (k.titleId.equals(titleId) && k.port.equals(port) && k.runs()) l.add(k);
        l.sort((x, y) -> KitNotes.compare(y.version, x.version));
        for (Kit k : l) {
            if (bytes(c, k) == null) continue;
            try { ModPort p = port(c, k); keep(c, k, log); return p; }
            catch (IOException e) { log.line("mod kit " + k + ": " + e.getMessage()); }
        }
        return null;
    }

    /** A kit's recipe, checked again: the bytes are the ones its list names, and it holds that port's recipe and nothing else */
    public static ModPort port(Context c, Kit k) throws IOException {
        if (!k.runs()) throw new IOException("it needs a newer app");
        byte[] b = bytes(c, k);
        if (b == null) throw new IOException("it is not on this device");
        return recipe(b, k);
    }

    /** The recipe in a kit's bytes, or an IOException that says what is wrong with the kit */
    static ModPort recipe(byte[] zip, Kit k) throws IOException {
        String entry = Kits.KIT_GAMES + k.titleId + "/mod_ports/" + k.port + ".tsv";
        Map<String, byte[]> files = new HashMap<>();
        try (ZipInputStream z = new ZipInputStream(new ByteArrayInputStream(zip))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                String n = e.getName();
                if (!n.equals("kit.tsv") && !n.equals(entry)) throw new IOException("it holds more than its recipe (" + n + ")");
                byte[] b = read(z, MAX_KIT);
                if (b == null) throw new IOException("its " + n + " is too large");
                if (files.put(n, b) != null) throw new IOException("it holds " + n + " twice");
            }
        } catch (IllegalArgumentException e) { throw new IOException("it is not a zip this app reads", e); }
        byte[] tsv = files.get("kit.tsv"), recipe = files.get(entry);
        if (tsv == null || recipe == null) throw new IOException("it is not a mod kit");
        String want = "format\t1\nkind\tmod\ntitle_id\t" + k.titleId + "\nport\t" + k.port + "\nversion\t" + k.version + "\nneeds\t" + k.needs + "\nfile\t" + entry + "\t" + sha(recipe) + "\n";
        if (!want.equals(new String(tsv, StandardCharsets.UTF_8))) throw new IOException("its kit.tsv is not of " + k);
        ModPort p = ModPort.parse(k.port + ".tsv", new String(recipe, StandardCharsets.UTF_8));
        p.version = k.version;
        p.sha256 = k.sha256;
        return p;
    }

    /** A kit's bytes when they are here, in the APK or in the cache, and the ones its list names; null otherwise */
    static byte[] bytes(Context c, Kit k) {
        byte[] b = null;
        try (InputStream in = c.getAssets().open(BAKED + k.file)) { b = read(in, MAX_KIT); } catch (IOException e) { b = null; }
        if (b != null && sha(b).equals(k.sha256)) return b;
        File f = cached(c, k);
        if (!f.isFile()) return null;
        try (InputStream in = new FileInputStream(f)) { b = read(in, MAX_KIT); } catch (IOException e) { return null; }
        return b != null && sha(b).equals(k.sha256) ? b : null;
    }

    /** Whether a kit is on this device and right */
    public static boolean here(Context c, Kit k) { return bytes(c, k) != null; }

    static File cached(Context c, Kit k) { return new File(new File(Kits.dir(c), "mods"), k.sha256 + ".zip"); }

    /**
     * Fetches the releases' list and each port's newest kit this app can run that is not here yet, when the player allowed downloads; the list in hand stays when
     * nothing can be reached, or when the new one is not well formed or not signed. Whether the releases answered
     */
    public static boolean refresh(Context c, Kits.Log log) {
        if (!Kits.allowed(c) || !fetches()) { log.line("mod kits: downloads are not allowed: nothing fetched"); return false; }
        try {
            byte[] b = Kits.fetchSigned(LIST, MAX_LIST);
            Book now = parse(new String(b, StandardCharsets.UTF_8));
            if (now == null) log.line("mod kits: the releases' list is not one: kept the one in hand");
            else if (!covers(now, fetched(c))) log.line("mod kits: the releases' list is older than the one in hand, which is kept");
            else { Kits.replace(new File(Kits.dir(c), LIST), b); changes++; }
        } catch (IOException e) {
            log.line("mod kits: list not fetched (" + e.getMessage() + "): the one in hand");
            return false;
        }
        for (Kit k : book(c).kits) {
            Kit newest = newest(c, k.titleId, k.port, false);
            if (newest == null || !newest.sha256.equals(k.sha256) || bytes(c, k) != null) continue;
            try { download(c, k); log.line("mod kits: " + k + " downloaded"); }
            catch (IOException e) { log.line("mod kits: " + k + ": " + e.getMessage()); }
        }
        return true;
    }

    /** A kit's bytes from the releases into the cache, when they are the ones its list names */
    public static void download(Context c, Kit k) throws IOException {
        if (!Kits.allowed(c) || !fetches()) throw new IOException("downloads of kits are not allowed");
        take(c, k, Kits.fetch(k.file, k.size));
    }

    /** Bytes that came from somewhere into the cache, when they are kit k's and hold what it says */
    static void take(Context c, Kit k, byte[] b) throws IOException {
        if (b.length != k.size || !sha(b).equals(k.sha256)) throw new IOException(k.file + " does not match its checksum");
        recipe(b, k);
        Kits.replace(cached(c, k), b);
        changes++;
    }

    /** Keeps a kit the APK brings in the cache too: an update of the app brings the newest one only, and a mod goes back to the one it had without a download */
    public static void keep(Context c, Kit k, Kits.Log log) {
        if (k == null || cached(c, k).isFile()) return;
        byte[] b = bytes(c, k);
        try { if (b != null) Kits.replace(cached(c, k), b); } catch (IOException e) { log.line("mod kit " + k + " not kept: " + e.getMessage()); }
    }

    /** Changes an installed mod to kit k, fetched when it is not here and the player allowed downloads (PortInstall.update). Off the UI thread */
    public static void apply(Context c, File mod, Kit k, ModPort.GameFiles game, java.util.function.BooleanSupplier gameRuns, Kits.Log log) throws IOException {
        PortInstall.Receipt r = PortInstall.receipt(mod);
        if (r != null) keep(c, find(c, r.titleId, r.port, r.version), log);
        if (!here(c, k)) {
            try { download(c, k); }
            catch (IOException e) { throw new IOException("Version " + k.version + " could not be downloaded (" + e.getMessage() + ").", e); }
        }
        ModPort p;
        try { p = port(c, k); }
        catch (IOException e) { throw new IOException("Version " + k.version + " cannot be used (" + e.getMessage() + ").", e); }
        keep(c, k, log);
        PortInstall.update(mod, p, game, gameRuns);
    }

    /** Use a kit file…: a mod kit downloaded on another device, taken only when a list this app trusts names its SHA-256. null: no mod kit of a list */
    static Kit importBytes(Context c, byte[] b) throws IOException {
        String s = sha(b);
        for (Kit k : book(c).kits) if (k.sha256.equals(s)) {
            if (!k.runs()) throw new IOException("Version " + k.version + " of this mod kit needs a newer Peanuts Native.");
            take(c, k, b);
            return k;
        }
        return null;
    }

    private static String asset(Context c, String name) {
        try (InputStream in = c.getAssets().open(BAKED + name)) { byte[] b = read(in, MAX_LIST); return b == null ? null : new String(b, StandardCharsets.UTF_8); }
        catch (IOException e) { return null; }
    }

    /** The stream's bytes, or null when there are more than max */
    private static byte[] read(InputStream in, int max) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] b = new byte[1 << 14];
        for (int n; (n = in.read(b)) > 0; ) {
            if (out.size() + n > max) return null;
            out.write(b, 0, n);
        }
        return out.toByteArray();
    }

    static String sha(byte[] b) {
        try {
            StringBuilder h = new StringBuilder();
            for (byte x : java.security.MessageDigest.getInstance("SHA-256").digest(b)) h.append(String.format(Locale.ROOT, "%02x", x));
            return h.toString();
        } catch (java.security.NoSuchAlgorithmException e) { throw new IllegalStateException(e); }
    }
}
