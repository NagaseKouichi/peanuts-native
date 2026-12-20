"""Online play: the Nextendo game token the host puts into the id_token unescaped (dm/peanuts/net/pn_account.c). It is checked where it comes in, from the
launcher's start lines and from a renewal during the run (Native.nextendoToken -> nxlaunch.c -> nxhost_nextendo_token), and swapped under a lock.
The C part compiles the production token_ok against a stand-in for g_nex."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
ACCOUNT = ROOT / 'dm/peanuts/net/pn_account.c'
NXLAUNCH = ROOT / 'android/app/src/main/cpp/nxlaunch.c'
NATIVE = ROOT / 'android/app/src/main/java/dev/nxnative/android/Native.java'


def function(text, head):
    a = text.index(head)
    return text[a:text.index('\n}\n', a) + 3]


class Wiring(unittest.TestCase):
    def test_renewal_reaches_the_host(self):
        self.assertIn('static native void nextendoToken(String token);', NATIVE.read_text(encoding='utf-8'))
        launch = NXLAUNCH.read_text(encoding='utf-8')
        jni = function(launch, 'JNIEXPORT void JNICALL Java_dev_nxnative_android_Native_nextendoToken(')
        self.assertIn('#pragma weak nxhost_nextendo_token', launch)
        self.assertIn('if (!token || !nxhost_nextendo_token) return;', jni)
        self.assertNotIn('fprintf', jni)   # never logged on the way
        account = ACCOUNT.read_text(encoding='utf-8')
        renew = function(account, '__attribute__((visibility("default"))) void nxhost_nextendo_token(const char *t) {')
        self.assertIn('if (!token_ok(t))', renew)
        self.assertIn('pthread_mutex_lock(&g_nex_mu)', renew)
        self.assertNotIn('g_id_once', renew)   # a renewal before start must not settle the account on an empty environment
        init = function(account, 'static void id_init(void) {')
        self.assertIn('if (!g_renewed && token_ok(t))', init)   # nor does the start line's older token replace a renewed one
        self.assertIn('g_pid = strtoull(p, NULL, 10);', init)   # the launcher writes the PID in decimal: base 0 read a leading 0 as octal
        self.assertNotIn('%s", t)', renew.replace('snprintf(g_nex, sizeof g_nex, "%s", t)', ''))   # the token goes into g_nex only, never into a log line
        make = function(account, 'static int make_token(char *out, size_t cap) {')
        self.assertIn('memcpy(nex, g_nex, sizeof nex)', make)
        self.assertNotIn('g_nex)', make.replace('sizeof g_nex', ''))   # the id_token takes the copy made under the lock


class TokenOk(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_checked(self):
        ok = function(ACCOUNT.read_text(encoding='utf-8'), 'static int token_ok(const char *t) {')
        # as C string literals: a quote, a backslash, a space, a tab and DEL are refused; 2047 characters fit g_nex, 2048 do not
        cases = [('nx2.abcDEF-123_xyz', 1), ('', 0), ('a\\"b', 0), ('a\\\\b', 0), ('a b', 0), ('a\\tb', 0), ('a\\177b', 0), ('x' * 2047, 1), ('x' * 2048, 0)]
        calls = '\n'.join(f'    printf("%d\\n", token_ok("{t}"));' for t, _ in cases[:-2]) + \
            '\n    { static char big[2049]; memset(big, \'x\', 2047); printf("%d\\n", token_ok(big)); memset(big, \'x\', 2048); printf("%d\\n", token_ok(big)); }' + \
            '\n    printf("%d\\n", token_ok(NULL));'
        harness = '#include <stdio.h>\n#include <string.h>\nstatic char g_nex[2048];\n' + ok + 'int main(void) {\n' + calls + '\n    return 0;\n}\n'
        with tempfile.TemporaryDirectory(prefix='token-ok-') as td:
            src, exe = Path(td) / 'token_ok.c', Path(td) / 'token_ok'
            src.write_text(harness, encoding='utf-8')
            subprocess.run(['cc', '-std=c11', '-Wall', '-Werror', '-o', str(exe), str(src)], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.split()
        self.assertEqual(out, [str(want) for _, want in cases] + ['0'])


if __name__ == '__main__':
    unittest.main()
