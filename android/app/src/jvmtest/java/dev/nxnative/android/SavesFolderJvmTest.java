// The saves folder's rules (SavesFolder) on the JVM, run by peanuts/tests/test_save_folder.py with SaveStore, SaveMigrate and UserSaveDirs.
package dev.nxnative.android;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.function.Supplier;

/**
 * Which save a game plays with a saves folder set, an older layout's save going into it, a folder or a game's folder in it out of reach, and the checked copy
 * that never goes over a save. Prints "PASS" and the number of checks.
 */
public final class SavesFolderJvmTest {
    private static int checks;
    private static final String UID = "0123456789abcdef0123456789abcdef";

    private static void check(boolean ok, String what) {
        checks++;
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) throws Exception {
        File t = Files.createTempDirectory("savesfolder").toFile();
        try {
            File appRoot = new File(t, "Android/data/app/files"), saves = new File(appRoot, "saves"), root = new File(t, "Switch saves");
            if (!root.mkdirs() || !saves.mkdirs()) throw new IOException("cannot create the test folders");
            pathChoice(saves, root);
            migration(t, saves, root);
            outOfReach(t, appRoot, root);
            copies(saves, root);
        } finally {
            SaveStore.deleteTree(t);
        }
        System.out.println("PASS " + checks);
    }

    /** AppStorage.save's choice between the app's save and the saves folder's */
    private static void pathChoice(File saves, File root) throws IOException {
        String id = "0100152000022000";
        File app = new File(saves, id), def = SavesFolder.folderIn(root, id.toLowerCase(java.util.Locale.ROOT));
        check(def.getName().equals(id), "a game's folder is its title ID in capitals: " + def.getName());
        check(SavesFolder.idOf("0100152000022000") != null && SavesFolder.idOf(id + "_device") == null && SavesFolder.idOf(id + "_user_" + UID) == null,
                "only a title ID folder is a game's folder");
        check(SavesFolder.pick(app, null, false) == app, "no saves folder: the app's save");
        check(SavesFolder.pick(app, def, false) == def, "no save anywhere: a new save starts in the saves folder");
        write(new File(app, "userdata.dat"), "app", 1_700_000_000_000L);
        check(SavesFolder.pick(app, def, false) == app, "a save made before the folder was set, not copied yet, is never hidden");
        check(SavesFolder.pick(app, def, true) == def, "a game that lives in the saves folder plays it, never the app's older copy, even with its folder gone");
        write(new File(def.getPath() + SaveStore.USER_SUFFIX + UID, "userdata.dat"), "second user", 1_700_000_000_000L);
        check(SavesFolder.holds(def) && SavesFolder.pick(app, def, false) == def, "another user's save there counts");
        File dev = new File(root, "0100000000010000");
        write(new File(SaveStore.device(dev), "device.dat"), "device", 1_700_000_000_000L);
        check(SavesFolder.holds(dev), "a device save alone counts");
        check(SavesFolder.pick(app, app, false) == app, "the same folder twice: the app's");
    }

    /** A 0.1.x save beside the game, with the saves folder set: the game's next start copies it straight into the folder (GameActivity.defaultSave) */
    private static void migration(File t, File saves, File root) throws IOException {
        String id = "01006BB00C6F0000";
        File old = new File(t, "Games/switch/saves/" + id), app = new File(saves, id), def = SavesFolder.folderIn(root, id);
        write(new File(old, "File1.bin"), "the old version's save", 1_690_000_000_000L);
        write(new File(SaveStore.device(old), "device.bin"), "its device save", 1_690_000_000_000L);
        File target = SavesFolder.pick(app, def, false);
        check(target == def, "with no save in the app or the folder, the start plays the saves folder");
        check(SaveMigrate.needed(old, target), "the old save is waiting to be copied into the saves folder");
        SaveMigrate.Result r = SaveMigrate.migrate(old, target);
        check(r.state == SaveMigrate.State.COPIED, "copied: " + r);
        check(SaveStore.scan(old).diff(SaveStore.scan(def)) == null && SaveStore.scan(SaveStore.device(old)).diff(SaveStore.scan(SaveStore.device(def))) == null,
                "the save and its device save are in the saves folder, file for file");
        check(new File(old, "File1.bin").isFile() && new File(SaveStore.device(old), "device.bin").isFile(), "the old folder is kept as it was");
        check(!SaveStore.hasFiles(app), "nothing went into the app's storage");
        check(SavesFolder.pick(app, def, false) == def, "the next start plays the saves folder");
        check(SaveMigrate.migrate(old, def).state == SaveMigrate.State.APP_HAS_SAVE, "copied once only");
    }

    /** The folder or one game's folder in it out of reach: a sentence, never the app's older copy */
    private static void outOfReach(File t, File appRoot, File root) throws IOException {
        check(SavesFolder.unreachable(null, false, appRoot) == null && SavesFolder.unreachable("", false, appRoot) == null, "no saves folder: nothing to say");
        check(SavesFolder.unreachable(root.getPath(), true, appRoot) == null, "the folder there, with All files access");
        String s = SavesFolder.unreachable(root.getPath(), false, appRoot);
        check(s != null && s.contains("All files access"), "All files access gone: " + s);
        File own = new File(appRoot, "my saves");
        if (!own.mkdirs()) throw new IOException("cannot create " + own);
        if (File.separatorChar == '/')   // SaveStore.inside compares with '/', as on Android
            check(SavesFolder.unreachable(own.getPath(), false, appRoot) == null, "a folder in the app's own storage needs no access");
        String sd = new File(t, "SD card/Switch saves").getPath();
        s = SavesFolder.unreachable(sd, true, appRoot);
        check(s != null && s.contains("cannot be reached") && s.contains(sd), "the folder gone (an SD card out): " + s);

        Supplier<String> unread = () -> { throw new AssertionError("the name is read only for the sentence"); };
        check(SavesFolder.gameGone(root, "01006BB00C6F0000", true, unread) == null, "a game whose folder is there (the save migrated above)");
        check(SavesFolder.gameGone(root, "0100F43008C44000", false, unread) == null, "a game that never lived in the folder plays as before");
        s = SavesFolder.gameGone(root, "0100f43008c44000", true, () -> "Some Game");
        check(s != null && s.contains("0100F43008C44000") && s.contains("Some Game") && s.contains("Put it back"), "a game's folder gone: " + s);
    }

    /** The copy into the new place: staged, checked, renamed; never over a save, the source kept */
    private static void copies(File saves, File root) throws IOException {
        String id = "0100A3D008C5C000";
        File src = new File(saves, id), dst = SavesFolder.folderIn(root, id), user = new File(src.getPath() + SaveStore.USER_SUFFIX + UID);
        long when = 1_700_000_123_000L;
        write(new File(src, "save/slot1.bin"), "slot 1", when);
        write(new File(src, "save/slot2.bin"), "slot 2, longer", when + 1000);
        write(new File(SaveStore.device(src), "device.bin"), "device", when);
        write(new File(user, "userdata.dat"), "second user", when);
        File leftover = new File(root, "." + id + SavesFolder.STAGING);
        write(new File(leftover, "half.bin"), "a copy that stopped", when);

        for (java.util.Map.Entry<String, File> u : UserSaveDirs.others(src).entrySet())
            SavesFolder.copyPart(u.getValue(), new File(dst.getPath() + SaveStore.USER_SUFFIX + u.getKey()));
        SavesFolder.copyPart(SaveStore.device(src), SaveStore.device(dst));
        SavesFolder.copyPart(src, dst);
        check(SaveStore.scan(src).diff(SaveStore.scan(dst)) == null, "the main save, file for file");
        check(SaveStore.scan(SaveStore.device(src)).diff(SaveStore.scan(SaveStore.device(dst))) == null, "the device save beside it");
        check(SaveStore.scan(user).diff(SaveStore.scan(new File(dst.getPath() + SaveStore.USER_SUFFIX + UID))) == null, "the other user's save beside it");
        check(new File(dst, "save/slot2.bin").lastModified() == when + 1000, "each file keeps its time");
        check(!leftover.exists(), "a staging folder a stopped copy left is cleared");
        String[] names = root.list();
        boolean staging = false;
        if (names != null) for (String n : names) staging |= n.endsWith(SavesFolder.STAGING);
        check(!staging, "no staging folder stays");
        check(new File(src, "save/slot1.bin").isFile() && SaveStore.hasFiles(user), "the source stays as it was");

        write(new File(src, "save/slot1.bin"), "played on in the app", when + 5000);
        SavesFolder.copyPart(src, dst);
        check(read(new File(dst, "save/slot1.bin")).equals("slot 1"), "never a copy over a save: two different saves are asked about (DefaultSaves.ask)");

        File empty = SavesFolder.folderIn(root, "0100000000020000");
        if (!new File(empty, "sub").mkdirs()) throw new IOException("cannot create " + empty);
        File src2 = new File(saves, "0100000000020000");
        write(new File(src2, "a.bin"), "a", when);
        SavesFolder.copyPart(src2, empty);
        check(read(new File(empty, "a.bin")).equals("a") && !new File(empty, "sub").exists(), "empty folders in the way are taken, a save is not");
    }

    private static void write(File f, String s, long time) throws IOException {
        File p = f.getParentFile();
        if (p != null && !p.isDirectory() && !p.mkdirs()) throw new IOException("cannot create " + p);
        try (FileOutputStream o = new FileOutputStream(f)) { o.write(s.getBytes(StandardCharsets.UTF_8)); }
        if (!f.setLastModified(time)) throw new IOException("cannot set the time of " + f);
    }

    private static String read(File f) throws IOException { return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8); }
}
