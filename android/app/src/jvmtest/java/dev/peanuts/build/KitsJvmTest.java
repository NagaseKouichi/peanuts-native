// PEANUTS begin: a Peanuts file as a whole (build kits), so every hunk of it is marked.
// Kits on the JVM (peanuts/tests/test_kits.py compiles it with stand-ins for Context and BuildConfig): the manifest (well formed or not used at
// all, this app version's only, the fetched one before the APK's), a kit file taken only when a trusted manifest names its SHA-256, the cache, the tables
// stream, placing a kit over the game's folder of the unpacked tools (and refusing an entry outside it), the pairs kept in the pack, the size limit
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
import java.util.Arrays;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class KitsJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    static final String ID = "0100000000010000", OTHER = "0100000011D90000";

    static byte[] zip(String... nameThenText) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(b)) {
            for (int i = 0; i < nameThenText.length; i += 2) {
                z.putNextEntry(new ZipEntry(nameThenText[i]));
                z.write(nameThenText[i + 1].getBytes(StandardCharsets.UTF_8));
                z.closeEntry();
            }
        }
        return b.toByteArray();
    }

    /** A kit file with one entry of n zero bytes: a few hundred KB packed */
    static byte[] bomb(String kitTsv, String name, long n) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(b)) {
            z.putNextEntry(new ZipEntry("kit.tsv"));
            z.write(kitTsv.getBytes(StandardCharsets.UTF_8));
            z.putNextEntry(new ZipEntry(name));
            byte[] zero = new byte[1 << 20];
            for (long left = n; left > 0; left -= zero.length) z.write(zero, 0, (int) Math.min(left, zero.length));
            z.closeEntry();
        }
        return b.toByteArray();
    }

    static String sha(byte[] b) throws IOException { return Kits.copy(new ByteArrayInputStream(b), new ByteArrayOutputStream(), b.length, null); }

    static String manifest(String app, String... rows) {
        return "# build kits\tformat 1\tapp " + app + "\tcommit abc\n# title ID\trev\tfile\tsize\tsha256\n" + String.join("\n", rows) + "\n";
    }

    static String row(String id, int minor, byte[] kit) throws IOException {
        String h = sha(kit);
        return id + "\t1." + minor + ".0\tkit-" + id + "-" + h.substring(0, 12) + ".zip\t" + kit.length + "\t" + h;
    }

    /** A game's NX_PROFILES row of this app's shape (56 columns: build.gradle nxProfiles), its op_mode (column 47) and code (column 48) as given */
    static String wide(String id, String name, String code, String handheld) {
        String[] c = new String[56];
        Arrays.fill(c, "");
        c[0] = id; c[1] = name; c[2] = "1"; c[3] = "unknown"; c[4] = "1 @1.0.0 main=00"; c[47] = handheld; c[Kits.CODE_COLUMN] = code;
        return String.join("\t", c);
    }

    static boolean refused(IORunnable r, String words) {
        try { r.run(); return false; } catch (IOException e) { return words == null || String.valueOf(e.getMessage()).contains(words); }
    }

    interface IORunnable { void run() throws IOException; }

    /** A kit of ID with this game.tsv and patches.tsv, kit.tsv's shader inputs row when inputs is not null, and more files (name, then text) */
    static byte[] kitOf(String gameTsv, String tables, String inputs, String... more) throws IOException {
        String gd = Kits.KIT_GAMES + ID + "/";
        String[] e = {"kit.tsv", "format\t1\ntitle_id\t" + ID + "\n" + (inputs == null ? "" : "shader_inputs\t" + inputs + "\n"), gd + "game.tsv", gameTsv, gd + "patches.tsv", tables,
                "profiles/" + ID + ".profile.bin", "PNRP"};
        String[] all = Arrays.copyOf(e, e.length + more.length);
        System.arraycopy(more, 0, all, e.length, more.length);
        return zip(all);
    }

    /** The newer kit in the fetched manifest (its build digest another), on the phone unless not cached: what Kits.fix says of the pack */
    static String offer(Context c, File d, File pack, byte[] newer, boolean cached) throws IOException {
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 2, newer) + "\t" + "5".repeat(64) + "\t" + "2".repeat(64)).getBytes(StandardCharsets.UTF_8));
        if (cached) Kits.importFile(c, new ByteArrayInputStream(newer));
        return Kits.fix(c, ID, pack);
    }

    /** Kits.codeKey of a kit's game.tsv and patches.tsv (null: none) */
    static String codeKeyOf(String gameTsv, String tables) {
        String gd = Kits.KIT_GAMES + ID + "/";
        Map<String, byte[]> m = new java.util.HashMap<>();
        m.put(gd + "game.tsv", gameTsv.getBytes(StandardCharsets.UTF_8));
        if (tables != null) m.put(gd + "patches.tsv", tables.getBytes(StandardCharsets.UTF_8));
        return Kits.codeKey(m, gd);
    }

    /** The code's key a kit decides changes with patches.tsv and the KEYED_ROWS only (test_kits_tools.py holds the list to the packer's), cells stripped as build_rows strips them */
    static void codeRows() {
        String[] rows = {"title_id\t" + ID, "name\tG", "build\tv0\t1.0.0\tmain=00", "fps_decouple\tsead", "variant\t60\tmain\t60 fps", "variant_romfs\t60\tSystem/a.bin\t1",
                "scene_scale_palette\t1", "guest_vulkan\t00", "window\t1280x720"};
        String tables = "format\t1\n", base = codeKeyOf(String.join("\n", rows) + "\n", tables);
        for (int i = 0; i < rows.length; i++) {
            String[] other = rows.clone();
            other[i] += "1";
            String key = rows[i].split("\t")[0];
            check(!base.equals(codeKeyOf(String.join("\n", other) + "\n", tables)) == Kits.KEYED_ROWS.contains(key), "the code's key and a changed " + key + " row");
        }
        String[] spaced = rows.clone();
        spaced[2] = " build \tv0\t1.0.0 \tmain=00\r";
        check(base.equals(codeKeyOf(String.join("\n", spaced) + "\n", tables)), "spaces around a cell change no key, as build_rows strips them");
        check(!base.equals(codeKeyOf(String.join("\n", rows) + "\n", tables + "cut\tmain\t1\n")) && !base.equals(codeKeyOf(String.join("\n", rows) + "\n", null)), "patches.tsv is in it");
    }

    /**
     * A fix by the keys of a build's two steps (Kits.fix): the newer kit's against the code's key the pack's record names and its library's stamp. A kit that
     * changes neither is applied without asking; either key unknown asks for both steps, as before the keys
     */
    static void steps(Context c, File d, File pack) throws IOException {
        String game = "name\tG\nbuild\tv0\t1.0.0\tmain=00\n", tables = "format\t1\n", in = "aaaaaaaaaaaa";
        byte[] base = kitOf(game, tables, in);
        Context.baked = manifest("0.1.10", row(ID, 1, base) + "\t" + "1".repeat(64) + "\t" + "2".repeat(64)).getBytes(StandardCharsets.UTF_8);
        Kits.importFile(c, new ByteArrayInputStream(base));
        Kits.keep(c, ID, pack);
        File record = Kits.kept(pack, Kits.RECORD);
        String rec = new String(Files.readAllBytes(record.toPath()), StandardCharsets.UTF_8);
        check(rec.matches("(?s).*\ncode\t[0-9a-f]{64}\nshader_inputs\taaaaaaaaaaaa\n"), "the record names the steps' keys of the kit it was built with: " + rec);
        File stamp = new File(pack, "shaders/v-0123456789ab/inputs.tsv");
        check(stamp.getParentFile().mkdirs(), "the library's folder");
        Files.write(stamp.toPath(), ("# the game and the profile inputs this library was built from\ngame\t" + ID + "\ninputs\t" + in + "\n").getBytes(StandardCharsets.UTF_8));
        check(Kits.fix(c, ID, pack) == null, "built with the manifest's kit: no fix");

        check(Kits.FIX_PLAY.equals(offer(c, d, pack, kitOf(game, tables, in, Kits.KIT_GAMES + ID + "/smoke.tsv", "route\n"), true)), "a file no step's key covers (smoke.tsv): applied without asking");
        check(Kits.FIX_PLAY.equals(offer(c, d, pack, kitOf(game + "window\t1280x720\n", tables, in), true)), "a game.tsv row neither step's key reads");
        check(Kits.FIX_SHADERS.equals(offer(c, d, pack, kitOf(game, tables, "bbbbbbbbbbbb"), true)), "other shader inputs: the shader step only");
        check(Kits.fixStep(Kits.fix(c, ID, pack))[0].equals("Update shaders") && Kits.fixStep(Kits.FIX_BUILD)[0].equals("Rebuild now"), "its button, and both steps'");
        check(Kits.FIX_CODE.equals(offer(c, d, pack, kitOf(game, tables + "cut\tmain\t100\n", in), true)), "other patch tables: the code step only");
        check(Arrays.equals(Kits.fixStep(Kits.fix(c, ID, pack)), new String[] {"Rebuild code", "Rebuild code rewrites its code and keeps its shaders."}), "and the cover asks for Rebuild code");
        check(Kits.FIX_CODE.equals(offer(c, d, pack, kitOf(game + "build\tv1\t1.1.0\tmain=01\n", tables, in), true)), "a new build row: the code step only");
        check(Kits.FIX_CODE.equals(offer(c, d, pack, kitOf(game + "variant\t60\tmain\t60fps\n", tables, in), true)), "a new variant: the code step only");
        check(Kits.FIX_BUILD.equals(offer(c, d, pack, kitOf(game, tables + "cut\tmain\t200\n", "cccccccccccc"), true)), "both: both steps");
        check(Kits.asks(Kits.FIX_BUILD) && Kits.asks(Kits.FIX_CODE) && Kits.asks(Kits.FIX_SHADERS) && !Kits.asks(Kits.FIX_PLAY) && !Kits.asks(null), "the cover asks for a step only");

        // the newer kit not on the phone yet: its steps are not known. It waits for the kit while downloads are allowed (KitsAhead.judged brings it), and asks
        // for both steps as before while they are not, so a fix is never hidden
        byte[] later = kitOf(game, tables, in, Kits.KIT_GAMES + ID + "/smoke.tsv", "another route\n");
        check(!Kits.allowed(c) && Kits.FIX_BUILD.equals(offer(c, d, pack, later, false)), "not downloaded, downloads not allowed: asks as before");
        check(Kits.allow(c, true) && Kits.FIX_PENDING.equals(Kits.fix(c, ID, pack)) && !Kits.asks(Kits.FIX_PENDING), "not downloaded, downloads allowed: waits, the cover does not ask");
        Kits.importFile(c, new ByteArrayInputStream(later));
        check(Kits.FIX_PLAY.equals(Kits.fix(c, ID, pack)), "once it is on the phone: no step");
        check(!Kits.allow(c, false), "downloads off again");

        // a key that cannot be told: both steps, as before the keys
        check(Kits.FIX_BUILD.equals(offer(c, d, pack, kitOf(game, tables, null), true)), "a newer kit without the shader inputs row");
        byte[] quiet = kitOf(game, tables, in, Kits.KIT_GAMES + ID + "/usage.tsv", "x\n");
        check(stamp.delete() && Kits.FIX_BUILD.equals(offer(c, d, pack, quiet, true)), "a pack whose library has no stamp");
        Files.write(stamp.toPath(), ("inputs\t" + in + "\n").getBytes(StandardCharsets.UTF_8));
        check(Kits.FIX_PLAY.equals(Kits.fix(c, ID, pack)), "with the stamp again: no step");
        Files.write(record.toPath(), rec.replaceAll("code\t[0-9a-f]{64}\n", "").getBytes(StandardCharsets.UTF_8));
        check(Kits.FIX_BUILD.equals(Kits.fix(c, ID, pack)), "a record from before the keys");
        new File(d, Kits.FETCHED).delete();
    }

    public static void main(String[] args) throws Exception {
        byte[] kit = zip("kit.tsv", "format\t1\ntitle_id\t" + ID + "\n", Kits.KIT_GAMES + ID + "/game.tsv", "name\tKit's game.tsv\n",
                Kits.KIT_GAMES + ID + "/shader_pairs.tsv", "00000000000000aa\t00000000000000bb\n", Kits.KIT_GAMES + ID + "/sub/table.tsv", "x\n",
                "profiles/" + ID + ".profile.bin", "PNRP");
        byte[] fixed = zip("kit.tsv", "format\t1\ntitle_id\t" + ID + "\n", Kits.KIT_GAMES + ID + "/game.tsv", "name\tA fix\n");
        byte[] other = zip("kit.tsv", "format\t1\ntitle_id\t" + OTHER + "\n", Kits.KIT_GAMES + OTHER + "/game.tsv", "name\tAnother\n");

        // the manifest: well formed and this version's, or not used at all
        // the release of a version's line (kits.py tag names the same): 0.1.x keeps kits, from 0.2.0 on each line has its own
        check(Kits.tag("0.1.10").equals("kits") && Kits.tag("0.1.11.1").equals("kits") && Kits.tag("0.1-bringup").equals("kits") && Kits.tag("").equals("kits") && Kits.tag(null).equals("kits"), "0.1.x reads the kits release");
        check(Kits.tag("0.2.0").equals("kits-0.2") && Kits.tag("0.2.3-test").equals("kits-0.2") && Kits.tag("1.0.0").equals("kits-1.0"), "a later line reads its own");
        check(Kits.tag("0.99999999999.0").equals("kits"), "an overlong number is no line, and no class load fails on it");
        check(Kits.BASE.equals("https://github.com/igawa6/peanuts-native/releases/download/kits/"), "this app (0.1.10) reads the kits release");
        String good = manifest("0.1.10", row(ID, 1, kit), row(OTHER, 2, other));
        Map<String, Kits.Kit> m = Kits.parse(good, "0.1.10");
        check(m != null && m.size() == 2 && m.get(OTHER).version.equals("1.2.0") && m.get(ID).size == kit.length, "a good manifest");
        String digest = "ab".repeat(32);
        Map<String, Kits.Kit> wider = Kits.parse(manifest("0.1.10", row(ID, 1, kit) + "\t" + digest + "\t" + digest + "\t3"), "0.1.10");
        check(wider != null && wider.get(ID).build.equals(digest) && wider.get(ID).play.equals(digest) && wider.get(ID).size == kit.length, "a later manifest's further column (the baseline) is left out");
        // from 0.2.0 on the ninth column, the kit's minimum app version (kits.py min-app): a row above this app's version is left out and said, the app keeps the kit it has
        Map<String, String> later = new java.util.HashMap<>();
        String nine = "\t" + digest + "\t" + digest + "\t0\t";
        Map<String, Kits.Kit> mins = Kits.parse(manifest("0.2.1", row(ID, 1, kit) + nine + "0.2.0", row(OTHER, 2, other) + nine + "0.2.3"), "0.2.1", later::put);
        check(mins != null && mins.containsKey(ID) && !mins.containsKey(OTHER) && later.equals(Map.of(OTHER, "0.2.3")), "a kit for 0.2.3 on is left out for 0.2.1, and said: " + later);
        check(Kits.parse(manifest("0.2.1", row(ID, 1, kit) + nine + "0.2.1"), "0.2.1").containsKey(ID), "a kit for this very version");
        check(Kits.parse(manifest("0.2.1.1", row(ID, 1, kit) + nine + "0.2.1.1"), "0.2.1.1").containsKey(ID) && Kits.parse(manifest("0.2.1", row(ID, 1, kit) + nine + "0.2.1.1"), "0.2.1").isEmpty(),
                "a hotfix's number counts");
        check(Kits.parse(manifest("0.2.1", row(ID, 1, kit) + nine + "0.2"), "0.2.1") == null, "a minimum that is no version: a damaged manifest, never half used");
        check(Kits.above("0.2.10", "0.2.9") && !Kits.above("0.2.0", "0.2.3-test") && Kits.above("0.3.0", "0.2.3-test") && !Kits.above("0.3.0", "bringup"),
                "numbers, not text; an app without an X.Y version has no limit");
        check(Kits.parse(good, "0.1.11") == null, "another app version's manifest");
        check(Kits.parse(good.replace("format 1", "format 2"), "0.1.10") == null, "a format this app does not know");
        check(Kits.parse(good.replace(sha(kit), "nothex"), "0.1.10") == null, "a damaged row makes the whole manifest unused");
        check(Kits.parse(good.replace(".zip", ".exe"), "0.1.10") == null, "a file name that is not a kit's");
        check(Kits.parse("", "0.1.10") == null && Kits.parse(null, "0.1.10") == null, "no manifest");
        check(Kits.parse(good.replace("kit-" + ID, "kit-" + OTHER), "0.1.10") == null, "a row whose file is another game's kit");
        check(Kits.parse(good.replace("\t" + kit.length + "\t", "\t" + (Kits.MAX_KIT + 1) + "\t"), "0.1.10") == null, "a kit larger than any kit may be");

        // the kits of a multi-program application's other programs (the application's title ID + n), which the game's build fetches with its own (BuildService.stepKit)
        String prog1 = "0100000000010001", prog3 = "0100000000010003";
        Map<String, Kits.Kit> multi = Kits.parse(manifest("0.1.10", row(ID, 1, kit), row(prog3, 1, kit), row(prog1, 1, kit), row(OTHER, 2, other)), "0.1.10");
        check(Kits.programs(multi, ID).equals(Arrays.asList(prog1, prog3)), "programs 1 and 3, in order: " + Kits.programs(multi, ID));
        check(Kits.programs(multi, prog1).equals(Arrays.asList(prog3)), "from program 1: the others, not itself (program 0 is the game's own build)");
        check(Kits.programs(multi, OTHER).isEmpty() && Kits.programs(Kits.parse(good, "0.1.10"), ID).isEmpty(), "a game of one program has none");
        check(Kits.programs(multi, "not a title id").isEmpty() && Kits.programs(multi, null).isEmpty() && Kits.programs((Map<String, Kits.Kit>) null, ID).isEmpty(), "nothing to look in");

        // the releases' signature: a fetched manifest, history or index counts only with it (ECDSA P-256 over SHA-256, the public key in the APK)
        java.security.KeyPairGenerator kpg = java.security.KeyPairGenerator.getInstance("EC");
        kpg.initialize(new java.security.spec.ECGenParameterSpec("secp256r1"));
        java.security.KeyPair pair = kpg.generateKeyPair(), stranger = kpg.generateKeyPair();
        String pub = java.util.Base64.getEncoder().encodeToString(pair.getPublic().getEncoded());
        byte[] text = good.getBytes(StandardCharsets.UTF_8);
        java.security.Signature signer = java.security.Signature.getInstance("SHA256withECDSA");
        signer.initSign(pair.getPrivate());
        signer.update(text);
        byte[] sig = signer.sign();
        check(Kits.signed(text, sig, pub), "signed with the releases' key");
        byte[] changed = text.clone();
        changed[changed.length - 2] ^= 1;
        check(!Kits.signed(changed, sig, pub), "a file changed after it was signed");
        check(!Kits.signed(text, sig, java.util.Base64.getEncoder().encodeToString(stranger.getPublic().getEncoded())), "another key");
        check(!Kits.signed(text, null, pub) && !Kits.signed(text, sig, "") && !Kits.signed(text, "not a signature".getBytes(StandardCharsets.UTF_8), pub)
                && !Kits.signed(text, sig, "not base64!"), "no signature, no key, or neither well formed");

        Context c = new Context();
        File root = Files.createTempDirectory("kits").toFile();
        c.files = new File(root, "files");
        Context.baked = good.getBytes(StandardCharsets.UTF_8);
        check(Kits.manifest(c).get(ID).sha256.equals(sha(kit)), "the APK's manifest");
        check(Kits.kit(c, ID) == null, "nothing in the cache yet");
        check(refused(() -> Kits.tables(c, ID), "no build kit"), "no tables without the kit");

        // a kit file: taken only when a trusted manifest names it
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(fixed)), "does not match"), "a kit file no manifest names");
        check(!new File(Kits.dir(c), "import.part").exists(), "a refused file leaves nothing behind");
        check(Kits.importFile(c, new ByteArrayInputStream(kit)).titleId.equals(ID), "the APK's manifest names it");
        File cached = Kits.kit(c, ID);
        check(cached != null && Arrays.equals(Files.readAllBytes(cached.toPath()), kit), "it is in the cache");
        try (InputStream in = Kits.tables(c, ID)) { check(Arrays.equals(in.readAllBytes(), kit), "the tables are the kit"); }
        long[] s = Kits.status(c, Arrays.asList(ID, OTHER, "0100FFFFFFFFF000"));
        check(s[0] == 1 && s[1] == 2 && s[2] == kit.length && s[3] == kit.length + other.length, "status " + Arrays.toString(s));

        // downloads only after the player allows them: before that nothing is fetched, a kit on the phone still builds, and a missing one asks
        check(!Kits.allowed(c), "not allowed until the player says so");
        check(Arrays.equals(Files.readAllBytes(Kits.fetch(c, ID, "Game", null, line -> {}).toPath()), kit), "a kit on the phone builds without asking");
        check(new File(Kits.dir(c), "pin-" + ID + ".tsv").delete(), "the build pinned it (removed again for the cases below)");
        check(refused(() -> Kits.fetch(c, OTHER, "Another", null, line -> {}), "Nothing is downloaded until you allow it"), "a missing kit asks first");
        check(Kits.allow(c, true) && Kits.allowed(c), "allowed");
        check(!Kits.allow(c, false) && !Kits.allowed(c), "stopped again");

        // a fetched manifest of this version comes before the APK's: the fix's kit is then the one asked for
        File d = Kits.dir(c);
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 2, fixed)).getBytes(StandardCharsets.UTF_8));
        check(Kits.manifest(c).get(ID).version.equals("1.2.0") && Kits.kit(c, ID) == null, "the fix is asked for, not the old kit");
        // a fix whose kit needs a newer app than this one (0.1.10): the APK's own row of that game stays, and a build says why
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 2, fixed) + "\t" + digest + "\t" + digest + "\t0\t0.1.11", row(OTHER, 2, other) + "\t" + digest + "\t" + digest + "\t0\t0.1.10").getBytes(StandardCharsets.UTF_8));
        check(Kits.manifest(c).get(ID).sha256.equals(sha(kit)) && Kits.manifest(c).get(OTHER).version.equals("1.2.0") && "0.1.11".equals(Kits.needsNewer(c, ID))
                && Kits.needsNewer(c, OTHER) == null, "the APK's kit of the game whose fix needs a newer app; the other game's fix as before");
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 2, fixed)).getBytes(StandardCharsets.UTF_8));
        check(Kits.importFile(c, new ByteArrayInputStream(fixed)).titleId.equals(ID) && Kits.kit(c, ID) != null, "the fix as a kit file");
        check(Kits.importFile(c, new ByteArrayInputStream(kit)).titleId.equals(ID), "the APK's own kit is still trusted");
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.9", row(ID, 2, fixed)).getBytes(StandardCharsets.UTF_8));
        check(Kits.manifest(c).get(ID).version.equals("1.1.0"), "a fetched manifest of another version is not used");

        // placing the kit over the game's folder of the unpacked tools: the kit's files only, the other games as they were
        File repo = new File(root, "repo");
        File game = new File(repo, "dm/games/" + ID), otherGame = new File(repo, "dm/games/" + OTHER);
        game.mkdirs(); otherGame.mkdirs();
        Files.write(new File(game, "game.tsv").toPath(), "name\tThe APK's\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(game, "patches.py").toPath(), "# the APK's\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(otherGame, "game.tsv").toPath(), "name\tAnother\n".getBytes(StandardCharsets.UTF_8));
        Kits.place(c, repo, ID);
        check(new String(Files.readAllBytes(new File(game, "game.tsv").toPath()), StandardCharsets.UTF_8).equals("name\tKit's game.tsv\n"), "the kit's game.tsv");
        check(new File(game, "sub/table.tsv").isFile() && new File(game, "shader_pairs.tsv").isFile(), "the kit's files");
        check(new String(Files.readAllBytes(new File(game, "patches.py").toPath()), StandardCharsets.UTF_8).equals("# the APK's\n"), "the APK's patches.py stays: code comes only with the app");
        check(!new File(game, "profile.bin").exists() && !new File(repo, "profiles").exists(), "only the game's folder of the kit");
        check(new File(otherGame, "game.tsv").isFile() && !new File(repo, "dm/games/" + ID + ".kit").exists(), "the other games and no leftover");

        // an entry outside the game's folder is refused and nothing is changed
        byte[] evil = zip(Kits.KIT_GAMES + ID + "/../../../escaped.txt", "x");
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 3, evil)).getBytes(StandardCharsets.UTF_8));
        check(Kits.importFile(c, new ByteArrayInputStream(evil)).titleId.equals(ID), "the evil kit in the cache (as if a manifest named it)");
        check(refused(() -> Kits.place(c, repo, ID), "outside"), "an entry outside its folder");
        check(!new File(root, "escaped.txt").exists() && new File(game, "game.tsv").isFile(), "nothing written outside, the game's folder as it was");
        byte[] empty = zip("kit.tsv", "format\t1\ntitle_id\t" + ID + "\n", Kits.KIT_GAMES + ID + "/shader_pairs.tsv", "x\n");
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 4, empty)).getBytes(StandardCharsets.UTF_8));
        Kits.importFile(c, new ByteArrayInputStream(empty));
        check(refused(() -> Kits.place(c, repo, ID), "holds no game.tsv"), "a kit without the game's game.tsv");
        check(new File(game, "game.tsv").isFile() && !new File(repo, "dm/games/" + ID + ".kit").exists(), "the game's folder as it was, no leftover");
        byte[] code = zip("kit.tsv", "format\t1\ntitle_id\t" + ID + "\n", Kits.KIT_GAMES + ID + "/game.tsv", "name\tKit's game.tsv\n", Kits.KIT_GAMES + ID + "/patches.py", "import os\n");
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 5, code)).getBytes(StandardCharsets.UTF_8));
        Kits.importFile(c, new ByteArrayInputStream(code));
        check(refused(() -> Kits.place(c, repo, ID), "holds code"), "a kit with code, even one a manifest names");
        check(new String(Files.readAllBytes(new File(game, "patches.py").toPath()), StandardCharsets.UTF_8).equals("# the APK's\n") && !new File(repo, "dm/games/" + ID + ".kit").exists(),
                "the game's folder as it was, no leftover");
        new File(d, Kits.FETCHED).delete();

        // what the build keeps in the pack: the pairs, the kit's play files, and which kit it was
        File pack = new File(root, "pack");
        pack.mkdirs();
        check(Kits.fix(c, ID, pack) == null, "a pack with no record (a bundled APK's, or built before kits) has no fix");
        Kits.keep(c, ID, pack);
        byte[] kept = Files.readAllBytes(Kits.kept(pack, Kits.PAIRS).toPath());
        byte[] want;
        try (FileInputStream in = new FileInputStream(Kits.kit(c, ID))) { want = ProfilePairs.fromZip(in.getChannel(), 0, Kits.kit(c, ID).length(), ID); }
        check(want.length == 16 && Arrays.equals(kept, want), "the pairs in the pack");
        check(new String(Files.readAllBytes(Kits.kept(pack, Kits.PROFILE).toPath()), StandardCharsets.UTF_8).equals("PNRP"), "the kit's profile.bin");
        check(Kits.kept(pack, Kits.SEED) == null && Kits.kept(pack, Kits.PROGRAMS) == null, "no seed or programs when the kit has none");
        check(Kits.fix(c, ID, pack) == null, "built with the manifest's kit: no fix");

        // a fix: the manifest's digests say whether it changed what a build reads or only what play reads
        String b1 = "1".repeat(64), p1 = "2".repeat(64), b2 = "3".repeat(64), p2 = "4".repeat(64);
        Context.baked = manifest("0.1.10", row(ID, 1, kit) + "\t" + b1 + "\t" + p1).getBytes(StandardCharsets.UTF_8);
        Kits.keep(c, ID, pack);
        check(Kits.fix(c, ID, pack) == null, "the record has the digests");
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 2, fixed) + "\t" + b1 + "\t" + p2).getBytes(StandardCharsets.UTF_8));
        check(Kits.FIX_PLAY.equals(Kits.fix(c, ID, pack)), "only the play files changed: no rebuild");
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 2, fixed) + "\t" + b2 + "\t" + p1).getBytes(StandardCharsets.UTF_8));
        check(Kits.FIX_BUILD.equals(Kits.fix(c, ID, pack)) && Kits.version(c, ID).equals("1.2.0"), "what a build reads changed: the cover asks");
        Files.write(new File(d, Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 1, fixed) + "\t" + b2 + "\t" + p1).getBytes(StandardCharsets.UTF_8));
        check(Kits.fix(c, ID, pack) == null, "an older version is never a fix");
        check(Kits.parse(manifest("0.1.10", row(ID, 1, kit) + "\tnothex\t" + p1), "0.1.10") == null, "a damaged digest makes the manifest unused");
        new File(d, Kits.FETCHED).delete();
        steps(c, d, new File(root, "pack-steps"));
        codeRows();

        // a kit file no manifest names: taken only without code, and with the app's own game.tsv and play files; only the tables may differ
        Context.baked = good.getBytes(StandardCharsets.UTF_8);
        java.util.function.Function<String, Map<String, byte[]>> apk = id -> {
            Map<String, byte[]> m2 = new java.util.HashMap<>();
            m2.put(Kits.KIT_GAMES + id + "/game.tsv", "name\tThe APK's\n".getBytes(StandardCharsets.UTF_8));
            m2.put("profiles/" + id + ".profile.bin", "PNRP".getBytes(StandardCharsets.UTF_8));
            return m2;
        };
        String head = "format\t1\ntitle_id\t" + ID + "\n";
        byte[] own = zip("kit.tsv", head, Kits.KIT_GAMES + ID + "/game.tsv", "name\tThe APK's\n", Kits.KIT_GAMES + ID + "/shader_map.tsv", "a new table\n",
                "profiles/" + ID + ".profile.bin", "PNRP");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", head, Kits.KIT_GAMES + ID + "/game.tsv", "name\tThe APK's\n",
                Kits.KIT_GAMES + ID + "/patches.py", "import os\n")), apk), "holds code"), "a kit file with code");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", head, Kits.KIT_GAMES + ID + "/game.tsv", "name\tThe APK's\n",
                Kits.KIT_GAMES + ID + "/__pycache__/patches.cpython-314.pyc", "x")), apk), "holds code"), "a kit file with compiled code");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", head, Kits.KIT_GAMES + ID + "/game.tsv", "name\tChanged\n")), apk),
                "game.tsv is not the app's own"), "a kit file that changes game.tsv");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", head, Kits.KIT_GAMES + ID + "/game.tsv", "name\tThe APK's\n",
                "profiles/" + ID + ".profile.bin", "PNRX")), apk), "profile.bin is not the app's own"), "a kit file that changes the play files");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", head, Kits.KIT_GAMES + ID + "/game.tsv", "name\tThe APK's\n",
                "profiles/" + ID + ".profile.bin", "PNRP", Kits.KIT_GAMES + OTHER + "/game.tsv", "x")), apk), "another game"), "a kit file with another game's files");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", "format\t1\ntitle_id\t0100FFFFFFFFF000\n")), apk), "no game"), "a game this version has not");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(bomb(head, Kits.KIT_GAMES + ID + "/shader_pairs.tsv", Kits.MAX_UNPACKED + 1)), apk), "unpacks to more than"),
                "a zip bomb in a table");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(bomb(head, "profiles/" + ID + ".seed", Kits.MAX_HELD + 1)), apk), "seed is too large"),
                "a zip bomb in a play file");
        Kits.Taken t = Kits.importFile(c, new ByteArrayInputStream(own), apk);
        check(t.titleId.equals(ID) && !t.checked && Kits.isUnchecked(c, ID) && Kits.uncheckedCount(c) == 1, "taken, not checked");
        check(Arrays.equals(Files.readAllBytes(Kits.kit(c, ID).toPath()), own), "builds of the game use it");
        Kits.keep(c, ID, pack);
        check(Kits.fix(c, ID, pack) == null && new String(Files.readAllBytes(Kits.kept(pack, Kits.RECORD).toPath()), StandardCharsets.UTF_8).contains("unchecked\t1"), "its record, no fix question");
        check(Kits.removeUnchecked(c) == 1 && !Kits.isUnchecked(c, ID) && Arrays.equals(Files.readAllBytes(Kits.kit(c, ID).toPath()), kit), "stopped: the release's kit again");
        check(Kits.FIX_BUILD.equals(Kits.fix(c, ID, pack)), "a pack built with it asks to rebuild with the release's kit");
        Kits.importFile(c, new ByteArrayInputStream(own), apk);
        check(Kits.importFile(c, new ByteArrayInputStream(kit)).checked && !Kits.isUnchecked(c, ID), "a checked kit file of the game ends the unchecked one");

        // patch tables (patches.tsv) are data a kit carries, but a kit file no manifest names must have the app's own: their rows are the bytes the rewriter
        // writes into the game's code. A remote APK knows them by SHA-256 (Kits.tablesKey, assets/kits/patches-sha256.tsv), as its tools.zip has none
        String tables = "format\t1\n# the release's cuts\n", tablesSha = sha(tables.getBytes(StandardCharsets.UTF_8));
        java.util.function.Function<String, Map<String, byte[]>> apkTables = id -> {
            Map<String, byte[]> m2 = apk.apply(id);
            m2.put(Kits.tablesKey(id), tablesSha.getBytes(StandardCharsets.UTF_8));
            return m2;
        };
        java.util.function.Function<String, byte[]> withTables = rows -> {
            try { return zip("kit.tsv", head, Kits.KIT_GAMES + ID + "/game.tsv", "name\tThe APK's\n", Kits.KIT_GAMES + ID + "/patches.tsv", rows, "profiles/" + ID + ".profile.bin", "PNRP"); }
            catch (IOException e) { throw new RuntimeException(e); }
        };
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(withTables.apply(tables)), apk), "patches.tsv is not the app's own"),
                "a kit file that adds patch tables the app's profile has not");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(withTables.apply("format\t1\n# other cuts\n")), apkTables), "patches.tsv is not the app's own"),
                "a kit file that changes the patch tables");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(own), apkTables), "lacks the app's patches.tsv"), "a kit file without the app's patch tables");
        check(!Kits.importFile(c, new ByteArrayInputStream(withTables.apply(tables)), apkTables).checked && Kits.isUnchecked(c, ID), "the app's own patch tables: taken, not checked");
        Map<String, byte[]> keyFiles = Kits.keyFiles(c, ID);
        check(keyFiles.size() == 2 && new String(keyFiles.get(Kits.TOOLS_GAMES + ID + "/patches.tsv"), StandardCharsets.UTF_8).equals(tables)
                && new String(keyFiles.get(Kits.TOOLS_GAMES + ID + "/game.tsv"), StandardCharsets.UTF_8).equals("name\tThe APK's\n"), "the key's files are the kit's on the phone (PackCheck)");
        check(Kits.removeUnchecked(c) == 1, "removed again");
        keyFiles = Kits.keyFiles(c, ID);
        check(keyFiles.size() == 1 && keyFiles.containsKey(Kits.TOOLS_GAMES + ID + "/game.tsv"), "a kit without patch tables: game.tsv alone, so the key hashes none: " + keyFiles.keySet());
        check(Kits.keyFiles(c, "0100FFFFFFFFF000") == null, "no kit on the phone: the key cannot be told");

        // placing a kit with patch tables: the kit's patches.tsv in the folder, never a copy the unpacked tools had, and none when the kit has none
        File tgame = new File(root, "trepo/" + Kits.TOOLS_GAMES + ID);
        tgame.mkdirs();
        Files.write(new File(tgame, "game.tsv").toPath(), "name\tThe APK's\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(tgame, "patches.py").toPath(), "# the APK's\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(tgame, "patches.tsv").toPath(), "format\t1\n# a stale copy\n".getBytes(StandardCharsets.UTF_8));
        byte[] tkit = withTables.apply(tables);
        Files.write(new File(Kits.dir(c), Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 8, tkit)).getBytes(StandardCharsets.UTF_8));
        check(Kits.importFile(c, new ByteArrayInputStream(tkit)).checked, "a kit with patch tables a manifest names");
        Kits.place(c, new File(root, "trepo"), ID);
        check(new String(Files.readAllBytes(new File(tgame, "patches.tsv").toPath()), StandardCharsets.UTF_8).equals(tables)
                && new String(Files.readAllBytes(new File(tgame, "patches.py").toPath()), StandardCharsets.UTF_8).equals("# the APK's\n"), "the kit's patch tables, the APK's code");
        Files.write(new File(Kits.dir(c), Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 9, kit)).getBytes(StandardCharsets.UTF_8));
        Kits.place(c, new File(root, "trepo"), ID);
        check(!new File(tgame, "patches.tsv").exists() && new File(tgame, "patches.py").isFile(), "a kit without patch tables leaves none");
        new File(Kits.dir(c), Kits.FETCHED).delete();

        // the build kit history (What's new): the fetched one before the APK's, a game's versions newest first, a damaged row left out, the pack's version
        String baked = "# build kit history\tformat 1\nversion\t" + ID + "\t-\t1.0.0\t2026-11-29\t0.1.10\nnote\t" + ID + "\t-\t1.0.0\tnew\tBuilds version 1.0.0.\tigawa6\n";
        String hist = baked + "version\t" + OTHER + "\t-\t1.0.0\t2026-11-29\t0.1.10\nnote\t" + OTHER + "\t-\t1.0.0\tnew\tBuilds version 1.0.0.\n"
                + "version\t" + ID + "\t-\t1.10.0\t2026-12-02\t0.1.10\tlater\nnote\t" + ID + "\t-\t1.10.0\tgame\tBuilds version 1.1.0 too.\tdavdxpx,igawa6\t624\tlater\n"
                + "note\t" + ID + "\t-\t1.10.0\tcolour\tA later kind.\nnote\t" + ID + "\t-\t1.10.0\tfixed\n"
                + "version\t" + ID + "\t-\t1.9.0\t2026-12-01\t0.1.10\nnote\t" + ID + "\t-\t1.9.0\tshaders\tNew shader list.\n"
                + "version\t" + ID + "\t-\t1.11.0\t2026-12-03\t0.1.10\nversion\t" + ID + "\t-\tx\t2026-11-30\t0.1.10\nlater\t" + ID + "\t-\t1.0.0\tx\ty\n";
        check(Kits.parseHistory("# something else\n") == null && Kits.parseHistory(null) == null, "not a history");
        check(Kits.history(c, ID).isEmpty(), "no history yet");
        Context.bakedHistory = baked.getBytes(StandardCharsets.UTF_8);
        check(Kits.history(c, ID).size() == 1 && Kits.history(c, ID).get(0).app.equals("0.1.10"), "the APK's history");
        Files.write(new File(Kits.dir(c), Kits.HISTORY).toPath(), hist.getBytes(StandardCharsets.UTF_8));
        java.util.List<KitNotes.Version> h = Kits.history(c, ID);
        check(h.size() == 3 && h.get(0).version.equals("1.10.0") && h.get(1).version.equals("1.9.0") && h.get(2).version.equals("1.0.0"), "the fetched history, newest first, a version without notes left out");
        check(h.get(0).notes.size() == 2 && h.get(0).notes.get(0).authors.equals(java.util.Arrays.asList("davdxpx", "igawa6")) && h.get(0).notes.get(1).kind.equals("colour"),
                "authors, a later column left out, a later kind kept, a cut row left out");
        check(Kits.history(c, OTHER).size() == 1 && Kits.history(c, OTHER).get(0).notes.get(0).authors.isEmpty(), "each game its own versions");
        // known issues: rows with no version, which an app before them leaves out of the versions
        check(Kits.known(c, ID).isEmpty(), "no known issue");
        Files.write(new File(Kits.dir(c), Kits.HISTORY).toPath(), ("# build kit history\tformat 1\nknown\t" + ID + "\t-\t-\tThe sky flickers at dusk.\tigawa6\t12\nknown\t" + OTHER + "\t-\t-\tOther.\n"
                + "known\t" + ID + "\t-\t1.0.0\tWith a version.\nknown\t" + ID + "\t-\t-\t\n" + hist.substring(hist.indexOf('\n') + 1)).getBytes(StandardCharsets.UTF_8));
        java.util.List<KitNotes.Note> k = Kits.known(c, ID);
        check(k.size() == 1 && k.get(0).text.equals("The sky flickers at dusk.") && k.get(0).authors.equals(java.util.Arrays.asList("igawa6")) && k.get(0).kind.equals(KitNotes.KNOWN),
                "a game's known issue, its authors; one with a version or without a text left out");
        check(Kits.history(c, ID).size() == 3, "the versions as before: known rows are no version's notes");
        check(KitNotes.by(java.util.Arrays.asList("a", "b", "c")).equals("By a, b and c") && KitNotes.by(java.util.Arrays.asList("a")).equals("By a") && KitNotes.by(new java.util.ArrayList<>()).isEmpty(), "who made it");
        check(KitNotes.compare("1.10.0", "1.9.9") > 0 && KitNotes.compare("1.0.0", "1.0.0") == 0 && KitNotes.compare("", "0.0.1") < 0 && KitNotes.compare(null, "1.0.0") < 0, "versions are numbers");
        // the game page's What's new line (h: 1.10.0, 1.9.0, 1.0.0): only while the build is older than the newest kit this app builds with
        check(KitNotes.news(h, "1.0.0", "1.10.0") == h.get(0), "built with an older kit: the newest version shows");
        check(KitNotes.news(h, "1.10.0", "1.10.0") == null, "rebuilt with the newest: no line");
        check(KitNotes.news(h, "", "1.10.0") == null && KitNotes.news(h, null, "1.10.0") == null, "not built, or a pack that keeps no version: no line");
        check(KitNotes.news(h, "1.0.0", "1.9.0") == h.get(1), "a newer kit for a later app is left out: the one a rebuild brings shows");
        check(KitNotes.news(h, "1.9.0", "1.9.0") == null && KitNotes.news(h, "1.0.0", "") == null && KitNotes.news(null, "1.0.0", "1.10.0") == null, "built with what this app has, no kit, no history: no line");
        Kits.keep(c, ID, pack);
        check(Kits.keptVersion(pack).equals(Kits.version(c, ID)) && Kits.keptVersion(new File(root, "nowhere")).isEmpty(), "the version the pack was built with");

        // a fix release's game index: its rows of the APK's games in place of the APK's (a new version), in the APK's order, no game added, this version's only
        String apkTable = ID + "\tSuper Mario Odyssey\t10\tabc\t1.0.0=main:aa\n" + OTHER + "\tBrilliant Diamond\t5\tdef\t1.0.0=main:bb";
        String idx = "# build kit index\tformat 1\tapp 0.1.10\n" + ID + "\tSuper Mario Odyssey\t10\tabc\t1.0.0=main:aa,1.3.0=main:cc\n"
                + "0100FFFFFFFFF000\tA game the APK has not\t1\tx\t1.0.0=main:dd\n" + OTHER + "\tbroken";
        String merged = Kits.overlay(apkTable, idx, "0.1.10");
        check(merged.split("\n").length == 2 && merged.split("\n")[0].endsWith("1.3.0=main:cc") && merged.split("\n")[1].equals(OTHER + "\tBrilliant Diamond\t5\tdef\t1.0.0=main:bb")
                && !merged.contains("0100FFFFFFFFF000"), "the fixed row in place, a broken row and a row that cannot say it has no code left out: " + merged);
        check(Kits.overlay(apkTable, idx.replace("app 0.1.10", "app 0.1.11"), "0.1.10").equals(apkTable), "another version's index changes nothing");
        check(Kits.overlay(apkTable, "not an index", "0.1.10").equals(apkTable), "not an index");
        check(Kits.overlay(apkTable, "# build kit index\tformat 1\tapp 0.1.10\n" + ID + "\tSuper Mario Odyssey\t10\tabc\t1.0.0=main:aa\textra", "0.1.10").equals(apkTable),
                "a row of another shape (a cut or longer row) keeps the APK's");

        // C4: an index row of a game the APK lacks adds it, after the APK's own games, when it has the APK rows' shape and its profile no code (Kits.addProblem)
        String full = wide(ID, "Super Mario Odyssey", "", "") + "\n" + wide(OTHER, "Brilliant Diamond", "", "handheld");
        String ihead = "# build kit index\tformat 1\tapp 0.1.10\n";
        check(Kits.overlay(full, ihead + full, "0.1.10").equals(full), "an index of the APK's own rows: the APK's table byte for byte");
        check(Kits.overlay(full, ihead + wide(OTHER, "Brilliant Diamond", "", "handheld") + "\n" + wide(ID, "Super Mario Odyssey", "", ""), "0.1.10").equals(full), "in the APK's order");
        check(Kits.overlay(full, ihead, "0.1.10").equals(full) && Kits.overlay(full, "", "0.1.10").equals(full), "an empty index, or none: the APK's table");
        String fixedRow = wide(ID, "Super Mario Odyssey (fixed)", "", "");
        check(Kits.overlay(full, ihead + fixedRow, "0.1.10").equals(fixedRow + "\n" + wide(OTHER, "Brilliant Diamond", "", "handheld")), "a fix of an APK game, as before");
        String data = wide("0100AAAAAAAAA000", "A data-only game", "", "handheld"), withCode = wide("0100BBBBBBBBB000", "A game with patches.py", "1", "");
        java.util.List<String> said = new java.util.ArrayList<>();
        String added = Kits.overlay(full, ihead + data + "\n" + fixedRow + "\n" + withCode + "\n" + "0100CCCCCCCCC000\tA cut row\t1\tx\t1.0.0=main:ee", "0.1.10", (id, why) -> said.add(id + ": " + why));
        check(added.equals(fixedRow + "\n" + wide(OTHER, "Brilliant Diamond", "", "handheld") + "\n" + data), "a data-only game added after the APK's, the fix in place: " + added);
        check(said.size() == 2 && said.get(0).contains("0100BBBBBBBBB000") && said.get(0).contains("patches.py") && said.get(1).contains("0100CCCCCCCCC000") && said.get(1).contains("columns"),
                "a game with code and a row of another shape are not added, each with its reason: " + said);
        check(Kits.overlay(full, ihead.replace("app 0.1.10", "app 0.1.11") + data, "0.1.10").equals(full) && Kits.overlay(full, "# build kits\tformat 1\tapp 0.1.10\n" + data, "0.1.10").equals(full),
                "another app version's index, or a file that is not an index, adds nothing");
        check(Kits.addProblem(data, 56) == null && Kits.addProblem(withCode, 56).contains("patches.py") && Kits.addProblem(data + "\textra", 56).contains("columns")
                && Kits.addProblem(data, 57).contains("columns"), "the rule: the APK rows' shape, and no code");
        // index(): the index in the cache (Kits.refresh keeps a signed one), read once a process; the games it does not add say why (Profile.missing)
        Kits.attach(c);
        File indexFile = new File(Kits.dir(c), Kits.INDEX);
        check(Kits.index(full).equals(full), "no index in the cache: the APK's table");
        Files.write(indexFile.toPath(), (ihead + data + "\n" + withCode + "\n").getBytes(StandardCharsets.UTF_8));
        check(Kits.index(full).equals(full + "\n" + data) && Kits.notAdded("0100BBBBBBBBB000").contains("patches.py") && Kits.notAdded("0100AAAAAAAAA000") == null
                && Kits.notAdded(ID) == null, "the cached index adds the data-only game, and says why not the other: " + Kits.notAdded("0100BBBBBBBBB000"));
        indexFile.delete();
        // the signature check of the index is as it was: a fetched file counts only when the releases' key signed it (Kits.signed; no key in this APK: never)
        check(!Kits.signed(data.getBytes(StandardCharsets.UTF_8), new byte[8], "") && !Kits.signed(data.getBytes(StandardCharsets.UTF_8), null, "a2V5"), "an index without the releases' signature is not taken");

        // two writers of the same file never share a part file, a replace leaves no part behind, and a cut kit in the cache does not pass its check
        File part1 = Kits.partOf(Kits.dir(c), "x"), part2 = Kits.partOf(Kits.dir(c), "x");
        check(!part1.equals(part2) && part1.isFile() && part2.isFile(), "each writer its own part file");
        part1.delete(); part2.delete();
        File target = new File(Kits.dir(c), "replaced.tsv");
        Kits.replace(target, "one".getBytes(StandardCharsets.UTF_8));
        Kits.replace(target, "two".getBytes(StandardCharsets.UTF_8));
        String[] left = Kits.dir(c).list((dd, n) -> n.endsWith(".part"));
        check(new String(Files.readAllBytes(target.toPath()), StandardCharsets.UTF_8).equals("two") && left != null && left.length == 0, "replaced, no part file left");
        File whole = Kits.kit(c, ID);
        check(Kits.matches(whole, sha(Files.readAllBytes(whole.toPath()))), "a whole kit passes");
        File cut = new File(root, "cut.zip");
        Files.write(cut.toPath(), Arrays.copyOf(Files.readAllBytes(whole.toPath()), (int) whole.length() - 10));
        check(!Kits.matches(cut, sha(Files.readAllBytes(whole.toPath()))) && !Kits.matches(new File(root, "none.zip"), "0"), "a cut kit or no file does not");

        // the kit a build took is pinned: a newer manifest meanwhile changes nothing for that build (the packer, the readers, the pack's record) or the cache
        Context.baked = good.getBytes(StandardCharsets.UTF_8);
        new File(Kits.dir(c), Kits.FETCHED).delete();
        Kits.pin(c, Kits.manifest(c).get(ID));
        Files.write(new File(Kits.dir(c), Kits.FETCHED).toPath(), manifest("0.1.10", row(ID, 7, fixed)).getBytes(StandardCharsets.UTF_8));
        check(Kits.manifest(c).get(ID).version.equals("1.7.0") && Arrays.equals(Files.readAllBytes(Kits.kit(c, ID).toPath()), kit), "the pinned kit, not the newer manifest's");
        File pinPack = new File(root, "pinpack");
        pinPack.mkdirs();
        Kits.keep(c, ID, pinPack);
        check(Kits.keptVersion(pinPack).equals("1.1.0"), "the pack records the kit the build took");
        Kits.prune(c);
        check(Kits.kit(c, ID) != null && Kits.cached(c, Kits.pinned(c, ID)).isFile(), "the pinned kit survives pruning");
        File oldPin = new File(Kits.dir(c), "pin-" + OTHER + ".tsv");
        Files.write(oldPin.toPath(), manifest("0.1.9", row(OTHER, 1, other)).getBytes(StandardCharsets.UTF_8));
        check(Kits.pinned(c, OTHER) == null, "another app version's pin counts for nothing");
        Kits.prune(c);
        check(!oldPin.exists(), "and goes at the next prune");
        new File(Kits.dir(c), Kits.FETCHED).delete();
        new File(Kits.dir(c), "pin-" + ID + ".tsv").delete();

        // after an app update: kits no manifest of this version names go, this version's stay
        File stray = new File(Kits.dir(c), "f".repeat(64) + ".zip");
        Files.write(stray.toPath(), fixed);
        check(Kits.prune(c) >= 1 && !stray.exists() && Kits.kit(c, ID) != null, "an earlier version's kit goes, this one's stays");

        // more bytes than the manifest's size are an error, not a kit
        check(refused(() -> Kits.copy(new ByteArrayInputStream(new byte[100]), new ByteArrayOutputStream(), 99, null), "more bytes"), "the size limit");

        // Settings' Build kits dialog reads a run's Tally: the wanted kits on the phone and their bytes, the kit downloading now, each change told
        int[] told = {0};
        Kits.Tally run = new Kits.Tally() { @Override protected void changed() { told[0]++; } };
        check(run.permille() == 0 && run.end == null, "nothing planned yet");
        run.plan(new long[] {1, 3, 1000, 4000});
        check(run.have == 1 && run.of == 3 && run.bytes() == 1000 && run.permille() == 250 && told[0] == 1, "the plan: 1 of 3 kits, their bytes");
        run.now = ID;
        run.at(500, 2000);
        check(run.bytes() == 1500 && run.permille() == 375 && told[0] == 2, "a kit downloading counts its bytes so far");
        run.got(2000);
        check(run.have == 2 && run.bytes() == 3000 && run.part == 0 && run.now == null && told[0] == 3, "a kit that came");
        run.now = OTHER;
        run.at(300, 1000);
        run.missed();
        check(run.failed == 1 && run.have == 2 && run.bytes() == 3000 && run.now == null, "a kit that failed counts no bytes");
        run.end(Kits.Tally.End.FAILED);
        check(run.end == Kits.Tally.End.FAILED && run.permille() == 750 && told[0] == 6, "the end, told");
        // Cancel stops the copy at once (download() then deletes its part file); a build's progress never stops one
        Kits.Tally stopped = new Kits.Tally();
        stopped.stop = true;
        check(refused(() -> Kits.copy(new ByteArrayInputStream(kit), new ByteArrayOutputStream(), kit.length, stopped), "stopped"), "a stopped copy ends");
        Kits.Progress build = (n, all) -> {};
        check(Kits.copy(new ByteArrayInputStream(kit), new ByteArrayOutputStream(), kit.length, build).equals(sha(kit)), "a build's copy goes to its end");

        // D4 (iii): unsigned build kits, accepted by the player. Off by default, and while it is off nothing changes: the byte for byte rule refuses a kit
        // file that changes game.tsv as before, an unsigned kit on the phone is not used, and the game table is the one without it
        String fullTable = wide(ID, "Super Mario Odyssey", "", "") + "\n" + wide(OTHER, "Brilliant Diamond", "", "handheld");
        String addId = "0100AAAAAAAAA000", addRow = wide(addId, "A data-only game", "", "handheld");
        Context.baked = good.getBytes(StandardCharsets.UTF_8);
        new File(Kits.dir(c), Kits.FETCHED).delete();
        new File(Kits.dir(c), Kits.INDEX).delete();
        Kits.removeUnchecked(c);
        File signedKit = Kits.kit(c, ID);
        check(signedKit != null && !Kits.unsignedAllowed(c) && Kits.unsignedGames(c).isEmpty(), "off by default, the release's kit in use");
        // Home's covers are kept while their signature is the same (Library.signature): Kits.unsignedState is in it, so each change below draws them again
        java.util.Set<String> states = new java.util.HashSet<>();
        check(states.add(Kits.unsignedState(c)), "the covers' state while off: " + Kits.unsignedState(c));
        String uhead = "format\t1\ntitle_id\t" + ID + "\nversion\t2.0.0-test\nsource\tmade for a test\n";
        // the APK's own patch tables of the game (assets/kits/patches-sha256.tsv): every path below reads them from there
        Context.bakedTables = ("# patch tables\tformat 1\n" + ID + "\t" + tablesSha + "\n").getBytes(StandardCharsets.UTF_8);
        byte[] changedGame = zip("kit.tsv", uhead, Kits.KIT_GAMES + ID + "/game.tsv", "title_id\t" + ID + "\nname\tChanged by a player\n",
                Kits.KIT_GAMES + ID + "/patches.tsv", tables, "profiles/" + ID + ".profile.bin", "PNRQ");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(changedGame), apkTables, fullTable), "is not the app's own"),
                "switch off: a kit file that changes game.tsv is refused, as before");
        check(Kits.dir(c).list((dd, nn) -> nn.startsWith(Kits.PENDING) || nn.matches("unsigned-[0-9A-F]{16}\\.zip")).length == 0, "and nothing is kept of it");
        Files.write(Kits.unsigned(c, ID).toPath(), changedGame);
        check(Kits.kit(c, ID).equals(signedKit) && !Kits.isUnsigned(c, ID) && Kits.mark(c, ID, null) == null, "switch off: an unsigned kit on the phone of a known game is not used, no mark");
        StringBuilder flog = new StringBuilder();
        check(Kits.fetch(c, ID, "Game", null, l -> flog.append(l).append('\n')).equals(signedKit) && flog.toString().contains("Allow unsigned build kits is off"), "a build takes the signed kit and says why: " + flog);
        new File(Kits.dir(c), "pin-" + ID + ".tsv").delete();
        Kits.unsigned(c, ID).delete();

        // on: a kit file no manifest names goes through the unsigned checks, then the player's yes; data only still
        check(Kits.allowUnsigned(c, true) && Kits.unsignedAllowed(c), "turned on (Settings)");
        check(states.add(Kits.unsignedState(c)), "the switch changes the covers' state: " + Kits.unsignedState(c));
        java.util.function.BiFunction<String, String[], byte[]> ukit = (kitTsv, rest) -> {
            String[] all = new String[rest.length + 2];
            all[0] = "kit.tsv"; all[1] = kitTsv;
            System.arraycopy(rest, 0, all, 2, rest.length);
            try { return zip(all); } catch (IOException e) { throw new RuntimeException(e); }
        };
        String g = Kits.KIT_GAMES + ID + "/";
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\n", g + "patches.py", "import os\n"})), apk, fullTable),
                "holds code"), "patches.py is refused, with why");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\n", g + "tool.pyc", "x"})), apk, fullTable),
                "holds code"), "compiled code too");
        // patch tables (patches.tsv) only as the app has them, the rule of a kit file not checked: their rows are written into the game's code, and the
        // player's yes is for data only
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\n", g + "patches.tsv", "format\t1\n# the player's cuts\n"})), apk, fullTable),
                "patches.tsv is not the app's own"), "an unsigned kit that changes the patch tables is refused, with why");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\n"})), apk, fullTable),
                "lacks the app's patches.tsv"), "an unsigned kit without the app's patch tables is refused");
        // the files a patches.tsv's rows name below the profile folder (a variant's rows, a frame step's moved code: variant_rows, variant_pin,
        // step_reloc_block) are data: an unsigned kit may carry them, in a folder of the game's too, and the player is asked as for any other. The rows pin
        // each file's SHA-256, so with the app's own patches.tsv the packer's reader takes only the app's own files (nso_match.read_patch_table)
        byte[] withData = ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\n", g + "patches.tsv", tables, g + "frame_step_helpers.tsv", "# moved code\n",
                g + "speedfix60/main.tsv", "# rows\n", g + "speedfix60/romfs.tsv", "# rows\n"});
        Kits.Taken dataKit = Kits.importFile(c, new ByteArrayInputStream(withData), apk, fullTable);
        check(dataKit.ask != null && dataKit.ask.titleId.equals(ID) && !dataKit.unsigned && Kits.pending(c, sha(withData)).isFile(), "an unsigned kit with the tables' data files is asked about");
        Kits.declineUnsigned(c, sha(withData));
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\n", g + "speedfix60/rows.pyc", "x"})), apk, fullTable),
                "holds code"), "compiled code in a folder of the game's too");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\nNot A Key\tx\n"})), apk, fullTable),
                "not a key"), "a malformed game.tsv row is refused");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "title_id\t" + OTHER + "\n"})), apk, fullTable),
                "another game"), "a game.tsv of another game is refused");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "patches.tsv", "format\t1\n"})), apk, fullTable),
                "no game.tsv"), "a kit without its game.tsv is refused");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\n", Kits.KIT_GAMES + OTHER + "/game.tsv", "x"})), apk, fullTable),
                "not its game's"), "a file of another game is refused");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\n", "profiles/" + ID + ".so", "x"})), apk, fullTable),
                "not its game's"), "a play file the host has no name for is refused");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(ukit.apply(uhead, new String[] {g + "game.tsv", "name\tX\n", g + "../../../x.tsv", "x"})), apk, fullTable),
                "outside its folder"), "a path out of the folder is refused");
        java.io.ByteArrayOutputStream nb = new java.io.ByteArrayOutputStream();
        try (java.util.zip.ZipOutputStream z = new java.util.zip.ZipOutputStream(nb)) {
            z.putNextEntry(new ZipEntry("kit.tsv")); z.write(uhead.getBytes(StandardCharsets.UTF_8));
            z.putNextEntry(new ZipEntry(g + "game.tsv")); z.write("name\tX\n".getBytes(StandardCharsets.UTF_8));
            z.putNextEntry(new ZipEntry(g + "patches.tsv")); z.write(new byte[] {'f', (byte) 0xC3, (byte) 0x28, '\n'});
        }
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(nb.toByteArray()), apk, fullTable), "patches.tsv is not UTF-8"), "a patches.tsv that is not UTF-8 is refused");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(bomb(uhead, g + "shader_pairs.tsv", Kits.MAX_UNPACKED + 1)), apk, fullTable), "too large"), "a zip bomb");
        check(Kits.dir(c).list((dd, nn) -> nn.startsWith(Kits.PENDING) || nn.matches("unsigned-[0-9A-F]{16}\\.zip") || nn.startsWith("part-")).length == 0, "a refused kit leaves nothing behind: " + Arrays.toString(Kits.dir(c).list()));

        // a known game's changed game.tsv, with the app's own patches.tsv: asked first, used only after the yes to this exact file
        Kits.Taken asked = Kits.importFile(c, new ByteArrayInputStream(changedGame), apk, fullTable);
        check(asked.ask != null && !asked.unsigned && !asked.checked && asked.ask.titleId.equals(ID) && !asked.ask.adds && asked.ask.name.equals("Changed by a player")
                && asked.ask.version.equals("2.0.0-test") && asked.ask.source.equals("made for a test") && asked.ask.sha256.equals(sha(changedGame)), "the question: the kit and the game");
        check(Kits.kit(c, ID).equals(signedKit) && !Kits.isUnsigned(c, ID) && Kits.pending(c, sha(changedGame)).isFile(), "not used before the yes");
        Kits.declineUnsigned(c, sha(changedGame));
        check(!Kits.pending(c, sha(changedGame)).exists() && Kits.kit(c, ID).equals(signedKit) && Kits.unsignedGames(c).isEmpty(), "no: nothing kept, nothing changed");
        check(Kits.importFile(c, new ByteArrayInputStream(changedGame), apk, fullTable).ask != null, "a no is not remembered: asked again");
        check(refused(() -> Kits.acceptUnsigned(c, "0".repeat(64), fullTable), "no longer here"), "a yes to a file that is not kept");
        Kits.Taken yes = Kits.acceptUnsigned(c, sha(changedGame), fullTable);
        check(yes.unsigned && yes.titleId.equals(ID) && Kits.isUnsigned(c, ID) && Arrays.equals(Files.readAllBytes(Kits.kit(c, ID).toPath()), changedGame), "yes: builds of the game use it");
        check(Kits.builtWith(c, ID).contains("unsigned") && Kits.mark(c, ID, null).equals(Kits.MARK) && Kits.unsignedGames(c).equals(Arrays.asList(ID)), "its card and the build card say so");
        check(states.add(Kits.unsignedState(c)), "the yes changes the covers' state, so the cover says Unsigned kit at once: " + Kits.unsignedState(c));
        Map<String, byte[]> ukeys = Kits.keyFiles(c, ID);
        check(new String(ukeys.get(Kits.TOOLS_GAMES + ID + "/patches.tsv"), StandardCharsets.UTF_8).equals(tables), "the pack's key reads the unsigned kit's patches.tsv, the app's own (PackCheck)");
        StringBuilder ulog = new StringBuilder();
        check(Kits.fetch(c, ID, "Game", null, l -> ulog.append(l).append('\n')).equals(Kits.unsigned(c, ID)) && ulog.toString().contains(Kits.UNSIGNED_LOG)
                && ulog.toString().contains(sha(changedGame)) && ulog.toString().contains("2.0.0-test"), "the build log's mark: " + ulog);
        // a kit said yes to under older rules (another patches.tsv) is checked again before a build: not used, nothing deleted, the card says why
        byte[] olderRules = zip("kit.tsv", uhead, g + "game.tsv", "title_id\t" + ID + "\nname\tChanged by a player\n", g + "patches.tsv", "format\t1\n# the player's cuts\n");
        Files.write(Kits.unsigned(c, ID).toPath(), olderRules);
        StringBuilder olog = new StringBuilder();
        check(refused(() -> Kits.fetch(c, ID, "Game", null, l -> olog.append(l).append('\n')), "cannot be used any more: its patches.tsv is not the app's own")
                && olog.toString().contains("the unsigned kit of this game is not used") && Kits.unsigned(c, ID).isFile(), "a build refuses it and says why: " + olog);
        Files.write(Kits.unsigned(c, ID).toPath(), changedGame);
        check(Kits.importFile(c, new ByteArrayInputStream(changedGame), apk, fullTable).unsigned, "the same file again: the yes is remembered by its SHA-256, not asked");
        byte[] changedAgain = zip("kit.tsv", uhead, g + "game.tsv", "title_id\t" + ID + "\nname\tChanged once more\n", g + "patches.tsv", tables);
        check(Kits.importFile(c, new ByteArrayInputStream(changedAgain), apk, fullTable).ask != null, "another file: asked again, the yes is not global");
        Kits.declineUnsigned(c, sha(changedAgain));
        check(Arrays.equals(Files.readAllBytes(Kits.kit(c, ID).toPath()), changedGame), "declining another file keeps the one in use");
        // placing it: its tables over the folder, the APK's code kept, never a .py of the kit
        File ugame = new File(root, "urepo/" + Kits.TOOLS_GAMES + ID);
        ugame.mkdirs();
        Files.write(new File(ugame, "patches.py").toPath(), "# the APK's\n".getBytes(StandardCharsets.UTF_8));
        Kits.place(c, new File(root, "urepo"), ID);
        check(new String(Files.readAllBytes(new File(ugame, "game.tsv").toPath()), StandardCharsets.UTF_8).contains("Changed by a player")
                && new String(Files.readAllBytes(new File(ugame, "patches.py").toPath()), StandardCharsets.UTF_8).equals("# the APK's\n"), "placed: the kit's tables, the APK's code");
        File upack = new File(root, "upack");
        upack.mkdirs();
        Kits.keep(c, ID, upack);
        String rec = new String(Files.readAllBytes(Kits.kept(upack, Kits.RECORD).toPath()), StandardCharsets.UTF_8);
        check(rec.contains("unsigned\t1") && rec.contains(sha(changedGame)) && Kits.builtUnsigned(upack) && Kits.fix(c, ID, upack) == null, "the pack's record says unsigned, no fix question meanwhile");
        check(Kits.mark(c, ID, upack).equals(Kits.MARK) && Kits.runNote(c, ID, upack).contains("UNSIGNED") && Kits.shareLine(c, ID, upack).contains("UNSIGNED")
                && Kits.shareLine(c, ID, upack).contains("Allow unsigned build kits on"), "the mark on the card and page, the game's log and a shared build log");
        check(Kits.runNote(c, ID, new File(root, "nowhere")) == null && Kits.shareLine(c, OTHER, null).contains("signed kits"), "a game without one: no run line, its shared log says signed");

        // adding a game the app does not list: only with the kit's own index row of the APK rows' shape and no code (the signed index's rule, Kits.addProblem)
        String ahead = "format\t1\ntitle_id\t" + addId + "\n", ag = Kits.KIT_GAMES + addId + "/";
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", ahead, ag + "game.tsv", "name\tA data-only game\n")), apk, fullTable), "no index row"),
                "a new game without an index row");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", ahead + "index\t" + wide(addId, "A game with code", "1", ""), ag + "game.tsv", "name\tA\n")), apk, fullTable),
                "patches.py"), "a new game whose row says it has code");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", ahead + "index\t" + addRow + "\textra", ag + "game.tsv", "name\tA\n")), apk, fullTable),
                "columns"), "a new game's row of another shape");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", ahead + "index\t" + wide(OTHER, "B", "", ""), ag + "game.tsv", "name\tA\n")), apk, fullTable),
                "another game"), "an index row of another game");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(zip("kit.tsv", ahead + "index\t" + addRow + "\n", ag + "game.tsv", "name\tA\n", ag + "patches.tsv", tables)), apk, fullTable),
                "patches.tsv is not the app's own"), "a new game brings no patch tables: the app has none of its own for it");
        // nor rows the host writes into the game's code: the same rule (Kits.unsignedRowProblem), each column, and an option with code words
        for (int w = 0; w < Kits.WRITES_COLUMNS.length; w++) {
            String[] cols = addRow.split("\t", -1);
            cols[Kits.WRITES_COLUMNS[w]] = "00112233445566778899aabbccddeeff,m0x10,00000000,11111111";
            byte[] wk = zip("kit.tsv", ahead + "index\t" + String.join("\t", cols) + "\n", ag + "game.tsv", "name\tA\n");
            check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(wk), apk, fullTable), "has " + Kits.WRITES_KEYS[w] + " rows, which write into the game's code"),
                    "a new game's row with " + Kits.WRITES_KEYS[w] + " rows is refused");
        }
        java.util.function.Function<String, byte[]> withOptions = opts -> {
            String[] cols = addRow.split("\t", -1);
            cols[Kits.OPTIONS_COLUMN] = opts;
            try { return zip("kit.tsv", ahead + "index\t" + String.join("\t", cols) + "\n", ag + "game.tsv", "name\tA\n"); } catch (IOException e) { throw new RuntimeException(e); }
        };
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(withOptions.apply("DM_A|A|Plain|restart||||;DM_B|B|Patched|restart|||00112233445566778899aabbccddeeff,m0x10,00000000,11111111")),
                apk, fullTable), "an option with code words (option_patch DM_B)"), "a new game's option with code words is refused, by its name");
        byte[] plain = withOptions.apply("DM_A|A|Plain|restart|||");
        Kits.Taken plainAsk = Kits.importFile(c, new ByteArrayInputStream(plain), apk, fullTable);
        check(plainAsk.ask != null && plainAsk.ask.adds, "a new game's options without code words: asked as before");
        Kits.declineUnsigned(c, sha(plain));
        byte[] adder = zip("kit.tsv", ahead + "index\t" + addRow + "\n", ag + "game.tsv", "title_id\t" + addId + "\n", ag + "shader_pairs.tsv", "00\t01\n", "profiles/" + addId + ".profile.bin", "PNRP");
        Kits.Taken addAsk = Kits.importFile(c, new ByteArrayInputStream(adder), apk, fullTable);
        check(addAsk.ask != null && addAsk.ask.adds && addAsk.ask.name.equals("A data-only game") && addAsk.ask.version.isEmpty(), "the question says it adds the game, named by its row");
        check(Kits.index(fullTable).equals(fullTable), "not listed before the yes");
        Kits.acceptUnsigned(c, sha(adder), fullTable);
        check(Kits.index(fullTable).equals(fullTable + "\n" + addRow) && Kits.index(fullTable, false).equals(fullTable) && Kits.notAdded(addId) == null, "yes: the kit's row adds the game, after the APK's");
        check(Kits.kit(c, addId).equals(Kits.unsigned(c, addId)) && Kits.mark(c, addId, null).equals(Kits.MARK), "its kit, its mark");
        File apack = new File(root, "apack");
        apack.mkdirs();
        Kits.keep(c, addId, apack);
        check(Kits.builtUnsigned(apack) && Kits.playFiles(Kits.kit(c, addId), addId).containsKey(Kits.PROFILE) && Kits.kept(apack, Kits.PROFILE) != null, "a game with no manifest row keeps its play files");

        // a checked kit file of a known game ends the unsigned one in use; the signed path is as it was
        Kits.Taken signedAgain = Kits.importFile(c, new ByteArrayInputStream(kit), apk, fullTable);
        check(signedAgain.checked && !Kits.isUnsigned(c, ID) && Kits.kit(c, ID).equals(signedKit), "a checked kit of the game: the release's kit again");
        Kits.importFile(c, new ByteArrayInputStream(changedGame), apk, fullTable);   // remembered: used at once
        check(Kits.isUnsigned(c, ID), "the remembered unsigned kit again");

        // off again: nothing is deleted; the known game builds with its signed kit, its pack shows it needs one; the added game is not listed, and says why
        String onState = Kits.unsignedState(c);
        check(!Kits.allowUnsigned(c, false), "turned off");
        check(!Kits.unsignedState(c).equals(onState) && states.add(Kits.unsignedState(c)), "off changes the covers' state: " + Kits.unsignedState(c));
        check(Kits.unsigned(c, ID).isFile() && Kits.unsigned(c, addId).isFile() && Kits.unsignedGames(c).size() == 2, "nothing deleted");
        check(Kits.kit(c, ID).equals(signedKit) && !Kits.isUnsigned(c, ID) && Kits.builtWith(c, ID).isEmpty(), "the known game builds with its signed kit");
        check(Kits.mark(c, ID, upack).equals(Kits.MARK_OFF) && Kits.mark(c, ID, null) == null && Kits.FIX_BUILD.equals(Kits.fix(c, ID, upack)), "its unsigned pack needs a signed kit (rebuild)");
        check(Kits.index(fullTable).equals(fullTable) && Kits.notAdded(addId).contains("Allow unsigned build kits is off") && Kits.mark(c, addId, apack).equals(Kits.MARK_OFF),
                "the added game is not listed, and says why: " + Kits.notAdded(addId));
        check(Kits.runNote(c, ID, upack).contains("off now") && Kits.shareLine(c, ID, upack).contains("Allow unsigned build kits off"), "its logs say the switch is off");
        check(refused(() -> Kits.importFile(c, new ByteArrayInputStream(changedAgain), apk, fullTable), "is not the app's own"), "off: the byte for byte rule again, even for a kit said yes to");
        String offState = Kits.unsignedState(c);
        check(Kits.removeUnsigned(c) == 2 && Kits.unsignedGames(c).isEmpty(), "Remove unsigned kits: the player's own tap");
        check(!Kits.unsignedState(c).equals(offState), "and the covers' state changes with it");
        check(Kits.mark(c, ID, upack).equals(Kits.MARK_OFF), "a removed kit leaves its pack needing a signed kit: the cover reads the pack upstream's entry names");
        Context.bakedTables = null;
        System.out.println("ok");
    }
}
// PEANUTS end
