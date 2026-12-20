// Optional co-op host seam: real portable module, no server or game assets.
// Build with NX_COOP_VENDOR=1 and the pinned module's ldn/vnet/mpnet/plat/auth/disc
// sources. Each mode runs in a fresh process because the node is created once.
#include "../hle.h"
// Keep plain SDK overloads in this seam without registering unrelated services.
#pragma push_macro("HLE_FORCE")
#undef HLE_FORCE
#define HLE_FORCE(mangled, why, ret, cname, ...) static ret plain_##cname(__VA_ARGS__)
#pragma push_macro("HLE_FORCE_BIG")   // PEANUTS(upstream-candidate): the nn::err stand-ins run on the big stack, which this test does not link
#undef HLE_FORCE_BIG
#define HLE_FORCE_BIG(mangled, why, ret, cname, ...) static ret plain_##cname(__VA_ARGS__)
#include "../hle_offline.c"
#include "../hle_friends.c"   // PEANUTS(upstream-candidate): the play history key while a node exists
#pragma pop_macro("HLE_FORCE_BIG")
#pragma pop_macro("HLE_FORCE")
#include <assert.h>

// Close a real virtual socket at the exact validation-to-poll boundary.
static int close_before_poll = -1;
static int test_coop_poll(coop_node *n, coop_pollfd *p, uint64_t count, int ms) {
    if (close_before_poll >= 0) {
        int fd = close_before_poll; close_before_poll = -1;
        assert(coop_vnet_close(n, fd) == 0);
    }
    return coop_vnet_poll(n, p, count, ms);
}
#define coop_vnet_poll test_coop_poll
#include "../hle_net.c"
#undef coop_vnet_poll
#include "../hle_coop.c"

module_t *g_mod;
int g_nmod;
static uint64_t current_binding = 1;
static int signals, checks, failures;
static int g_errno;   // PEANUTS(upstream-candidate): the guest's C errno, which a failed socket call sets too (hle_net.c dm_sk_seterr)
static int *errno_loc(void) { return &g_errno; }   // PEANUTS(upstream-candidate)
void *guest_sym(const char *name) { return !strcmp(name, "__errno_location") ? (void *)errno_loc : NULL; }   // PEANUTS(upstream-candidate)
_Static_assert(SK_ENETDOWN == 100 && SK_EAGAIN == 11, "Horizon numbers socket errors as Linux does");   // PEANUTS(upstream-candidate)
void dm_guest_sleep_ns(int64_t ns) { struct timespec t = {ns / 1000000000, ns % 1000000000}; nanosleep(&t, NULL); }
void dm_thread_native_wait(int entering) { (void)entering; }   // PEANUTS(upstream-candidate): hle_thread.c's, which hle_net.c's waits now enter
uint64_t hle_system_event_binding(void *g) { return g ? current_binding : 0; }
int hle_signal_system_event_binding(uint64_t binding) { if (binding != current_binding) return 0; signals++; return 1; }
#define CHECK(c, text) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL: %s\n", text); } } while (0)
static void bit(uint64_t *s, int fd) { s[fd >> 6] |= 1ull << (fd & 63); }
static int has(const uint64_t *s, int fd) { return !!(s[fd >> 6] & (1ull << (fd & 63))); }

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "enabled";
    int enabled = !strcmp(mode, "enabled") || !strcmp(mode, "select-race");
    unsetenv("DM_UID"); unsetenv("DM_COOP_JOIN"); unsetenv("DM_COOP_ROOM"); unsetenv("DM_COOP_RELAY");
    setenv("DM_COOP_INTERNET", "0", 1);
    if (!strcmp(mode, "unset")) unsetenv("DM_COOP");
    else setenv("DM_COOP", enabled ? "join:127.0.0.1" :
                !strcmp(mode, "zero") ? "0" : !strcmp(mode, "empty") ? "" : mode, 1);
    coop_node *n = dm_coop_node();
    if (!enabled) {
        CHECK(n == NULL, "unset/off/0/empty/invalid yields no node");
        CHECK(h_sk_Socket(2, 2, 17) == -1 && t_skerr == SK_ENETDOWN_OFF, "C++ socket stays offline (ENETDOWN 50, as before)");   // PEANUTS: SK_ENETDOWN_OFF without a node
        CHECK(h_nsk_Socket(2, 2, 17) == -1 && t_skerr == SK_ENETDOWN_OFF, "C socket stays offline (ENETDOWN 50, as before)");   // PEANUTS: SK_ENETDOWN_OFF without a node
        CHECK(plain_h_ldn_WlCtl(0) == RES_FAIL, "no node: SetWirelessControllerRestriction fails, as the other nn::ldn calls");
        CHECK(plain_h_sk_Errno() == 50, "GetLastErrno without a node: 50, as before");   // PEANUTS: hle_offline.c SK_ENETDOWN_OFF
        int fd = h_sk_EventFd(1, 4); sk_pollfd p = {fd, SK_POLLIN, 0};
        CHECK(fd >= EFD_BASE && dm_sk_poll(&p, 1, 0) == 1 && p.revents == SK_POLLIN, "eventfd still works offline");
        h_sk_Close(fd);
        plain_h_nifm_LocalMode(1); CHECK(h_nifm_Available() == 0, "no node: no network, local network mode or not");   // PEANUTS
        uint8_t key[0x40] = {0}, uid[16] = {1};   // PEANUTS(upstream-candidate) begin: no node, no play history
        CHECK(plain_h_fr_GetPHKey(key, uid, 1) == RES_FAIL && plain_h_fr_AddPlayHistory(key, NULL, NULL) == RES_FAIL &&
              plain_h_fr_PlayHist2(uid, key, NULL, NULL) == RES_FAIL, "no node: the play history key and AddPlayHistory fail as before");
        // PEANUTS(upstream-candidate) end
    } else {
        CHECK(n != NULL, "valid opt-in creates node");
        if (!n) return 1;
        CHECK(coop_ldn_initialize(n) == 0, "LDN initializes without a host connection");
        CHECK(plain_h_ldn_WlCtl(0) == RES_OK && plain_h_ldn_WlCtl(1) == RES_OK, "a node: SetWirelessControllerRestriction succeeds");
        CHECK(h_nifm_Available() == 0, "a node outside local network mode: no network");   // PEANUTS begin: nifm in local network mode
        plain_h_nifm_LocalMode(1); CHECK(h_nifm_Available() == 1, "a node in local network mode: the request is available");
        plain_h_nifm_LocalMode(0); CHECK(h_nifm_Available() == 0, "local network mode off again: no network");   // PEANUTS end
        if (!strcmp(mode, "select-race")) {
            int fd = h_sk_Socket(2, 2, 17);
            assert(fd >= COOP_FD_BASE);
            uint64_t ex[16] = {0}; int64_t tv[2] = {0, 0}; bit(ex, fd);
            close_before_poll = fd;
            CHECK(dm_sk_select(1024, NULL, NULL, ex, tv) == -1 && t_skerr == SK_EBADF && has(ex, fd),
                  "exception-only select reports EBADF and preserves sets after a concurrent close");
            coop_ldn_finalize(n);
            printf("co-op host (%s): %d checks, %d failed\n", mode, checks, failures);
            return failures != 0;
        }
        int v = h_sk_Socket(2, 2, 17), c = h_nsk_Socket(2, 2, 17), e = h_sk_EventFd(1, 4);
        CHECK(v >= COOP_FD_BASE && c > v && e >= EFD_BASE, "virtual C/C++ sockets and eventfd have separate ranges");
        CHECK(h_nsk_Fcntl(c, SK_F_SETFL, SK_O_NONBLOCK) == 0 && h_nsk_Fcntl(c, SK_F_GETFL, 0) == (2 | SK_O_NONBLOCK), "C fcntl reaches virtual socket");
        unsigned char sa[16] = {16, 2}; unsigned len = sizeof sa;
        CHECK(h_nsk_Bind(c, sa, sizeof sa) == 0 && h_nsk_GetSockName(c, sa, &len) == 0 && len == 16, "C bind and getsockname reach virtual socket");
        char one;
        CHECK(h_nsk_Recv(c, &one, 1, 0) == -1 && t_skerr == SK_EAGAIN && g_errno == LIBC_EAGAIN, "empty nonblocking virtual receive reports EAGAIN, 11, as the socket code and the C errno");   // PEANUTS(upstream-candidate)
        CHECK(h_nsk_Send(c, &one, 1, 0) == -1 && t_skerr == 89 && g_errno == 89, "a send without a destination reports Linux's EDESTADDRREQ, 89 (the module's 39)");   // PEANUTS(upstream-candidate)
        CHECK(plain_h_sk_Connect2(c, NULL, 0) == -1 && plain_h_sk_Errno() == 22,
              "plain Connect without an address on a virtual socket replaces a prior EAGAIN with EINVAL");   // PEANUTS: Connect reaches the co-op socket (its default destination)
        assert(h_nsk_Recv(c, &one, 1, 0) == -1 && t_skerr == SK_EAGAIN);   // PEANUTS(upstream-candidate)
        CHECK(plain_h_sk_Accept2(c, NULL, NULL) == -1 && plain_h_sk_Errno() == SK_ENETDOWN,
              "plain Accept replaces a prior EAGAIN with ENETDOWN");
        assert(h_nsk_Recv(c, &one, 1, 0) == -1 && t_skerr == SK_EAGAIN);   // PEANUTS(upstream-candidate)
        CHECK(plain_h_sk_Bind(-1, sa, sizeof sa) == -1 && plain_h_sk_Errno() == SK_ENETDOWN,
              "plain Bind fallback replaces a prior EAGAIN with ENETDOWN");
        CHECK(h_nsk_Socket(2, 1, 0) == -1 && t_skerr == SK_ENETDOWN, "TCP remains unavailable");
        sk_pollfd p[160];
        for (int i = 0; i < 160; i++) p[i] = (sk_pollfd){i & 1 ? v : e, i & 1 ? SK_POLLOUT : SK_POLLIN, -1};
        int got = dm_sk_poll(p, 160, 0), complete = 1;
        for (int i = 0; i < 160; i++) complete &= p[i].revents == p[i].events;
        CHECK(got == 160 && complete, "mixed poll writes all entries beyond its 64-entry batch");
        sk_pollfd mixed[3] = {{v, SK_POLLOUT, 0}, {e, SK_POLLIN, 0}, {-1, SK_POLLIN, -1}};
        CHECK(dm_sk_poll(mixed, 3, 0) == 2 && mixed[2].revents == 0, "mixed poll ignores negative descriptors");
        uint64_t rd[16] = {0}, wr[16] = {0}; int64_t tv[2] = {0, 0}; bit(rd, e); bit(wr, v);
        CHECK(dm_sk_select(1024, rd, wr, NULL, tv) == 2 && has(rd, e) && has(wr, v), "mixed select reports both descriptor kinds");
        CHECK(h_nsk_Close(c) == 0 && !dm_coop_vfd(c), "C close releases the virtual socket");
        dm_coop_set_event(&one); c_state(NULL, 1);
        CHECK(signals == 1, "LDN state signals the attached binding");
        current_binding++; c_state(NULL, 1);
        CHECK(signals == 1, "closed/reused guest event cannot receive a stale callback");
        dm_coop_set_event(NULL); c_state(NULL, 0);
        CHECK(signals == 1, "cleared event binding is not signalled");
        {   // PEANUTS(upstream-candidate) begin: the play history key (hle_friends.c): Ryujinx's layout, a UUID per user and player ID, zero HMAC
            uint8_t uid[16] = {0x11, 0x22, 0x33}, zero[16] = {0}, k1[0x40], k2[0x40], k3[0x40], nil[0x20] = {0};
            CHECK(plain_h_fr_GetPHKey(k1, uid, 0x101) == RES_OK && k1[0] == 1 && k1[1] == 1 && k1[2] == 0 && k1[3] == 0 && k1[4] == 1 &&
                  !memcmp(k1 + 5, nil, 11) && memcmp(k1 + 0x10, zero, 16) && !memcmp(k1 + 0x20, nil, 0x20), "play history key: type 0x101, the bool's low bit, a UUID, zero HMAC");
            setenv("DM_UID", "33333333333333334444444444444444", 1);
            CHECK(plain_h_fr_GetPHKey(k2, uid, 0) == RES_OK && k2[4] == 0 && memcmp(k1 + 0x10, k2 + 0x10, 16) &&
                  plain_h_fr_GetPHKey(k3, uid, 0) == RES_OK && !memcmp(k2, k3, 0x40), "another player ID gives another UUID; the same one the same key");
            uid[0] ^= 1;
            CHECK(plain_h_fr_GetPHKey(k3, uid, 0) == RES_OK && memcmp(k2 + 0x10, k3 + 0x10, 16), "another user gives another UUID");
            CHECK(plain_h_fr_GetPHKey(k3, zero, 0) == RES_FAIL, "the invalid Uid is refused");
            CHECK(plain_h_fr_AddPlayHistory(k1, NULL, NULL) == RES_OK && plain_h_fr_PlayHist2(uid, k1, NULL, NULL) == RES_OK, "AddPlayHistory succeeds with a node");
            uint8_t blocked_avail = 1;
            CHECK(plain_h_fr_BlockedAvail(&blocked_avail, uid) == RES_OK && blocked_avail == 0 && plain_h_fr_BlockedAvail(NULL, uid) == RES_OK, "CheckBlockedUserListAvailability clears output and returns RES_OK");
            unsetenv("DM_UID");
        }   // PEANUTS(upstream-candidate) end
        {   // PEANUTS(upstream-candidate) begin: the launcher's mods fingerprint (hle_coop.c c_mods, DM_COOP_MODS)
            char what[64] = "x";
            unsetenv("DM_COOP_MODS");
            CHECK(c_mods(NULL, what, sizeof what) == 0 && !what[0], "no DM_COOP_MODS: no mods");
            setenv("DM_COOP_MODS", "00f1e2d3c4b5a697", 1);
            CHECK(c_mods(NULL, what, sizeof what) == 0x00f1e2d3c4b5a697ull && !strcmp(what, "DM_COOP_MODS"), "16 hex digits: the fingerprint");
            setenv("DM_COOP_MODS", "0000000000000000", 1);
            CHECK(c_mods(NULL, what, sizeof what) == 0 && !what[0], "sixteen zeros: no mods");
            const char *bad[] = {"", "f1e2d3c4b5a697", "00f1e2d3c4b5a6970", "00f1e2d3c4b5a69g", " 0f1e2d3c4b5a697", "0x f1e2d3c4b5a69"};
            int all = 1;
            for (int i = 0; i < 6; i++) { setenv("DM_COOP_MODS", bad[i], 1); all &= c_mods(NULL, what, sizeof what) == 0; }
            CHECK(all, "not exactly 16 hex digits: no mods");
            unsetenv("DM_COOP_MODS");
        }   // PEANUTS(upstream-candidate) end
        h_sk_Close(v); h_sk_Close(e); coop_ldn_finalize(n);
    }
    printf("co-op host (%s): %d checks, %d failed\n", mode, checks, failures);
    return failures != 0;
}
