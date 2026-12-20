"""Force a texture upload worker to resume its claim in a smaller batch."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

SOURCE = Path(__file__).resolve().parents[2] / "gfx/vk_android/vka_tex.c"

PRELUDE = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>

typedef int nvn_texdesc;
#define VKA_ENV(key, fallback) 1
#define vka_fp_host(name) ((void)0)

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static _Thread_local int caller;
static int parked, resume, resumed;
static unsigned calls[2][4];

static void before_claim(uint32_t next) {
    if (next != 3) return;
    pthread_mutex_lock(&mu);
    if (caller) {
        while (!parked) pthread_cond_wait(&cv, &mu);
    } else if (!parked) {
        parked = 1;
        pthread_cond_broadcast(&cv);
        while (!resume) pthread_cond_wait(&cv, &mu);
    }
    pthread_mutex_unlock(&mu);
}

static void after_claim(int success) {
    if (caller) return;
    pthread_mutex_lock(&mu);
    if (resume && !success) {
        resumed = 1;
        pthread_cond_broadcast(&cv);
    }
    pthread_mutex_unlock(&mu);
}

#undef atomic_compare_exchange_weak
#define atomic_compare_exchange_weak(slot, expected, desired) __extension__ ({ \
    before_claim((uint32_t)(desired)); \
    int claimed = atomic_compare_exchange_strong(slot, expected, desired); \
    after_claim(claimed); \
    claimed; \
})

static int nvn_deswizzle_rows(const nvn_texdesc *batch, unsigned level, unsigned layer,
                             const void *src, void *dst, size_t pitch, uint32_t part, uint32_t end) {
    (void)level; (void)layer; (void)src; (void)dst; (void)pitch; (void)end;
    pthread_mutex_lock(&mu);
    calls[*batch][part]++;
    if (*batch == 1 && part == 1) {
        // Both claims in batch B are now taken. Release the helper from batch A.
        resume = 1;
        pthread_cond_broadcast(&cv);
        while (!resumed) pthread_cond_wait(&cv, &mu);
    } else if (*batch == 1 && part == 2) {
        resumed = 1;
        pthread_cond_broadcast(&cv);
    }
    pthread_mutex_unlock(&mu);
    return 0;
}
"""

MAIN = r"""
int main(void) {
    const nvn_texdesc batch_a = 0, batch_b = 1;
    up_part a[4] = {0}, b[3] = {0};
    int fail;
    caller = 1;
    for (unsigned i = 0; i < 4; i++) a[i] = (up_part){.d = &batch_a, .y0 = i};
    // The extra element makes an invalid index observable without an invalid memory access.
    for (unsigned i = 0; i < 3; i++) b[i] = (up_part){.d = &batch_b, .y0 = i};
    assert(up_parallel(a, 4, &fail) && !fail);
    assert(up_parallel(b, 2, &fail) && !fail);
    printf("Batch A parts: %u %u %u %u; batch B parts: %u %u; out-of-range claims: %u\n",
           calls[0][0], calls[0][1], calls[0][2], calls[0][3], calls[1][0], calls[1][1], calls[1][2]);
    for (unsigned i = 0; i < 4; i++) assert(calls[0][i] == 1);
    assert(calls[1][0] == 1 && calls[1][1] == 1);
    return calls[1][2] != 0;
}
"""


class UploadBatch(unittest.TestCase):
    def test_stale_claim_cannot_run_outside_next_batch(self):
        cc = shutil.which("cc")
        if cc is None:
            self.skipTest("needs a C compiler")
        source = SOURCE.read_text()
        start = source.index("typedef struct { const nvn_texdesc *d; const uint8_t *src;")
        end = source.index("// The block-linear pieces of a texture", start)
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)
            harness = path / "upload.c"
            executable = path / "upload"
            harness.write_text(PRELUDE + source[start:end] + MAIN)
            subprocess.run(
                [cc, "-std=gnu11", "-O1", "-pthread", str(harness), "-o", str(executable)],
                check=True, timeout=20,
            )
            run = subprocess.run([str(executable)], capture_output=True, text=True, timeout=10)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("out-of-range claims: 0", run.stdout)
