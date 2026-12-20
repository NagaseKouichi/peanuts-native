"""A game that holds other programs this app runs is not played from its NSP/XCI directly (#2603): direct reads only program 0's code and RomFS, so SONIC X
SHADOW GENERATIONS' Sonic Generations (program 1) was never built nor found. Its build imports one .nup for all of them, says so on the page, the card and in
the space failure, and a direct folder it replaces goes only once that build has ended ready.
The JVM part runs Profile.otherPrograms (javac/java only, the sources test_nsp_direct_java.py compiles); the rest are source checks."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
MAIN = REPO / 'android/app/src/main/java'
UP = MAIN / 'dev/nxnative/android'
BUILD = MAIN / 'dev/peanuts/build'

PROFILES = '\\n'.join([
    '01005EA01C0FC000\\tSONIC X SHADOW GENERATIONS\\t100\\tdeadbeef0000\\t131072 main=11112222333344445555666677778888',
    '01005EA01C0FC001\\tSONIC X SHADOW GENERATIONS - Sonic Generations\\t100\\tdeadbeef0000\\t131072 main=22223333444455556666777788889999',
    '0100AAAA0000B000\\tOne Program Game\\t100\\tdeadbeef0000\\t131072 main=33334444555566667777888899990000',
])

BUILD_CONFIG_STUB = r'''package dev.nxnative.android;
public final class BuildConfig {
    public static final String NX_PROFILES = "%s";
    public static final String NX_DMSH_VK_CHAIN = "6607c8d19abc";
    public static final String NX_DMSH_VK_ABI = "01b52a48538b";
    public static final String NX_DMSH_VK_ABI_COMPAT = "";
}
''' % PROFILES

RUNNER = r'''package dev.nxnative.android;

public final class ProgramsJvmTest {
    static String ids(java.util.List<Profile> l) {
        StringBuilder s = new StringBuilder();
        for (Profile p : l) s.append(s.length() == 0 ? "" : ",").append(p.titleId);
        return s.toString();
    }
    public static void main(String[] a) {
        System.out.println("sonic=" + ids(Profile.otherPrograms("01005EA01C0FC000")));
        System.out.println("program1=" + ids(Profile.otherPrograms("01005EA01C0FC001")));
        System.out.println("single=" + ids(Profile.otherPrograms("0100AAAA0000B000")));
    }
}
'''


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class OtherPrograms(unittest.TestCase):
    def test_which_games_hold_other_programs(self):
        with tempfile.TemporaryDirectory(prefix='nspdirect_programs_') as tmp:
            root = Path(tmp)
            classes = root / 'classes'
            classes.mkdir()
            (root / 'BuildConfig.java').write_text(BUILD_CONFIG_STUB, encoding='utf-8')
            (root / 'ProgramsJvmTest.java').write_text(RUNNER, encoding='utf-8')
            (root / 'Importer.java').write_text('package dev.peanuts.build;\nfinal class Importer {\n    static final String CLASS = "dev.peanuts.importer.Native";\n'
                                                '    static String lastError() { return ""; }\n}\n', encoding='utf-8')
            srcs = [BUILD / 'Compressed.java', BUILD / 'NspDirect.java',
                    *(UP / f'{n}.java' for n in ('Nup', 'Nsp', 'Zstd', 'Pack', 'DumpLayout', 'BuildCheck', 'RomfsCheck', 'Profile', 'ShaderLibs')),
                    root / 'BuildConfig.java', root / 'ProgramsJvmTest.java', root / 'Importer.java']
            c = subprocess.run(['javac', '-encoding', 'UTF-8', '-d', str(classes), *map(str, srcs)], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stdout + c.stderr)
            r = subprocess.run(['java', '-cp', str(classes), 'dev.nxnative.android.ProgramsJvmTest'], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            out = dict(line.split('=', 1) for line in r.stdout.split())
            self.assertEqual(out['sonic'], '01005EA01C0FC001', 'program 0 of a game with another program: a .nup')
            self.assertEqual(out['program1'], '', 'a program n > 0 is no game of its own here')
            self.assertEqual(out['single'], '', 'a game of one program may still be played directly')


class Wiring(unittest.TestCase):
    def read(self, p):
        return Path(p).read_text(encoding='utf-8')

    def test_the_build_imports_a_nup_and_says_why(self):
        svc = self.read(BUILD / 'BuildService.java')
        takes = svc[svc.index('private boolean directTakes(BuildRequest r, List<File> inputs) {'):svc.index('private File runDirectExtract(')]
        first, choice = takes.index('String others = BuildPipeline.otherPrograms(r.titleId);'), takes.index('if (r.take.all()) return true;')
        self.assertLess(first, choice, 'other programs are asked first: even a choice direct gives goes to a .nup')
        self.assertIn('nupForPrograms = others;\n            return false;', takes[first:choice])
        imp = svc[svc.index('private File importNup('):]
        self.assertIn('"One .nup for all of its games, about " + Reimport.size(nupBytes) + ". "', imp, 'the import card says why and how big')
        self.assertIn('forAll + Compressed.stepText(step, done, total)', imp)
        space = imp[imp.index('if (!again) {'):imp.index('long importStart')]
        self.assertIn('". Nothing was written."', space, 'the first import stops before anything is written when it does not fit')
        self.assertIn('It needs a .nup because it holds other games too', space, 'and the space failure says why a .nup is made')
        self.assertIn('" It plays from one .nup"', svc, 'the ready card says it too')
        pipe = self.read(BUILD / 'BuildPipeline.java')
        self.assertIn('public static String otherPrograms(String titleId) { return Upstream.otherPrograms(titleId); }', pipe)
        up = self.read(BUILD / 'Upstream.java')
        self.assertIn('call(k("Profile"), null, "otherPrograms", new Class<?>[] {String.class}, titleId)', up)
        self.assertRegex(self.read(UP / 'Profile.java'), r'\n    static List<Profile> otherPrograms\(String titleId\) \{', 'the name Upstream reaches by reflection')

    def test_the_direct_folder_goes_only_after_a_ready_build(self):
        svc = self.read(BUILD / 'BuildService.java')
        self.assertNotIn('NspDirect.deleteDirectDir(r.base)', svc, 'never right after the import: the build of the .nup may still fail')
        imp = svc[svc.index('private File stepImport(BuildRequest r) throws IOException {'):svc.index('private boolean directTakes(')]
        self.assertIn('File nup = runNupImport(r, desired, dir, out, false, dir, packVolume);\n            directToDrop = r.base;', imp)
        run = svc[svc.index('private String[] run(BuildRequest r, String place) {'):svc.index('private static String category(IOException e) {')]
        self.assertIn('directToDrop = null;', run[:run.index('logStart(r);')], 'each run starts with nothing to drop')
        ready, drop = run.index('ok = true;'), run.index('NspDirect.deleteDirectDir(directToDrop);')
        self.assertLess(ready, drop, 'deleted only once the build has ended ready')
        self.assertEqual(svc.count('NspDirect.deleteDirectDir('), 1, 'no other place deletes a direct folder')

    def test_the_page_says_it(self):
        g = self.read(MAIN / 'dev/peanuts/ui/GameSheet.java')
        self.assertIn('|| !directChoiceOk() || nupForPrograms() != null) return false;', g, 'the page never says direct for such a game')
        self.assertIn('"One .nup for all of its games first, " + forAll', g, 'the Build tile says why and how big')
        self.assertIn('" It holds other games too, which need a .nup: Rebuild makes one from your files first ("', g)
        self.assertIn('removes the direct folder once the build is ready.', g)
        self.assertNotIn('and removes the direct folder.")', g)


if __name__ == '__main__':
    unittest.main()
