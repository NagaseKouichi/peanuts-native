"""The host's LOG macro and the host's own locks (GitHub issue #2314). A game's start hung about once in 10: the main thread logged a StandardAllocator
line (hle_os.c) whose arguments call the game's allocator, which asks svcGetInfo, which takes g_map_lock. At the same time the game's network thread held
g_map_lock in MapPhysicalMemory and logged its alias line (hle_svc.c). LOG took stderr's lock before it evaluated its arguments, so each thread waited for
the lock the other held.

The test takes the LOG definitions from dm/host/dm.h and dm/host/hle_mod.c as they are and compiles each into a harness. There, one thread logs with an
argument that waits for a lock the main thread holds, and the main thread logs while it holds that lock. LOG has to evaluate its arguments before it takes
stderr's lock, so both lines come out. With the old LOG (flockfile, then fprintf) the harness hangs until its watchdog fails it. The harness also checks
that each LOG writes one whole line, with and without arguments, and that die's "FATAL " prefix still joins the message."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCES = [ROOT / 'dm/host/dm.h', ROOT / 'dm/host/hle_mod.c']

HARNESS = r'''
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
@LOG@

static pthread_mutex_t g_map = PTHREAD_MUTEX_INITIALIZER;   /* stands in for hle_svc.c's g_map_lock */
static pthread_mutex_t g_step = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_step_cv = PTHREAD_COND_INITIALIZER;
static int g_in_argument;

/* As the game's StandardAllocator::GetTotalFreeSize: it asks the kernel (svcGetInfo), which takes g_map_lock. It first says it has begun: with a LOG that
   locks stderr before its arguments, its thread holds stderr's lock from then on */
static int free_size_from_guest(void) {
    pthread_mutex_lock(&g_step); g_in_argument = 1; pthread_cond_signal(&g_step_cv); pthread_mutex_unlock(&g_step);
    pthread_mutex_lock(&g_map); pthread_mutex_unlock(&g_map);
    return 7;
}
static void *allocator_thread(void *arg) {
    (void)arg;
    LOG("StandardAllocator::Allocate: heap free %d MiB", free_size_from_guest());
    return NULL;
}
static void on_alarm(int sig) {
    static const char m[] = "HUNG: LOG and a host lock waited for each other\n";
    (void)sig;
    if (write(1, m, sizeof m - 1) < 0) { }
    _exit(3);
}

int main(void) {
    pthread_t t;
    signal(SIGALRM, on_alarm); alarm(5);
    LOG("no arguments");
    LOG("FATAL " "%s %d", "joined", 2);
    pthread_mutex_lock(&g_map);   /* the network thread maps memory: it holds g_map_lock */
    if (pthread_create(&t, NULL, allocator_thread, NULL)) return 2;
    pthread_mutex_lock(&g_step); while (!g_in_argument) pthread_cond_wait(&g_step_cv, &g_step); pthread_mutex_unlock(&g_step);
    LOG("alias region mapped up to %d MiB", 64);   /* it logs while it holds g_map_lock, as MapPhysicalMemory does */
    pthread_mutex_unlock(&g_map);
    pthread_join(t, NULL);
    alarm(0);
    puts("done");
    return 0;
}
'''


def log_define(path):
    """The one #define LOG line of a host source, without its trailing comment."""
    lines = [l for l in path.read_text(encoding='utf-8').splitlines() if re.match(r'\s*#define LOG\(', l)]
    if len(lines) != 1:
        raise AssertionError(f'{path.relative_to(ROOT)}: {len(lines)} LOG definitions, expected 1')
    return re.sub(r'\s+//.*$', '', lines[0])


@unittest.skipUnless(shutil.which('cc'), 'a C compiler required')
class LogLock(unittest.TestCase):
    def run_harness(self, define):
        with tempfile.TemporaryDirectory() as d:
            src, exe = Path(d) / 'h.c', Path(d) / 'h'
            src.write_text(HARNESS.replace('@LOG@', define), encoding='utf-8')
            build = subprocess.run(['cc', '-O1', '-Wall', '-Werror', '-pthread', '-o', str(exe), str(src)], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)

    def test_arguments_run_before_stderr_lock(self):
        for path in SOURCES:
            with self.subTest(source=str(path.relative_to(ROOT))):
                run = self.run_harness(log_define(path))
                self.assertNotIn('HUNG', run.stdout, f'{path.relative_to(ROOT)}: LOG evaluates its arguments with stderr locked (#2314)')
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertEqual(run.stdout, 'done\n')
                self.assertEqual(sorted(run.stderr.splitlines()), sorted([
                    '[dm] no arguments', '[dm] FATAL joined 2', '[dm] alias region mapped up to 64 MiB',
                    '[dm] StandardAllocator::Allocate: heap free 7 MiB']))
                self.assertTrue(run.stderr.endswith('\n'))

    def test_old_definition_hangs(self):
        # The harness tells the two apart: LOG as it was before #2314 hangs it
        old = '#define LOG(...) do { flockfile(stderr); fprintf(stderr, "[dm] " __VA_ARGS__); fputc(\'\\n\', stderr); funlockfile(stderr); } while (0)'
        run = self.run_harness(old)
        self.assertIn('HUNG', run.stdout)
        self.assertEqual(run.returncode, 3)


if __name__ == '__main__':
    unittest.main()
