"""Peanuts Local: no device address in a run log's start lines. nxlaunch.c writes every start line ("[nxlaunch] env KEY=VALUE") into the run log, and a
join's DM_COOP holds the host's address; log_env puts <lan> for it by the host log's own rule (pn_local_ipv4_at, tested by dm/host/tests t_peanuts_local.c).
The C part compiles the production log_env block against the production header."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
NXLAUNCH = ROOT / 'android/app/src/main/cpp/nxlaunch.c'
HEADER = ROOT / 'dm/peanuts/peanuts_local.h'
BEGIN = '// PEANUTS begin: a start line into the run log'


def block(text):
    a = text.index(BEGIN)
    return text[a:text.index('// PEANUTS end', a)]


class Wiring(unittest.TestCase):
    def test_start_lines_go_through_log_env(self):
        launch = NXLAUNCH.read_text(encoding='utf-8')
        self.assertIn('#include "../../../../../dm/peanuts/peanuts_local.h"', launch)
        start = launch[launch.index('JNIEXPORT jint JNICALL Java_dev_nxnative_android_Native_start('):]
        start = start[:start.index('\n}\n')]
        self.assertIn('log_env(kv, eq + 1);', start)
        self.assertNotIn('"[nxlaunch] env %s=%s', start)


class LogEnv(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_addresses_masked(self):
        # the address is put together from numbers: no private address written out in the repository (AGENTS.md)
        host = '.'.join(map(str, (192, 168, 7, 23)))
        cases = [('DM_COOP', f'join:{host}:47600', 'join:<lan>:47600'),
                 ('DM_COOP', 'auto', 'auto'),
                 ('DM_COOP_ROOM', '', ''),
                 ('DM_COOP', f'join:{".".join(map(str, (10, 1, 2, 3)))}', 'join:<lan>'),
                 ('NX_GAME_VERSION', '1.2.3.4.5', '1.2.3.4.5'),          # a longer dotted number is not an address
                 ('DM_COOP', 'join:127.0.0.1:47600', 'join:127.0.0.1:47600'),
                 ('DM_COOP_PEERS', f'{host},{host}', '<lan>,<lan>'),
                 ('PN_NEXTENDO_PID', '0123456789abcdef', '(hidden)'),          # the Nextendo account, never in a run log
                 ('PN_NEXTENDO_TOKEN', 'eyJhbGciOi.test.token', '(hidden)'),
                 ('PN_NEXTENDO_COUNTRY', 'DE', '(hidden)'),                    # every PN_NEXTENDO_* value: the account's country too
                 ('PN_NEXTENDO_SERVER', '192.0.2.1', '(hidden)')]
        calls = '\n'.join(f'    log_env("{k}", "{v}");' for k, v, _ in cases)
        harness = f'#include <stdio.h>\n#include <string.h>\n#include "{HEADER.as_posix()}"\n' + block(NXLAUNCH.read_text(encoding='utf-8')) + \
            'int main(void) {\n' + calls + '\n    return 0;\n}\n'
        with tempfile.TemporaryDirectory(prefix='run-log-c-') as td:
            src, exe = Path(td) / 'log_env.c', Path(td) / 'log_env'
            src.write_text(harness, encoding='utf-8')
            subprocess.run(['cc', '-std=c11', '-D_POSIX_C_SOURCE=200809L', '-Wall', '-Werror', '-o', str(exe), str(src)], check=True)
            err = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stderr
        self.assertEqual(err.splitlines(), [f'[nxlaunch] env {k}={want}' for k, _, want in cases])


if __name__ == '__main__':
    unittest.main()
