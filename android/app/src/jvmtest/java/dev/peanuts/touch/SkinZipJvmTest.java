package dev.peanuts.touch;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/** SkinZip on the JVM (no argument; prints "ok" or throws): a hand-edited manifest, none at all, a folder in the zip, names that try to leave the skin,
 *  a file that is not a picture, a zip bomb, too many files, a newer format, a file that is not a zip, and installing over a skin of the same name. */
public final class SkinZipJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    private static final byte[] PNG = {(byte) 0x89, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    private static final byte[] JPEG = {(byte) 0xFF, (byte) 0xD8, (byte) 0xFF, (byte) 0xE0, 0, 16};

    private static byte[] zip(Map<String, byte[]> entries) throws IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(b)) {
            for (Map.Entry<String, byte[]> e : entries.entrySet()) { z.putNextEntry(new ZipEntry(e.getKey())); z.write(e.getValue()); z.closeEntry(); }
        }
        return b.toByteArray();
    }

    private static Map<String, byte[]> files(Object... kv) {
        Map<String, byte[]> m = new LinkedHashMap<>();
        for (int k = 0; k < kv.length; k += 2) m.put((String) kv[k], kv[k + 1] instanceof String ? ((String) kv[k + 1]).getBytes(StandardCharsets.UTF_8) : (byte[]) kv[k + 1]);
        return m;
    }

    private static SkinZip.Skin install(File root, Map<String, byte[]> entries, String name) throws IOException {
        SkinZip.Skin s = SkinZip.unpack(new ByteArrayInputStream(zip(entries)), root, name);
        SkinZip.commit(root, s);
        return s;
    }

    private static void refused(File root, Map<String, byte[]> entries, String why) throws IOException {
        try { SkinZip.unpack(new ByteArrayInputStream(zip(entries)), root, "x"); }
        catch (SkinZip.Refused e) {
            check(!new File(root, SkinZip.INSTALLING).exists(), "nothing left behind: " + why);
            return;
        }
        throw new AssertionError("not refused: " + why);
    }

    private static void deleteTree(File f) {
        File[] in = f.listFiles();
        if (in != null) for (File c : in) deleteTree(c);
        f.delete();
    }

    public static void main(String[] args) throws IOException {
        File tmp = Files.createTempDirectory("skinzip").toFile(), root = new File(tmp, "touch-skins");
        try {
            // ---- a hand-edited manifest in one top folder: other case, a number for its version, unknown fields, a byte order mark
            String bom = String.valueOf((char) 0xFEFF);
            SkinZip.Skin s = install(root, files(
                    "Clean Frosted/skin.json", bom + "{\"name\": \"Clean Frosted\", \"author\": \"someone\", \"version\": 1.1, \"made_with\": \"an editor\","
                            + " \"images\": {\"A\": \"cross.png\", \"stick_r_knob\": \"knob.png\", \"preview\": \"shot.jpg\", \"b\": \"missing.png\"}}",
                    "Clean Frosted/cross.png", PNG, "Clean Frosted/knob.png", PNG, "Clean Frosted/shot.jpg", JPEG, "Clean Frosted/b.png", PNG,
                    "Clean Frosted/notes.txt", "not a picture", "Clean Frosted/unused.png", PNG), "clean.zip");
            check(s.name.equals("Clean Frosted") && s.author.equals("someone") && s.version.equals("1.1"), "name, author and version: " + s.name + " " + s.author + " " + s.version);
            check(s.images.get("a").equals("cross.png") && s.images.get("stick_r_knob").equals("knob.png") && s.images.get("preview").equals("shot.jpg"), "named slots");
            check(s.images.get("b").equals("b.png"), "a name it lists but does not have: the slot's own file");
            check(s.pictures() == 3 && Arrays.equals(s.parts(), new String[] {"someone", "3 images", "1.1"}), "the list's line: " + Arrays.toString(s.parts()));
            check(s.folder.equals("clean-frosted"), "folder: " + s.folder);
            List<String> kept = Arrays.asList(new File(root, "clean-frosted").list());
            check(kept.contains("cross.png") && kept.contains("skin.json") && !kept.contains("notes.txt") && !kept.contains("unused.png") && kept.size() == 5,
                    "only the pictures it uses and its manifest: " + kept);
            SkinZip.Skin again = SkinZip.load(root, "clean-frosted");
            check(again != null && again.name.equals("Clean Frosted") && again.images.equals(s.images) && again.version.equals("1.1"), "read back as installed");

            // ---- no manifest: the slots' own names; the name from the file; a picture's extension in any case
            s = install(root, files("a.png", PNG, "DPAD.PNG", PNG, "stick_knob.webp", "RIFF0000WEBPVP8 ".getBytes(StandardCharsets.US_ASCII)), "Plain Skin");
            check(s.name.equals("Plain Skin") && Arrays.equals(s.parts(), new String[] {null, "3 images", null}), "no manifest: " + s.name + " / " + Arrays.toString(s.parts()));
            check(s.images.get("dpad").equals("DPAD.PNG") && s.images.containsKey("stick_knob"), "slots by file name");

            // ---- names that try to leave: the zip's folders are dropped, so ../ lands inside; a manifest that names one is refused
            s = install(root, files("../../evil/a.png", PNG, "/abs/b.png", PNG, "C:\\x\\y.png", PNG), "Leaving");
            check(new File(root, "leaving/a.png").isFile() && new File(root, "leaving/b.png").isFile() && !new File(tmp, "evil").exists(), "flat inside the skin");
            refused(root, files("skin.json", "{\"images\": {\"a\": \"../a.png\"}}", "a.png", PNG), "a manifest naming ../a.png");
            refused(root, files("skin.json", "{\"images\": {\"a\": \"sub/a.png\"}}", "a.png", PNG), "a manifest naming a folder");
            check(!SkinZip.plain("..") && !SkinZip.plain(".hidden") && !SkinZip.plain("a/b") && SkinZip.plain("clean-frosted"), "plain names");
            check(SkinZip.load(root, "../touch-skins/clean-frosted") == null, "a pref naming a path is no skin");

            // ---- hidden files, Mac leftovers and pictures that are not pictures are skipped
            s = install(root, files("__MACOSX/._a.png", PNG, ".a.png", PNG, "a.png", "<html>not a png</html>", "b.png", PNG), "Leftovers");
            check(!s.images.containsKey("a") && s.images.containsKey("b") && s.pictures() == 1, "skipped: " + s.images);

            // ---- an ARMSX2 skin: its names fill the slot in the same place, marked as from ARMSX2; what fills none is named
            s = install(root, files("Pack/ic_controller_circle_button.png", PNG, "Pack/ic_controller_Cross_button.png", PNG, "Pack/L1.png", PNG,
                    "Pack/ic_controller_analog_base.png", PNG, "Pack/ic_controller_analog_stick_left.png", PNG, "Pack/square.png", PNG,
                    "Pack/ic_controller_up_button.png", PNG, "Pack/ic_controller_macro1_button.png", PNG, "Pack/._ic_controller_triangle_button.png", PNG, "Pack/readme.txt", "hi"), "Thumbs");
            check(s.images.get("a").equals("ic_controller_circle_button.png") && s.images.get("b").equals("ic_controller_Cross_button.png")
                    && s.images.get("l").equals("L1.png") && s.images.get("y").equals("square.png"), "circle A, cross B, L1 L, square Y: " + s.images);
            check(s.images.get("stick_base").equals("ic_controller_analog_base.png") && s.images.get("stick_l_knob").equals("ic_controller_analog_stick_left.png"),
                    "the analog ring and the left knob: " + s.images);
            check(s.images.get("arrow_up").equals("ic_controller_up_button.png") && !s.images.containsKey("dpad_up"), "the up arrow is an arm of the D-pad, not its pressed picture");
            check(!s.images.containsKey("x") && s.unused.equals(List.of("ic_controller_macro1_button.png")), "a macro picture is named, a resource fork skipped: " + s.unused);
            check("ARMSX2".equals(s.source) && "Thumbs".equals(s.name), "from ARMSX2, named after the file");
            SkinZip.Skin loaded = SkinZip.load(root, s.folder);
            check(loaded != null && "ARMSX2".equals(loaded.source) && loaded.images.equals(s.images) && loaded.unused.isEmpty(), "installed as read, only what it uses");
            byte[] manifest = Files.readAllBytes(new File(new File(root, s.folder), SkinZip.MANIFEST).toPath());
            Map<String, byte[]> reinstall = files("skin.json", manifest);   // installed again from its own files (as a .pnc carries it): the same skin.json
            for (String n : new java.util.TreeSet<>(s.images.values())) reinstall.put(n, PNG);
            SkinZip.Skin re = SkinZip.unpack(new ByteArrayInputStream(zip(reinstall)), root, "x");
            check(Arrays.equals(Files.readAllBytes(new File(new File(root, SkinZip.INSTALLING), SkinZip.MANIFEST).toPath()), manifest) && re.images.equals(s.images),
                    "installed again, byte for byte");
            SkinZip.discard(root);
            SkinZip.delete(root, s.folder);
            s = SkinZip.unpack(new ByteArrayInputStream(zip(files("a.png", PNG, "circle.png", JPEG))), root, "Both");
            check(s.images.get("a").equals("a.png") && s.source == null && s.unused.equals(List.of("circle.png")), "our own name comes first: " + s.images);
            SkinZip.discard(root);
            check(SkinZip.armsx2Core("ic_controller_R2_button.PNG").equals("r2") && SkinZip.armsx2Core("analog_stick.png").equals("analog_stick"), "ARMSX2 names");

            // ---- refused: a newer format, no pictures, not JSON, not a zip, too many files, a picture too large (a zip bomb stops early)
            refused(root, files("skin.json", "{\"format\": 2}", "a.png", PNG), "a newer format");
            refused(root, files("skin.json", "{\"name\": \"Empty\"}"), "no pictures");
            refused(root, files("skin.json", "{\"name\": ", "a.png", PNG), "a manifest that is not JSON");
            refused(root, files("readme.txt", "hello"), "a zip without a skin");
            try { SkinZip.unpack(new ByteArrayInputStream(PNG), root, "x"); throw new AssertionError("a picture taken as a zip"); }
            catch (SkinZip.Refused e) { check(!new File(root, SkinZip.INSTALLING).exists(), "not a zip: nothing left"); }
            Map<String, byte[]> many = new LinkedHashMap<>();
            for (int k = 0; k <= SkinZip.MAX_FILES; k++) many.put("p" + k + ".png", PNG);
            refused(root, many, "65 pictures");
            byte[] bomb = new byte[(int) SkinZip.MAX_PICTURE + 1];
            System.arraycopy(PNG, 0, bomb, 0, PNG.length);
            refused(root, files("a.png", bomb), "a picture over 8 MB");

            // ---- the same name replaces the installed one; a killed install's leftovers are cleaned
            check(SkinZip.installed(root, "clean-frosted"), "installed");
            s = SkinZip.unpack(new ByteArrayInputStream(zip(files("skin.json", "{\"name\": \"Clean Frosted\", \"version\": \"2.0\"}", "a.png", PNG))), root, "x");
            check(s.folder.equals("clean-frosted") && SkinZip.installed(root, s.folder), "the same folder: the page asks first");
            SkinZip.commit(root, s);
            SkinZip.Skin now = SkinZip.load(root, "clean-frosted");
            check(now.version.equals("2.0") && !now.images.containsKey("stick_r_knob") && !new File(root, SkinZip.REPLACED + "clean-frosted").exists(), "replaced");
            check(new File(root, SkinZip.INSTALLING).mkdirs() && new File(root, SkinZip.REPLACED + "gone").mkdirs(), "leftovers made");
            SkinZip.recover(root);
            check(!new File(root, SkinZip.INSTALLING).exists() && new File(root, "gone").isDirectory(), "recovered");
            SkinZip.delete(root, "gone");
            List<SkinZip.Skin> all = SkinZip.list(root);
            check(all.size() == 4 && all.get(0).name.equals("Clean Frosted"), "listed by name: " + all.size());
            SkinZip.delete(root, "clean-frosted");
            check(SkinZip.load(root, "clean-frosted") == null && SkinZip.list(root).size() == 3, "deleted");
            check(SkinZip.folder("Dragon Ball Z: Tenkaichi 3 - Blue!").equals("dragon-ball-z-tenkaichi-3-blue") && SkinZip.folder("***").equals("skin"), "folder names");
        } finally {
            deleteTree(tmp);
        }
        System.out.println("ok");
    }
}
