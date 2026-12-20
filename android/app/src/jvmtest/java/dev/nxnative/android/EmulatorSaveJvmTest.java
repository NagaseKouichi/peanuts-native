package dev.nxnative.android;
// PEANUTS: new file. EmulatorSave on the JVM (peanuts/tests/test_emulator_save.py): this game's save found inside a Switch emulator's save folder (issue #375)

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

public final class EmulatorSaveJvmTest {
    static int n;
    static final String TOTK = "0100F2C0115B6000", BOTW = "01007EF00011E000", A = "F255133E7DABC494CD4B3089D53DB2DB", B = "85DB91DCBD304DA4C24810CF9BF88573";

    static void check(boolean ok, String what) {
        n++;
        if (!ok) { System.out.println("FAIL " + what); System.exit(1); }
    }

    static void write(File f, String text, long time) throws IOException {
        f.getParentFile().mkdirs();
        try (FileOutputStream o = new FileOutputStream(f)) { o.write(text.getBytes(StandardCharsets.UTF_8)); }
        if (time > 0) f.setLastModified(time);
    }

    /** A folder on disk as the picked folder is listed through the provider */
    static final class FileNode implements EmulatorSave.Node {
        final File f;
        FileNode(File f) { this.f = f; }
        @Override public String name() { return f.getName(); }
        @Override public boolean dir() { return f.isDirectory(); }
        @Override public List<FileNode> children() {
            List<FileNode> out = new ArrayList<>();
            File[] l = f.listFiles();
            if (l != null) for (File x : l) out.add(new FileNode(x));
            return out;
        }
    }

    static File under(File to, List<EmulatorSave.Node> path) {
        File f = to;
        for (EmulatorSave.Node n : path) f = new File(f, n.name());
        return f;
    }

    static void copy(File from, File to) throws IOException {
        if (from.isDirectory()) {
            to.mkdirs();
            File[] l = from.listFiles();
            if (l != null) for (File x : l) copy(x, new File(to, x.getName()));
        } else { Files.copy(from.toPath(), to.toPath()); to.setLastModified(from.lastModified()); }
    }

    /** SaveUi.emulatorCopy's narrow copy, with files: this game's folders whole, the folders on the way and the other games' empty */
    static File narrow(File from, File to, String titleId) throws IOException {
        EmulatorSave.Scan s = EmulatorSave.scan(new FileNode(from), titleId);
        check(s.narrow(), "narrow copy of " + from);
        to.mkdirs();
        for (List<EmulatorSave.Node> p : s.ways) under(to, p).mkdirs();
        for (List<EmulatorSave.Node> p : s.others) under(to, p).mkdirs();
        for (List<EmulatorSave.Node> p : s.found) copy(((FileNode) p.get(p.size() - 1)).f, under(to, p));
        return to;
    }

    static int files(File d) {
        int n = 0;
        File[] l = d.listFiles();
        if (l != null) for (File x : l) n += x.isDirectory() ? files(x) : 1;
        return n;
    }

    public static void main(String[] args) throws IOException {
        File t = new File(args[0]);
        // the save itself (what Import save… always took): nothing found, nothing refused
        File own = new File(t, "own/" + TOTK);
        write(new File(own, "option.sav"), "o", 0); write(new File(own, "slot_00/progress.sav"), "p", 0);
        EmulatorSave.Look l = EmulatorSave.look(own, TOTK);
        check(l.found.isEmpty() && l.others == 0 && EmulatorSave.refuse(own, l, TOTK) == null, "the save itself is taken as it is");

        // a user's folder of the emulator: every game of that user, this game's among them
        File user = new File(t, "tree/user/save/0000000000000000/" + A);
        write(new File(user, TOTK + "/option.sav"), "tears", 2_000_000_000L); write(new File(user, TOTK + "/slot_00/progress.sav"), "progress", 3_000_000_000L);
        write(new File(user, BOTW + "/option.sav"), "breath", 1_000_000_000L);
        write(new File(user, "0100152000022000/userdata.dat"), "kart", 0);
        l = EmulatorSave.look(user, TOTK);
        check(l.found.size() == 1 && l.found.get(0).dir.equals(new File(user, TOTK)) && l.others == 2, "a user's folder: this game's folder, " + l.found.size() + " found, " + l.others + " others");
        check(l.found.get(0).files == 2 && l.found.get(0).bytes == 13 && l.found.get(0).newest == 3_000_000_000L && l.found.get(0).user.equals(A), "its files, bytes and newest time, and the picked user's folder is that user's");
        check(EmulatorSave.look(user, TOTK.toLowerCase(java.util.Locale.ROOT)).found.size() == 1, "the title ID in either case");

        // the emulator's whole tree, two users with this game: the newest first, each with its user; the device save (the all-zero user) is no user's save
        File other = new File(t, "tree/user/save/0000000000000000/" + B);
        write(new File(other, TOTK + "/option.sav"), "older", 1_500_000_000L);
        write(new File(t, "tree/user/save/0000000000000000/00000000000000000000000000000000/" + TOTK + "/device.bin"), "device", 4_000_000_000L);
        write(new File(t, "tree/system/save/8000000000000010/su/avators/profiles.dat"), "x", 0);
        new File(other, BOTW).mkdirs();   // an empty folder is no save
        for (String top : new String[] {"tree", "tree/user", "tree/user/save", "tree/user/save/0000000000000000"}) {
            l = EmulatorSave.look(new File(t, top), TOTK);
            check(l.found.size() == 2 && l.found.get(0).user.equals(A) && l.found.get(1).user.equals(B), "from " + top + ": both users, the newest first (" + l.found.size() + ")");
        }
        l = EmulatorSave.look(new File(t, "tree"), BOTW);
        check(l.found.size() == 1 && l.found.get(0).user.equals(A), "an empty folder of the game is not offered");
        check(EmulatorSave.label(l.found.get(0)).startsWith("User F255133E…\n1 file, ") && EmulatorSave.label(l.found.get(0)).contains("last saved 1970-01-1"), "label: " + EmulatorSave.label(l.found.get(0)));
        File nand = new File(t, "nand");
        write(new File(nand, "nand/user/save/0000000000000000/" + A + "/" + TOTK + "/option.sav"), "n", 0);
        check(EmulatorSave.look(nand, TOTK).found.size() == 1, "under nand/ too");

        // a user's folder without this game: refused, with the folder to pick; a folder with files of its own is not
        l = EmulatorSave.look(user, "0100000000010000");
        String why = EmulatorSave.refuse(user, l, "0100000000010000");
        check(l.found.isEmpty() && why != null && why.contains("3 other games") && why.contains("0100000000010000"), "other games only: refused: " + why);
        write(new File(own, "0100152000022000/x"), "x", 0);
        l = EmulatorSave.look(own, TOTK);
        check(EmulatorSave.refuse(own, l, TOTK) == null, "a save with a folder that looks like a title ID, and files of its own, is still taken");
        // scan(): the picked folder listed where it is, before anything is copied
        EmulatorSave.Scan sc = EmulatorSave.scan(new FileNode(new File(t, "tree")), TOTK);
        check(sc.found.size() == 3 && sc.narrow() && !sc.files, "the whole tree: this game's three folders (two users' and the device save's), narrow: " + sc.found.size());
        check(sc.found.get(0).size() == 5 && sc.found.get(0).get(4).name().equals(TOTK), "a found folder with the folders down to it");
        File own2 = new File(t, "own2/" + TOTK);
        write(new File(own2, "option.sav"), "o", 0); write(new File(own2, "slot_00/progress.sav"), "p", 0);
        sc = EmulatorSave.scan(new FileNode(own2), TOTK);
        check(sc.found.isEmpty() && sc.others.isEmpty() && sc.files && !sc.narrow(), "the save itself: copied whole");
        sc = EmulatorSave.scan(new FileNode(own), TOTK);
        check(sc.others.size() == 1 && sc.files && !sc.narrow(), "a save with a folder that looks like a title ID, and files of its own: copied whole");
        // the narrow copy says what the whole tree says, without the other games' files and the firmware
        File nc = narrow(new File(t, "tree"), new File(t, "narrow/tree"), TOTK);
        l = EmulatorSave.look(nc, TOTK);
        EmulatorSave.Look whole = EmulatorSave.look(new File(t, "tree"), TOTK);
        check(l.found.size() == 2 && l.found.get(0).user.equals(A) && l.found.get(1).user.equals(B) && l.others == whole.others, "the narrow copy: the same users, the newest first, as many other games");
        check(l.found.get(0).files == whole.found.get(0).files && l.found.get(0).bytes == whole.found.get(0).bytes && l.found.get(0).newest == whole.found.get(0).newest, "and the same files, with their times");
        check(files(nc) == 4 && files(new File(t, "tree")) == 7, "only this game's files are copied: " + files(nc) + " of " + files(new File(t, "tree")));
        // a user's folder without this game: listed, nothing copied but empty folders, and refused as before
        File no = narrow(user, new File(t, "narrow/" + A), "0100000000010000");
        l = EmulatorSave.look(no, "0100000000010000");
        check(files(no) == 0 && l.found.isEmpty() && EmulatorSave.refuse(no, l, "0100000000010000") != null, "other games only: no file copied, refused");
        // only the device save of this game (the all-zero user's) and no other game: no user's save, refused (review of #1286), from the tree, from the
        // all-zero user's folder picked itself, and from the narrow copy of the tree
        File dev = new File(t, "devonly/user/save/0000000000000000/00000000000000000000000000000000");
        write(new File(dev, BOTW + "/option.sav"), "d", 0);
        for (File from : new File[] {new File(t, "devonly"), dev}) {
            l = EmulatorSave.look(from, BOTW);
            why = EmulatorSave.refuse(from, l, BOTW);
            check(l.found.isEmpty() && l.unoffered == 1 && why != null && why.contains("device save") && why.contains(BOTW), "the device save alone is refused, from " + from.getName() + ": " + why);
        }
        sc = EmulatorSave.scan(new FileNode(new File(t, "devonly")), BOTW);
        check(sc.narrow(), "the device save alone: the narrow copy");
        File dc = narrow(new File(t, "devonly"), new File(t, "narrow/devonly"), BOTW);
        l = EmulatorSave.look(dc, BOTW);
        check(l.found.isEmpty() && EmulatorSave.refuse(dc, l, BOTW) != null, "and its copy is refused too");
        // a user's save beside the device save and an empty folder of the game: the user's is offered, nothing refused
        l = EmulatorSave.look(new File(t, "tree"), BOTW);
        check(l.found.size() == 1 && l.unoffered == 1 && EmulatorSave.refuse(new File(t, "tree"), l, BOTW) == null, "a user's save beside an empty folder: offered");
        System.out.println("PASS " + n);
    }
}
