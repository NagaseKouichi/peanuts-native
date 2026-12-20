package dev.nxnative.android;
// PEANUTS: new file. Two saves of one game compared when Settings › Library › Saves folder changes (DefaultSaves): the place a game moves to may hold a save
// already, the app's own from before the folder was set (Turn off), or a folder's from an earlier pick. Without Android classes, so the JVM test
// (SaveCompareJvmTest, run by peanuts/tests/test_save_folder.py) runs it with SaveStore.

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.util.Map;

/**
 * Whether two saves are the same (paths, sizes, SHA-256 of every file), and each one's newest file time for the question DefaultSaves asks. The times are only
 * shown, never used to choose: a folder that another app or a sync app writes can keep old file times (issue #571), so two saves that differ are always asked about.
 */
final class SaveCompare {
    private SaveCompare() {}

    /** Two whole saves (the main save, and the device save beside it) hold the same files, whatever their times */
    static boolean same(File from, File there) throws IOException {
        return SaveStore.scanParts(SaveStore.parts(from)).diff(SaveStore.scanParts(SaveStore.parts(there))) == null;
    }

    /** Another user's save (&lt;save&gt;_user_&lt;uid&gt;: their account save alone, no device save) */
    static boolean sameUser(File from, File there) throws IOException {
        return SaveStore.scan(from).diff(SaveStore.scan(there)) == null;
    }

    /** The time of a save's newest file, its device save's included; 0 for none */
    static long newest(File save) {
        long t = 0;
        for (Map.Entry<String, File> e : SaveStore.parts(save).entrySet()) t = Math.max(t, newestIn(e.getValue()));
        return t;
    }

    /** The newest file's time below a folder, 0 for none (folders alone do not count: a commit leaves them with the time of its rename) */
    static long newestIn(File dir) {
        long t = 0;
        String[] l = dir.list();
        if (l == null) return 0;
        for (String n : l) {
            File f = new File(dir, n);
            if (Files.isSymbolicLink(f.toPath())) continue;
            t = Math.max(t, Files.isDirectory(f.toPath(), LinkOption.NOFOLLOW_LINKS) ? newestIn(f) : f.lastModified());
        }
        return t;
    }
}
