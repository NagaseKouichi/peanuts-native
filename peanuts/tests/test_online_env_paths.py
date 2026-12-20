"""Play together, contract 3: PN_ONLINE* and PN_NEXTENDO_* come only from the launcher's start lines. Besides GameActivity.guard (test_online_env.py), every other way
a line reaches the game's process leaves them out: the readiness check's environment (Readiness.gameEnv, ReadinessJvmTest), whatever the process holds before
start (nxlaunch.c drop_online_env, compiled and run here), the DM_CTL control lines during the run (hle_hid.c) and a profile's fastboot_env (main.c)."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
NXLAUNCH = ROOT / 'android/app/src/main/cpp/nxlaunch.c'
HID = ROOT / 'dm/host/hle_hid.c'
MAIN = ROOT / 'dm/host/main.c'
READINESS = ROOT / 'android/app/src/main/java/dev/nxnative/android/Readiness.java'


class Wiring(unittest.TestCase):
    def test_start_drops_them_before_its_own_lines(self):
        t = NXLAUNCH.read_text(encoding='utf-8')
        start = t[t.index('JNIEXPORT jint JNICALL Java_dev_nxnative_android_Native_start('):]
        start = start[:start.index('\n}\n')]
        self.assertLess(start.index('drop_online_env();'), start.index('setenv(kv, eq + 1, 1); log_env(kv, eq + 1);'))

    def test_readiness_leaves_them_out(self):
        t = READINESS.read_text(encoding='utf-8')
        body = t[t.index('static String[] gameEnv('):]
        self.assertIn('dev.peanuts.online.OnlineEnv.launcherOnly(k)', body[:body.index('\n    }\n')])

    def test_control_lines_refuse_them(self):
        t = HID.read_text(encoding='utf-8')
        refuse = t.index('if (!strncmp(k, "PN_ONLINE", 9) || !strncmp(k, "PN_NEXTENDO_", 12))')
        handlers = [i for i in range(len(t)) if t.startswith('if (!strncmp(line, "env ", 4)) { char *eq', i)]
        self.assertEqual(len(handlers), 2)
        self.assertTrue(all(refuse < h for h in handlers), 'the refusal comes before both env handlers')
        line = t[refuse:t.index('\n', t.index('\n', refuse) + 1)]
        self.assertIn('(int)strcspn(k, "= "), k', line)   # the key is logged, never the value

    def test_fastboot_refuses_them(self):
        t = MAIN.read_text(encoding='utf-8')
        body = t[t.index('static void fastboot_apply(void) {'):]
        body = body[:body.index('\n}\n')]
        self.assertLess(body.index('!strncmp(kv, "PN_NEXTENDO_", 12)) {'), body.index('setenv(kv, eq + 1, 0)'))


class DropOnlineEnv(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_dropped(self):
        t = NXLAUNCH.read_text(encoding='utf-8')
        a = t.index('extern char **environ;')
        block = t[a:t.index('\n}\n', t.index('static void drop_online_env(void) {')) + 3]
        harness = '#define _GNU_SOURCE\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n' + block + r'''
int main(void) {
    setenv("PN_ONLINE", "1", 1); setenv("PN_ONLINE_UNVERIFIED", "1", 1); setenv("PN_NEXTENDO_SERVER", "192.0.2.1", 1);
    setenv("PN_NEXTENDO_TOKEN", "secret-token", 1); setenv("PN_NET_TRACE", "1", 1); setenv("DM_VK_DRIVER", "system", 1); setenv("XPN_ONLINE", "1", 1);
    drop_online_env();
    const char *keys[] = {"PN_ONLINE", "PN_ONLINE_UNVERIFIED", "PN_NEXTENDO_SERVER", "PN_NEXTENDO_TOKEN", "PN_NET_TRACE", "DM_VK_DRIVER", "XPN_ONLINE"};
    for (unsigned i = 0; i < sizeof keys / sizeof *keys; i++) printf("%s=%s\n", keys[i], getenv(keys[i]) ? getenv(keys[i]) : "-");
    return 0;
}
'''
        with tempfile.TemporaryDirectory(prefix='drop-online-env-') as td:
            src, exe = Path(td) / 'drop.c', Path(td) / 'drop'
            src.write_text(harness, encoding='utf-8')
            subprocess.run(['cc', '-std=c11', '-Wall', '-Werror', '-o', str(exe), str(src)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
        self.assertEqual(r.stdout.split(), ['PN_ONLINE=-', 'PN_ONLINE_UNVERIFIED=-', 'PN_NEXTENDO_SERVER=-', 'PN_NEXTENDO_TOKEN=-',
                                            'PN_NET_TRACE=1', 'DM_VK_DRIVER=system', 'XPN_ONLINE=1'])
        self.assertNotIn('secret-token', r.stderr)   # the key is named, never the value
        self.assertIn('env PN_NEXTENDO_TOKEN was in the process before start: dropped', r.stderr)


if __name__ == '__main__':
    unittest.main()
