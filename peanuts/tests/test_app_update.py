"""The app's own update (dev.peanuts.update, peanuts-docs/development/UPDATES.md): the download that goes on where it stopped and hands out only the release's bytes, what an
APK must be before Android's installer gets it, and the words of every failure (UpdateJvmTest on the JVM, no Android classes). Skipped without a JDK."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
APP = REPO / 'android/app/src'
UPDATE = APP / 'main/java/dev/peanuts/update'
TEST = APP / 'jvmtest/java/dev/peanuts/update/UpdateJvmTest.java'


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class Jvm(unittest.TestCase):
    def test_jvm(self):
        with tempfile.TemporaryDirectory(prefix='appupdate_') as t:
            c = subprocess.run(['javac', '-encoding', 'UTF-8', '-Xlint:all', '-Werror', '-d', t] + [str(UPDATE / f'{n}.java') for n in ('Problem', 'ApkDownload', 'ApkCheck', 'HttpWeb')]
                               + [str(TEST)], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run(['java', '-Djava.io.tmpdir=' + t, '-cp', t, 'dev.peanuts.update.UpdateJvmTest'], capture_output=True, text=True, timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertRegex(r.stdout, r'^ok \d+')


def read(p): return p.read_text(encoding='utf-8')


class Wiring(unittest.TestCase):
    UPDATER = APP / 'main/java/dev/nxnative/android/Updater.java'
    UI = APP / 'main/java/dev/peanuts/ui'

    def test_the_release_takes_no_test_source(self):
        """update.txt and a release in a folder name where an update comes from: never in the release"""
        self.assertIn('if (BuildConfig.NX_RELEASE) return m;', read(self.UPDATER))
        self.assertIn('on = BuildConfig.NX_RELEASE || !o.containsKey("dir") ? null', read(UPDATE / 'TestRelease.java'))
        self.assertIn('if (BuildConfig.NX_RELEASE) return true;', read(self.UI / 'UpdatePage.java'))
        self.assertIn('!BuildConfig.NX_RELEASE', [l for l in read(APP / 'main/java/dev/nxnative/android/MainActivity.java').splitlines() if 'release_page_sample' in l][0])
        self.assertIn('HttpWeb() { this("https"); }', read(UPDATE / 'HttpWeb.java'))
        self.assertIn('new HttpWeb(),', read(UPDATE / 'Updates.java'), 'the app asks over https')

    def test_pictures_follow_github_only(self):
        self.assertIn('allowedImageRedirect(hop == 0 ? null : url, cur, source)', read(APP / 'main/java/dev/nxnative/android/ReleaseImages.java'))

    def test_hooks(self):
        u = read(self.UPDATER)
        for call in ('UpdatePage.onStart(a, peanuts(a), checks(a))', 'UpdatePage.checkNow(a, peanuts(a))', 'UpdatePage.sample(a, offer(u), peanuts(a))', 'Updates.listAnswer(c)'):
            line = [l for l in u.splitlines() if call in l]
            self.assertEqual(len(line), 1, call)
            self.assertIn('// PEANUTS', line[0])
        self.assertRegex(read(APP / 'main/AndroidManifest.xml'), r'<activity android:name="dev\.peanuts\.ui\.UpdatePage"[^\n]*android:exported="false"[^\n]*PEANUTS')
        self.assertIn('UpdatePage.class.getName()', read(self.UI / 'AppScreens.java'), 'the second screen stays with the page')

    def test_install_asks_and_hashes(self):
        """Android's own question always; the bytes the installer gets are hashed as they are written, and nothing runs that the install would end"""
        i = read(UPDATE / 'Install.java')
        self.assertIn('setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_REQUIRED)', i)
        self.assertLess(i.index('if (!got.equals(sha256)) throw'), i.index('s.commit('))
        for what in ('ReuseCheck.gameRunning(c)', 'BuildPipeline.running() != 0', 'ModBuildPipeline.running() != 0'):
            self.assertIn(what, i)
        up = read(UPDATE / 'Updates.java')
        body = up[up.index('public static void install(Activity a)'):]
        self.assertLess(body.index('Install.free(app)'), body.index('Install.commit('))
        self.assertLess(body.index('Install.check(app, apk)'), body.index('Install.commit('))
        self.assertIn('if (resumed && !gone(a)) Updates.ask(a); else waiting = true;', up, 'the question waits for the app to be in front')

    def test_every_next_step_has_its_button(self):
        p, page = read(UPDATE / 'Problem.java'), read(self.UI / 'UpdatePage.java')
        for step in ('AGAIN', 'PAGE', 'STORAGE', 'ANYWAY'):
            self.assertIn(f'Next.{step})', p)
            self.assertIn(f'case {step}:', page)


if __name__ == '__main__':
    unittest.main()
