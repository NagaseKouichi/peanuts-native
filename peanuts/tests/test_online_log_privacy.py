"""Online play's run log, which players share on issues (dm/peanuts/net): nothing of the Nextendo account in it. nxlaunch.c's log_env hides every PN_NEXTENDO_* value
(test_local_run_log.py), pn_account.c names no country, and pn_ssl.c's first_line logs a request's method and path with no query and with each segment that may
name a player or an account as <id>. The C part compiles the production first_line with the address and undefined-behaviour sanitizers."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SSL = ROOT / 'dm/peanuts/net/pn_ssl.c'
ACCOUNT = ROOT / 'dm/peanuts/net/pn_account.c'


class Account(unittest.TestCase):
    def test_no_country_in_the_log(self):
        t = ACCOUNT.read_text(encoding='utf-8')
        body = t[t.index('LoadCachedNintendoAccountInfoEPNS0_25CachedNintendoAccountInfoERKNS0_10UserHandleEPvm'):]
        body = body[:body.index('\n}\n')]
        for line in body.splitlines():
            if 'LOG(' in line:
                self.assertNotRegex(line, r'LOG\([^;]*,\s*cc\s*[,)]', line)   # the country's value as an argument (cc && ... as a test is fine)


class FirstLine(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_paths(self):
        t = SSL.read_text(encoding='utf-8')
        block = t[t.index('static int id_like('):t.index('\n}\n', t.index('static void first_line(')) + 3]
        cases = [
            ('GET /v1/users/1234567890/friends?token=abc HTTP/1.1\r\nHost: x\r\n', 1, 'GET /v1/users/<id>/friends'),
            ('POST /api/nex-token HTTP/1.1\r\n', 1, 'POST /api/nex-token HTTP/1.1'),
            ('PUT /a/0123456789abcdef0123/b HTTP/1.1\r\n', 1, 'PUT /a/<id>/b HTTP/1.1'),
            ('DELETE /friends/987654 HTTP/1.1\r\n', 1, 'DELETE /friends/<id> HTTP/1.1'),
            ('HTTP/1.1 200 OK\r\n', 0, 'HTTP/1.1 200 OK'),
            ('DELE', 1, None),                     # shorter than "DELETE ": not read past the end
            ('PATCH /x HTTP/1.1\r\n', 1, None),     # not a method it logs
            ('GET /' + 'a/' * 200 + ' HTTP/1.1', 1, 'BOUNDED'),
        ]
        calls = []
        for i, (data, request, _) in enumerate(cases):
            esc = data.replace('\\', '\\\\').replace('"', '\\"').replace('\r', '\\r').replace('\n', '\\n')
            calls.append(f'    {{ const char s[] = "{esc}"; char *b = malloc(sizeof s - 1); memcpy(b, s, sizeof s - 1); printf("%d:", {i}); '
                         f'first_line("request to", &c, b, sizeof s - 1, {request}); printf("|\\n"); free(b); }}')
        harness = ('#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n'
                   'typedef struct { unsigned long long id; char host[16]; } conn_t;\n'
                   '#define LOG(...) printf(__VA_ARGS__)\n' + block +
                   'int main(void) {\n    conn_t c = {7, "h"};\n' + '\n'.join(calls) + '\n    return 0;\n}\n')
        with tempfile.TemporaryDirectory(prefix='first-line-') as td:
            src, exe = Path(td) / 'first_line.c', Path(td) / 'first_line'
            src.write_text(harness, encoding='utf-8')
            subprocess.run(['cc', '-std=c11', '-Wall', '-Werror', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-o', str(exe), str(src)], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout
        got = dict(line.split(':', 1) for line in out.splitlines())
        for i, (_, _, want) in enumerate(cases):
            line = got[str(i)].rstrip('|')
            if want is None:
                self.assertEqual(line, '', cases[i][0])
            elif want == 'BOUNDED':
                self.assertTrue(line.startswith('online: ssl 7 request to h: GET /a/a/') and len(line) < 200, line)
            else:
                self.assertEqual(line, f'online: ssl 7 request to h: {want}', cases[i][0])


if __name__ == '__main__':
    unittest.main()
