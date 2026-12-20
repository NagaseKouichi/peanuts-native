package dev.peanuts.touch;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

import dev.peanuts.ctl.Json;

/**
 * An on-screen controller skin: a .zip of pictures, with a skin.json when it has one, that restyles the controls. Only how a control looks changes; its
 * place, size and what it presses stay as the layout says. No Android classes: SkinZipJvmTest runs it on a PC; the app decodes the pictures (Skins).
 * <ul>
 * <li>Unpacked flat into &lt;root&gt;/.installing: a folder in the zip is dropped, so no entry can leave it. Only skin.json and pictures (PNG, WebP or JPEG,
 *     known by their first bytes) are kept, the first file of a name; at most 64 files, 8 MiB a picture, 64 MiB unpacked and a 32 MiB zip, refused while it
 *     is read.</li>
 * <li>skin.json and each of its fields are optional, so a hand-edited one works: name (else the file's name), author, version, format (1; a higher one is
 *     refused), images (slot to a file of the skin, a plain name; unknown fields are ignored). A slot it does not name takes the file named after the slot
 *     (a.png). An ARMSX2 skin's pictures (ic_controller_cross_button.png, or bare: cross.png) fill the slot in the same place (ARMSX2); it is marked
 *     "source": "ARMSX2". The installed copy keeps only the pictures it uses and a skin.json written again from what was read; the others are named
 *     (Skin.unused).</li>
 * <li>commit puts it in &lt;root&gt;/&lt;folder&gt;, the folder made from its name, so a skin of the same name replaces the installed one (the page asks
 *     first). The old one is kept as .replaced-&lt;folder&gt; until the new one has its name, and put back when that fails; leftovers of a killed install
 *     are cleaned at the next one.</li>
 * </ul>
 */
public final class SkinZip {
    private SkinZip() {}

    public static final int FORMAT = 1, MAX_FILES = 64, MAX_MANIFEST = 64 * 1024, MAX_TEXT = 64;
    public static final long MAX_ZIP = 32L << 20, MAX_PICTURE = 8L << 20, MAX_BYTES = 64L << 20;
    public static final String MANIFEST = "skin.json", INSTALLING = ".installing", REPLACED = ".replaced-", PREVIEW = "preview";
    /** The controls with a picture of their own (and button / shoulder, the shared fill of those without); each also has &lt;slot&gt;_pressed */
    public static final List<String> BUTTONS = Collections.unmodifiableList(Arrays.asList(
            "a", "b", "x", "y", "l", "r", "zl", "zr", "minus", "plus", "l3", "r3", "home", "capture", "button", "shoulder"));
    /** The D-pad's picture, then what lies over it while a direction is pressed: up, right, down, left */
    public static final List<String> DPAD = Collections.unmodifiableList(Arrays.asList("dpad", "dpad_up", "dpad_right", "dpad_down", "dpad_left"));
    /** A D-pad of four arrows instead of one picture (as an ARMSX2 skin has it): up, right, down, left, each in its arm */
    public static final List<String> ARROWS = Collections.unmodifiableList(Arrays.asList("arrow_up", "arrow_right", "arrow_down", "arrow_left"));
    /** Every slot a skin can fill */
    public static final List<String> SLOTS;
    static {
        List<String> s = new ArrayList<>();
        for (String b : BUTTONS) { s.add(b); s.add(b + "_pressed"); }
        s.addAll(DPAD);
        s.addAll(ARROWS);
        for (String st : new String[] {"stick", "stick_l", "stick_r"}) Collections.addAll(s, st + "_base", st + "_knob", st + "_knob_pressed");
        s.add(PREVIEW);
        SLOTS = Collections.unmodifiableList(s);
    }
    private static final String[] TYPES = {".png", ".webp", ".jpg", ".jpeg"};
    /** An ARMSX2 skin's picture names (ic_controller_cross_button.png, or bare: cross.png, L1.png) to our slot in the same place: circle A, cross B,
     *  triangle X, square Y, L1 / R1 L / R, L2 / R2 ZL / ZR, Select −, Start +, the four D-pad arrows ARROWS, the analog ring and knob a stick's base and knob */
    private static final Map<String, String> ARMSX2 = new HashMap<>();
    static {
        String[] pairs = {"circle", "a", "cross", "b", "triangle", "x", "square", "y", "l1", "l", "r1", "r", "l2", "zl", "r2", "zr", "select", "minus",
                "start", "plus", "l3", "l3", "r3", "r3", "up", "arrow_up", "right", "arrow_right", "down", "arrow_down", "left", "arrow_left", "analog_base", "stick_base", "analog_stick", "stick_knob", "analog_base_left", "stick_l_base",
                "analog_stick_left", "stick_l_knob", "analog_base_right", "stick_r_base", "analog_stick_right", "stick_r_knob"};
        for (int i = 0; i < pairs.length; i += 2) ARMSX2.put(pairs[i], pairs[i + 1]);
    }

    /** Why a file is not taken as a skin, in the player's words; nothing was installed */
    public static final class Refused extends IllegalArgumentException {
        private static final long serialVersionUID = 1L;
        Refused(String why) { super(why); }
    }

    /** An installed skin, or one read before it is installed */
    public static final class Skin {
        public String folder, name, author, version;
        /** What it was made for when not for us ("ARMSX2"), null for a skin of ours */
        public String source;
        /** slot to the file of the skin that is its picture */
        public final Map<String, String> images = new LinkedHashMap<>();
        /** Its pictures that fill no slot (not kept; the page names them) */
        public final List<String> unused = new ArrayList<>();

        /** How many pictures it has for the controls (its preview aside) */
        public int pictures() { return images.size() - (images.containsKey(PREVIEW) ? 1 : 0); }

        /** What the skin list shows under its name: its author, "19 images" and its version, null where it says nothing (PUi.joined skips those) */
        public String[] parts() { return new String[] {author, pictures() == 1 ? "1 image" : pictures() + " images", version}; }
    }

    /** The skin a manifest (null: none) and the files of a skin make; fallbackName when it names itself not (the file's name). Throws Refused */
    public static Skin read(String manifest, Collection<String> files, String fallbackName) {
        Map<?, ?> m = Collections.emptyMap();
        if (manifest != null) {
            Object o;
            try { o = Json.read(manifest.startsWith("\uFEFF") ? manifest.substring(1) : manifest); }   // a byte order mark from a Windows editor
            catch (IllegalArgumentException e) { throw new Refused("Its skin.json is not readable JSON (" + e.getMessage() + ")."); }
            if (!(o instanceof Map)) throw new Refused("Its skin.json is not a skin's description.");
            m = (Map<?, ?>) o;
        }
        Object f = m.get("format");
        if (f instanceof Number && ((Number) f).doubleValue() > FORMAT) throw new Refused("It was made for a newer version of Peanuts Native.");
        Skin s = new Skin();
        s.name = text(m.get("name"));
        if (s.name == null) s.name = text(fallbackName);
        if (s.name == null) s.name = "Skin";
        s.author = text(m.get("author"));
        s.version = text(m.get("version"));
        s.source = text(m.get("source"));
        Map<String, String> have = new HashMap<>(), named = new HashMap<>();
        for (String n : files) have.put(n.toLowerCase(Locale.ROOT), n);
        if (m.get("images") instanceof Map)
            for (Map.Entry<?, ?> e : ((Map<?, ?>) m.get("images")).entrySet())
                if (e.getKey() instanceof String && e.getValue() instanceof String) named.put(((String) e.getKey()).trim().toLowerCase(Locale.ROOT), ((String) e.getValue()).trim());
        for (String slot : SLOTS) {
            String file = named.get(slot);
            if (file != null) {
                if (!plain(file)) throw new Refused("Its skin.json names a picture outside the skin: " + file + ".");
                file = have.get(file.toLowerCase(Locale.ROOT));   // a name it lists but does not have: the slot's own name below
            }
            for (int k = 0; file == null && k < TYPES.length; k++) file = have.get(slot + TYPES[k]);
            if (file != null) s.images.put(slot, file);
        }
        List<String> sorted = new ArrayList<>(files);
        Collections.sort(sorted, String.CASE_INSENSITIVE_ORDER);
        for (String n : sorted) {   // an ARMSX2 skin's names fill what ours left empty
            String slot = ARMSX2.get(armsx2Core(n));
            if (slot != null && !s.images.containsKey(slot)) { s.images.put(slot, n); if (s.source == null) s.source = "ARMSX2"; }
        }
        for (String n : sorted) if (!s.images.containsValue(n)) s.unused.add(n);
        if (s.pictures() == 0)
            throw new Refused("It has no pictures for the controls. A skin's pictures are named after the control (a.png, dpad.png, stick_knob.png), "
                    + "as an ARMSX2 skin's are (ic_controller_cross_button.png), or listed in its skin.json.");
        s.folder = folder(s.name);
        return s;
    }

    /** An ARMSX2 picture name's key: lower case, without ic_controller_, _button and its type (ic_controller_L1_button.png → l1) */
    static String armsx2Core(String file) {
        String n = file.toLowerCase(Locale.ROOT);
        int dot = n.lastIndexOf('.');
        if (dot > 0) n = n.substring(0, dot);
        if (n.startsWith("ic_controller_")) n = n.substring("ic_controller_".length());
        if (n.endsWith("_button")) n = n.substring(0, n.length() - "_button".length());
        return n;
    }

    /** A manifest's text as shown: a string or a number, without control characters, at most 64 characters; null when there is none */
    private static String text(Object o) {
        if (!(o instanceof String) && !(o instanceof Number)) return null;
        String t = String.valueOf(o).replaceAll("\\p{Cntrl}", "").trim();
        if (t.length() > MAX_TEXT) t = t.substring(0, MAX_TEXT).trim();
        return t.isEmpty() ? null : t;
    }

    /** A plain file name: no folder, not hidden, nothing that leaves a folder */
    public static boolean plain(String n) {
        return n != null && !n.isEmpty() && !n.startsWith(".") && n.indexOf('/') < 0 && n.indexOf('\\') < 0 && n.indexOf(':') < 0 && !n.contains("..");
    }

    /** The folder a skin of this name is kept in: lower case letters and digits joined by "-", at most 40 characters */
    public static String folder(String name) {
        String f = name.toLowerCase(Locale.ROOT).replaceAll("[^a-z0-9]+", "-").replaceAll("^-+|-+$", "");
        if (f.length() > 40) f = f.substring(0, 40).replaceAll("-+$", "");
        return f.isEmpty() ? "skin" : f;
    }

    /** A picture by its first bytes: PNG, JPEG or WebP */
    static boolean picture(byte[] b) {
        return b.length >= 8 && (b[0] & 255) == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G'
                || b.length >= 3 && (b[0] & 255) == 0xFF && (b[1] & 255) == 0xD8 && (b[2] & 255) == 0xFF
                || b.length >= 12 && b[0] == 'R' && b[1] == 'I' && b[2] == 'F' && b[3] == 'F' && b[8] == 'W' && b[9] == 'E' && b[10] == 'B' && b[11] == 'P';
    }

    private static boolean pictureName(String lower) { for (String t : TYPES) if (lower.endsWith(t)) return true; return false; }

    /**
     * The zip unpacked into &lt;root&gt;/.installing and read; nothing installed yet (commit or discard). fallbackName: the file's name, for a skin that names
     * itself not. Throws Refused for a file that is not a skin or breaks a limit, IOException when it cannot be read or written; then nothing is left behind
     */
    public static Skin unpack(InputStream zip, File root, String fallbackName) throws IOException {
        recover(root);
        File dir = new File(root, INSTALLING);
        if (!dir.mkdirs() && !dir.isDirectory()) throw new IOException("the skins folder cannot be written");
        boolean ok = false;
        try {
            String manifest = null;
            List<String> files = new ArrayList<>();
            int count = 0;
            long total = 0;
            try (ZipInputStream z = new ZipInputStream(new BufferedInputStream(capped(zip)))) {
                for (ZipEntry e; (e = next(z)) != null; ) {
                    if (e.isDirectory()) continue;
                    String n = new File(e.getName().replace('\\', '/')).getName(), lower = n.toLowerCase(Locale.ROOT);   // flat: the zip's folders are dropped
                    boolean man = lower.equals(MANIFEST);
                    if (n.isEmpty() || n.startsWith(".") || !man && !pictureName(lower) || man && manifest != null || files.contains(n)) continue;
                    if (++count > MAX_FILES) throw new Refused("It has more than " + MAX_FILES + " pictures: not a skin.");
                    byte[] b = read(z, man ? MAX_MANIFEST : MAX_PICTURE, n);
                    if ((total += b.length) > MAX_BYTES) throw new Refused("It unpacks to more than " + (MAX_BYTES >> 20) + " MB: not a skin.");
                    if (man) { manifest = new String(b, StandardCharsets.UTF_8); continue; }
                    if (!picture(b)) continue;   // named like a picture but not one
                    try (OutputStream out = new FileOutputStream(new File(dir, n))) { out.write(b); }
                    files.add(n);
                }
            }
            if (manifest == null && files.isEmpty()) throw new Refused("This file is not a skin: a skin is a .zip with pictures of the controls.");
            Skin s = read(manifest, files, fallbackName);
            for (String n : files) if (!s.images.containsValue(n)) Files.delete(new File(dir, n).toPath());   // only what it uses
            Files.write(new File(dir, MANIFEST).toPath(), Json.write(describe(s)).getBytes(StandardCharsets.UTF_8));
            ok = true;
            return s;
        } finally {
            if (!ok) deleteTree(dir);
        }
    }

    /** What the installed copy's skin.json says: read again by load, it gives the same skin */
    private static Map<String, Object> describe(Skin s) {
        Map<String, Object> m = new LinkedHashMap<>();
        m.put("format", FORMAT);
        m.put("name", s.name);
        if (s.author != null) m.put("author", s.author);
        if (s.version != null) m.put("version", s.version);
        if (s.source != null) m.put("source", s.source);
        Map<String, String> images = new LinkedHashMap<>();   // in SLOTS order, so a skin installed again from a .pnc writes the same file
        for (String slot : SLOTS) if (s.images.containsKey(slot)) images.put(slot, s.images.get(slot));
        m.put("images", images);
        return m;
    }

    /** The zip reader's own complaints (an entry name that is not UTF-8 throws IllegalArgumentException) are a file that cannot be read */
    private static ZipEntry next(ZipInputStream z) throws IOException {
        try { return z.getNextEntry(); }
        catch (Refused r) { throw r; }
        catch (IllegalArgumentException e) { throw new IOException("a zip entry that cannot be read: " + e.getMessage(), e); }
    }

    /** At most max bytes of one entry, counted while it is read (a zip bomb stops early) */
    private static byte[] read(InputStream in, long max, String name) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        byte[] buf = new byte[16384];
        for (int k; (k = in.read(buf)) > 0; ) {
            b.write(buf, 0, k);
            if (b.size() > max) throw new Refused(name + " is larger than " + (max >> 20 > 0 ? (max >> 20) + " MB" : (max >> 10) + " KB") + ": not a skin's.");
        }
        return b.toByteArray();
    }

    /** The zip itself, at most MAX_ZIP */
    private static InputStream capped(InputStream in) {
        return new FilterInputStream(in) {
            private long n;
            @Override public int read() throws IOException { int c = super.read(); if (c >= 0) count(1); return c; }
            @Override public int read(byte[] b, int off, int len) throws IOException { int k = super.read(b, off, len); if (k > 0) count(k); return k; }
            private void count(int k) { if ((n += k) > MAX_ZIP) throw new Refused("It is larger than " + (MAX_ZIP >> 20) + " MB: not a skin."); }
        };
    }

    /** Whether a skin is installed in this folder (the page asks before replacing it) */
    public static boolean installed(File root, String folder) { return plain(folder) && new File(root, folder).isDirectory(); }

    /** The unpacked skin into its folder, in place of one of the same name */
    public static void commit(File root, Skin s) throws IOException {
        File dir = new File(root, INSTALLING), to = new File(root, s.folder), old = new File(root, REPLACED + s.folder);
        deleteTree(old);
        if (to.exists() && !to.renameTo(old)) throw new IOException("the installed skin cannot be moved aside");
        if (!dir.renameTo(to)) {
            if (old.exists() && !old.renameTo(to)) throw new IOException("the skin cannot be put in place, and the one before stays as " + old.getName());
            throw new IOException("the skin cannot be put in place");
        }
        deleteTree(old);
    }

    /** The unpacked skin thrown away (the player said no) */
    public static void discard(File root) { deleteTree(new File(root, INSTALLING)); }

    /** Leftovers of a killed install: .installing goes, a .replaced-x comes back where x is missing (else it goes) */
    public static void recover(File root) {
        deleteTree(new File(root, INSTALLING));
        File[] all = root.listFiles();
        if (all == null) return;
        for (File f : all) {
            if (!f.getName().startsWith(REPLACED)) continue;
            File back = new File(root, f.getName().substring(REPLACED.length()));
            if (back.exists() || !f.renameTo(back)) deleteTree(f);
        }
    }

    /** The installed skin in this folder (a pref's value), or null when there is none or it cannot be read */
    public static Skin load(File root, String folder) {
        if (!plain(folder)) return null;
        File dir = new File(root, folder);
        String[] names = dir.list();
        if (names == null) return null;
        try {
            File man = new File(dir, MANIFEST);
            String text = man.isFile() && man.length() <= MAX_MANIFEST ? new String(Files.readAllBytes(man.toPath()), StandardCharsets.UTF_8) : null;
            List<String> files = new ArrayList<>(Arrays.asList(names));
            files.remove(MANIFEST);
            Skin s = read(text, files, folder);
            s.folder = folder;
            return s;
        } catch (IOException | IllegalArgumentException e) {
            return null;
        }
    }

    /** Every installed skin, by name */
    public static List<Skin> list(File root) {
        List<Skin> out = new ArrayList<>();
        String[] names = root.list();
        if (names == null) return out;
        Arrays.sort(names);
        for (String n : names) { Skin s = load(root, n); if (s != null) out.add(s); }
        out.sort((a, b) -> a.name.compareToIgnoreCase(b.name));
        return out;
    }

    /** An installed skin removed */
    public static void delete(File root, String folder) { if (plain(folder)) deleteTree(new File(root, folder)); }

    private static void deleteTree(File f) {
        File[] in = f.listFiles();
        if (in != null) for (File c : in) deleteTree(c);
        //noinspection ResultOfMethodCallIgnored
        f.delete();
    }
}
