package dev.peanuts.mods;

import java.io.File;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

/** The catalogue's rows (ModCatalog.parse, ModSource.of) and where a mod came from (record, from). Prints "ok" (peanuts/tests/test_mod_catalog.py); args: a work folder */
public final class ModCatalogJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }

    static final String MK = "0100152000022000", SHA = "ab12ab12ab12ab12ab12ab12ab12ab12ab12ab12ab12ab12ab12ab12ab12ab12";

    static List<String[]> rows(String... lines) {
        List<String[]> out = new ArrayList<>();
        for (String l : lines) out.add(l.split("\t", -1));
        return out;
    }

    public static void main(String[] args) throws Exception {
        String[] ctgp = {
            "entry\t" + MK + "\tctgp-deluxe\tname\tCTGP Deluxe",
            "entry\t" + MK + "\tctgp-deluxe\tby\tCTGP Deluxe Team | Port by davdxpx",
            "entry\t" + MK + "\tctgp-deluxe\tsite\thttps://www.ctgpdx.com/",
            "entry\t" + MK + "\tctgp-deluxe\tlicense\tdownload-install",
            "entry\t" + MK + "\tctgp-deluxe\tsource\tpage\thttps://www.ctgpdx.com/download",
            "entry\t" + MK + "\tctgp-deluxe\tkit\tctgpdx",
            "entry\t" + MK + "\tctgp-deluxe\tstatus\t1.1.1\t4.0.1\tport\t2026-11-29\tAYN Thor (Android 13)\tIts cups race\tdavdxpx",
        };
        List<ModCatalog.Entry> l = ModCatalog.parse(rows(ctgp));
        check(l.size() == 1, "one entry");
        ModCatalog.Entry e = l.get(0);
        check(e.name.equals("CTGP Deluxe") && e.kit.equals("ctgpdx") && e.source().kind().equals("page") && e.source().link().equals("https://www.ctgpdx.com/download"),
                "a page: its makers' download page");
        check(e.on("4.0.1").state.equals("port") && e.on("3.0.3") == null, "a status per game version");
        check("davdxpx".equals(e.on("4.0.1").by) && e.by.endsWith("Port by davdxpx"), "who ported it and who tried it");

        List<String> more = new ArrayList<>(java.util.Arrays.asList(ctgp));
        more.add("entry\t" + MK + "\tctgp-deluxe\tpicture\thttps://example.org/x.png");   // a later field
        more.add(2, "entry\t" + MK + "\tctgp-deluxe\tsource\tgb\t200001");   // a later kind of source, before the page
        more.add("entry\t" + MK + "\tother\tname\tOther");
        more.add("entry\t" + MK + "\tother\tby\tOther maker");
        more.add("entry\t" + MK + "\tother\tsource\turl\thttps://github.com/o/r/releases/download/v1/m.zip\t" + SHA + "\t1427879\tm.zip");
        more.add("entry\t" + MK + "\tother\tsource\tpage\thttps://example.org/other");
        more.add("entry\t" + MK + "\tother\tstatus\t1.0.0\t4.0.1\tworks\t2026-12-04\tAYN Thor (Android 13)\tKart and its parts");
        l = ModCatalog.parse(rows(more.toArray(new String[0])));
        check(l.size() == 2 && l.get(0).source().kind().equals("page"), "a later field and a later source kind are passed over");
        check(l.get(1).sources.size() == 1 && l.get(1).source().kind().equals("page"), "a file to download is a kind this app passes over: it downloads no mod itself");
        check(l.get(1).on("4.0.1").by == null, "a status without who tried it");
        List<String> fileOnly = new ArrayList<>(more);
        fileOnly.remove("entry\t" + MK + "\tother\tsource\tpage\thttps://example.org/other");
        check(ModCatalog.parse(rows(fileOnly.toArray(new String[0]))).size() == 1, "an entry with only a file to download is left out");

        check(ModCatalog.parse(rows(ctgp[0], ctgp[1], ctgp[4])).isEmpty(), "no status: left out");
        check(ModCatalog.parse(rows(ctgp[0], ctgp[4], ctgp[6])).isEmpty(), "no makers: left out");
        check(ModCatalog.parse(rows(ctgp[0], ctgp[1], ctgp[4], ctgp[6])).size() == 1, "no site: kept, the by line names the source's host");
        check(ModCatalog.parse(rows(ctgp[0], ctgp[1], ctgp[6])).isEmpty(), "no source this app knows: left out");
        List<String> bad = new ArrayList<>(more);
        bad.add("entry\t" + MK + "\tother\tsource\tpage\thttp://plain.example.org/other");
        l = ModCatalog.parse(rows(bad.toArray(new String[0])));
        check(l.size() == 1 && l.get(0).id.equals("ctgp-deluxe"), "an entry with a link that is not https is left out, and no other");
        check(ModCatalog.parse(rows("entry\tnot-a-title\tx\tname\tX", "mod\t" + MK + "\tx\tY")).isEmpty(), "other rows and broken ones are not entries");

        File mod = new File(args[0], "CTGP Deluxe");
        mod.mkdirs();
        check(ModCatalog.from(mod) == null, "no record yet");
        ModCatalog.record(mod, e, e.source(), "2026-12-04");
        String[] from = ModCatalog.from(mod);
        check(from != null && from[0].equals(MK) && from[1].equals("ctgp-deluxe"), "where it came from");
        String text = new String(Files.readAllBytes(new File(mod, ModCatalog.SOURCE).toPath()), "UTF-8");
        check(text.contains("source\tpage\thttps://www.ctgpdx.com/download\n") && !text.contains("sha256") && !new File(mod, ModCatalog.SOURCE + ".part").exists(), "its record, nothing beside");
        System.out.println("ok");
    }
}
