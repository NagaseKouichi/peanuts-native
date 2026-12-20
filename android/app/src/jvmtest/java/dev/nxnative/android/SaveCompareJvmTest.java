// PEANUTS: new file. Two saves of one game compared when the saves folder changes (SaveCompare), on the JVM, run by peanuts/tests/test_save_folder.py with SaveStore.
package dev.nxnative.android;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/**
 * The same save (same files, whatever their times) is the same; a different one is different whatever its times say (a folder can keep old file times: #571).
 * The newest file's time counts the device save; folders' own times do not; another user's save is compared alone. Prints "PASS" and the number of checks.
 */
public final class SaveCompareJvmTest {
    private static int checks;

    private static void check(boolean ok, String what) {
        checks++;
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) throws Exception {
        File t = Files.createTempDirectory("savecompare").toFile();
        try {
            long old = 1_700_000_000_000L, mid = old + 3_600_000L, now = old + 7_200_000L;
            File app = new File(t, "app/0100152000022000"), folder = new File(t, "Switch Saves/0100152000022000");
            write(new File(app, "userdata.dat"), "v1", old);
            write(new File(folder, "userdata.dat"), "v1", now);
            check(SaveCompare.same(folder, app), "the same files are the same save, whatever their times");

            // Turn off: the folder played on since it was set, the app keeps the save from before
            write(new File(folder, "userdata.dat"), "v2", now);
            check(!SaveCompare.same(folder, app) && !SaveCompare.same(app, folder), "different files are a different save");
            check(SaveCompare.newest(folder) == now && SaveCompare.newest(app) == old, "the newest file's time: " + SaveCompare.newest(folder));

            // a commit that kept the old time (#571): still different
            write(new File(folder, "userdata.dat"), "v3", old);
            check(!SaveCompare.same(folder, app), "a save with the same time but other bytes is different");

            // the device save counts too
            write(new File(folder, "userdata.dat"), "v1", now);
            check(SaveCompare.same(folder, app), "the same again");
            write(new File(SaveStore.device(app), "rp.dat"), "replay", now + 1000);
            check(!SaveCompare.same(folder, app), "a device save on one side only makes them differ");
            check(SaveCompare.newest(app) == now + 1000, "the device save's time");

            // a folder's own time does not count (a commit's rename sets it)
            File empty = new File(t, "e/0100000000010000");
            write(new File(empty, "File1.bin"), "a", old);
            new File(empty, "sub").mkdirs();
            new File(empty, "sub").setLastModified(now);
            check(SaveCompare.newestIn(empty) == old, "a folder alone is not a newer file");

            // another user's save, alone
            File ua = new File(app.getPath() + SaveStore.USER_SUFFIX + "0123456789abcdef0123456789abcdef"), ub = new File(folder.getPath() + SaveStore.USER_SUFFIX + "0123456789abcdef0123456789abcdef");
            write(new File(ua, "userdata.dat"), "anna", old);
            write(new File(ub, "userdata.dat"), "anna", mid);
            check(SaveCompare.sameUser(ub, ua), "another user's same save");
            write(new File(ub, "userdata.dat"), "anna 2", mid);
            check(!SaveCompare.sameUser(ub, ua), "another user's different save");
            check(SaveCompare.newestIn(ub) == mid, "another user's time");
            check(SaveCompare.newestIn(new File(t, "nothing")) == 0, "no folder: 0");
        } finally {
            SaveStore.deleteTree(t);
        }
        System.out.println("PASS " + checks);
    }

    private static void write(File f, String s, long time) throws IOException {
        File p = f.getParentFile();
        if (p != null) p.mkdirs();
        try (FileOutputStream o = new FileOutputStream(f)) { o.write(s.getBytes(StandardCharsets.UTF_8)); }
        if (!f.setLastModified(time)) throw new IOException("cannot set the time of " + f);
    }
}
