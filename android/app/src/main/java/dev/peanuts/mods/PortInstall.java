package dev.peanuts.mods;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.TreeSet;

/**
 * A port's installed mod, changed to another version of its mod kit in place (peanuts-docs/development/BUILD-KITS.md, "Mod kits"), without the mod's own download. The install
 * ({@link ModImporter}) keeps beside the mod's files, in {@code .port/}, what that needs: {@code port.tsv}, which version the files are and where each came from, and
 * {@code src/}, the mod's files the port does not install (its own archives, whose texts and pictures go into the game's). Its code is never kept.
 * <p>
 * {@link #update} makes everything new beside the mod first ({@code .port/next/}); until that is done and written down ({@code journal.tsv}) nothing of the
 * installed mod changed, and a stop or an error leaves the version before. What is left then are renames on one storage: {@link #finish} does them, and does
 * them again from the start when it was stopped (ModRuntime.mods settles such a mod before anything reads it), so a mod is never between two versions.
 * Going back is the same with the version before. Plain Java, like {@link ModImporter}.
 */
public final class PortInstall {
    private PortInstall() {}

    static final String DIR = ".port", RECEIPT = "port.tsv", SRC = "src", NEXT = "next", HOLD = "hold", JOURNAL = "journal.tsv", JOURNAL2 = "journal2.tsv", HEAD = "# port\tformat 1";

    /** What an installed port's port.tsv says */
    public static final class Receipt {
        public String titleId = "", port = "", version = "", sha256 = "";
        /** The version it was before the last change, "" when there is none (Go back) */
        public String before = "";
        /** An installed file's path → the mod's path it came from */
        final Map<String, String> files = new LinkedHashMap<>();
        /** Installed files made from the game's */
        final Set<String> made = new TreeSet<>();
        /** Every file the mod's download had, so a later version still knows the mod */
        final Set<String> has = new TreeSet<>();

        String text() {
            StringBuilder b = new StringBuilder(HEAD).append('\n');
            b.append("title_id\t").append(titleId).append("\nport\t").append(port).append("\nversion\t").append(version).append("\nsha256\t").append(sha256).append("\nbefore\t").append(before).append('\n');
            for (Map.Entry<String, String> e : files.entrySet()) b.append("file\t").append(e.getKey()).append('\t').append(e.getValue()).append('\n');
            for (String m : made) b.append("made\t").append(m).append('\n');
            for (String h : has) b.append("has\t").append(h).append('\n');
            return b.toString();
        }

        static Receipt parse(String text) throws IOException {
            if (!text.startsWith(HEAD + "\n")) throw new IOException("not a port's record");
            Receipt r = new Receipt();
            for (String l : text.substring(HEAD.length() + 1).split("\n")) {
                String[] c = l.split("\t", -1);
                if (c.length == 3 && c[0].equals("file")) r.files.put(c[1], c[2]);
                else if (c.length == 2 && c[0].equals("made")) r.made.add(c[1]);
                else if (c.length == 2 && c[0].equals("has")) r.has.add(c[1]);
                else if (c.length == 2 && c[0].equals("title_id")) r.titleId = c[1];
                else if (c.length == 2 && c[0].equals("port")) r.port = c[1];
                else if (c.length == 2 && c[0].equals("version")) r.version = c[1];
                else if (c.length == 2 && c[0].equals("sha256")) r.sha256 = c[1];
                else if (c.length == 2 && c[0].equals("before")) r.before = c[1];
                else throw new IOException("a port's record has a line it cannot have");
            }
            return r;
        }
    }

    private static File dir(File mod) { return new File(mod, DIR); }

    /** The record of an installed port; null when the mod is none, or was installed before ports kept one (it then updates when it is added again) */
    public static Receipt receipt(File mod) {
        File f = new File(dir(mod), RECEIPT);
        if (!f.isFile()) return null;
        try { return Receipt.parse(new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8)); } catch (IOException e) { return null; }
    }

    /** The record of a port's install in a folder that is picked to be added (a mod's own folder, as an install left it): null when it has none for this game,
     *  or a change of it was not finished there */
    static Receipt carried(File root, String titleId) {
        Receipt r = receipt(root);
        return r == null || !r.titleId.equalsIgnoreCase(titleId) || pending(root) ? null : r;
    }

    /** Copies such a folder's record and the mod's files it kept ({@code .port/src}) to the new install, as an install of it writes them */
    static void carry(File root, File mod) throws IOException {
        File from = dir(root), to = dir(mod);
        for (Map.Entry<String, File> e : ModPort.files(new File(from, SRC)).entrySet()) {
            File t = new File(new File(to, SRC), e.getKey());
            Files.createDirectories(t.getParentFile().toPath());
            Files.copy(e.getValue().toPath(), t.toPath(), StandardCopyOption.REPLACE_EXISTING);
        }
        Files.createDirectories(to.toPath());
        write(new File(to, RECEIPT), new String(Files.readAllBytes(new File(from, RECEIPT).toPath()), StandardCharsets.UTF_8));
    }

    /** Whether a mod's name is the one its port gives it, or that name with the number a second install of it got (ModStore.freeName: "Name (2)") */
    public static boolean named(String modName, String portName) {
        String n = ModStore.sanitizeName(portName);
        return modName.equals(portName) || modName.equals(n) || modName.matches(java.util.regex.Pattern.quote(n) + " \\(\\d+\\)");
    }

    /** Whether an installed mod is a copy of a port's mod: its record is that port's; or it has none and is named as the port names it (a port's install before mod
     *  kits, which brings no code), or it still has the mod's own files (raw: added as it is) */
    public static boolean same(ModStore.Mod m, String port, String portName, java.util.function.Predicate<File> raw) {
        Receipt r = receipt(m.dir);
        if (r != null) return r.port.equals(port);
        return !m.hasCode() && named(m.name, portName) || raw.test(m.dir);
    }

    /** What {@link #merge} did: the folder of the mod that stays, and the names of the ones that went */
    public static final class Merged {
        public String keep;
        public final List<String> gone = new ArrayList<>();
    }

    /**
     * One mod of a port where there are several copies of it ({@link #same}): the one with the record written last (the install or change the player made last)
     * stays, in the place and with the switch of the first copy in the order, and the others go: their files are the same mod's, and only that one can update.
     * Nothing changes when no copy has a record (its row offers Convert or Add again) or there is one copy. Off the UI thread: a copy's files can be GBs.
     * prefer: the folder of the copy that stays whatever the records' times say (the one just installed), null for none. out is filled as it goes, so a stop in
     * the middle still says what was done
     */
    public static Merged merge(File modsRoot, String titleId, String port, String portName, java.util.function.Predicate<File> raw, String prefer, Merged out) throws IOException {
        List<ModStore.Mod> copies = new ArrayList<>();
        ModStore.Mod keep = null;
        long at = Long.MIN_VALUE;
        for (ModStore.Mod m : ModStore.list(modsRoot, titleId)) {
            if (pending(m.dir) || !same(m, port, portName, raw)) continue;
            copies.add(m);
            long t = m.dir.getName().equals(prefer) ? Long.MAX_VALUE : new File(dir(m.dir), RECEIPT).lastModified();
            if (receipt(m.dir) != null && t > at) { keep = m; at = t; }
        }
        if (keep == null) return out;
        out.keep = keep.dir.getName();
        copies.remove(keep);
        // the first in the order last: the place and the switch the mod keeps are that one's (ModStore.takePlace)
        for (int i = copies.size() - 1; i >= 0; i--) {
            out.keep = ModStore.takePlace(modsRoot, titleId, out.keep, copies.get(i).dir.getName(), portName, null);
            out.gone.add(copies.get(i).name);
        }
        return out;
    }

    /** What of a mod's files a port keeps besides those it installs: data, as ModPort.data, with the mod's own root */
    private static boolean keeps(String rel) { return ModPort.data(rel); }

    /**
     * After an install: the record and the mod's files the port left out. root: the mod's download; plan: what was installed from it; made: the paths the port
     * wrote from the game's files (over what the plan put there)
     */
    static void installed(File mod, String titleId, ModPort port, File root, Map<String, String> plan, Set<String> made) throws IOException {
        Receipt r = new Receipt();
        r.titleId = titleId; r.port = port.id(); r.version = port.version; r.sha256 = port.sha256;
        Map<String, File> files = ModPort.files(root);
        r.has.addAll(files.keySet());
        r.made.addAll(made);
        for (Map.Entry<String, String> e : plan.entrySet()) if (!made.contains(e.getKey())) r.files.put(e.getKey(), e.getValue());
        Set<String> there = new HashSet<>(r.files.values());
        for (Map.Entry<String, File> e : files.entrySet()) {
            if (there.contains(e.getKey()) || !keeps(e.getKey())) continue;
            File t = new File(new File(dir(mod), SRC), e.getKey());
            Files.createDirectories(t.getParentFile().toPath());
            Files.copy(e.getValue().toPath(), t.toPath(), StandardCopyOption.REPLACE_EXISTING);
        }
        Files.createDirectories(dir(mod).toPath());
        write(new File(dir(mod), RECEIPT), r.text());
    }

    private static void put(File f, byte[] b) throws IOException {
        Files.createDirectories(f.getParentFile().toPath());
        Files.write(f.toPath(), b);
    }

    /**
     * Changes the mod to port's version. game: the game's own files, which a port's texts and pictures go into; gameRuns: whether a game runs, asked before the mod
     * itself changes (null: not asked). An IOException with player words when it cannot; the mod is then as it was, unless it is {@link #pending}
     */
    public static void update(File mod, ModPort port, ModPort.GameFiles game, java.util.function.BooleanSupplier gameRuns) throws IOException {
        if (pending(mod)) finish(mod);
        Receipt r = receipt(mod);
        if (r == null || !r.port.equals(port.id())) throw new IOException("This mod was added before its conversion could be updated. Add it once more.");
        change(mod, r, new ArrayList<>(), port, game, gameRuns);
    }

    /**
     * Converts a mod that was added as it is, before its port was there: its files lie in the mod's folder as in its download, so they go to the port's places from
     * there, without the download, and what the mod then holds is what an install of it with this port holds. Its code goes (made for another version, it cannot run).
     * The same rules as {@link #update}, and the same way back from a stop; there is no way back to the mod as it was but adding it again without the port
     */
    public static void convert(File mod, String titleId, ModPort port, ModPort.GameFiles game, java.util.function.BooleanSupplier gameRuns) throws IOException {
        if (pending(mod)) finish(mod);
        if (receipt(mod) != null) throw new IOException("This mod is converted already.");
        Receipt r = new Receipt();
        r.titleId = titleId; r.port = port.id();
        List<String> code = new ArrayList<>();
        for (String f : ModPort.files(mod).keySet()) {
            if (!f.startsWith("romfs/") && !f.startsWith("exefs/") && !f.startsWith("exefs_patches/")) continue;   // its cheats, its place in the list
            r.has.add(f);
            if (ModPort.data(f)) r.files.put(f, f); else code.add(f);
        }
        change(mod, r, code, port, game, gameRuns);
    }

    /** The mod as r says it is, with the files in gone taken out, becomes port's version */
    private static void change(File mod, Receipt r, List<String> gone, ModPort port, ModPort.GameFiles game, java.util.function.BooleanSupplier gameRuns) throws IOException {
        if (game == null) throw new IOException("Build the game first. The conversion needs the game's own files.");
        Files.createDirectories(dir(mod).toPath());
        try { prepare(mod, r, gone, port, game, gameRuns); }
        finally { if (!pending(mod)) clean(dir(mod)); }   // it did not get as far as a decision: the mod is as it was
        finish(mod);
    }

    /** Everything of the new version beside the mod, and the journal last */
    static void prepare(File mod, Receipt r, List<String> gone, ModPort port, ModPort.GameFiles game, java.util.function.BooleanSupplier gameRuns) throws IOException {
        if (!port.matches(r.has)) throw new IOException("This version is for another release of the mod.");
        File d = dir(mod), next = new File(d, NEXT), src = new File(d, SRC);
        clean(d);

        // where each of the mod's files is now
        Map<String, List<String>> at = new HashMap<>();   // the mod's path → its installed copies
        Map<String, File> here = new TreeMap<>();
        for (Map.Entry<String, String> e : r.files.entrySet()) {
            if (!new File(mod, e.getKey()).isFile()) throw new IOException("A file of the mod is missing (" + e.getKey() + "). Add it once more.");
            at.computeIfAbsent(e.getValue(), k -> new ArrayList<>()).add(e.getKey());
            here.putIfAbsent(e.getValue(), new File(mod, e.getKey()));
        }
        for (Map.Entry<String, File> e : ModPort.files(src).entrySet()) here.putIfAbsent(e.getKey(), e.getValue());

        // the new version's own files first: made from the game's, beside the mod
        Set<String> made = new LinkedHashSet<>(port.gamefiles(game, next, port.plan(here.keySet()).keySet()));
        for (Map.Entry<String, byte[]> e : port.edits(here, game).entrySet()) { put(new File(next, e.getKey()), e.getValue()); made.add(e.getKey()); }
        Map<String, String> plan = new LinkedHashMap<>();
        for (Map.Entry<String, String> e : port.plan(here.keySet()).entrySet()) if (!made.contains(e.getKey())) plan.put(e.getKey(), e.getValue());
        if (plan.isEmpty() && made.isEmpty()) throw new IOException("This version would leave nothing of the mod.");

        // then which file goes where: kept, moved from a place nothing needs any more, or copied when the mod's file is wanted more often than before
        List<String[]> first = new ArrayList<>(), second = new ArrayList<>();   // renames: out of the way (mod → hold), into place (hold or next → mod)
        Map<String, List<String>> free = new HashMap<>();
        Set<String> kept = new HashSet<>();
        for (Map.Entry<String, String> e : r.files.entrySet()) {
            if (e.getValue().equals(plan.get(e.getKey()))) kept.add(e.getKey());
            else free.computeIfAbsent(e.getValue(), k -> new ArrayList<>()).add(e.getKey());
        }
        int[] n = {0};
        Set<String> placed = new HashSet<>();   // the mod's files that stay installed
        for (Map.Entry<String, String> e : plan.entrySet()) if (kept.contains(e.getKey())) placed.add(e.getValue());
        for (Map.Entry<String, String> e : plan.entrySet()) {
            String to = e.getKey(), from = e.getValue();
            if (kept.contains(to)) continue;
            List<String> pool = free.get(from);
            File kept1 = new File(src, from);
            if (pool != null && !pool.isEmpty()) hold(first, second, pool.remove(pool.size() - 1), to, n);
            else if (kept1.isFile() && placed.add(from)) hold(first, second, DIR + "/" + SRC + "/" + from, to, n);
            else {
                File copy = new File(next, to);
                Files.createDirectories(copy.getParentFile().toPath());
                Files.copy(here.get(from).toPath(), copy.toPath(), StandardCopyOption.REPLACE_EXISTING);
            }
            placed.add(from);
        }
        // a copy nothing needs any more: kept with the mod's other files when it is the last one (going back needs it), else gone
        for (Map.Entry<String, List<String>> e : free.entrySet())
            for (String p : e.getValue()) {
                boolean last = placed.add(e.getKey());
                hold(first, second, p, last && keeps(e.getKey()) ? DIR + "/" + SRC + "/" + e.getKey() : null, n);
            }
        for (String m : r.made) if (!made.contains(m) && !plan.containsKey(m)) hold(first, second, m, null, n);
        for (String m : gone) hold(first, second, m, null, n);
        // files that were not installed before may bring shaders of their own: the packer looks again (ModShaders)
        if (!r.files.values().containsAll(plan.values())) for (String f : ModPort.files(new File(mod, "shaders")).keySet()) hold(first, second, "shaders/" + f, null, n);
        for (String f : ModPort.files(next).keySet()) second.add(new String[] {DIR + "/" + NEXT + "/" + f, f});

        Receipt now = new Receipt();
        now.titleId = r.titleId; now.port = r.port; now.version = port.version; now.sha256 = port.sha256; now.before = r.version;
        now.files.putAll(plan);
        now.made.addAll(made);
        now.has.addAll(r.has);
        write(new File(d, RECEIPT + ".next"), now.text());
        second.add(new String[] {DIR + "/" + RECEIPT + ".next", DIR + "/" + RECEIPT});
        StringBuilder j = new StringBuilder();
        for (String[] m : first) j.append("1\t").append(m[0]).append('\t').append(m[1]).append('\n');
        for (String[] m : second) j.append("2\t").append(m[0]).append('\t').append(m[1]).append('\n');
        j.append("end\n");
        if (gameRuns != null && gameRuns.getAsBoolean()) throw new IOException("A game was started. Close it and try again.");   // it reads the mod's files where they are
        write(new File(d, JOURNAL), j.toString());   // from here the new version is what the mod becomes
    }

    /** A file that leaves its place: to hold, and from there to its new place (null: deleted) */
    private static void hold(List<String[]> first, List<String[]> second, String from, String to, int[] n) {
        String h = DIR + "/" + HOLD + "/" + n[0]++;
        first.add(new String[] {from, h});
        second.add(new String[] {h, to == null ? "" : to});
    }

    /** Whether a change to another version was decided but not finished */
    public static boolean pending(File mod) { return new File(dir(mod), JOURNAL).isFile() || new File(dir(mod), JOURNAL2).isFile(); }

    /** Finishes what a stop left of a change that was decided; whether there was something. What cannot be finished now stays pending */
    static boolean settle(File mod) {
        if (!pending(mod)) return false;
        try { finish(mod); } catch (IOException | RuntimeException e) { return true; }
        return true;
    }

    /** Finishes a change that was decided ({@link #update}); every step can be done again after a stop */
    static synchronized void finish(File mod) throws IOException {
        File d = dir(mod), j1 = new File(d, JOURNAL), j2 = new File(d, JOURNAL2);
        try (RandomAccessFile l = new RandomAccessFile(new File(d, "lock"), "rw")) {
            lock(l);   // the launcher and a game that starts both look: one of them finishes it (held until l closes)
            if (j1.isFile()) {
                List<String[]> all = read(j1);
                if (all == null) { Files.deleteIfExists(j1.toPath()); return; }   // cut while it was written: nothing was decided
                // out of the way; done again after a stop: a file that is in hold already stays there (its old place is still empty in this step)
                for (String[] m : all) if (m[0].equals("1")) {
                    File from = new File(mod, m[1]), to = new File(mod, m[2]);
                    if (to.isFile()) continue;
                    move(from, to);
                }
                Files.move(j1.toPath(), j2.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
            }
            if (!j2.isFile()) return;   // another process finished it
            List<String[]> all = read(j2);
            if (all == null) throw new IOException("a port's change cannot be finished: " + j2);
            for (String[] m : all) if (m[0].equals("2")) {
                File from = new File(mod, m[1]);
                if (!from.isFile()) continue;   // done before a stop
                if (m[2].isEmpty()) Files.deleteIfExists(from.toPath()); else move(from, new File(mod, m[2]));
            }
            Receipt r = receipt(mod);
            if (r != null) setVersion(mod, r.version);
            Files.deleteIfExists(j2.toPath());
            clean(d);
            for (String top : new String[] {"romfs", "exefs", "exefs_patches"}) { empty(new File(mod, top)); File[] left = new File(mod, top).listFiles(); if (left != null && left.length == 0) new File(mod, top).delete(); }
        }
    }

    private static void lock(RandomAccessFile f) {
        try { f.getChannel().lock(); } catch (IOException | java.nio.channels.OverlappingFileLockException e) { return; }   // a storage without locks
    }

    private static void move(File from, File to) throws IOException {
        Files.createDirectories(to.getParentFile().toPath());
        Files.move(from.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING);
    }

    private static List<String[]> read(File j) throws IOException {
        List<String[]> out = new ArrayList<>();
        String text = new String(Files.readAllBytes(j.toPath()), StandardCharsets.UTF_8);
        if (!text.endsWith("end\n")) return null;
        for (String l : text.substring(0, text.length() - 4).split("\n")) {
            if (l.isEmpty()) continue;
            String[] c = l.split("\t", -1);
            if (c.length != 3 || !c[0].matches("[12]") || !inside(c[1]) || !inside(c[2])) return null;
            out.add(c);
        }
        return out;
    }

    /** A journal path stays in the mod's folder: not absolute and no ".." part, the importer's rule (a file such as "Model..bfres" is no traversal) */
    private static boolean inside(String rel) {
        if (rel.startsWith("/")) return false;
        for (String part : rel.split("/", -1)) if (part.equals("..")) return false;
        return true;
    }

    private static void setVersion(File mod, String version) throws IOException {
        ModStore.Mod m = ModStore.read(mod);
        if (m == null || version.equals(m.version) && ModStore.KIND_FILES.equals(m.kind)) return;
        m.version = version;
        m.kind = ModStore.KIND_FILES;   // a port brings no code
        ModStore.save(m);
    }

    /** What a change that was not decided left beside the mod */
    private static void clean(File d) {
        ModStore.deleteQuietly(new File(d, NEXT));
        ModStore.deleteQuietly(new File(d, HOLD));
        ModStore.deleteQuietly(new File(d, RECEIPT + ".next"));
    }

    private static void empty(File dir) {
        File[] kids = dir.listFiles();
        if (kids == null) return;
        for (File k : kids) if (k.isDirectory()) { empty(k); String[] left = k.list(); if (left != null && left.length == 0) k.delete(); }
    }

    /** A text file's new bytes at once, on the storage before its name is */
    private static void write(File f, String text) throws IOException {
        File tmp = new File(f.getPath() + ".tmp");
        try (java.io.FileOutputStream o = new java.io.FileOutputStream(tmp)) { o.write(text.getBytes(StandardCharsets.UTF_8)); o.getFD().sync(); }
        Files.move(tmp.toPath(), f.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
    }
}
