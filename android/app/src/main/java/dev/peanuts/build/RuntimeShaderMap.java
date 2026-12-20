package dev.peanuts.build;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.util.HashSet;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** Reads the shipped profile without starting the packer's native engine in the launcher process. */
public final class RuntimeShaderMap {
    private RuntimeShaderMap() {}

    static boolean compilesAtRunTime(InputStream tools, String titleId) throws IOException {
        return !runtimeKeys(tools, titleId).isEmpty();
    }

    private static Set<Long> runtimeKeys(InputStream tools, String titleId) throws IOException {
        Set<Long> keys = new HashSet<>();
        String name = "dm/games/" + titleId + "/shader_map.tsv";
        String kitName = "dm/games/" + titleId + "/shader_map.tsv";   // kit format
        try (ZipInputStream zip = new ZipInputStream(tools)) {
            for (ZipEntry e; (e = zip.getNextEntry()) != null; ) {
                if (!name.equals(e.getName()) && !kitName.equals(e.getName())) continue;
                BufferedReader r = new BufferedReader(new InputStreamReader(zip, StandardCharsets.UTF_8));
                for (String line; (line = r.readLine()) != null; ) {
                    if (line.startsWith("#")) continue;
                    String[] cols = line.split("\t");
                    if (cols.length >= 5 && cols[4].startsWith("/glslc_capture/")) {
                        try { keys.add(Long.parseUnsignedLong(cols[3], 16)); }
                        catch (NumberFormatException ex) { throw new IOException("The app's list for this game is damaged. Install the app again, then tap Retry.\nInvalid run-time shader key in " + name, ex); }
                    }
                }
                return keys;
            }
        }
        throw new IOException("The app's list for this game is missing. Install the app again, then tap Retry.\n" + titleId);
    }

    /**
     * The profile's capture_keys row (game.tsv): the buttons a capture boot presses, in the host's DM_KEYS form, "" when the profile has none.
     * A capture boot starts on an empty save, and a game that then waits for a button before it compiles its shaders (Crash Team Racing Nitro-Fueled:
     * its Language Select screen) would never compile them (issue #111).
     */
    static String captureKeys(InputStream tools, String titleId) throws IOException {
        String name = "dm/games/" + titleId + "/game.tsv";
        String kitName = "dm/games/" + titleId + "/game.tsv";   // kit format
        try (ZipInputStream zip = new ZipInputStream(tools)) {
            for (ZipEntry e; (e = zip.getNextEntry()) != null; ) {
                if (!name.equals(e.getName()) && !kitName.equals(e.getName())) continue;
                BufferedReader r = new BufferedReader(new InputStreamReader(zip, StandardCharsets.UTF_8));
                for (String line; (line = r.readLine()) != null; ) {
                    String[] cols = line.split("\t");
                    if (cols.length < 2 || !cols[0].equals("capture_keys")) continue;
                    String keys = cols[1].trim();
                    // one environment line of button steps only: no touch of the env file's own syntax
                    if (!keys.matches("[A-Za-z0-9:+~*/.,-]{1,256}")) throw new IOException("The app's list for this game is damaged. Install the app again, then tap Retry.\nInvalid capture_keys in " + name);
                    return keys;
                }
                return "";
            }
        }
        return "";
    }

    // PEANUTS begin: shaders still missing after Build's capture start (issue #1764)
    /**
     * After Build's capture start and the job's second run (BuildService.stepRuntimeShaders): how many shaders to stop the build for, 0 to keep the pack. need: the count
     * missing before the capture; before: the capture files an earlier build had made; have: the files there now; left: the job's missing count after the second run;
     * runtimeLeft: the map's run-time shaders the pack still lacks.
     * Run-time shaders: kept when the folder holds at least as many files as are missing. RuntimeShaders.capture starts no game then, so a Retry could not get further;
     * the missing ones are compiled where the profile's capture_keys do not lead (ASTLIBRA Revision: 28 of its 31 in the 150 s, every time), and the host skips their draws. With
     * fewer files a Retry does start the game again (a start cut short: one of Fire Emblem: Three Houses' nine boot shaders), so the build stops.
     * Others (not made at run time: Mario Kart 8 Deluxe's 135 of another version): kept after a capture that made a difference, or whose files were there before
     */
    static int stillMissing(int need, int before, int have, int left, int runtimeLeft) {
        if (runtimeLeft > have) return runtimeLeft;
        return left > 0 && left >= need && before < need ? left : 0;
    }
    // PEANUTS end

    /** Check the pack itself: an adopted job may have lost its shaders_missing count (issue #81). Reads only the library's entry table. */
    static int missing(InputStream tools, String titleId, File library) throws IOException {
        return missingKeys(runtimeKeys(tools, titleId), titleId, library);
    }

    /** A first build may lack only boot-generated outputs; every file-based key must still be present. Null preserves normal failure handling. */
    public static java.util.List<String> missingRuntime(File profile, File found) throws IOException {
        Set<String> expected = new HashSet<>(), runtime = new HashSet<>(), have = new HashSet<>();
        for (File file : new File[] {profile, found}) {
            try (BufferedReader r = java.nio.file.Files.newBufferedReader(file.toPath(), StandardCharsets.UTF_8)) {
                for (String line; (line = r.readLine()) != null; ) {
                    String[] cols = line.split("\t");
                    if (cols.length < 5 || !cols[0].endsWith(".bin")) continue;
                    if (file == profile) {
                        expected.add(cols[3]);
                        if (cols[4].startsWith("/glslc_capture/")) runtime.add(cols[3]);
                    } else have.add(cols[3]);
                }
            }
        }
        if (!expected.containsAll(have)) return null;   // a changed or different build
        expected.removeAll(have);
        if (expected.isEmpty() || !runtime.containsAll(expected)) return null;
        return new java.util.ArrayList<>(new java.util.TreeSet<>(expected));
    }

    // PEANUTS begin: a profile whose shaders are all compiled by the game at run time (The Binding of Isaac: Afterbirth+, 43 GLSLC outputs at boot)
    /**
     * Whether every shader row of the profile's map (profileMap: dm/games/&lt;title ID&gt;/shader_map.tsv) is a GLSLC run-time capture (/glslc_capture/ source), and it has
     * one at least. Its game files hold no shader, so the first pass of an on-device build splits none: that pass builds an empty library and Build's capture boot
     * (RuntimeShaders) feeds the second pass (PackService.emptySplit, the shaders step; vk_android_delta.py package_keys). A map with one file-based row is not
     */
    public static boolean allRuntime(File profileMap) throws IOException {
        boolean any = false;
        try (BufferedReader r = java.nio.file.Files.newBufferedReader(profileMap.toPath(), StandardCharsets.UTF_8)) {
            for (String line; (line = r.readLine()) != null; ) {
                String[] cols = line.split("\t");
                if (cols.length < 5 || !cols[0].endsWith(".bin")) continue;
                if (!cols[4].startsWith("/glslc_capture/")) return false;
                any = true;
            }
        }
        return any;
    }
    // PEANUTS end

    /** The shipped shader map describes the package build, not every registered older game version. */
    static boolean matchesBuild(InputStream tools, String titleId, java.util.List<String> actual) throws IOException {
        String name = "dm/games/" + titleId + "/game.tsv";
        String kitName = "dm/games/" + titleId + "/game.tsv";   // kit format
        String primary = null;
        java.util.Map<String, String[]> builds = new java.util.HashMap<>();
        try (ZipInputStream zip = new ZipInputStream(tools)) {
            for (ZipEntry e; (e = zip.getNextEntry()) != null; ) {
                if (!name.equals(e.getName()) && !kitName.equals(e.getName())) continue;
                BufferedReader r = new BufferedReader(new InputStreamReader(zip, StandardCharsets.UTF_8));
                for (String line; (line = r.readLine()) != null; ) {
                    String[] cols = line.split("\t");
                    if (cols.length > 1 && cols[0].equals("package")) primary = cols[1];
                    if (cols.length > 3 && cols[0].equals("build")) builds.put(cols[1], cols);
                }
                break;
            }
        }
        String[] expected = builds.get(primary);
        if (expected == null) return false;
        boolean checked = false;
        for (int i = 3; i < expected.length; i++) {
            String[] pair = expected[i].split("=", 2);
            if (pair.length != 2 || pair[1].length() < 32) continue;
            boolean found = false;
            for (String value : actual) {
                String[] a = value.split("=", 2);
                if (a.length == 2 && a[0].equals(pair[0]) && a[1].length() >= 32 && a[1].substring(0, 32).equalsIgnoreCase(pair[1].substring(0, 32))) found = true;
            }
            if (!found) return false;
            checked = true;
        }
        return checked;
    }

    /**
     * Required file-based shaders: optional keys and deliberately selected libraries are not incomplete packs. Nor are the rows a map that is the union of
     * several versions (game.tsv shader_versions) tags with a version other than its package build's: the caller checked the pack is of that build
     * (matchesBuild), and the packer leaves those rows out for it (ShaderLibs.otherVersionKeys, pack_android.py may_lack). Counted, they asked for a build
     * after every build: 1,185 for Breath of the Wild 1.9.0, 451 for DRAGON BALL: Sparking! ZERO 2.0.76 (#658, #1819)
     */
    static int missingStatic(InputStream tools, String titleId, File library) throws IOException {
        Set<Long> keys = new HashSet<>(), optional = new HashSet<>();
        java.util.List<String[]> tagged = new java.util.ArrayList<>();   // {key, source} of the rows whose source may name a version
        java.util.List<String> versions = new java.util.ArrayList<>();
        String root = "dm/games/" + titleId + "/";
        String kitRoot = "dm/games/" + titleId + "/";   // kit format
        String pkg = null;
        boolean found = false, selected = false;
        try (ZipInputStream zip = new ZipInputStream(tools)) {
            for (ZipEntry e; (e = zip.getNextEntry()) != null; ) {
                String name = e.getName();
                String base = name.startsWith(root) ? root : name.startsWith(kitRoot) ? kitRoot : null;
                if (base == null) continue;
                if (name.equals(base + "shader_seen.tsv")) selected = true;
                boolean map = name.equals(base + "shader_map.tsv"), opt = name.equals(base + "shader_optional.tsv"), game = name.equals(base + "game.tsv");
                if (!map && !opt && !game) continue;
                if (map) found = true;
                BufferedReader r = new BufferedReader(new InputStreamReader(zip, StandardCharsets.UTF_8));
                for (String line; (line = r.readLine()) != null; ) {
                    if (game) {
                        String[] c = line.split("\t", 2);
                        if (c.length < 2) continue;
                        if (c[0].trim().equals("package")) pkg = c[1].trim();
                        if (c[0].trim().equals("shader_versions")) for (String v : c[1].trim().split("\\s+")) if (v.matches("v[0-9]+")) versions.add(v);
                        continue;
                    }
                    if (line.isEmpty() || line.startsWith("#") || line.startsWith("package\t")) continue;
                    String[] cols = line.split("\t");
                    try {
                        if (map && cols.length >= 5 && cols[0].endsWith(".bin") && !cols[4].startsWith("/glslc_capture/")) {
                            keys.add(Long.parseUnsignedLong(cols[3], 16));
                            if (cols[4].startsWith("/v") || cols[4].contains("@v")) tagged.add(new String[] {cols[3], cols[4]});
                        }
                        else if (opt) optional.add(Long.parseUnsignedLong(cols[0], 16));
                    } catch (NumberFormatException ex) { throw new IOException("Invalid shader key in " + name, ex); }
                }
            }
        }
        if (!found) return 0;   // a generated profile may live only with its pack: no shipped map to compare
        keys.removeAll(optional);
        if (pkg != null && versions.contains(pkg))
            for (String v : versions) if (!v.equals(pkg)) for (String[] t : tagged) if (taggedWith(t[1], v)) keys.remove(Long.parseUnsignedLong(t[0], 16));
        return selected ? 0 : missingKeys(keys, titleId, library);
    }

    /** Whether a map row's source is tagged with version v (shader_split.py: /v1507328/Common/..., main@v1507328), as ShaderLibs.otherVersionKeys reads it */
    private static boolean taggedWith(String source, String v) {
        int at = source.indexOf("@" + v), end = at + v.length() + 1;
        return source.startsWith("/" + v + "/") || at >= 0 && (end >= source.length() || !Character.isDigit(source.charAt(end)));
    }

    private static int missingKeys(Set<Long> keys, String titleId, File library) throws IOException {
        if (keys.isEmpty()) return 0;
        // dmsh_abi_vk.h: 128-byte header; entry_count/off at 72/76; 64-byte entries, key at 0 and module count at 17.
        try (RandomAccessFile f = new RandomAccessFile(library, "r")) {
            if (f.length() < 128 || Integer.reverseBytes(f.readInt()) != 0x4B56534D || Integer.reverseBytes(f.readInt()) != 1)
                throw new IOException("Cannot read the run-time shader library: " + library.getName());
            byte[] game = new byte[16]; f.seek(40); f.readFully(game);
            if (!titleId.equalsIgnoreCase(new String(game, StandardCharsets.US_ASCII)))
                throw new IOException("The shader library belongs to another game.");
            f.seek(72);
            long count = Integer.toUnsignedLong(Integer.reverseBytes(f.readInt()));
            long offset = Integer.toUnsignedLong(Integer.reverseBytes(f.readInt()));
            if (offset < 128 || offset > f.length() || count > (f.length() - offset) / 64)
                throw new IOException("The shader library's entry table is incomplete.");
            for (long i = 0; i < count && !keys.isEmpty(); i++) {
                f.seek(offset + i * 64);
                long key = Long.reverseBytes(f.readLong());
                f.seek(offset + i * 64 + 17);
                if (f.readUnsignedByte() != 0) keys.remove(key);
            }
        }
        return keys.size();
    }
}
