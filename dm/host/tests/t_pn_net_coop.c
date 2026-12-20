// PEANUTS: online play (dm/peanuts/net) and local wireless over IP (hle_coop.c, the real co-op module) in one start: a datagram socket made while the LDN is open is the module's
// virtual socket, every other socket is Android's; each call reaches the right one by descriptor, the internet's descriptors never take the virtual range, Poll mixes both,
// a virtual socket's error is the online hooks' GetLastErrno, and the play history key is local wireless's. Mode "coop" with DM_COOP set, "online" without it.
// Real sockets on 127.0.0.1 only; nothing leaves the machine. hle_net.c, hle_coop.c and hle_friends.c are in t_pn_net_coop_hle.c (their own HLE_FORCE names)
#include "../../peanuts/net/pn_net.h"
#include <sys/types.h>
#include <sys/socket.h>
pid_t gettid(void);   // glibc declares these two only with _GNU_SOURCE, which the host headers do not take on Linux (plat.h's sigcontext)
int accept4(int, struct sockaddr *, socklen_t *, int);
#undef PN_FORCE
#undef PN_FORCE_BIG
#define PN_FORCE(mangled, why, ret, cname, ...) static ret cname(__VA_ARGS__)   // the online hooks as plain functions of this test
#define PN_FORCE_BIG(mangled, why, ret, cname, ...) static ret cname(__VA_ARGS__)
#include "../../peanuts/net/pn_net.c"
#undef WHY
#include "../../peanuts/net/pn_friends.c"
#include <stdio.h>

module_t *g_mod;
int g_nmod;
static int g_errno;
static int *errno_loc(void) { return &g_errno; }   // the guest's __errno_location
void *guest_sym(const char *name) { return !strcmp(name, "__errno_location") ? (void *)errno_loc : NULL; }
module_t *module_of(const void *p) { (void)p; return NULL; }
void dm_thread_native_wait(int entering) { (void)entering; }
void dm_guest_sleep_ns(int64_t ns) { struct timespec t = {ns / 1000000000, ns % 1000000000}; nanosleep(&t, NULL); }
uint64_t hle_system_event_binding(void *g) { return g ? 1 : 0; }
int hle_signal_system_event_binding(uint64_t binding) { (void)binding; return 1; }
int pn_ssl_pending(int g) { (void)g; return 0; }
Result t_upstream_key(void *k, const void *u, int local);   // t_pn_net_coop_hle.c: upstream's GetPlayHistoryRegistrationKey
const void *plat_table(const char *name, unsigned long *size) {   // upstream's swforce table, as pn_upstream reads it: the key alone
    static const hle_force_ent t[] = {{KEY, (void *)t_upstream_key, "play history key"}};
    if (strcmp(name, "swforce")) { *size = 0; return NULL; }
    *size = sizeof t; return t;
}

static int checks, failures;
#define CHECK(c, text) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL: %s\n", text); } } while (0)
static int virt(int fd) { return fd >= COOP_FD_BASE && fd < COOP_FD_BASE + DM_COOP_FD_MAX && dm_coop_vfd(fd); }
static int android(int fd) { return fd >= FD_FIRST && pn_sock_host(fd) >= 0; }
static int g_wait_fd; static long g_wait_r = -2;
static void *blocked_recv(void *unused) { (void)unused; char b[8]; g_wait_r = pn_sk2_Recv(g_wait_fd, b, sizeof b, 0); return NULL; }
static g_pollfd g_poll; static int g_poll_r = -2, g_select_r = -2; static uint64_t g_rd[16];
static void *blocked_poll(void *unused) { (void)unused; g_poll_r = pn_sk_Poll(&g_poll, 1, -1); return NULL; }
static void *blocked_select(void *unused) { (void)unused; g_select_r = pn_sk_Select(1024, g_rd, NULL, NULL, NULL); return NULL; }
static int calls_on(int g) { pthread_mutex_lock(&g_fd_mu); int n = g >= 0 && g < FD_MAX ? g_use[g] : -1; pthread_mutex_unlock(&g_fd_mu); return n; }
static int in_call(int g) {   // until a call on another thread holds g (pn_net.c fd_get), at most 10 s: a fixed sleep raced a loaded machine
    for (int i = 0; i < 1000; i++) { if (calls_on(g) > 0) return 1; dm_guest_sleep_ns(10000000); }
    return 0;
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "coop";
    int coop = !strcmp(mode, "coop");
    unsetenv("DM_UID"); unsetenv("DM_COOP_JOIN"); unsetenv("DM_COOP_ROOM"); unsetenv("DM_COOP_RELAY");
    setenv("DM_COOP_INTERNET", "0", 1);
    if (coop) setenv("DM_COOP", "join:127.0.0.1", 1); else unsetenv("DM_COOP");
    setenv("PN_ONLINE", "1", 1); setenv("PN_NEXTENDO_PID", "0123456789abcdef", 1); setenv("PN_NEXTENDO_TOKEN", "test", 1);
    CHECK(pn_online() == 1, "PN_ONLINE=1 with an account is online, DM_COOP set or not, for any game");
    coop_node *n = dm_coop_node();
    CHECK(!!n == coop, "a co-op node exactly when DM_COOP is set");

    int u = pn_sk_Socket(2, 2, 17);
    CHECK(android(u) && u < COOP_FD_BASE, "a datagram socket with the LDN not open is Android's");
    pn_sk_Close(u);
    {   // a Close while another thread waits in Recv: the waiting call ends (end of stream), and Android's socket is not handed out again until it has
        int w = pn_sk_Socket(2, 2, 17); unsigned char lo[16] = {16, 2, 0, 0, 127, 0, 0, 1};
        CHECK(pn_sk2_Bind(w, lo, sizeof lo) == 0, "a blocking datagram socket on 127.0.0.1");
        int wh = pn_sock_host(w); pthread_t th; g_wait_fd = w;
        pthread_create(&th, NULL, blocked_recv, NULL);
        CHECK(in_call(w), "the Recv is in its call (within 10 s)");
        dm_guest_sleep_ns(20000000);   // and in its wait: a Close before the wait is the same case, it only shortens the test
        // a second call in flight that the test ends itself: the Close wakes the Recv at once, so after it the socket's end would race the checks below
        int held = fd_get(w);
        CHECK(held == wh, "a second call holds the socket");
        CHECK(pn_sk_Close(w) == 0, "Close while a Recv waits on the socket");
        pthread_join(th, NULL);
        CHECK(g_wait_r == -1, "the waiting Recv ends (EBADF: its socket is gone, as Horizon cancels it)");
        CHECK(fcntl(wh, F_GETFD) != -1, "Android's socket stays open while a call still holds it");
        int w2 = pn_sk_Socket(2, 2, 17);
        CHECK(w2 >= 0 && pn_sock_host(w2) != wh, "the held Android socket is not handed out again while a call runs");
        int slot = w; fd_put(&slot);
        CHECK(fcntl(wh, F_GETFD) == -1 && errno == EBADF, "the last call's end closed Android's socket");
        pn_sk_Close(w2);
    }
    {   // a Close while another thread waits in Poll, then in Select: each holds the socket for its call, so Android's number is not handed out again
        // under it (a later slice would watch another socket), and the wait ends: Poll with POLLNVAL, Select with the socket readable (its next call fails)
        unsigned char lo[16] = {16, 2, 0, 0, 127, 0, 0, 1};
        int w = pn_sk_Socket(2, 2, 17), wh = pn_sock_host(w); pthread_t th;
        CHECK(w >= 0 && w < 1024 && pn_sk2_Bind(w, lo, sizeof lo) == 0, "a datagram socket on 127.0.0.1 for Poll");
        g_poll = (g_pollfd){w, POLLIN, 0};
        pthread_create(&th, NULL, blocked_poll, NULL);
        CHECK(in_call(w), "the Poll holds the socket while it waits (within 10 s)");
        int held = fd_get(w);   // the test's own call: it keeps Android's number until the checks below are done
        CHECK(pn_sk_Close(w) == 0, "Close while a Poll waits on the socket");
        pthread_join(th, NULL);
        CHECK(g_poll_r == 1 && g_poll.revents == POLLNVAL, "the Poll ends, its socket gone (POLLNVAL)");
        CHECK(calls_on(w) == 1 && held == wh, "the Poll's end gave its hold back");
        int slot = w; fd_put(&slot);
        CHECK(fcntl(wh, F_GETFD) == -1 && errno == EBADF, "the last call's end closed Android's socket");

        w = pn_sk_Socket(2, 2, 17); wh = pn_sock_host(w);
        if (w < 0 || w >= 1024) { fprintf(stderr, "FAIL: no socket for Select\n"); return 1; }   // the fd_set index below
        CHECK(pn_sk2_Bind(w, lo, sizeof lo) == 0, "a datagram socket on 127.0.0.1 for Select");
        memset(g_rd, 0, sizeof g_rd); g_rd[w >> 6] |= 1ull << (w & 63);
        pthread_create(&th, NULL, blocked_select, NULL);
        CHECK(in_call(w), "the Select holds the socket while it waits (within 10 s)");
        CHECK(pn_sk_Close(w) == 0, "Close while a Select waits on the socket");
        pthread_join(th, NULL);
        CHECK(g_select_r == 1 && g_rd[w >> 6] >> (w & 63) & 1, "the Select ends with the closed socket readable");
        CHECK(calls_on(w) == 0 && fcntl(wh, F_GETFD) == -1 && errno == EBADF, "the Select's end gave its hold back and closed Android's socket");
    }
    {   // the game's online play as it declares it, and the players it meets (AddPlayHistory), for the quick menu's Online card
        screen_name_t me = {"David"}, other[] = {{"Mario"}, {"Lu\x01igi\xe2\x80\xae"}, {"Pe\xf0\x9f\x98\x80" "ach"}, {"\xff\xfe"}, {"David"}, {"Mario"}, {"  Toad  "}};
        char out[1024];
        CHECK(pn_online_session() == 0 && pn_online_players(out, sizeof out) == 0 && !out[0], "no online play declared, nobody met");
        for (unsigned i = 0; i < sizeof other / sizeof other[0]; i++) pn_fr_Add(NULL, &other[i], &me);
        pn_online_players(out, sizeof out);
        CHECK(!strcmp(out, "Mario\nLuigi\nPeach\nToad"), "the names met, each once, without controls, direction marks, 4-byte forms, invalid bytes, the player's own name or outer spaces");
        CHECK(pn_fr_Open(NULL) == RES_OK && pn_online_session() == 1, "DeclareOpenOnlinePlaySession: the game plays online");
        char small[12]; pn_online_players(small, sizeof small);
        CHECK(!strcmp(small, "Mario\nLuigi"), "a name that does not fit whole is left out");
        for (int i = 0; i < 14; i++) { screen_name_t n = {{0}}; snprintf(n.name, sizeof n.name, "P%d", i); pn_fr_AddU(NULL, NULL, &n, &me); }
        pn_online_players(out, sizeof out);
        CHECK(!strncmp(out, "P2\nP3", 5) && strstr(out, "\nP13") && !strstr(out, "Mario"), "at most 12 names, the oldest go first");
        CHECK(pn_fr_Close(NULL) == RES_OK && pn_online_session() == 0 && pn_online_players(out, sizeof out) == 0, "DeclareCloseOnlinePlaySession: online play ends, the list starts anew");
    }
    if (!coop) {
        uint8_t key[0x40] = {0}, uid[16] = {1}, zero[0x40] = {0};
        CHECK(pn_fr_Key(key, uid, 1) == RES_OK && !memcmp(key, zero, sizeof key), "online alone: the play history key is left as the game passed it");
        printf("online and local wireless (%s): %d checks, %d failed\n", mode, checks, failures);
        return failures != 0;
    }

    CHECK(coop_ldn_initialize(n) == 0, "the LDN initializes without a host connection");
    u = pn_sk_Socket(2, 2, 17);
    CHECK(android(u), "an initialized LDN that is not open leaves datagram sockets on the internet");
    pn_sk_Close(u);
    pn_nifm_LocalMode(1);
    int v = pn_sk_Socket(2, 2, 17);
    CHECK(virt(v), "after SetLocalNetworkMode(true) a datagram socket is local wireless's");
    pn_sk_Close(v); pn_nifm_LocalMode(0);
    CHECK(coop_ldn_open_station(n) == 0 && coop_ldn_state(n) == COOP_LS_STATION, "a station opens");
    v = pn_sk_Socket(2, 2, 17);
    int t = pn_sk_Socket(2, 1, 6), c = pn_csk_Socket(2, 2, 17);
    CHECK(virt(v) && virt(c) && v != c, "with the LDN open, datagram sockets (C++ and C API) are local wireless's");
    CHECK(android(t), "a TCP socket stays Android's with the LDN open");

    // the virtual socket answers as upstream's hooks do: FreeBSD's fcntl numbers, a guest sockaddr, Linux's error numbers through the online hooks' GetLastErrno
    unsigned char sa[16] = {16, 2}; unsigned len = sizeof sa; char one = 0;
    CHECK(pn_sk2_Fcntl(v, 4, 4) == 0 && (pn_sk2_Fcntl(v, 3, 0) & 4), "fcntl reaches the virtual socket");
    CHECK(pn_sk2_Bind(v, sa, sizeof sa) == 0 && pn_sk2_GetSockName(v, sa, &len) == 0 && len == 16, "bind and getsockname reach the virtual socket");
    CHECK(pn_sk2_Recv(v, &one, 1, 0) == -1 && pn_sk_Errno() == 11 && g_errno == 11, "an empty nonblocking virtual receive: EAGAIN, 11, as GetLastErrno and the C errno");
    CHECK(pn_csk_Send(c, &one, 1, 0) == -1 && pn_csk_Errno() == 89, "a virtual send without a destination: Linux's EDESTADDRREQ, 89");
    CHECK(pn_sk_Listen(v, 1) == -1 && pn_sk_Errno() == ENETDOWN && pn_sk_Shutdown(v, 2) == 0, "listen on a virtual socket fails as upstream's, shutdown succeeds");

    // the internet's descriptors skip the virtual range, however many are open
    int open_fds[300], k = 0, in_range = 0;
    for (; k < 300; k++) { open_fds[k] = pn_sk_Socket(2, 1, 6); if (open_fds[k] < 0) break; in_range += open_fds[k] >= COOP_FD_BASE && open_fds[k] < COOP_FD_BASE + DM_COOP_FD_MAX; }
    CHECK(k == 300 && in_range == 0 && open_fds[299] > COOP_FD_BASE + DM_COOP_FD_MAX, "300 internet sockets: none in the virtual range");
    for (int i = 0; i < k; i++) pn_sk_Close(open_fds[i]);

    // Poll over both kinds: a datagram waiting on an Android socket and a virtual one that is writable
    pn_nifm_LocalMode(0);
    CHECK(coop_ldn_close_station(n) == 0, "the station closes");
    u = pn_sk_Socket(2, 2, 17);
    unsigned char lo[16] = {16, 2, 0, 0, 127, 0, 0, 1}, at[16]; unsigned al = sizeof at;
    CHECK(android(u) && pn_sk2_Bind(u, lo, sizeof lo) == 0 && pn_sk2_GetSockName(u, at, &al) == 0 && pn_sk2_SendTo(u, "x", 1, 0, at, al) == 1,
          "after the station closes a datagram socket is Android's again, and reaches itself on 127.0.0.1");
    if (u < 0 || u >= 1024 || v < 0 || v >= 1024) { fprintf(stderr, "FAIL: no sockets for Poll and Select\n"); return 1; }   // the fd_set indexes below
    g_pollfd p[3] = {{u, POLLIN, 0}, {v, POLLOUT, 0}, {-1, POLLIN, 0}};
    CHECK(pn_sk_Poll(p, 3, 500) == 2 && p[0].revents & POLLIN && p[1].revents & POLLOUT && !p[2].revents, "one Poll reports the Android socket and the virtual one");
    uint64_t rd[16] = {0}, wr[16] = {0}; int64_t tv[2] = {0, 500000};
    rd[u >> 6] |= 1ull << (u & 63); wr[v >> 6] |= 1ull << (v & 63);
    CHECK(pn_sk_Select(1024, rd, wr, NULL, tv) == 2 && rd[u >> 6] >> (u & 63) & 1 && wr[v >> 6] >> (v & 63) & 1, "one Select reports both kinds");

    CHECK(pn_sk_Close(v) == 0 && !dm_coop_vfd(v) && pn_csk_Close(c) == 0 && pn_sk_Close(u) == 0 && pn_sk_Close(t) == 0, "close reaches each kind");
    CHECK(pn_sk_Close(v) == -1 && pn_sk_Errno() == EBADF, "a closed virtual descriptor is EBADF");

    uint8_t key[0x40] = {0}, uid[16] = {0x11, 0x22};
    CHECK(pn_fr_Key(key, uid, 1) == RES_OK && key[0] == 1 && key[1] == 1 && key[4] == 1, "with local wireless the play history key is local wireless's (upstream's)");
    coop_ldn_finalize(n);
    printf("online and local wireless (%s): %d checks, %d failed\n", mode, checks, failures);
    return failures != 0;
}
