package dev.peanuts.build;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * Direct NSP/XCI dump folder ({@code nsp-direct.tsv} beside extracted {@code base/exefs/} or
 * {@code updates/<ver>/exefs/}; zero RomFS bytes copied on disk).
 * <p>
 * Pure Java (no {@code android.*} imports) so JVM unit tests compile and run it directly.
 */
public final class NspDirect {
    public static final String MANIFEST = "nsp-direct.tsv";
    private static final String MARKER = MANIFEST + ":";

    private NspDirect() {}

    public static final class Aoc {
        public final int index;
        public final String titleId;
        public final File file;

        public Aoc(int index, String titleId, File file) {
            this.index = index;
            this.titleId = titleId;
            this.file = file;
        }
    }

    public static final class Manifest {
        public final File dir;
        public final String titleId;
        public final long version;
        public final File base;
        public final File update;
        public final Map<Integer, Aoc> aoc;

        Manifest(File dir, String titleId, long version, File base, File update, Map<Integer, Aoc> aoc) {
            this.dir = dir;
            this.titleId = titleId;
            this.version = version;
            this.base = base;
            this.update = update;
            this.aoc = Collections.unmodifiableMap(aoc);
        }

        /** Host DM_ROMFS value: {@code nsp:<base>} or {@code nsp:<base>|<update>}. */
        public String romfsSpec() throws IOException {
            if (base == null) throw new IOException(dir + "/" + MANIFEST + ": no base file");
            String b = base.getAbsolutePath();
            if (update != null && !update.getAbsolutePath().equals(b)) return "nsp:" + b + "|" + update.getAbsolutePath();
            return "nsp:" + b;
        }

        /** Host/native spec for one add-on index: {@code nsp:<file>|aoc/<index>}. */
        public String aocSpec(int index) throws IOException {
            Aoc a = aoc.get(index);
            if (a == null) throw new IOException(dir + "/" + MANIFEST + ": no add-on " + index);
            return "nsp:" + a.file.getAbsolutePath() + "|aoc/" + index;
        }

        /** Missing base or update files (required to read the game's RomFS). */
        public List<File> missingRequired() {
            List<File> out = new ArrayList<>();
            if (base == null || !base.isFile()) out.add(base != null ? base : new File(dir, MANIFEST));
            if (update != null && !update.equals(base) && !update.isFile()) out.add(update);
            return out;
        }

        /** Canonical (or absolute) paths of every dump file referenced by this manifest (base, update, DLCs). */
        public Set<String> referencedPaths() {
            Set<String> out = new LinkedHashSet<>();
            addPath(out, base);
            addPath(out, update);
            for (Aoc a : aoc.values()) addPath(out, a.file);
            return out;
        }

        /** Total size on disk of the referenced NSP/XCI files (instant stat, no recursive walk). */
        public long referencedBytes() {
            Set<String> seen = new LinkedHashSet<>();
            long total = 0;
            for (File f : new File[] {base, update}) {
                if (f != null && f.isFile() && seen.add(canon(f))) total += f.length();
            }
            for (Aoc a : aoc.values()) {
                if (a.file != null && a.file.isFile() && seen.add(canon(a.file))) total += a.file.length();
            }
            return total;
        }
    }

    /** True when dir is a direct NSP/XCI folder holding {@code nsp-direct.tsv}. */
    public static boolean isDirect(File dir) {
        return dir != null && dir.isDirectory() && new File(dir, MANIFEST).isFile();
    }

    /** The game's home folder for mods/work: the parent of a direct folder or .nup, else the folder itself. */
    public static File gameHome(File game) {
        if (game == null) return null;
        return isDirect(game) || !game.isDirectory() ? game.getParentFile() : game;
    }

    /** Parses {@code <dir>/nsp-direct.tsv}. */
    public static Manifest read(File dir) throws IOException {
        File f = new File(dir, MANIFEST);
        if (!f.isFile()) throw new IOException(f + " does not exist");
        String fmt = null, titleId = "";
        long version = 0;
        File base = null, update = null;
        Map<Integer, Aoc> aoc = new LinkedHashMap<>();
        for (String raw : Files.readAllLines(f.toPath(), StandardCharsets.UTF_8)) {
            String line = raw.trim();
            if (line.isEmpty() || line.startsWith("#")) continue;
            String[] c = raw.split("\t", -1);
            if (c.length < 2) continue;
            switch (c[0]) {
                case "format": fmt = c[1].trim(); break;
                case "title_id": titleId = c[1].trim().toUpperCase(Locale.ROOT); break;
                case "version":
                    try { version = Long.parseLong(c[1].trim()); } catch (NumberFormatException e) { throw new IOException(f + ": bad version " + c[1]); }
                    break;
                case "base": base = new File(c[1]); break;
                case "update": update = new File(c[1]); break;
                case "aoc":
                    if (c.length >= 4) {
                        int idx;
                        try { idx = Integer.parseInt(c[1].trim()); } catch (NumberFormatException e) { throw new IOException(f + ": bad aoc index " + c[1]); }
                        aoc.put(idx, new Aoc(idx, c[2].trim().toUpperCase(Locale.ROOT), new File(c[3])));
                    }
                    break;
                default: break;
            }
        }
        if (!"1".equals(fmt)) throw new IOException(f + ": unsupported format " + fmt);
        if (base == null) throw new IOException(f + ": missing base row");
        return new Manifest(dir, titleId, version, base, update, aoc);
    }

    /** Host DM_ROMFS value for a direct folder. */
    public static String romfsSpec(File dir) throws IOException {
        return read(dir).romfsSpec();
    }

    /** Python romfs.py root path for a direct folder: {@code <dir>/nsp-direct.tsv:romfs}. */
    public static String pythonRomfsPath(File dir) {
        return new File(dir, MANIFEST).getPath() + ":romfs";
    }

    /** Python romfs.py add-on paths for a direct folder: {@code <dir>/nsp-direct.tsv:aoc/<index>}. */
    public static List<String> pythonAocPaths(File dir) throws IOException {
        Manifest m = read(dir);
        List<String> out = new ArrayList<>();
        String prefix = new File(dir, MANIFEST).getPath() + ":aoc/";
        for (Aoc a : m.aoc.values()) {
            if (a.file.isFile()) out.add(prefix + a.index);
        }
        return out;
    }

    /** True when the manifest parses and all required source dumps (base, optional update) exist on disk. */
    public static boolean filesExist(File dir) {
        try {
            return read(dir).missingRequired().isEmpty();
        } catch (IOException e) {
            return false;
        }
    }

    /** Missing required source dumps (empty when all exist). */
    public static List<File> missingFiles(File dir) {
        try {
            return read(dir).missingRequired();
        } catch (IOException e) {
            return Collections.singletonList(new File(dir, MANIFEST));
        }
    }

    /** Short comma-separated display of missing dump filenames for UI messages. */
    public static String missingSummary(List<File> missing) {
        if (missing == null || missing.isEmpty()) return "";
        List<String> names = new ArrayList<>();
        for (File f : missing) names.add(f.getName());
        return String.join(", ", names);
    }

    /** All dump paths referenced by this direct folder (empty set if not direct or unreadable). */
    public static Set<String> referencedFiles(File dir) {
        if (!isDirect(dir)) return Collections.emptySet();
        try {
            return read(dir).referencedPaths();
        } catch (IOException e) {
            return Collections.emptySet();
        }
    }

    /**
     * Whether these inputs can be built directly without converting to a .nup:
     * non-empty, no compressed NSZ/XCZ files (by extension or by inspecting PFS0/XCI headers for .ncz entries),
     * and no path characters forbidden in {@code nsp-direct.tsv} or {@code DM_ROMFS}.
     */
    public static boolean canDirect(List<File> inputs) {
        if (inputs == null || inputs.isEmpty()) return false;
        for (File f : inputs) {
            if (f == null) return false;
            if (Compressed.is(f) || hasNczEntry(f)) return false;
            String p = f.getAbsolutePath();
            if (p.indexOf('|') >= 0 || p.indexOf('\t') >= 0 || p.indexOf('\n') >= 0 || p.indexOf('\r') >= 0) return false;
        }
        return true;
    }

    /** True when a native direct-extract error message reports compressed (.ncz) content that must fall back to .nup. */
    public static boolean isCompressedError(String msg) {
        if (msg == null) return false;
        String low = msg.toLowerCase(Locale.ROOT);
        return low.contains("compressed dump") || low.contains(".ncz");
    }

    /**
     * Inspects a PFS0 (.nsp) or XCI (.xci) container header for any {@code .ncz} entry so an NSZ/XCZ
     * renamed to {@code .nsp}/{@code .xci} is detected before choosing direct mode.
     */
    public static boolean hasNczEntry(File f) {
        if (f == null || !f.isFile()) return false;
        try (RandomAccessFile raf = new RandomAccessFile(f, "r")) {
            long len = raf.length();
            if (len < 16) return false;
            byte[] head = new byte[16];
            raf.readFully(head);
            if (head[0] == 'P' && head[1] == 'F' && head[2] == 'S' && head[3] == '0') {
                return tableHasNcz(raf, 0L, len, false);
            }
            if (len >= 0x140) {
                raf.seek(0x100L);
                byte[] xci = new byte[0x40];
                raf.readFully(xci);
                if (xci[0] == 'H' && xci[1] == 'E' && xci[2] == 'A' && xci[3] == 'D') {
                    long rootOff = le64(xci, 0x30);
                    if (rootOff >= 0 && rootOff + 16 <= len) {
                        long secOff = findHfs0EntryOffset(raf, rootOff, len, "secure");
                        if (secOff >= 0 && secOff + 16 <= len) return tableHasNcz(raf, secOff, len, true);
                    }
                }
            }
        } catch (IOException ignored) { /* unreadable or truncated: native importer will report clearly */ }
        return false;
    }

    private static boolean tableHasNcz(RandomAccessFile raf, long off, long fileLen, boolean hfs0) throws IOException {
        raf.seek(off);
        byte[] hdr = new byte[16];
        raf.readFully(hdr);
        if (hfs0) {
            if (hdr[0] != 'H' || hdr[1] != 'F' || hdr[2] != 'S' || hdr[3] != '0') return false;
        } else {
            if (hdr[0] != 'P' || hdr[1] != 'F' || hdr[2] != 'S' || hdr[3] != '0') return false;
        }
        int count = le32(hdr, 4), strSize = le32(hdr, 8);
        int entSize = hfs0 ? 64 : 24;
        if (count <= 0 || count > 8192 || strSize <= 0 || strSize > (1 << 20)) return false;
        long strOff = off + 16L + (long) count * entSize;
        if (strOff + strSize > fileLen) return false;
        byte[] ents = new byte[count * entSize];
        raf.readFully(ents);
        byte[] strs = new byte[strSize];
        raf.readFully(strs);
        for (int i = 0; i < count; i++) {
            int nameOff = le32(ents, i * entSize + 16);
            String name = cstr(strs, nameOff);
            if (name != null && name.toLowerCase(Locale.ROOT).endsWith(".ncz")) return true;
        }
        return false;
    }

    private static long findHfs0EntryOffset(RandomAccessFile raf, long off, long fileLen, String want) throws IOException {
        raf.seek(off);
        byte[] hdr = new byte[16];
        raf.readFully(hdr);
        if (hdr[0] != 'H' || hdr[1] != 'F' || hdr[2] != 'S' || hdr[3] != '0') return -1;
        int count = le32(hdr, 4), strSize = le32(hdr, 8);
        if (count <= 0 || count > 256 || strSize <= 0 || strSize > (1 << 16)) return -1;
        long dataBase = off + 16L + (long) count * 64L + strSize;
        if (dataBase > fileLen) return -1;
        byte[] ents = new byte[count * 64];
        raf.readFully(ents);
        byte[] strs = new byte[strSize];
        raf.readFully(strs);
        for (int i = 0; i < count; i++) {
            int nameOff = le32(ents, i * 64 + 16);
            String name = cstr(strs, nameOff);
            if (want.equalsIgnoreCase(name)) return dataBase + le64(ents, i * 64);
        }
        return -1;
    }

    private static String cstr(byte[] buf, int off) {
        if (off < 0 || off >= buf.length) return null;
        int end = off;
        while (end < buf.length && buf[end] != 0) end++;
        return new String(buf, off, end - off, StandardCharsets.UTF_8);
    }

    private static int le32(byte[] b, int o) {
        return (b[o] & 0xff) | ((b[o + 1] & 0xff) << 8) | ((b[o + 2] & 0xff) << 16) | ((b[o + 3] & 0xff) << 24);
    }

    private static long le64(byte[] b, int o) {
        return (le32(b, o) & 0xffffffffL) | ((long) le32(b, o + 4) << 32);
    }

    /**
     * Safely removes a direct NSP/XCI ExeFS directory (never following symlinks and never touching referenced NSP/XCI dumps).
     * Used after converting an existing direct build to a .nup (for example when a compressed update is added).
     */
    public static void deleteDirectDir(File directDir) {
        if (!isDirect(directDir)) return;
        deleteTreeNoFollow(directDir.toPath());
    }

    private static void deleteTreeNoFollow(Path p) {
        if (p == null) return;
        try {
            if (!Files.exists(p, java.nio.file.LinkOption.NOFOLLOW_LINKS)) return;
            if (!Files.isSymbolicLink(p) && Files.isDirectory(p)) {
                try (java.util.stream.Stream<Path> s = Files.list(p)) {
                    for (Path child : s.toArray(Path[]::new)) deleteTreeNoFollow(child);
                }
            }
            Files.deleteIfExists(p);
        } catch (IOException ignored) { /* best-effort cleanup */ }
    }

    /**
     * True when {@code directDir} already holds a valid direct extraction for the exact same input set
     * and its manifest is at least as new as every input file.
     */
    public static boolean upToDate(File directDir, List<File> inputs) {
        if (!isDirect(directDir) || inputs == null || inputs.isEmpty()) return false;
        try {
            Manifest m = read(directDir);
            File exefsMain = m.version == 0
                    ? new File(directDir, "base/exefs/main")
                    : new File(directDir, "updates/" + m.version + "/exefs/main");
            if (!exefsMain.isFile()) return false;
            File manFile = new File(directDir, MANIFEST);
            long manTime = manFile.lastModified();
            Set<String> want = new LinkedHashSet<>();
            for (File f : inputs) {
                if (f == null || !f.isFile()) return false;
                if (f.lastModified() > manTime) return false;
                want.add(canon(f));
            }
            Set<String> have = m.referencedPaths();
            return have.equals(want);
        } catch (IOException e) {
            return false;
        }
    }

    /** Resolves either {@code nsp:...} or {@code <dir>/nsp-direct.tsv:<romfs|aoc/N>} to a native {@code nsp:...} spec. */
    public static String toNativeSpec(String romfsPathOrSpec) throws IOException {
        if (romfsPathOrSpec == null) throw new IOException("null direct NSP path");
        if (romfsPathOrSpec.startsWith("nsp:")) return romfsPathOrSpec;
        int idx = romfsPathOrSpec.lastIndexOf(MARKER);
        if (idx < 0) throw new IOException("not a direct NSP path: " + romfsPathOrSpec);
        File man = new File(romfsPathOrSpec.substring(0, idx + MANIFEST.length()));
        String sel = romfsPathOrSpec.substring(idx + MARKER.length()).replace('\\', '/');
        while (sel.startsWith("/")) sel = sel.substring(1);
        Manifest m = read(man.getParentFile());
        if (sel.equals("romfs") || sel.startsWith("romfs/")) return m.romfsSpec();
        if (sel.startsWith("aoc/")) {
            String rest = sel.substring(4);
            int slash = rest.indexOf('/');
            String num = slash < 0 ? rest : rest.substring(0, slash);
            try {
                return m.aocSpec(Integer.parseInt(num));
            } catch (NumberFormatException e) {
                throw new IOException("bad direct NSP aoc selector: " + romfsPathOrSpec);
            }
        }
        throw new IOException("unsupported direct NSP selector: " + romfsPathOrSpec);
    }

    /** Testable hook for reading a single file from a direct NSP/XCI RomFS (used by RomfsCheck and PackService). */
    public interface Reader {
        byte[] read(String spec, String relPath, int maxBytes) throws IOException;
    }

    private static volatile Reader testReader;
    private static volatile String keysPath;

    public static void setReaderForTest(Reader r) { testReader = r; }

    public static void setKeysPath(String path) { keysPath = path; }

    /**
     * Reads up to {@code maxBytes} of {@code relPath} from a direct NSP/XCI RomFS (either a {@code nsp:...} spec or
     * a {@code .../nsp-direct.tsv:romfs} path). Returns null if the file does not exist or cannot be read.
     */
    public static byte[] readRomfsFile(String romfsPathOrSpec, String relPath, int maxBytes) throws IOException {
        String spec = toNativeSpec(romfsPathOrSpec);
        String clean = rel(relPath);
        Reader r = testReader;
        if (r != null) return r.read(spec, clean, maxBytes);
        try {
            Class<?> cls = Class.forName(Importer.CLASS);
            Method m = cls.getMethod("readRomfsFile", String.class, String.class, int.class);
            byte[] data = (byte[]) m.invoke(null, spec, clean, maxBytes);
            if (data == null && keysPath != null && new File(keysPath).isFile()) {
                Method km = cls.getMethod("keys", String.class);
                if (((Integer) km.invoke(null, keysPath)) == 0) {
                    data = (byte[]) m.invoke(null, spec, clean, maxBytes);
                }
            }
            return data;
        } catch (Throwable t) {
            throw new IOException("cannot read " + clean + " from " + spec + ": " + t.getMessage(), t);
        }
    }

    /**
     * {@link #readRomfsFile} for a caller that must tell a file the game does not have (null) from one that could not be read (an IOException with the
     * importer's reason: keys not loaded, a file that does not decrypt): a mod port takes null for a file the game lacks and leaves it unedited
     * (dev.nxnative.android.GameFilesBridge, #1552)
     */
    public static byte[] readRomfsFileOrFail(String romfsPathOrSpec, String relPath, int maxBytes) throws IOException {
        byte[] data = readRomfsFile(romfsPathOrSpec, relPath, maxBytes);
        if (data != null || testReader != null) return data;
        String clean = rel(relPath), why = Importer.lastError();
        // nx_direct.c nximport_romfs_read_file: "<spec>: <path> not found", matched whole, so a message an earlier read on this thread left (the JNI's
        // readRomfsFile returns null without calling the importer when its buffer cannot be had) counts only when it is this very file's
        if (why.equals(toNativeSpec(romfsPathOrSpec) + ": " + clean + " not found")) return null;
        throw new IOException(clean + " of the game could not be read from its NSP or XCI files: " + (why.isEmpty() ? "the importer gave no reason" : why));
    }

    private static String rel(String relPath) {
        String clean = relPath == null ? "" : relPath;
        while (clean.startsWith("/")) clean = clean.substring(1);
        return clean;
    }

    private static void addPath(Set<String> out, File f) {
        if (f != null) out.add(canon(f));
    }

    public static String canon(File f) {
        try { return f.getCanonicalPath(); } catch (IOException e) { return f.getAbsolutePath(); }
    }
}
