// t_android_compwake: the completion thread's sleep and the replay's wake (vka_compwake.h). A producer posts 200,000 fences as the replay does (the count raised
// and the wake under the mutex) while a consumer takes them in batches as the completion thread does, sometimes busy a while between batches. No fence is missed:
// the consumer reaches the last one (a missed wake-up would leave it asleep: the alarm fails the test), and the wakes are fewer than the fences.
#include "../../gfx/vk_android/vka_compwake.h"
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

enum { N = 200000 };
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int idle;
static uint64_t submitted, done;
static long batches;

static void *consumer(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&mu);
        vkcw_sleep(&cv, &mu, &idle, &done, &submitted);
        done = submitted; batches++;
        int last = done >= N;
        pthread_mutex_unlock(&mu);
        if (last) return NULL;
        if (batches % 7 == 0) for (volatile int k = 0; k < 2000; k++) {}   // at work a while: fences come in meanwhile without a wake
    }
}
static void too_long(int sig) { (void)sig; static const char m[] = "t_android_compwake: the consumer did not reach the last fence (a missed wake-up)\n"; (void)!write(2, m, sizeof m - 1); _exit(1); }

int main(void) {
    signal(SIGALRM, too_long); alarm(30);
    pthread_t t; assert(!pthread_create(&t, NULL, consumer, NULL));
    long wakes = 0;
    for (uint64_t f = 1; f <= N; f++) {
        pthread_mutex_lock(&mu);
        submitted = f; wakes += vkcw_wake(&cv, idle);
        pthread_mutex_unlock(&mu);
        if (f % 64 == 0) sched_yield();
    }
    pthread_join(t, NULL); alarm(0);
    assert(done == N);
    assert(wakes < N);
    printf("t_android_compwake: %d fences, %ld wakes, %ld batches: no fence missed, all passed\n", N, wakes, batches);
    return 0;
}
