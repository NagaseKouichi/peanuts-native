package dev.peanuts.build;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** PEANUTS: what a build takes in from the game's files (FileChoice, issue #867), on the JVM: peanuts/tests/test_file_choice.py runs it */
public final class FileChoiceJvmTest {
    private static final String D1 = "0100152000023001", D2 = "0100152000023002";

    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    private static Reimport.Part part(int kind, String id, long version) { return new Reimport.Part(kind, id, version, null); }

    private static List<Reimport.Part> game(long update, String... dlcs) {
        List<Reimport.Part> l = new ArrayList<>();
        l.add(part(Reimport.BASE, "0100152000022000", 0));
        if (update > 0) l.add(part(Reimport.UPDATE, "0100152000022800", update));
        for (String d : dlcs) l.add(part(Reimport.DLC, d, 0));
        return l;
    }

    public static void main(String[] args) {
        FileChoice none = new FileChoice(FileChoice.NONE, Collections.<String>emptyList()), v1 = new FileChoice(65536, Arrays.asList("0100152000023002", D1.toLowerCase(), D1));
        check(FileChoice.ALL.update(65536) && FileChoice.ALL.update(131072) && FileChoice.ALL.dlc(D1) && FileChoice.ALL.all(), "nothing chosen: everything");
        check(!none.update(65536) && none.dlc(D1) && !none.all(), "no update");
        check(v1.update(65536) && !v1.update(131072) && !v1.update(0), "only the one picked");
        check(v1.without.equals(Arrays.asList(D1, D2)) && !v1.dlc(D1.toLowerCase()) && v1.dlc("0100152000023003"), "the DLC left out, once each, whatever the case");
        check(new FileChoice(-5, Collections.<String>emptyList()).all(), "no version is none picked");

        for (FileChoice c : new FileChoice[] {FileChoice.ALL, none, v1, new FileChoice(FileChoice.ANY, Arrays.asList(D1))}) {
            FileChoice r = FileChoice.parse(c.toString());
            check(r.update == c.update && r.without.equals(c.without), "read back: " + c);
        }
        for (String s : new String[] {null, "", "all", "x:1", "1"}) check(FileChoice.parse(s).all(), "not a choice: " + s);

        // the .nup that is there, against what the files give with the choice
        List<Reimport.Part> files = game(131072, D1, D2);
        check(FileChoice.ALL.holds(game(131072, D1, D2), files), "it holds everything");
        check(!none.holds(game(131072, D1, D2), files), "it has the update that was left out since");
        check(none.holds(game(0, D1, D2), files), "it was made without it");
        check(!FileChoice.ALL.holds(game(0, D1, D2), files), "the update goes in again");
        check(!new FileChoice(131072, Arrays.asList(D1)).holds(game(131072, D1, D2), files), "it has DLC that was left out since");
        check(new FileChoice(131072, Arrays.asList(D1)).holds(game(131072, D2), files) && !FileChoice.ALL.holds(game(131072, D2), files), "and one that goes in again");
        List<Reimport.Part> two = game(131072);
        two.add(part(Reimport.UPDATE, "0100152000022800", 65536));
        check(new FileChoice(65536, Collections.<String>emptyList()).holds(game(65536), two) && !new FileChoice(65536, Collections.<String>emptyList()).holds(game(131072), two), "the older of two updates");
        check(FileChoice.ALL.holds(two, game(131072)), "an older update beside the newest one is no difference: the game starts the newest");
        check(FileChoice.ALL.holds(game(131072, D1, D2), game(0, D1, D2)), "the update file gone since: the .nup stays, never the base");
        check(FileChoice.ALL.holds(game(131072), game(65536)), "only an older update file left: the .nup's newer one stays");
        check(none.holds(game(131072), Collections.<Reimport.Part>emptyList()) && none.holds(Collections.<Reimport.Part>emptyList(), files), "files or a .nup that cannot be read: as it was");

        // direct NSP/XCI takes the newest update and every DLC: only a choice that takes the same goes that way (asAll), else a .nup that honours it
        List<FileChoice> anyUpdate = Arrays.asList(FileChoice.ALL, new FileChoice(FileChoice.ANY, Collections.<String>emptyList()));
        for (FileChoice c : anyUpdate) check(c.asAll(game(131072, D1, D2)) && c.asAll(Collections.<Reimport.Part>emptyList()), "nothing picked: everything");
        check(new FileChoice(131072, Collections.<String>emptyList()).asAll(two), "the newest of two updates picked");
        check(!new FileChoice(65536, Collections.<String>emptyList()).asAll(two), "the older of two updates picked");
        check(!new FileChoice(65536, Collections.<String>emptyList()).asAll(game(131072)), "a version the files do not hold");
        check(!none.asAll(game(131072, D1)), "no update, and the files hold one");
        check(none.asAll(game(0, D1, D2)), "no update, and the files hold none");
        check(!new FileChoice(FileChoice.ANY, Arrays.asList(D1)).asAll(game(131072, D1, D2)), "a DLC of the files left out");
        check(new FileChoice(FileChoice.ANY, Arrays.asList("0100152000023009")).asAll(game(131072, D1, D2)), "a DLC left out that the files do not hold");
        check(!none.asAll(Collections.<Reimport.Part>emptyList()) && !new FileChoice(FileChoice.ANY, Arrays.asList(D1)).asAll(Collections.<Reimport.Part>emptyList()),
                "files that cannot be read with a choice: a .nup");

        // one file that holds the game, its update and its DLC is one input
        File one = new File("one.nsp");
        BuildRequest r = new BuildRequest("0100152000022000", "Game", one, one, Arrays.asList(one, new File("dlc.nsp"), one), null, null);
        check(r.inputs().equals(Arrays.asList(one, new File("dlc.nsp"))), "each file once, the base first: " + r.inputs());

        // a dump folder as the base skips the import, which alone takes in separate files: they are left out, and the build says so (#2494)
        try {
            File dir = java.nio.file.Files.createTempDirectory("leftout").toFile(), dump = new File(dir, "Game"), direct = new File(dir, "direct");
            File upd = new File(dir, "update.nsp"), dlc = new File(dir, "dlc.nsp"), manifest = new File(direct, "nsp-direct.tsv");
            check(dump.mkdir() && direct.mkdir() && manifest.createNewFile(), "the folders");
            BuildRequest f = new BuildRequest("0100152000022000", "Game", dump, upd, Arrays.asList(dlc), null, null);
            check(f.leftOut().equals(Arrays.asList(upd, dlc)), "a dump folder: its update and DLC files are left out: " + f.leftOut());
            check(f.leftOutNote().startsWith(" Its update and DLC files beside it were not taken in: a game built from a dump folder"), f.leftOutNote());
            f.update = null;
            check(f.leftOutNote().startsWith(" Its DLC files beside it"), "only DLC: " + f.leftOutNote());
            f.update = upd; f.dlcs.clear();
            check(f.leftOutNote().startsWith(" Its update file beside it"), "only the update: " + f.leftOutNote());
            f.update = null;
            check(f.leftOut().isEmpty() && f.leftOutNote().isEmpty(), "a dump folder alone: nothing left out");
            for (File base : new File[] {new File(dir, "game.nsp"), new File(dir, "game.xci"), new File(dir, "Game.nup"), direct}) {
                BuildRequest g = new BuildRequest("0100152000022000", "Game", base, upd, Arrays.asList(dlc), null, null);
                check(g.leftOut().isEmpty() && g.leftOutNote().isEmpty(), "the import, a .nup's Import again or direct NSP/XCI take them: " + base.getName());
            }
            check(manifest.delete() && direct.delete() && dump.delete() && dir.delete(), "cleanup");
        } catch (java.io.IOException e) {
            throw new AssertionError(e);
        }
        System.out.println("ok");
    }
}
