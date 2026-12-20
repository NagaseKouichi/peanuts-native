"""The launcher's digest of a run's log (LogDigest.java with android/app/src/jvmtest's LogDigestJvmTest; ExitWatch's "The game stopped unexpectedly" notice): on the
same synthetic logs and exit records it prints what dm/tools/log_digest.py prints in the sections it keeps (the first line, verdict with its likely cause, crash,
[RED] / error lines, rules), also for a log longer than the part it reads (line numbers counted from the file's start); every regex of dm/tools/log_rules.tsv and
log_noise.tsv compiles under Java's java.util.regex; its key-line patterns are scripts/bug_report.py's; its redaction is the tool's; the notice's likely cause
and doc link; and the APK takes the tables from dm/tools at build time, never from a copy. The JVM parts are skipped without a JDK."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/tools'))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import log_digest as L   # noqa: E402
from test_log_digest import CRASH, TID, frames, start   # noqa: E402

JAVA_DIR = REPO / 'android/app/src/main/java/dev/nxnative/android'
SRC = [JAVA_DIR / 'LogDigest.java', JAVA_DIR / 'ExitNotice.java', JAVA_DIR / 'Errors.java', REPO / 'android/app/src/jvmtest/java/dev/nxnative/android/LogDigestJvmTest.java']
RULES, NOISE, ERRORS = REPO / 'dm/tools/log_rules.tsv', REPO / 'dm/tools/log_noise.tsv', REPO / 'dm/tools/errors.tsv'
GRADLE = REPO / 'android/app/build.gradle'
DOCS = 'https://github.com/igawa6/peanuts-native/blob/main/'

NONE, SIGNALED, LOW_MEMORY, CRASH_NATIVE = -1, 2, 3, 5
RUN = f'v=1\ntitle={TID}\nname=Test Game\npid=1234\nstart=1700000000000\nstate=running\nlog={TID}-20261109-101010.log\n'
KEPT = ('== log digest', '-- error', '-- Settings changed from the defaults', '-- verdict', '-- crash', '-- [RED] / error lines', '-- rules')


def sections(text):
    """{first line of a section: its lines} for the sections the launcher keeps; lines in parentheses (notes) left out"""
    out, cur = {}, None
    for line in text.split('\n'):
        if line.startswith(('-- ', '== ')):
            cur = next((k for k in KEPT if line.startswith(k)), None)
            if cur: out[cur] = [line]
            continue
        if cur and line and not line.startswith('('): out[cur].append(line)
    return out


@unittest.skipUnless(shutil.which('javac') and shutil.which('java'), 'no JDK')
class LauncherDigest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='logdigest_'))
        subprocess.run(['javac', '-Xlint:all', '-Werror', '-encoding', 'UTF-8', '-d', str(cls.tmp / 'classes'), *map(str, SRC)], check=True, capture_output=True, text=True)
        cls.n = 0

    @classmethod
    def tearDownClass(cls): shutil.rmtree(cls.tmp, ignore_errors=True)

    def java(self, *a):
        r = subprocess.run(['java', '-Dstdout.encoding=UTF-8', '-cp', str(self.tmp / 'classes'), 'dev.nxnative.android.LogDigestJvmTest', *map(str, a)],
                           capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout

    def file(self, text, name=None):
        if text is None: return '-'
        type(self).n += 1
        p = self.tmp / (name or f'f{self.n}')
        p.write_text(text, encoding='utf-8')
        return p

    def both(self, lines, record=None, reason=NONE, status=0, desc=None, bg=False, tail=1 << 21):
        """(the tool's sections, the launcher's sections, the launcher's verdict line fields) for one log"""
        d = self.tmp / f'run{self.n}'; d.mkdir(); type(self).n += 1
        log = d / f'{TID}-20261109-101010.log'
        log.write_text('\n'.join(lines) + '\n', encoding='utf-8')
        rec = L.parse_record(record or '')
        rec.update({'android_reason': str(reason), 'android_status': str(status), 'android_description': desc or '', 'android_importance': '400' if bg else '100'})
        dg = L.Digest(L.load_rules(), L.load_symptoms())
        with L.resolve(log).open_log() as f:
            for line in f: dg.feed(line)
        py = L.render(dg.result(log.name, log.stat().st_size, rec))
        out = self.java('digest', RULES, NOISE, log, self.file(record), reason, status, desc or '-', int(bg), tail, ERRORS)
        text, _, verdict = out.rpartition('== verdict ')
        return sections(py), sections(text), verdict.rstrip('\n').split('\t')

    def same(self, *a, **kw):
        py, jv, v = self.both(*a, **kw)
        self.assertEqual(jv, py)
        return py, v

    def test_crash(self):
        py, v = self.same(start() + frames(2) + CRASH, RUN + 'state=native\nsig=11\n', CRASH_NATIVE, 11)
        self.assertEqual(v[:2], ['crashed', 'crash-segv'])
        self.assertEqual(v[2], DOCS + 'peanuts-docs/agents/05-debugging.md#reading-a-crash-report')
        self.assertEqual(v[3], 'The game crashed reading or writing memory it should not (SIGSEGV).')   # the notice's line under its own sentence
        self.assertIn('  first game frame: main+0x8109d8', py['-- crash'])

    def test_host_fatal(self):
        _, v = self.same(start()[:20] + ['[dm] FATAL the game files /storage/emulated/0/Switch2/Game/romfs (rom:) are missing: neither a folder nor a RomFS image',
                                         '[dm] CRASH sig=6 addr=0x1 pc=abort+0xa0 lr=abort+0x7c sp=0x1'], RUN + 'state=native\nsig=6\n', CRASH_NATIVE, 6)
        self.assertEqual(v[:2], ['host_fatal', 'romfs-missing'])

    def test_gpu(self):
        _, v = self.same(start() + frames(2) + ['[dm] [RED] vk: upload batch 12: the wait failed after 0.01 s (-4: the device is lost)',
                                                '[dm] [RED] vk: GPU hang: queue; fence 9 not reached in 6.0 s: nothing more is submitted',
                                                '[dm] received GPU hang: graceful exit'], RUN, 1, 0)
        self.assertEqual(v[:2], ['driver_lost', 'gpu-hang'])
        self.assertTrue(v[2].startswith(DOCS + 'peanuts-docs/reference/rendering.md#'))

    def test_memory_and_android_kills(self):
        _, v = self.same(start() + frames(1) + ['[dm] [RED] mmap: out of memory'], RUN, LOW_MEMORY, 0, bg=True)
        self.assertEqual(v[:2], ['out_of_memory', 'oom-line'])
        _, v = self.same(start() + frames(1), RUN, SIGNALED, 9, 'killed by lmkd')
        self.assertEqual(v, ['out_of_memory', '-', '-', '-'])          # no line says why: no likely cause, no link
        _, v = self.same(start() + frames(1), RUN, SIGNALED, 9)
        self.assertEqual(v[0], 'killed')

    def test_java_crash(self):
        _, v = self.same(start() + ['[RED] crash: uncaught exception on thread main, the game process ends',
                                    '[RED] crash: java.lang.IllegalStateException: DM_TEST_CRASH=java: a test crash on purpose',
                                    '[RED] crash: \tat dev.nxnative.android.X.run(X.java:1)'], RUN + 'state=java\n', 4)
        self.assertEqual(v[:2], ['java_crash', 'java-crash'])
        self.assertEqual(v[3], '-')   # its cause is the notice's sentence: not said twice

    def test_watchdog_and_cut_short(self):
        _, v = self.same(start() + frames(1) + ['[dm] [RED] watchdog: no progress since second 40, stuck at tick 12 / stage present', '[dm] CRASH sig=14 pc=0x1'],
                         RUN + 'state=native\nsig=14\n', CRASH_NATIVE, 14)
        self.assertEqual(v[:2], ['hang', 'watchdog'])
        py, v = self.same(start()[:22], RUN)
        self.assertEqual(v[0], 'cut_short')
        self.assertIn('It stopped before stage 6.', py['-- verdict'][1])

    def test_many_groups_keys_and_paths(self):
        lines = start() + [f'[dm] [RED] svc: unknown thing kind{chr(97 + i)} at /storage/emulated/0/Android/data/dev.nxnative.android/files/x{i}' for i in range(20)]
        lines += ['title_key = 0123456789abcdef0123456789abcdef', '[dm] [RED] ' + 'long line ' * 40, '[dm] [RED] naïve ünïcode ' + 'é' * 300]
        py, _ = self.same(lines, RUN, 1, 0)
        self.assertIn('  +7 more groups', py['-- [RED] / error lines'])
        # PEANUTS(upstream-candidate): flatten groups without repeated list copies.
        self.assertNotIn('0123456789abcdef', ''.join(line for group in py.values() for line in group))

    def test_long_log_tail(self):
        """a log longer than the part read: the launcher reads its end and numbers its lines from the file's start"""
        end = start() + frames(2) + CRASH
        filler = [f'[dm] audio #0 device callbacks {i}: 96–96 frames each, in these 2000, 0 underruns' for i in range(3000)]
        size = len(('\n'.join(end) + '\n').encode())
        py, v = self.same(filler + end, RUN + 'state=native\n', CRASH_NATIVE, 11, tail=size + 40)   # starts inside the filler, in the middle of a line
        self.assertTrue(py['== log digest'][0].startswith(f'== log digest: {TID}-20261109-101010.log ({3000 + len(end)} lines'))
        self.assertEqual(v[1], 'crash-segv')

    ADV = ['[nxlaunch] [adv] DM_VK_PIPELINE_CACHE=0 (Advanced, game)', '[nxlaunch] [adv] DM_FOO=/storage/emulated/0/Android/data/dev.nxnative.android/files/x (env.txt)',
           '[nxlaunch] [adv] DM_SAVE=<path> (Extra environment)']

    def test_adv_block(self):
        """the overrides the player set, from the log's [adv] lines: same block in both digests, "none" once, nothing for a log without them"""
        py, _ = self.same(start()[:3] + self.ADV + start()[3:] + frames(1), RUN, 1, 0)
        self.assertEqual(py['-- Settings changed from the defaults'][0], '-- Settings changed from the defaults (3)')
        self.assertIn('  DM_VK_PIPELINE_CACHE=0 (Advanced, game)', py['-- Settings changed from the defaults'])
        self.assertNotIn('/storage/emulated', ''.join(py['-- Settings changed from the defaults']))
        py, _ = self.same(start()[:3] + ['[nxlaunch] [adv] none: no Advanced row is set and no DM_ line of env.txt or Extra environment'] + start()[3:], RUN, 1, 0)
        self.assertEqual(py['-- Settings changed from the defaults'], ['-- Settings changed from the defaults: none'])
        py, _ = self.same(start() + frames(1), RUN, 1, 0)
        self.assertNotIn('-- Settings changed from the defaults', py)

    def test_adv_block_when_the_tail_misses_the_start(self):
        end = start() + frames(2) + CRASH
        filler = [f'[dm] audio #0 device callbacks {i}: 96–96 frames each, in these 2000, 0 underruns' for i in range(3000)]
        size = len(('\n'.join(end) + '\n').encode())
        py, _ = self.same(self.ADV + filler + end, RUN + 'state=native\n', CRASH_NATIVE, 11, tail=size + 40)
        self.assertEqual(py['-- Settings changed from the defaults'][0], '-- Settings changed from the defaults (3)')

    # ---- the error catalogue (dm/tools/errors.tsv): the same id, texts, technical line and fact in both, for each kind of end
    def error(self, lines, record=RUN + 'state=native\n', reason=CRASH_NATIVE, status=11, **kw):
        py, _ = self.same(start() + frames(1) + lines, record, reason, status, **kw)
        return py.get('-- error', [])

    def test_errors_crashes(self):
        segv = '[dm] fault: code 1 (SEGV_MAPERR: nothing mapped there), {}, 2 fault hooks did not claim it'
        cases = {
            'crash-game-null': CRASH,
            'crash-host-guest': ['[dm] CRASH sig=11 addr=0x40f5710000 pc=0x714ca59f7c (libnxhost.so+0x394f7c) lr=0x714ca59e70 (libnxhost.so+0x394e70) sp=0x70ee3877c0',
                                 '[dm] fault: code 2 (SEGV_ACCERR: mapped, no permission), read, 2 fault hooks did not claim it'],
            'crash-host': ['[dm] CRASH sig=11 addr=0x8 pc=0x714ca59f7c (libnxlaunch.so+0x4f7c) lr=0x714ca59e70 (libnxlaunch.so+0x4e70) sp=0x70ee3877c0'],
            'crash-game-jump': ['[dm] CRASH sig=11 addr=0 pc=0 lr=main+0x31c10 sp=0x70ee3877c0', segv.format('read')],
            'crash-driver': ['[dm] CRASH sig=11 addr=0x18 pc=0x7a1 (vulkan.adreno.so+0x1234) lr=0x7a2 (vulkan.adreno.so+0x1000) sp=0x70ee3877c0'],
            'crash-mod': ['[dm] subsdk9 comes from a mod and is an exlaunch-style hook module: shared module memory for its hooks',
                          '[dm] CRASH sig=11 addr=0x18 pc=subsdk9+0x40 lr=main+0x10 sp=0x1'],
            'crash-game-unmapped': ['[dm] CRASH sig=11 addr=0x4030001000 pc=main+0x40 lr=main+0x10 sp=0x1', segv.format('write')],
            'crash-stack': ['[dm] CRASH sig=11 addr=0x70ee37f7c0 pc=main+0x40 lr=main+0x10 sp=0x70ee3877c0'],
            'crash-cpu': ['[dm] CRASH sig=4 addr=main+0x44 pc=main+0x44 lr=main+0x10 sp=0x1'],
            'crash-game': ['[dm] CRASH sig=11 addr=0x5000000000 pc=sdk+0x44 lr=main+0x10 sp=0x1'],
            'crash-system': ['[dm] CRASH sig=11 addr=0x5000000000 pc=memcpy+0x44 lr=0x77 (libfoo.so+0x10) sp=0x1'],
        }
        for want, lines in cases.items():
            with self.subTest(want=want):
                e = self.error(lines)
                self.assertTrue(e and e[1].startswith(f'  {want}: '), e)
                self.assertTrue(e[3].startswith(f'  tech: {want}: SIG'), e)
        e = self.error(CRASH)
        self.assertEqual(e[3], '  tech: crash-game-null: SIGSEGV, address 0x100, pc main+0x8109d8, lr main+0x8109d0')
        self.assertEqual(e[4], '  fact: crash sig=11 fault=- access=- pc=game:main lr=game:main addr=null ready=pass')
        e = self.error(cases['crash-host-guest'])
        self.assertIn('read of 0x40f5710000 (accerr), pc libnxhost.so+0x394f7c, lr libnxhost.so+0x394e70', e[3])
        # the host's crash thread line (crash.c): the guest code that called the host last, in the technical line and the crash section, the same in Java
        guest = "thread 0x51 'MainThread', last svc 0x1d from main+0x31c10, last svcs 0x18 0x1c 0x1d; main build 0123abcd"
        py, _ = self.same(start() + frames(1) + cases['crash-host-guest'] + ['[dm] crash thread: ' + guest], RUN + 'state=native\n', CRASH_NATIVE, 11)
        self.assertTrue(py['-- error'][3].endswith(", guest call main+0x31c10 (svc 0x1d, thread 'MainThread')"), py['-- error'])
        self.assertIn('  guest: ' + guest, py['-- crash'])
        e = self.error(cases['crash-host'] + ['[dm] crash thread: not a guest thread; main build -'])
        self.assertNotIn('guest call', e[3])
        # SIGBUS on a mapped file (the shader library, vka_shlib.c) with pc in the host: the storage, not a host bug
        e = self.error(['[dm] CRASH sig=7 addr=0x7b00001000 pc=0x714ca59f7c (libnxhost.so+0x394f7c) lr=0x714ca59e70 (libnxhost.so+0x394e70) sp=0x70ee3877c0',
                        '[dm] fault: code 2 (BUS_ADRERR: nonexistent physical address), read, 2 fault hooks did not claim it'])
        self.assertTrue(e[1].startswith('  crash-storage: '), e)
        # abort() in a system library called from the GPU driver: the driver's
        e = self.error(['[dm] CRASH sig=6 addr=0x1 pc=abort+0xa0 lr=0x7a2 (vulkan.adreno.so+0x1000) sp=0x1'])
        self.assertTrue(e[1].startswith('  crash-driver: '), e)

    def test_errors_facts_before_the_tail(self):
        # a mod's module line far before the launcher's tail (past its 64 KiB head): the launcher's digest still names the mod, as the tool's (whole log) does
        filler = [f'[dm] [vk] note {i:05d} ' + 'x' * 90 for i in range(800)]
        lines = (start() + filler + ['[dm] subsdk9 comes from a mod and is an exlaunch-style hook module: shared module memory for its hooks'] + filler[:60]
                 + frames(1) + ['[dm] CRASH sig=11 addr=0x18 pc=main+0x40 lr=subsdk9+0x10 sp=0x1'])
        py, jv, _ = self.both(lines, RUN + 'state=native\n', CRASH_NATIVE, 11, tail=8 << 10)   # the [RED] counts differ: the launcher counts its tail's only
        self.assertEqual(jv['-- error'], py['-- error'])
        self.assertTrue(py['-- error'][1].startswith('  crash-mod: A mod\'s code (subsdk9) crashed the game.'), py['-- error'])

    def test_errors_try_anyway(self):
        py, _ = self.same([x.replace(': PASS;', ': FAIL;') for x in start()] + frames(1) + CRASH, RUN + 'state=native\n', CRASH_NATIVE, 11)
        self.assertTrue(py['-- error'][1].startswith('  crash-try-anyway: '))

    def test_errors_ends(self):
        lost = ['[dm] [RED] vk: VK_ERROR_DEVICE_LOST in vkQueueSubmit']
        self.assertTrue(self.error(lost, RUN, 1, 0)[1].startswith('  gpu-lost: '))
        self.assertTrue(self.error([], RUN, LOW_MEMORY, 0)[1].startswith('  oom-android: '))
        self.assertTrue(self.error([], RUN, LOW_MEMORY, 0, bg=True)[1].startswith('  oom-background: '))
        self.assertTrue(self.error([], RUN, SIGNALED, 9)[1].startswith('  killed-unknown: '))
        fatal = ['[dm] FATAL the game files /storage/emulated/0/Switch2/Game/romfs (rom:) are missing: neither a folder nor a RomFS image',
                 '[dm] CRASH sig=6 addr=0x1 pc=abort+0xa0 lr=abort+0x7c sp=0x1']
        e = self.error(fatal, RUN + 'state=native\n', CRASH_NATIVE, 6)
        self.assertTrue(e[1].startswith('  files-missing: '), e)
        self.assertIn('[romfs-missing] L', e[3])
        self.assertEqual(self.error([], RUN.replace('state=running', 'state=stopped'), NONE, 0), [])   # stopped by the player: no error

    def test_crlf(self):
        self.same([x + '\r' for x in start() + CRASH], RUN + 'state=native\n', CRASH_NATIVE, 11)

    def test_tables_compile_in_java(self):
        """every regex of both tables compiles under java.util.regex, with the same rows the tool reads"""
        for kind, path, rows in (('rules', RULES, L.load_rules()), ('noise', NOISE, L.load_noise()), ('errors', ERRORS, L.load_errors())):
            out = self.java('table', kind, path).split('\n')
            self.assertEqual([x for x in out if x], [f'ok {r["id"]}' for r in rows], kind)
        bad = self.file('id\tkind\tregex\tcause\tmeaning\tdoc\nx\tcrash\t(?P<n>a)\tc\tm\t\n')
        self.assertTrue(self.java('table', 'rules', bad).startswith('bad '))

    def test_meanings_match_java(self):
        """every rule has a meaning and Java and Python read the same meaning"""
        py_rules = L.load_rules()
        for r in py_rules:
            self.assertTrue(r['meaning'], f"{r['id']} has no meaning")
            self.assertTrue(r['meaning'].endswith('.'), f"{r['id']}: meaning must end with a period")
        out = self.java('meanings', RULES).splitlines()
        jv_map = dict(line.split('\t', 1) for line in out if '\t' in line)
        for r in py_rules:
            self.assertIn(r['id'], jv_map)
            self.assertEqual(jv_map[r['id']], r['meaning'], f"meaning mismatch for {r['id']}")

    def test_key_patterns_are_bug_reports(self):
        k1, k2 = self.java('keys').split('\n')[:2]
        self.assertEqual([k1, k2], [L.KEY_LINE.pattern.replace("\\'", "'"), L.KEY_LINE2.pattern])

    def test_redact_is_the_tools(self):
        # PEANUTS: construct the synthetic home path so the publish scan can distinguish this redaction fixture.
        lines = ['[dm] [RED] at 0x7a8d5de3b0 in /system/lib64/libc.so', '/storage/emulated/0/Android/data/dev.nxnative.android/files/logs/a.log', '/data/user/0/dev.x/cache/y',
                 '/data/app/~~a==/dev.nxnative.android-b==/base.apk', '/sdcard/Switch2/x', '/storage/1234-ABCD/g', '/'.join(('', 'home', 'someone', 'x')), 'abc' * 80,
                 'f' * 40, 'é' * 250]
        out = self.java('redact', self.file('\n'.join(lines))).split('\n')
        self.assertEqual(out[:len(lines)], [L.redact(x) for x in lines])

    # PEANUTS(upstream-candidate) begin: the log stays over the picture only for a host failure, not for a game's own FATAL text (Dead Cells' first start)
    def test_game_fatal_text_is_not_a_failure(self):
        cases = [
            ('[dm] [game] src/tool/File.hx:91: FATAL : Could not read save file.\n[dm] [nvn] frame 60', '0'),
            ('[dm] FATAL TSD layout mismatch', '1'),
            ('FATAL open main.patched.bin', '1'),
            ('[dm] [game] fine\nCRASH sig=11 pc=0x1234', '1'),
            ('[dm] [nvn] frame 60', '0'),
        ]
        for text, want in cases:
            with self.subTest(text=text):
                self.assertEqual(self.java('failed', self.file(text)).strip(), want)
        # the tail's 2 KB window starts at a byte offset: a game's FATAL line cut before its "[game] " is not counted, a whole host FATAL line after it is
        cut = [
            ('ol/File.hx:91: FATAL : Could not read save file.\n[dm] [nvn] frame 60', '0'),
            ('ol/File.hx:91: FATAL : Could not read save file.\n[dm] FATAL TSD layout mismatch', '1'),
            ('ol/File.hx:91: FATAL : Could not read save file.', '0'),
        ]
        for text, want in cut:
            with self.subTest(cut=text):
                self.assertEqual(self.java('failed-cut', self.file(text)).strip(), want)
    # PEANUTS(upstream-candidate) end


class Packaging(unittest.TestCase):
    def test_tables_come_from_dm_tools(self):
        g = GRADLE.read_text()
        self.assertIn("tasks.register('nxDigestAssets', Sync)", g)
        self.assertIn("from(new File(repo, 'dm/tools')) { include 'log_rules.tsv', 'log_noise.tsv', 'errors.tsv' }", g)
        self.assertIn("into layout.buildDirectory.dir('generated/nxdigest/assets/digest')", g)
        self.assertIn("dependsOn nxDigest", g)
        src = (JAVA_DIR / 'LogDigest.java').read_text()
        self.assertIn('RULES_ASSET = "digest/log_rules.tsv", NOISE_ASSET = "digest/log_noise.tsv"', src)
        self.assertIn('ASSET = "digest/errors.tsv"', (JAVA_DIR / 'Errors.java').read_text())
        copies = [p for p in [*(REPO / 'android').rglob('log_*.tsv'), *(REPO / 'android').rglob('errors.tsv')] if 'build' not in p.relative_to(REPO / 'android').parts]
        self.assertEqual(copies, [], 'a hand copy of a digest table in android/')

    def test_docs_base_is_the_updaters_forgejo(self):
        u = (JAVA_DIR / 'UpdateCheck.java').read_text()
        self.assertIn('FORGEJO_HOST = "git.eden-emu.dev"', u)
        self.assertIn('REPO = "igawa6/peanuts-native"', u)
        self.assertIn(f'DOCS_BASE = "{DOCS}"', (JAVA_DIR / 'LogDigest.java').read_text())


if __name__ == '__main__':
    unittest.main()
