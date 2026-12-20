// Thread names on Android are printable ASCII (dm/host/plat/plat_thread_name.h; plat_android.c plat_thread_set_name, #2745). The old name, the first 15 bytes of the guest's,
// is run too as the control: hle_thread.c names a guest thread "<handle> <guest name>", and Super Mario Odyssey's セーブスレッド cut at 15 bytes ended inside a character.
// On Linux each name also goes through the kernel and is read back from /proc/thread-self/comm, the file MediaTek's boostfwk reads over JNI on a touch
#define _GNU_SOURCE 1
#include "../plat/plat_thread_name.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int utf8_ok(const char *s) {   // a whole UTF-8 string: each lead byte followed by all of its continuation bytes
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        int k = *p < 0x80 ? 0 : (*p & 0xe0) == 0xc0 ? 1 : (*p & 0xf0) == 0xe0 ? 2 : (*p & 0xf8) == 0xf0 ? 3 : -1;
        if (k < 0) return 0;
        for (p++; k--; p++) if ((*p & 0xc0) != 0x80) return 0;
    }
    return 1;
}
static void name_is(const char *in, const char *want) {
    char b[16]; memset(b, 'x', sizeof b);
    plat_thread_name_ascii(b, in);
    CHECK(!strcmp(b, want), "%s: '%s', expected '%s'", in ? in : "(null)", b, want);
}
#ifdef __linux__
static void kernel_keeps(const char *name) {   // set as plat_thread_set_name does, read back as boostfwk does
    char comm[32] = "";
    CHECK(!pthread_setname_np(pthread_self(), name), "pthread_setname_np '%s'", name);
    FILE *f = fopen("/proc/thread-self/comm", "re");
    CHECK(f && fgets(comm, sizeof comm, f), "/proc/thread-self/comm");
    if (f) fclose(f);
    comm[strcspn(comm, "\n")] = 0;
    CHECK(!strcmp(comm, name), "comm '%s', set '%s'", comm, name);
}
#endif

int main(void) {
    const char *save = "0x2c セーブスレッド";   // a name as hle_thread.c gives SMO's save thread
    char old[16]; memcpy(old, save, 15); old[15] = 0;   // the old plat_thread_set_name: snprintf into 16 bytes
    CHECK(strlen(old) == 15 && !utf8_ok(old), "control: the old name '%s' should end inside a character", old);
    name_is(save, "0x2c _");
    name_is("セーブスレッド", "_");   // all of it outside ASCII: one '_'
    name_is("", "guest");
    name_is(NULL, "guest");
    name_is("0x51 MainThread", "0x51 MainThread");   // exactly 15 bytes: kept whole
    name_is("0x1001 main thread", "0x1001 main thr");   // longer: its first 15 bytes, as before (nxlaunch.c places threads by "0x1001 ")
    name_is("0x40 ab\xe3\x83", "0x40 ab_");   // a character already cut in the guest's name
    name_is("0x41 a_スレッド", "0x41 a_");   // a '_' of the name's own followed by others: still one
    name_is("tab\tnl\ndel\x7f", "tab_nl_del_");   // control bytes and DEL
    name_is("0123456789abcdeé", "0123456789abcde");   // the 16th byte is never looked at
    char b[16]; plat_thread_name_ascii(b, save);
    CHECK(utf8_ok(b), "'%s' is not UTF-8", b);
#ifdef __linux__
    kernel_keeps(b);
    kernel_keeps("0x51 MainThread");
    char comm[32] = "";
    if (!pthread_setname_np(pthread_self(), old)) {   // control: the old name reaches the kernel as it was, cut inside a character
        FILE *f = fopen("/proc/thread-self/comm", "re");
        if (f) { if (fgets(comm, sizeof comm, f)) comm[strcspn(comm, "\n")] = 0; fclose(f); }
        CHECK(!utf8_ok(comm), "control: comm '%s' should not be UTF-8", comm);
    }
#endif
    if (fails) { printf("t_android_thread_name: %d failed\n", fails); return 1; }
    printf("t_android_thread_name: ok\n");
    return 0;
}
