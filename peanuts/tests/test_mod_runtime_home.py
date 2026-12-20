"""ModRuntime.home resolution for picked .nup stand-in paths (PickedNup/PickedPath) vs normal builds."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
JAVA = REPO / 'android/app/src/main/java/dev/peanuts'
SRCS = [
    JAVA / 'build/Compressed.java',
    JAVA / 'build/NspDirect.java',
    JAVA / 'mods/ModRuntime.java',
    JAVA / 'mods/ModStore.java',
    JAVA / 'mods/ModImporter.java',
    JAVA / 'mods/ModShaders.java',
    JAVA / 'mods/ModPort.java',
    JAVA / 'mods/PortInstall.java',
    JAVA / 'mods/Sarc.java',
    JAVA / 'mods/Msbt.java',
    JAVA / 'mods/Bntx.java',
    JAVA / 'mods/Bflan.java',
    JAVA / 'mods/Bflyt.java',
]

CTX_STUB = """package android.content;
import java.io.File;
public class Context { public File getFilesDir() { return null; } }
"""

PREFS_STUB = """package dev.peanuts;
import android.content.Context;
import java.io.File;
public final class PeanutsPrefs {
    public static File buildGameDir(Context c, String id) { return null; }
}
"""

IMPORTER_STUB = """package dev.peanuts.build;
public final class Importer {
    public static final String CLASS = "dev.peanuts.importer.Native";
    static String lastError() { return ""; }
}
"""

RUNNER = """package dev.peanuts.mods;
import java.io.File;
public final class ModRuntimeHomeTest {
    private static void check(boolean ok, String msg) {
        if (!ok) throw new AssertionError(msg);
    }
    public static void main(String[] args) throws Exception {
        File root = new File(args[0]);
        File buildDir = new File(root, "builds/0100ABF008968000");
        File planned = new File(root, "packs");

        // 1. Existing .nup on storage -> its parent folder
        File nupDir = new File(root, "games/Sword");
        nupDir.mkdirs();
        File nup = new File(nupDir, "Sword.nup");
        nup.createNewFile();
        check(nupDir.equals(ModRuntime.resolveHome(nup, false, buildDir, planned)), "existing .nup uses parent");

        // 2. Existing folder dump -> the folder itself
        File dumpDir = new File(root, "games/SwordDump");
        dumpDir.mkdirs();
        check(dumpDir.equals(ModRuntime.resolveHome(dumpDir, false, buildDir, planned)), "existing dump dir uses itself");

        // 3. Existing direct NSP folder -> its parent folder
        File directParent = new File(root, "builds/direct_game");
        File directDir = new File(directParent, "direct");
        directDir.mkdirs();
        new File(directDir, "nsp-direct.tsv").createNewFile();
        check(directParent.equals(ModRuntime.resolveHome(directDir, false, buildDir, planned)), "direct NSP uses parent");

        // 4. Picked .nup stand-in (file does NOT exist on disk by design) -> picked/<key>/ parent, matching GameActivity
        File pickedKeyDir = new File(root, "app/picked/0123456789abcdef");
        File pickedStandIn = new File(pickedKeyDir, "Sword.nup");
        check(!pickedStandIn.exists(), "stand-in must not exist on disk");
        check(pickedKeyDir.equals(ModRuntime.resolveHome(pickedStandIn, true, buildDir, planned)),
              "picked .nup stand-in must use its parent folder, not buildDir/plannedHome");

        // 5. Unbuilt or missing non-picked game -> buildDir if set, else plannedHome
        File missing = new File(root, "gone/Sword.nup");
        check(buildDir.equals(ModRuntime.resolveHome(missing, false, buildDir, planned)), "missing non-picked falls back to buildDir");
        check(planned.equals(ModRuntime.resolveHome(null, false, null, planned)), "null builtGame and buildDir falls back to plannedHome");

        // 6. Mods an earlier Mods page kept for a picked .nup in the build folder's <title ID> move to its home, once
        File oldMod = new File(buildDir, "mods/Run/romfs/a.bin");
        oldMod.getParentFile().mkdirs();
        oldMod.createNewFile();
        check(ModRuntime.adoptMods(buildDir, pickedKeyDir), "the build folder's mods move to the picked game's home");
        check(new File(pickedKeyDir, "mods/Run/romfs/a.bin").isFile() && !new File(buildDir, "mods").exists(), "moved, not copied");
        new File(buildDir, "mods/Other").mkdirs();
        check(!ModRuntime.adoptMods(buildDir, pickedKeyDir), "never over mods the home has");

        // 7. ... but not from a folder where a game of its own lives (its .nup, or a direct NSP folder): those mods are that game's
        File withNup = new File(root, "builds/0100000000000001");
        new File(withNup, "mods/Mine").mkdirs();
        new File(withNup, "Game.nup").createNewFile();
        check(!ModRuntime.adoptMods(withNup, new File(root, "app/picked/1111111111111111")), "a built .nup keeps its mods");
        File withDirect = new File(root, "builds/0100000000000002");
        new File(withDirect, "mods/Mine").mkdirs();
        new File(withDirect, "direct").mkdirs();
        new File(withDirect, "direct/nsp-direct.tsv").createNewFile();
        check(!ModRuntime.adoptMods(withDirect, new File(root, "app/picked/2222222222222222")), "a direct NSP keeps its mods");
        System.out.println("ok");
    }
}
"""


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class ModRuntimeHomeJvmTest(unittest.TestCase):
    def test_resolve_home_matches_game_activity_for_picked_nup(self):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            stubs = tmp / 'stubs'
            (stubs / 'android/content').mkdir(parents=True)
            (stubs / 'dev/peanuts/mods').mkdir(parents=True)
            (stubs / 'dev/peanuts/build').mkdir(parents=True)
            ctx = stubs / 'android/content/Context.java'
            prefs = stubs / 'dev/peanuts/PeanutsPrefs.java'
            imp = stubs / 'dev/peanuts/build/Importer.java'
            runner = stubs / 'dev/peanuts/mods/ModRuntimeHomeTest.java'
            ctx.write_text(CTX_STUB, encoding='utf-8')
            prefs.write_text(PREFS_STUB, encoding='utf-8')
            imp.write_text(IMPORTER_STUB, encoding='utf-8')
            runner.write_text(RUNNER, encoding='utf-8')
            classes = tmp / 'classes'
            classes.mkdir()
            cmd = ['javac', '-encoding', 'UTF-8', '-d', str(classes), str(ctx), str(prefs), str(imp), str(runner)] + [str(s) for s in SRCS]
            c = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            work = tmp / 'work'
            work.mkdir()
            r = subprocess.run(['java', '-cp', str(classes), 'dev.peanuts.mods.ModRuntimeHomeTest', str(work)],
                               capture_output=True, text=True, timeout=60)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), 'ok')


class ModRuntimeHomeWiringTest(unittest.TestCase):
    def test_picked_nup_reflection_matches_picked_nup_signature(self):
        picked = (REPO / 'android/app/src/main/java/dev/nxnative/android/PickedNup.java').read_text(encoding='utf-8')
        runtime = (JAVA / 'mods/ModRuntime.java').read_text(encoding='utf-8')
        self.assertIn('static boolean is(Context c, File f)', picked)
        self.assertIn('dev.nxnative.android.PickedNup', runtime)
        self.assertIn('getDeclaredMethod("is", Context.class, File.class)', runtime)


if __name__ == '__main__':
    unittest.main()
