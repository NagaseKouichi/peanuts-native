package dev.peanuts.build;

import java.io.BufferedReader;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.util.HashSet;
import java.util.Set;
import java.util.regex.Pattern;
import java.util.zip.DataFormatException;
import java.util.zip.Inflater;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * A game's programs for the preparing step (vka_pso.c pp_prepare, DM_PROFILE_PAIRS), made on the phone from its profile's shader_pairs.tsv and
 * pso_pairs.tsv in the APK's tools.zip. build.gradle used to write the same bytes into assets/profiles/&lt;title ID&gt;.pairs, a second copy of
 * the tables (9.5 MB of the APK for 95 games). The bytes must stay exactly those: the host stamps how far it prepared a driver's cache with
 * their hash (pstamp pairs_id), so any other order or row would prepare the whole list again (minutes for Super Mario Odyssey).
 */
public final class ProfilePairs {
    private ProfilePairs() {}

    static final String[] TABLES = {"shader_pairs.tsv", "pso_pairs.tsv"};
    private static final Pattern KEY = Pattern.compile("[0-9a-fA-F]{16}");

    /**
     * build.gradle's rule: the rows of the tables in this order, a line starting with '#' or without two 16-digit keys skipped, each pair once
     * (as written, so the same keys in other letter case count twice), each row the two keys' 16 hexadecimal digits as 8 bytes. A null table is absent.
     */
    public static byte[] of(InputStream... tables) throws IOException {
        Set<String> seen = new HashSet<>();
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        for (InputStream t : tables) {
            if (t == null) continue;
            BufferedReader r = new BufferedReader(new InputStreamReader(t, StandardCharsets.UTF_8));
            for (String l; (l = r.readLine()) != null; ) {
                String[] c = l.trim().split("\\s+");
                if (!l.startsWith("#") && c.length >= 2 && KEY.matcher(c[0]).matches() && KEY.matcher(c[1]).matches() && seen.add(c[0] + c[1])) {
                    out.write(bytes(c[0]), 0, 8);
                    out.write(bytes(c[1]), 0, 8);
                }
            }
        }
        return out.toByteArray();
    }

    /**
     * The game's pairs from a tools.zip that lies at [start, start + length) of a file: the APK, which stores the zip as it is. Only the zip's
     * central directory and the game's two entries are read, so nothing before them is inflated. Empty when the zip has neither table.
     */
    public static byte[] fromZip(FileChannel ch, long start, long length, String titleId) throws IOException {
        return of(entries(ch, start, length, titleId, TABLES));
    }

    /** The game's files named in names (dm/games/&lt;title ID&gt;/&lt;name&gt;) from a tools.zip read in place, as fromZip reads it; null for each one the zip lacks */
    static InputStream[] entries(FileChannel ch, long start, long length, String titleId, String[] names) throws IOException {
        // the end of the central directory: 22 bytes and a comment of at most 65535 (build.gradle's Zip task writes none, and no zip64: fewer than 65535 entries)
        int tail = (int) Math.min(length, 22 + 0xffff);
        ByteBuffer end = read(ch, start + length - tail, tail);
        int e = tail - 22;
        while (e >= 0 && end.getInt(e) != 0x06054b50) e--;
        if (e < 0) throw new IOException("tools.zip has no central directory");
        int count = end.getShort(e + 10) & 0xffff;
        long size = end.getInt(e + 12) & 0xffffffffL, at = end.getInt(e + 16) & 0xffffffffL;
        if (at + size > length - tail + e) throw new IOException("tools.zip has a damaged central directory");
        ByteBuffer cd = read(ch, start + at, (int) size);

        String dir = "dm/games/" + titleId + "/";
        String kitDir = "dm/games/" + titleId + "/";   // kit format
        InputStream[] tables = new InputStream[names.length];
        for (int i = 0, p = 0; i < count; i++) {
            if (p + 46 > size || cd.getInt(p) != 0x02014b50) throw new IOException("tools.zip has a damaged central directory");
            int method = cd.getShort(p + 10) & 0xffff;
            long packed = cd.getInt(p + 20) & 0xffffffffL;
            int nameLen = cd.getShort(p + 28) & 0xffff, extraLen = cd.getShort(p + 30) & 0xffff, commentLen = cd.getShort(p + 32) & 0xffff;
            long local = cd.getInt(p + 42) & 0xffffffffL;
            if (p + 46 + nameLen > size) throw new IOException("tools.zip has a damaged central directory");
            String name = new String(cd.array(), p + 46, nameLen, StandardCharsets.UTF_8);
            p += 46 + nameLen + extraLen + commentLen;
            String base = name.startsWith(dir) ? dir : name.startsWith(kitDir) ? kitDir : null;
            if (base == null) continue;
            for (int t = 0; t < names.length; t++) {
                if (!name.equals(base + names[t])) continue;
                if (local + 30 > at) throw new IOException("tools.zip: " + name + " lies outside the zip");
                ByteBuffer head = read(ch, start + local, 30);
                if (head.getInt(0) != 0x04034b50) throw new IOException("tools.zip: " + name + " has a damaged header");
                long data = local + 30 + (head.getShort(26) & 0xffff) + (head.getShort(28) & 0xffff);
                if (data + packed > at) throw new IOException("tools.zip: " + name + " lies outside the zip");
                tables[t] = entry(name, method, read(ch, start + data, (int) packed).array());
            }
        }
        return tables;
    }

    /** The same from a zip read from its start (an APK that compressed tools.zip, so it cannot be read in place): every entry before the game's is inflated. */
    public static byte[] fromStream(InputStream zip, String titleId) throws IOException {
        return of(entries(zip, titleId, TABLES));
    }

    /** The game's files named in names from a zip read from its start, as fromStream reads it; null for each one the zip lacks */
    static InputStream[] entries(InputStream zip, String titleId, String[] names) throws IOException {
        String dir = "dm/games/" + titleId + "/";
        String kitDir = "dm/games/" + titleId + "/";   // kit format
        InputStream[] tables = new InputStream[names.length];
        try (ZipInputStream z = new ZipInputStream(zip)) {
            int found = 0;
            for (ZipEntry e; found < names.length && (e = z.getNextEntry()) != null; ) {
                String n0 = e.getName();
                for (int t = 0; t < names.length; t++) {
                    if (!n0.equals(dir + names[t]) && !n0.equals(kitDir + names[t])) continue;
                    ByteArrayOutputStream out = new ByteArrayOutputStream();
                    byte[] buf = new byte[1 << 16];
                    for (int n; (n = z.read(buf)) > 0; ) out.write(buf, 0, n);
                    tables[t] = new ByteArrayInputStream(out.toByteArray());
                    found++;
                }
            }
        }
        return tables;
    }

    private static InputStream entry(String name, int method, byte[] packed) throws IOException {
        if (method == 0) return new ByteArrayInputStream(packed);
        if (method != 8) throw new IOException("tools.zip: " + name + " uses compression method " + method);
        Inflater inflater = new Inflater(true);
        try {
            // raw deflate wants one byte past its end (java.util.zip.Inflater, nowrap)
            byte[] in = new byte[packed.length + 1];
            System.arraycopy(packed, 0, in, 0, packed.length);
            inflater.setInput(in);
            ByteArrayOutputStream out = new ByteArrayOutputStream(packed.length * 2);
            byte[] buf = new byte[1 << 16];
            while (!inflater.finished()) {
                int n = inflater.inflate(buf);
                if (n == 0 && (inflater.needsInput() || inflater.needsDictionary())) throw new IOException("tools.zip: " + name + " is cut short");
                out.write(buf, 0, n);
            }
            return new ByteArrayInputStream(out.toByteArray());
        } catch (DataFormatException x) {
            throw new IOException("tools.zip: " + name + " is damaged", x);
        } finally {
            inflater.end();
        }
    }

    private static ByteBuffer read(FileChannel ch, long at, int n) throws IOException {
        ByteBuffer b = ByteBuffer.allocate(n).order(ByteOrder.LITTLE_ENDIAN);
        while (b.hasRemaining()) if (ch.read(b, at + b.position()) < 0) throw new EOFException("tools.zip ends early");
        return b;
    }

    private static byte[] bytes(String key) {
        byte[] b = new byte[8];
        for (int i = 0; i < 8; i++) b[i] = (byte) (Character.digit(key.charAt(2 * i), 16) << 4 | Character.digit(key.charAt(2 * i + 1), 16));
        return b;
    }
}
