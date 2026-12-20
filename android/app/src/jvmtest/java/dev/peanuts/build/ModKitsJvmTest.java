// PEANUTS begin: a Peanuts file as a whole (mod kits), so every hunk of it is marked.
// ModKits on the JVM (peanuts/tests/test_mod_kits.py, with stand-ins for Context and BuildConfig): args[0] holds the kits and the list modkits.py made of this tree
// (the APK's assets). The list (well formed or not used at all), a kit's bytes and what it may hold, the newest version an app can run, the list of the releases
// beside the APK's, a signature, a kit file by hand
package dev.peanuts.build;

import android.content.Context;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.Signature;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import dev.peanuts.mods.ModPort;

public final class ModKitsJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    static final String ID = "0100152000022000", PORT = "ctgpdx", ENTRY = Kits.KIT_GAMES + ID + "/mod_ports/" + PORT + ".tsv";
    static final String RECIPE = "name\tPack\nmatch\tromfs/Course\n";
    static final List<String> LOG = new ArrayList<>();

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

    static String tsv(String version, int needs, String recipe) {
        return "format\t1\nkind\tmod\ntitle_id\t" + ID + "\nport\t" + PORT + "\nversion\t" + version + "\nneeds\t" + needs + "\nfile\t" + ENTRY + "\t" + ModKits.sha(recipe.getBytes(StandardCharsets.UTF_8)) + "\n";
    }

    static byte[] kit(String version, int needs, String recipe) throws IOException { return zip("kit.tsv", tsv(version, needs, recipe), ENTRY, recipe); }

    static String row(String version, int needs, byte[] zip) {
        String s = ModKits.sha(zip);
        return "kit\t" + ID + "\t" + PORT + "\t" + version + "\t2026-12-24\t" + needs + "\tmodkit-" + ID + "-" + PORT + "-" + s.substring(0, 12) + ".zip\t" + zip.length + "\t" + s + "\n";
    }

    static ModKits.Kit of(String version, int needs, byte[] zip) { return ModKits.parse(ModKits.HEAD + "\n" + row(version, needs, zip)).kits.get(0); }

    static String wrong(byte[] zip, ModKits.Kit k) {
        try { ModKits.recipe(zip, k); } catch (IOException e) { return e.getMessage(); }
        throw new AssertionError("taken: " + k);
    }

    public static void main(String[] a) throws Exception {
        File assets = new File(a[0]), files = new File(a[1]);
        Context c = new Context();
        c.files = files;
        c.assets = assets;
        Kits.Log log = LOG::add;

        // this tree's own kits: every port of the list is here, its recipe reads and is of a level this app has
        String list = new String(Files.readAllBytes(new File(assets, "kits/mods/modkits.tsv").toPath()), StandardCharsets.UTF_8);
        ModKits.Book own = ModKits.parse(list);
        check(own != null && own.kits.size() == 1 && own.kits.get(0).port.equals(PORT) && own.kits.get(0).runs(), "this tree's list");
        ModKits.Kit base = own.kits.get(0);
        String first = base.version;   // the tree's own newest
        check(ModKits.here(c, base) && ModKits.needsApp(c, ID, PORT) == null, "CTGP Deluxe is here");
        ModPort port = ModKits.here(c, ID, PORT, log);
        check(port.name.equals("CTGP Deluxe") && port.version.equals(first) && port.sha256.equals(base.sha256) && port.id().equals(PORT), "its port");
        check(ModKits.here(c, "0100000000010000", PORT, log) == null && ModKits.mods(c, "0100000000010000").isEmpty() && LOG.isEmpty(), "a game without ports");

        // the mod is known by its list, before any kit is here: in a zip wherever its root is, and in a folder by its files
        String nro = "romfs/skyline/plugins/CTGPDX.nro", model = "romfs/Course/CT_00/course_model.szs", music = "romfs/Audio/Resource/Stream/pBGM_CT_00_N.bfstm", top = "atmosphere/contents/" + ID + "/";
        List<String> names = java.util.Arrays.asList("readme.txt", top + nro, top + model, top + music);
        check(ModKits.of(c, ID.toLowerCase(), names).name.equals("CTGP Deluxe") && ModKits.of(c, ID, names.subList(0, 3)) == null && ModKits.of(c, "0100000000010000", names) == null, "a zip");
        check(ModKits.of(c, ID, java.util.Arrays.asList(nro, model, music)) != null && ModKits.of(c, ID, java.util.Arrays.asList("x" + nro, model, music)) == null, "a zip with the mod at its top");
        File root = new File(files, "rawmod");
        for (String f : new String[] {nro, model}) { new File(root, f).getParentFile().mkdirs(); Files.write(new File(root, f).toPath(), new byte[0]); }
        check(ModKits.of(c, ID, root) == null, "not all of its files");
        new File(root, music).getParentFile().mkdirs();
        Files.write(new File(root, music).toPath(), new byte[0]);
        check(ModKits.of(c, ID, root).port.equals(PORT), "a folder");
        List<KitNotes.Note> notes = ModKits.notes(c, ID, PORT);
        check(notes.get(0).kind.equals(KitNotes.ABOUT) && notes.stream().anyMatch(x -> x.kind.equals(KitNotes.NEW)) && notes.stream().anyMatch(x -> x.kind.equals(KitNotes.NOT)), "its notes");

        // a list is well formed or not used at all
        byte[] z = kit("1.1.0", 1, RECIPE);
        String good = ModKits.HEAD + "\n" + row("1.1.0", 1, z) + "note\t" + ID + "\t" + PORT + "\t1.1.0\tnew\tBetter.\n";
        check(ModKits.parse(good).kits.size() == 1 && ModKits.parse(good).notes.size() == 1, "a list");
        ModKits.Book laterApp = ModKits.parse(good + "note\t" + ID + "\t" + PORT + "\t1.1.0\tgame\tRuns on 4.0.2.\tdavdxpx\t1256\n");
        check(laterApp.notes.size() == 2 && laterApp.notes.get(1).kind.equals("game") && laterApp.notes.get(1).text.equals("Runs on 4.0.2.") && laterApp.notes.get(1).authors.get(0).equals("davdxpx"), "a note's authors, and columns of a later app");
        check(ModKits.parse(good + "note\t" + ID + "\t" + PORT + "\t1.1.0\tnew\n") == null && ModKits.parse(good + "kit\t" + ID + "\t" + PORT + "\t1.2.0\n") == null, "a malformed row of a known kind");
        ModKits.Book older = ModKits.parse(ModKits.HEAD + "\n" + row("1.1.0", 1, z)), newer = ModKits.parse(ModKits.HEAD + "\n" + row("1.1.0", 1, z) + row("1.2.0", 1, kit("1.2.0", 1, RECIPE)));
        check(ModKits.covers(newer, older) && !ModKits.covers(older, newer) && ModKits.covers(older, null), "an older list, however well signed, does not take a newer one's place");
        check(ModKits.parse(good + "colour\t" + ID + "\t" + PORT + "\tblue\n").kits.size() == 1, "a later app's row is passed over: one list serves all app versions");
        String known = good + "mod\t" + ID + "\t" + PORT + "\tPack\nmatch\t" + ID + "\t" + PORT + "\tromfs/Course\n";
        check(ModKits.parse(known).mods.get(0).name.equals("Pack") && ModKits.parse(known).mods.get(0).in(java.util.Arrays.asList("x/romfs/Course/a.bin")), "a list's mod");
        for (String bad : new String[] {known.replace("mod\t" + ID + "\t" + PORT + "\tPack\n", ""), known.replace("romfs/Course", "../romfs"), known.replace("\tPack", "\t")}) check(ModKits.parse(bad) == null, "not a list: " + bad);
        for (String bad : new String[] {"", "# mod kits\tformat 2\n" + row("1.1.0", 1, z), good.replace("1.1.0", "1.1"), good.replace("\tnew\t", "\tnew!\t"), good.replace("2026-12-24", "24.12."), good + "x\n",
                good.replace(PORT + "-", "other-"), good.replaceFirst("\tmodkit-" + ID, "\tmodkit-0100000000010000"), good + row("1.1.0", 1, z), good.replace("\t" + z.length + "\t", "\t9999999\t"),
                good.replaceFirst("\t1\tmodkit", "\t0\tmodkit"), good.replace("Better.", " ")})
            check(ModKits.parse(bad) == null, "not a list: " + bad);
        check(KitNotes.compare("1.10.0", "1.9.9") > 0 && KitNotes.compare("1.0.0", "1.0.0") == 0 && KitNotes.compare("", "0.0.1") < 0, "versions are numbers");

        // a kit is its list's, and holds one recipe and nothing else
        ModKits.Kit k = of("1.1.0", 1, z);
        check(ModKits.recipe(z, k).version.equals("1.1.0"), "a kit");
        check(wrong(zip("kit.tsv", tsv("1.1.0", 1, RECIPE), ENTRY, RECIPE, Kits.KIT_GAMES + ID + "/patches.py", "print(1)"), k).contains("patches.py"), "code in a kit");
        check(wrong(zip("kit.tsv", tsv("1.1.0", 1, RECIPE), ENTRY, RECIPE, "../x.tsv", "x"), k).contains("../x.tsv"), "a file outside its folder");
        check(wrong(zip("kit.tsv", tsv("1.1.0", 1, RECIPE)), k).contains("not a mod kit"), "no recipe");
        check(wrong(zip("kit.tsv", tsv("1.1.0", 1, RECIPE), ENTRY, RECIPE + "drop\tx\n"), k).contains("kit.tsv is not of"), "a changed recipe");
        check(wrong(kit("1.2.0", 1, RECIPE), k).contains("kit.tsv is not of") && wrong(kit("1.1.0", 2, RECIPE), k).contains("kit.tsv is not of"), "another version, another level");
        check(wrong("not a zip".getBytes(StandardCharsets.UTF_8), k).contains("not a mod kit"), "no zip");
        for (String row : new String[] {"move\tromfs/a\texefs/main", "move\tromfs/a\tromfs/skyline/plugins/x.nro", "gamefile\tCourse/x\tromfs/../../x"}) {
            byte[] evil = kit("1.1.0", 1, RECIPE + row + "\n");
            check(wrong(evil, of("1.1.0", 1, evil)).contains("never code") || row.contains(".."), "a recipe that writes " + row);
        }
        byte[] later = kit("1.1.0", 1, RECIPE + "laser\tx\n");
        check(wrong(later, of("1.1.0", 1, later)).contains("not a recipe row"), "a row this app does not have, in a kit that says it can");

        // a kit's bytes: only the ones its list names. A cut or changed one is not used, and the version before it is
        File cache = new File(Kits.dir(c), "mods");
        Files.createDirectories(cache.toPath());
        Files.write(new File(Kits.dir(c), "modkits.tsv").toPath(), good.getBytes(StandardCharsets.UTF_8));
        check(ModKits.newest(c, ID, PORT, false).version.equals("1.1.0") && ModKits.newest(c, ID, PORT, true).version.equals(first), "a newer version that is not here yet");
        check(ModKits.here(c, ID, PORT, log).version.equals(first), "a mod installs with the newest that is here");
        byte[] cut = z.clone();
        cut[cut.length / 2] ^= 1;
        Files.write(new File(cache, k.sha256 + ".zip").toPath(), cut);
        check(!ModKits.here(c, k) && ModKits.here(c, ID, PORT, log).version.equals(first), "a damaged kit in the cache");
        try { ModKits.take(c, k, cut); throw new AssertionError("taken"); } catch (IOException e) { check(e.getMessage().contains("checksum"), "a changed download: " + e.getMessage()); }
        ModKits.take(c, k, z);
        check(ModKits.here(c, k) && ModKits.here(c, ID, PORT, log).version.equals("1.1.0") && ModKits.port(c, base).version.equals(first), "the new one, and the old one to go back to");
        check(ModKits.notes(c, ID, PORT).get(0).text.equals("Better."), "the newest version's notes first");

        // a version that needs a newer app: the newest this app can run stays, and the app can say so
        byte[] z2 = kit("2.0.0", ModPort.LEVEL + 1, RECIPE);
        Files.write(new File(Kits.dir(c), "modkits.tsv").toPath(), (good + row("2.0.0", ModPort.LEVEL + 1, z2)).getBytes(StandardCharsets.UTF_8));
        ModKits.Kit two = ModKits.find(c, ID, PORT, "2.0.0");
        check(two != null && !two.runs() && ModKits.newest(c, ID, PORT, false).version.equals("1.1.0") && ModKits.needsApp(c, ID, PORT).version.equals("2.0.0"), "a level too high");
        Files.write(new File(cache, two.sha256 + ".zip").toPath(), z2);
        check(ModKits.here(c, ID, PORT, log).version.equals("1.1.0"), "also when its kit is here");
        try { ModKits.port(c, two); throw new AssertionError("run"); } catch (IOException e) { check(e.getMessage().contains("newer app"), "never run"); }

        // a list of the releases that is damaged counts for nothing: the APK's
        Files.write(new File(Kits.dir(c), "modkits.tsv").toPath(), (good + "junk\n").getBytes(StandardCharsets.UTF_8));
        check(ModKits.newest(c, ID, PORT, false).version.equals(first), "a damaged list");
        // the same version in both: the APK's, whose kit is here
        byte[] same = kit(first, 1, RECIPE);
        Files.write(new File(Kits.dir(c), "modkits.tsv").toPath(), (ModKits.HEAD + "\n" + row(first, 1, same)).getBytes(StandardCharsets.UTF_8));
        check(ModKits.find(c, ID, PORT, first).sha256.equals(base.sha256), "the APK's own version");

        // the releases' key: a list another key signed, or a changed one, is never taken (Kits.fetchSigned asks this)
        KeyPairGenerator g = KeyPairGenerator.getInstance("EC");
        g.initialize(new java.security.spec.ECGenParameterSpec("secp256r1"));
        KeyPair ours = g.generateKeyPair(), stranger = g.generateKeyPair();
        Signature s = Signature.getInstance("SHA256withECDSA");
        s.initSign(stranger.getPrivate());
        s.update(good.getBytes(StandardCharsets.UTF_8));
        byte[] sig = s.sign();
        String pub = java.util.Base64.getEncoder().encodeToString(ours.getPublic().getEncoded());
        check(!Kits.signed(good.getBytes(StandardCharsets.UTF_8), sig, pub), "a list signed with another key");
        s.initSign(ours.getPrivate());
        s.update(good.getBytes(StandardCharsets.UTF_8));
        sig = s.sign();
        check(Kits.signed(good.getBytes(StandardCharsets.UTF_8), sig, pub) && !Kits.signed((good + "\n").getBytes(StandardCharsets.UTF_8), sig, pub), "the releases' key, and a list changed after");

        // nothing is fetched before the player's yes, and a kit file by hand needs none but must be one a list names
        LOG.clear();
        check(!Kits.remote() && !Kits.allow(c, false) && !Kits.refresh(c, log) && LOG.isEmpty(), "a bundled APK");
        check(Kits.allow(c, true) && !Kits.refresh(c, log), "a bundled APK asks for no build kit, also after the yes to mod kits");
        Kits.ahead(c, java.util.Collections.singletonList(ID), log);
        check(LOG.isEmpty() && !Kits.allow(c, false), "and none ahead: " + LOG);
        check(!Kits.allowed(c) && !ModKits.refresh(c, log) && LOG.get(0).contains("not allowed"), "nothing before the yes: " + LOG);
        try { ModKits.download(c, k); throw new AssertionError("downloaded"); } catch (IOException e) { check(e.getMessage().contains("not allowed"), "no download either"); }
        Files.write(new File(Kits.dir(c), "modkits.tsv").toPath(), good.getBytes(StandardCharsets.UTF_8));
        new File(cache, k.sha256 + ".zip").delete();
        check(ModKits.importBytes(c, cut) == null && !ModKits.here(c, k), "a kit file no list names");
        check(ModKits.importBytes(c, z).version.equals("1.1.0") && ModKits.here(c, k), "a kit file a list names");
        Files.write(new File(Kits.dir(c), "modkits.tsv").toPath(), (good + row("2.0.0", ModPort.LEVEL + 1, z2)).getBytes(StandardCharsets.UTF_8));
        try { ModKits.importBytes(c, z2); throw new AssertionError("taken"); } catch (IOException e) { check(e.getMessage().equals("Version 2.0.0 of this mod kit needs a newer Peanuts Native."), "too new by hand: " + e.getMessage()); }

        // an update of the app brings the newest kit only: the one a mod was installed with stays, to go back to
        File baked = new File(assets, "kits/mods/" + base.file);
        ModKits.here(c, ID, PORT, log);
        ModKits.keep(c, base, log);
        check(baked.delete() && ModKits.here(c, base) && ModKits.port(c, base).version.equals(first), "the kit of before an app update");
        // a version that is nowhere is not applied
        ModKits.Kit gone = of("1.5.0", 1, kit("1.5.0", 1, RECIPE));
        try { ModKits.apply(c, new File(files, "mod"), gone, null, null, log); throw new AssertionError("applied"); }
        catch (IOException e) { check(e.getMessage().startsWith("Version 1.5.0 could not be downloaded"), "nowhere: " + e.getMessage()); }

        // the catalogue is the fetched list's: an entry taken out of the tree and published is gone, though the APK's list still has it
        check(!own.entries.isEmpty(), "this tree's list has the catalogue");
        File fetchedList = new File(Kits.dir(c), "modkits.tsv");
        Files.write(fetchedList.toPath(), list.getBytes(StandardCharsets.UTF_8));
        check(ModKits.entries(c).size() == own.entries.size(), "the fetched list's entries");
        Files.write(fetchedList.toPath(), list.replaceAll("(?m)^entry\t[^\n]*\n", "").getBytes(StandardCharsets.UTF_8));
        check(ModKits.entries(c).isEmpty(), "an entry the published list took out is not brought back by the APK's");
        check(fetchedList.delete() && ModKits.entries(c).size() == own.entries.size(), "no list fetched: the APK's");
        System.out.println("ok");
    }
}
// PEANUTS end
