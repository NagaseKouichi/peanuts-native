// PEANUTS: nn::ssl for Nextendo Network (PN_ONLINE=1), on Mbed TLS (dm/peanuts/third_party/mbedtls). Replaces hle_net.c's offline answers.
//
// The game's Context and Connection objects are only keys here: each is found by its address, and nothing of the SDK's own layout is read or written. That also makes
// the C interface the same code: the SDK's nnssl* functions are wrappers that pass their arguments unchanged to the C++ methods (nnsslConnectionRead ->
// Connection::Read(char *, int *, unsigned), nnsslConnectionDoHandshakeWithCertBuffer -> Connection::DoHandshake(unsigned *, unsigned *), and so on: read from Mario Kart 8
// Deluxe's SDK, its wrappers branch through the PLT with x0 = the object).
//
// SetSocketDescriptor duplicates the game's socket; the connection works on the duplicate. As on Horizon, the game's own descriptor is closed then unless DoNotCloseSocket
// is set, so a later close of it cannot hit another socket that took its number. Result codes are the ssl service's (module 123: no socket 103, invalid socket 106, would
// block 204, timeout 205; as in yuzu / Eden / Lemon). The server's certificate is always verified, with its host name (pn_trust.c): a connection to an address of the
// DNS redirect against Nextendo Network's CA or, for Nextendo's self-signed game servers, their pinned keys; any other against the phone's system CAs. A refused
// certificate fails the handshake (R_INTERNAL: the ssl service's own code for it is not known here) and GetVerifyCertError reports it. Each handshake logs the
// certificate's subject and what it was verified against. Without a host name, or with an address for one, the server name sent is the host the DNS redirect stood in
// for (pn_redirected_host). Decrypted data waiting in a connection counts as readable in socket Poll (pn_ssl_pending; Lemon's fix for Animal
// Crossing's hosting, error 2219-1028).
#include "pn_net.h"
#include "pn_trust.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#define SSL_RES(d) ((Result)(123u | ((d) << 9)))
#define R_NO_SOCKET SSL_RES(103)
#define R_INVALID_SOCKET SSL_RES(106)
#define R_WOULD_BLOCK SSL_RES(204)
#define R_INTERNAL SSL_RES(999)
enum { IO_BLOCKING = 1, IO_NONBLOCKING = 2 };
enum { OPT_DO_NOT_CLOSE_SOCKET = 0, OPT_GET_SERVER_CERT_CHAIN = 1, OPT_SKIP_DEFAULT_VERIFY = 2, OPT_ENABLE_ALPN = 3 };
enum { EV_READ = 1, EV_WRITE = 2, EV_EXCEPT = 4 };
static int trace_on(void) { static _Atomic int v = -1; int x = atomic_load(&v); if (x < 0) { const char *e = getenv("PN_NET_TRACE"); x = e && e[0] == '1'; atomic_store(&v, x); } return x; }
static __thread void *t_ra;   // the game's call site (set by every entry below)
static const char *where(void) {
    static __thread char b[48]; module_t *m = t_ra ? module_of(t_ra) : NULL;
    if (m) snprintf(b, sizeof b, "%s+0x%llx", m->name, (unsigned long long)((uint8_t *)t_ra - m->base)); else snprintf(b, sizeof b, "%p", t_ra);
    return b;
}
#define TRACE(fmt, ...) do { if (trace_on()) LOG("online: trace [%d] ssl " fmt ", from %s", gettid(), __VA_ARGS__, where()); } while (0)

// ---------- random numbers (also the id_token's key, pn_account.c) ----------
static mbedtls_entropy_context g_ent; static mbedtls_ctr_drbg_context g_drbg; static int g_rng_ok;
static pthread_once_t g_rng_once = PTHREAD_ONCE_INIT;
static void rng_init(void) {
    mbedtls_entropy_init(&g_ent); mbedtls_ctr_drbg_init(&g_drbg);
    g_rng_ok = !mbedtls_ctr_drbg_seed(&g_drbg, mbedtls_entropy_func, &g_ent, (const unsigned char *)"peanuts-nextendo", 16);
    psa_status_t ps = psa_crypto_init();
    if (!g_rng_ok || ps != PSA_SUCCESS) LOG("[RED] online: ssl: random number generator %s, PSA %d", g_rng_ok ? "ok" : "failed", (int)ps);
}
int pn_random(void *unused, unsigned char *out, size_t n) {
    (void)unused; pthread_once(&g_rng_once, rng_init);
    return g_rng_ok ? mbedtls_ctr_drbg_random(&g_drbg, out, n) : MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
}

// ---------- the objects ----------
typedef struct { const void *key; uint64_t id; } ctx_t;
typedef struct {
    const void *key; uint64_t id, ctx_id;
    int gfd, hfd;                                    // the game's socket, and the duplicate the connection works on
    char host[256]; int do_not_close, handshaken, setup, nb;   // nb: the connection's IoMode is non-blocking
    Result last, verify;                             // verify: the handshake's certificate result (GetVerifyCertError)
    pn_trust_t trust;
    mbedtls_ssl_context ssl; mbedtls_ssl_config conf;
    unsigned char peek[16384]; size_t npeek, opeek;  // Peek's data, handed out by the next Read
    uint64_t rx, tx;
    char *cert_buf; uint32_t cert_cap, cert_size;    // SetServerCertBuffer's buffer, and the size of the server certificate the handshake put in it
    char alpn[8][64]; const char *alpn_list[9];      // SetNextAlpnProto's protocols, offered at the handshake (NULL-terminated)
    int alpn_asked;
    // A game's threads can use one connection at once (a reader and a writer) and Destroy it while another waits in it: each call holds a reference and the
    // connection's lock (CONN, conn_get / conn_put), Mbed TLS's context is used under the lock alone, the waits for the socket let the lock go, and Destroy
    // frees the connection only after the last call has left it (dead: Destroyed, its calls end with R_NO_SOCKET)
    pthread_mutex_t mu; int refs, failed; _Atomic int dead;   // refs under g_mu; failed: the handshake failed for good (Mbed TLS takes no second try on it)
    int writing;   // under mu: a blocking Write waits for the socket with its record half sent (tls_write)
} conn_t;
enum { MAXOBJ = 64 };
static ctx_t *g_ctx[MAXOBJ]; static conn_t *g_conn[MAXOBJ];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint64_t g_next_id = 1;
static _Atomic unsigned g_tls_ok, g_tls_failed;   // the run's finished and failed handshakes (pn_online_state)
static _Atomic int g_tls_open;   // connections with a finished handshake not destroyed yet: the game is in its online menus while one is open
static ctx_t *ctx_of(const void *self) {
    pthread_mutex_lock(&g_mu); ctx_t *r = NULL;
    for (int i = 0; i < MAXOBJ && !r; i++) if (g_ctx[i] && g_ctx[i]->key == self) r = g_ctx[i];
    pthread_mutex_unlock(&g_mu); return r;
}
static void conn_free(conn_t *c);
static conn_t *conn_get(const void *self) {   // the connection with a reference and its lock held, or NULL
    pthread_mutex_lock(&g_mu); conn_t *r = NULL;
    for (int i = 0; i < MAXOBJ && !r; i++) if (g_conn[i] && g_conn[i]->key == self) r = g_conn[i];
    if (r) r->refs++;
    pthread_mutex_unlock(&g_mu);
    if (r) pthread_mutex_lock(&r->mu);
    return r;
}
static void conn_put(conn_t **pc) {   // the end of conn_get's call (a cleanup: every return passes here)
    conn_t *c = *pc; if (!c) return;
    pthread_mutex_unlock(&c->mu);
    pthread_mutex_lock(&g_mu); int last = --c->refs == 0 && atomic_load(&c->dead); pthread_mutex_unlock(&g_mu);
    if (last) conn_free(c);
}
int pn_ssl_pending(int gfd) {   // lock order: g_mu, then a connection's lock (no call takes g_mu while it holds one)
    int n = 0;
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < MAXOBJ; i++) {
        conn_t *c = g_conn[i]; if (!c || c->gfd != gfd) continue;
        pthread_mutex_lock(&c->mu);
        if (c->handshaken) n += (int)(c->npeek - c->opeek) + (int)mbedtls_ssl_get_bytes_avail(&c->ssl);
        pthread_mutex_unlock(&c->mu);
    }
    pthread_mutex_unlock(&g_mu); return n;
}

// ---------- the TLS session ----------
// Android's socket under a connection is always non-blocking (pn_net.c), so Mbed TLS's callbacks never block: they answer WANT_READ / WANT_WRITE. A connection in the
// blocking IoMode then waits for its socket in pn_wait's slices (the core released, no lock held) and goes on; a non-blocking one answers WouldBlock
static int nonblocking(const conn_t *c) { return c->nb; }
static Result io_wait(conn_t *c, int want) {   // 0 to go on, else the result to give up with. Called with the connection's lock, which it lets go while it waits
    if (nonblocking(c)) return c->last = R_WOULD_BLOCK;
    int h = c->hfd;   // read under the lock: a SetSocketDescriptor on another thread may change it while this one waits
    pthread_mutex_unlock(&c->mu);
    int r = pn_wait_fd(h, want == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT, -1), e = errno;
    pthread_mutex_lock(&c->mu);
    if (atomic_load(&c->dead)) return c->last = R_NO_SOCKET;   // Destroyed while it waited (cn_destroy shut the socket down to wake it)
    if (r < 0) { LOG("online: ssl %llu (%s): wait for the socket: %s", (unsigned long long)c->id, c->host, strerror(e)); return c->last = R_INTERNAL; }
    return 0;
}
static int bio_send(void *p, const unsigned char *b, size_t n) {
    conn_t *c = p; long r = send(c->hfd, b, n, MSG_NOSIGNAL);
    if (r >= 0) return (int)r;
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
}
static int bio_recv(void *p, unsigned char *b, size_t n) {
    conn_t *c = p; long r = recv(c->hfd, b, n, 0);
    if (r >= 0) return (int)r;   // 0: the peer closed
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED;
}
static void tls_err(const conn_t *c, const char *what, int r) { char b[160]; mbedtls_strerror(r, b, sizeof b); LOG("online: ssl %llu (%s): %s: %s (-%#x)", (unsigned long long)c->id, c->host, what, b, (unsigned)-r); }
static const char *redirected_for(const conn_t *c) {   // the host the DNS redirect stood in for, when the connection goes to one of its addresses
    struct sockaddr_in s; socklen_t l = sizeof s;
    return !getpeername(c->hfd, (struct sockaddr *)&s, &l) && s.sin_family == AF_INET ? pn_redirected_host(s.sin_addr.s_addr) : NULL;
}
static const char *server_name(conn_t *c, const char *red) {
    struct in_addr a;
    if (c->host[0] && !inet_pton(AF_INET, c->host, &a)) return c->host;
    return red ? red : c->host[0] ? c->host : NULL;
}
static Result tls_setup(conn_t *c) {
    pthread_once(&g_rng_once, rng_init);
    mbedtls_ssl_config_init(&c->conf); mbedtls_ssl_init(&c->ssl); c->setup = 1;
    int r = mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (r) { tls_err(c, "config", r); return R_INTERNAL; }
    char red[128]; const char *rp = redirected_for(c); if (rp) snprintf(red, sizeof red, "%s", rp);
    const char *sni = server_name(c, rp ? red : NULL);
    c->trust.redirected = rp != NULL;
    snprintf(c->trust.host, sizeof c->trust.host, "%s", sni ? sni : "");   // a pinned key counts for this host alone (pn_trust.c)
    pn_trust_conf(&c->conf, &c->trust);
    mbedtls_ssl_conf_rng(&c->conf, pn_random, NULL);
    if (c->alpn_list[0] && (r = mbedtls_ssl_conf_alpn_protocols(&c->conf, c->alpn_list))) { tls_err(c, "ALPN", r); return R_INTERNAL; }
    if ((r = mbedtls_ssl_setup(&c->ssl, &c->conf))) { tls_err(c, "setup", r); return R_INTERNAL; }
    if (sni && (r = mbedtls_ssl_set_hostname(&c->ssl, sni))) { tls_err(c, "server name", r); return R_INTERNAL; }
    if (sni && sni != c->host) snprintf(c->host, sizeof c->host, "%s", sni);
    mbedtls_ssl_set_bio(&c->ssl, c, bio_send, bio_recv, NULL);
    return RES_OK;
}
static Result handshake(conn_t *c) {
    if (c->hfd < 0) return c->last = R_NO_SOCKET;
    if (c->handshaken) return RES_OK;
    if (c->failed) return c->last = R_INTERNAL;   // a failed handshake stays failed: Mbed TLS's context takes no second try
    if (!c->setup && tls_setup(c)) return c->last = R_INTERNAL;
    for (;;) {
        int r = mbedtls_ssl_handshake(&c->ssl);
        if (!r) break;
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) { Result w = io_wait(c, r); if (w) return w; continue; }
        tls_err(c, "handshake", r);
        uint32_t f = mbedtls_ssl_get_verify_result(&c->ssl);
        if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED && f && f != (uint32_t)-1) {
            char why[256]; mbedtls_x509_crt_verify_info(why, sizeof why, "", f);
            for (char *p = why; *p; p++) if (*p == '\n') *p = *(p + 1) ? ';' : 0;
            LOG("online: ssl %llu (%s): server certificate refused (checked against %s): %s", (unsigned long long)c->id, c->host, pn_trust_how(&c->trust), why);
            c->verify = R_INTERNAL;
        }
        c->failed = 1; atomic_fetch_add(&g_tls_failed, 1);
        return c->last = R_INTERNAL;
    }
    c->handshaken = 1; atomic_fetch_add(&g_tls_ok, 1); atomic_fetch_add(&g_tls_open, 1);
    char subj[256] = "(none)"; const mbedtls_x509_crt *crt = mbedtls_ssl_get_peer_cert(&c->ssl);
    if (crt) mbedtls_x509_dn_gets(subj, sizeof subj, &crt->subject);
    LOG("online: ssl %llu to %s: %s, %s; server certificate %s, verified by %s", (unsigned long long)c->id, c->host[0] ? c->host : "(no name)",
        mbedtls_ssl_get_version(&c->ssl), mbedtls_ssl_get_ciphersuite(&c->ssl), subj, pn_trust_how(&c->trust));
    return c->last = RES_OK;
}
// An HTTP request's method and path, or the answer's status line, into the run log, which players share on issues: no query (it can carry tokens), and each path
// segment that may name a player or an account (5 or more digits, or 16 or more letters and digits in a row: an ID, a key, a token) as <id>
static int id_like(const char *s, size_t n) {
    size_t digits = 0, run = 0, longest = 0;
    for (size_t i = 0; i < n; i++) {
        char ch = s[i]; int alnum = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        digits += ch >= '0' && ch <= '9';
        run = alnum ? run + 1 : 0; if (run > longest) longest = run;
    }
    return digits >= 5 || longest >= 16;
}
static int starts(const char *b, size_t n, const char *p) { size_t l = strlen(p); return n >= l && !memcmp(b, p, l); }
static void first_line(const char *what, conn_t *c, const char *b, size_t n, int request) {
    size_t k = 0; while (k < n && k < 120 && b[k] != '\r' && b[k] != '\n' && !(request && b[k] == '?')) k++;
    if (!(request ? starts(b, n, "GET ") || starts(b, n, "POST ") || starts(b, n, "PUT ") || starts(b, n, "DELETE ") : starts(b, n, "HTTP/"))) return;
    char out[160]; size_t o = 0;
    for (size_t i = 0; i < k && o + 6 < sizeof out;) {
        if (!request || b[i] != '/') { out[o++] = b[i++]; continue; }
        size_t j = i + 1; while (j < k && b[j] != '/' && b[j] != ' ') j++;   // one path segment, b[i + 1 .. j)
        out[o++] = '/';
        if (id_like(b + i + 1, j - i - 1)) { memcpy(out + o, "<id>", 4); o += 4; }
        else { size_t m = j - i - 1, room = sizeof out - 6 - o; if (m > room) m = room; memcpy(out + o, b + i + 1, m); o += m; }
        i = j;
    }
    out[o] = 0;
    LOG("online: ssl %llu %s %s: %s", (unsigned long long)c->id, what, c->host, out);
}
static Result tls_read(conn_t *c, char *b, int *out, unsigned n, int peek) {
    if (out) *out = 0;
    if (!c->handshaken) { Result r = handshake(c); if (r) return r; }
    if (c->npeek > c->opeek) {
        size_t k = c->npeek - c->opeek; if (k > n) k = n;
        memcpy(b, c->peek + c->opeek, k); if (!peek) c->opeek += k;
        if (c->opeek == c->npeek) c->npeek = c->opeek = 0;
        if (out) *out = (int)k; return c->last = RES_OK;
    }
    for (;;) {
        int r = mbedtls_ssl_read(&c->ssl, peek ? c->peek : (unsigned char *)b, peek ? sizeof c->peek : n);
        if (r > 0) {
            if (!c->rx) first_line("answer from", c, peek ? (char *)c->peek : b, (size_t)r, 0);
            c->rx += (uint64_t)r;
            if (peek) { c->npeek = (size_t)r; c->opeek = 0; if ((unsigned)r > n) r = (int)n; memcpy(b, c->peek, (size_t)r); }
            if (out) *out = r; return c->last = RES_OK;
        }
        if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_SSL_CONN_EOF) return c->last = RES_OK;   // closed: 0 bytes
        if (r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) { Result w = io_wait(c, r); if (w) return w; continue; }
        tls_err(c, "read", r); return c->last = R_INTERNAL;
    }
}
static Result tls_write(conn_t *c, const char *b, int *out, unsigned n) {
    if (out) *out = 0;
    if (!c->handshaken) { Result r = handshake(c); if (r) return r; }
    while (c->writing) {   // Mbed TLS sends the rest of a half-sent record only with its own writer's data: a second writer would lose its bytes and repeat the first's
        pthread_mutex_unlock(&c->mu); pn_wait(NULL, 0, 5); pthread_mutex_lock(&c->mu);   // its turn after that record (the core released meanwhile)
        if (atomic_load(&c->dead)) return c->last = R_NO_SOCKET;
    }
    for (;;) {
        int r = mbedtls_ssl_write(&c->ssl, (const unsigned char *)b, n);
        if (r >= 0) { if (!c->tx) first_line("request to", c, b, (size_t)r, 1); c->tx += (uint64_t)r; if (out) *out = r; return c->last = RES_OK; }
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) { c->writing = !nonblocking(c); Result w = io_wait(c, r); c->writing = 0; if (w) return w; continue; }
        tls_err(c, "write", r); return c->last = R_INTERNAL;
    }
}
static int pending(conn_t *c) { return c->handshaken ? (int)(c->npeek - c->opeek) + (int)mbedtls_ssl_get_bytes_avail(&c->ssl) : 0; }

// ---------- Context ----------
static Result ctx_create(const void *self, int version) {
    if (ctx_of(self)) return RES_OK;
    ctx_t *x = calloc(1, sizeof *x); if (!x) return R_INTERNAL;
    x->key = self; x->id = atomic_fetch_add(&g_next_id, 1);
    pthread_mutex_lock(&g_mu); int i = 0; while (i < MAXOBJ && g_ctx[i]) i++; if (i < MAXOBJ) g_ctx[i] = x; pthread_mutex_unlock(&g_mu);
    if (i == MAXOBJ) { free(x); LOG("[RED] online: ssl: more than %d contexts", MAXOBJ); return R_INTERNAL; }
    LOG("online: ssl context %llu (version %#x)", (unsigned long long)x->id, version);
    return RES_OK;
}
static Result ctx_destroy(const void *self) {
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < MAXOBJ; i++) if (g_ctx[i] && g_ctx[i]->key == self) { free(g_ctx[i]); g_ctx[i] = NULL; }
    pthread_mutex_unlock(&g_mu); return RES_OK;
}
static Result ctx_create(const void *self, int version);
static ctx_t *ctx_adopt(const void *self) {   // a context the game uses without a Create seen here: taken as one, as the service would have it
    ctx_t *x = ctx_of(self);
    if (!x && self) { LOG("online: ssl: a context never created here is in use: adopted"); ctx_create(self, -1); x = ctx_of(self); }
    return x;
}
static Result ctx_id(const void *self, uint64_t *out) { ctx_t *x = ctx_adopt(self); if (out) *out = x ? x->id : 0; TRACE("Context::GetContextId(%p) = %llu", self, (unsigned long long)(x ? x->id : 0)); return x ? RES_OK : R_INTERNAL; }
static Result ctx_pki(const void *self, uint64_t *id, const char *what, unsigned n) {   // certificates the game brings: kept by nobody, as nothing is verified
    if (id) *id = atomic_fetch_add(&g_next_id, 1);
    LOG("online: ssl context %llu: %s (%u bytes) taken, not used", (unsigned long long)(ctx_of(self) ? ctx_of(self)->id : 0), what, n);
    return RES_OK;
}

// ---------- Connection ----------
static Result cn_create(const void *self, const void *ctx) {
    conn_t *c = calloc(1, sizeof *c); if (!c) return R_INTERNAL;
    c->key = self; c->id = atomic_fetch_add(&g_next_id, 1); c->gfd = c->hfd = -1;
    pthread_mutex_init(&c->mu, NULL);
    ctx_t *x = ctx_adopt(ctx); c->ctx_id = x ? x->id : 0;
    TRACE("Connection::Create(%p, context %p = %llu)", self, ctx, (unsigned long long)c->ctx_id);
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < MAXOBJ; i++) if (g_conn[i] && g_conn[i]->key == self) { LOG("[RED] online: ssl connection object created twice without Destroy"); }
    int i = 0; while (i < MAXOBJ && g_conn[i]) i++; if (i < MAXOBJ) g_conn[i] = c;
    pthread_mutex_unlock(&g_mu);
    if (i == MAXOBJ) { pthread_mutex_destroy(&c->mu); free(c); LOG("[RED] online: ssl: more than %d connections", MAXOBJ); return R_INTERNAL; }
    return RES_OK;
}
static void conn_free(conn_t *c) {   // no call holds it any more
    if (c->handshaken) { mbedtls_ssl_close_notify(&c->ssl); atomic_fetch_sub(&g_tls_open, 1); }
    if (c->setup) { mbedtls_ssl_free(&c->ssl); mbedtls_ssl_config_free(&c->conf); }
    if (c->hfd >= 0) close(c->hfd);
    LOG("online: ssl %llu (%s) closed: sent %llu, received %llu bytes", (unsigned long long)c->id, c->host, (unsigned long long)c->tx, (unsigned long long)c->rx);
    pthread_mutex_destroy(&c->mu);
    free(c);
}
// How the game's connections to Nextendo stand this run, for the quick menu's Online card (Bridge.onlineState, peanuts_services.c): one finished handshake
// is connected, failures without one are no answer (dev.peanuts.online.NextendoText.connection); tls_open: connections open now (Mario Kart 8 Deluxe keeps
// one to Nextendo through its online menus and closes it when the player leaves them); session 1 while the game declares its online play open
#pragma weak pn_online_session
size_t pn_online_state(char *out, size_t cap) {
    int n = snprintf(out, cap, "tls_ok %u tls_failed %u connect_failed %u tls_open %d session %d", atomic_load(&g_tls_ok), atomic_load(&g_tls_failed),
                     pn_net_connect_failed(), atomic_load(&g_tls_open), pn_online_session ? pn_online_session() : 0);
    return n < 0 ? 0 : (size_t)n;
}
static Result cn_destroy(const void *self) {
    conn_t *c = NULL; int now = 0;
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < MAXOBJ; i++) if (g_conn[i] && g_conn[i]->key == self) { c = g_conn[i]; g_conn[i] = NULL; break; }
    if (c) {
        atomic_store(&c->dead, 1); now = c->refs == 0;
        // calls still in it: a waiting one wakes and ends, and the last of them frees it (conn_put). Under g_mu: that conn_put cannot free it before this line
        if (!now && c->hfd >= 0) shutdown(c->hfd, SHUT_RDWR);
    }
    pthread_mutex_unlock(&g_mu);
    if (!c) return R_INTERNAL;
    if (now) conn_free(c);
    return RES_OK;
}
#define CONN(self, c) conn_t *c __attribute__((cleanup(conn_put))) = conn_get(self); if (!c) { TRACE("%s on a connection never created here (%p)", __func__, self); return R_NO_SOCKET; }
static Result cn_socket(const void *self, int gfd) {
    CONN(self, c);
    int h = pn_sock_host(gfd);
    if (h < 0 || (h = fcntl(h, F_DUPFD_CLOEXEC, 0)) < 0) { LOG("online: ssl %llu: socket %d is not one of ours", (unsigned long long)c->id, gfd); return c->last = R_INVALID_SOCKET; }
    if (c->hfd >= 0) close(c->hfd);
    c->hfd = h; c->gfd = gfd; c->nb = pn_sock_nonblocking(gfd);   // the socket's mode until SetIoMode says otherwise
    if (!c->do_not_close) { pn_sock_close(gfd); c->gfd = -1; }   // Horizon's ssl owns the socket now
    TRACE("SetSocketDescriptor(%llu, %d)", (unsigned long long)c->id, gfd);
    return c->last = RES_OK;
}
static Result cn_host(const void *self, const char *h, unsigned n) {
    CONN(self, c); size_t k = 0;
    while (h && k < n && k < sizeof c->host - 1 && h[k]) { c->host[k] = h[k]; k++; }
    c->host[k] = 0; TRACE("SetHostName(%llu, \"%s\")", (unsigned long long)c->id, c->host); return RES_OK;
}
static Result cn_iomode(const void *self, int mode) {
    CONN(self, c);
    if (c->hfd < 0) return c->last = R_NO_SOCKET;
    c->nb = mode == IO_NONBLOCKING;   // the connection's own mode: the socket's O_NONBLOCK is shared with the game's descriptor and stays set (pn_net.c)
    TRACE("SetIoMode(%llu, %d)", (unsigned long long)c->id, mode);
    return RES_OK;
}
static Result cn_option(const void *self, int opt, int on) {
    CONN(self, c);
    TRACE("SetOption(%llu, %d, %d)", (unsigned long long)c->id, opt, on);
    if (opt == OPT_DO_NOT_CLOSE_SOCKET) c->do_not_close = on;
    else LOG("online: ssl %llu: option %d %s (taken, not used)", (unsigned long long)c->id, opt, on ? "on" : "off");
    return RES_OK;
}
// The server's certificate: with a buffer from SetServerCertBuffer, the handshake writes the server's own certificate (DER) into it, as Horizon's does without
// GetServerCertChain (no game here asks for the chain: that format, magic "CertChMN", is not written). DoHandshake's size and count, and GetServerCertDetail,
// describe it. The SDK's own GetServerCertDetail cannot: it reads the size and count from its Connection object, which the SDK's handshake fills and this one
// never touches (Animal Crossing: New Horizons' libcurl, error 2219-1035 before any byte was sent).
static Result cn_certbuf(const void *self, char *b, uint32_t n) {
    CONN(self, c);
    c->cert_buf = b; c->cert_cap = b ? n : 0; c->cert_size = 0;
    TRACE("SetServerCertBuffer(%llu, %u bytes)", (unsigned long long)c->id, n);
    return RES_OK;
}
static Result cn_handshake(const void *self, uint32_t *size, uint32_t *count) {
    CONN(self, c);
    if (size) *size = 0;
    if (count) *count = 0;
    Result r = handshake(c);
    TRACE("DoHandshake(%llu) = %#x", (unsigned long long)c->id, r);
    const mbedtls_x509_crt *crt = r ? NULL : mbedtls_ssl_get_peer_cert(&c->ssl);
    if (crt && c->cert_buf && !c->cert_size) {
        if (crt->raw.len <= c->cert_cap) { memcpy(c->cert_buf, crt->raw.p, crt->raw.len); c->cert_size = (uint32_t)crt->raw.len; }
        else LOG("online: ssl %llu (%s): the server certificate (%zu bytes) does not fit the game's buffer (%u bytes)", (unsigned long long)c->id, c->host, crt->raw.len, c->cert_cap);
    }
    if (crt && size) *size = c->cert_size;
    if (crt && count) *count = 1;
    return r;
}
typedef struct { uint32_t size; uint32_t pad; const char *der; } cert_detail_t;   // nn::ssl::Connection::ServerCertDetail (the SDK's GetServerCertDetail writes +0 and +8)
static Result cn_certdetail(const void *self, cert_detail_t *out, const char *b, uint32_t index) {
    CONN(self, c);
    TRACE("GetServerCertDetail(%llu, index %u) = %u bytes", (unsigned long long)c->id, index, c->cert_size);
    if (!out) return R_INTERNAL;
    if (index != 0 || !c->cert_size) return R_INTERNAL;
    out->size = c->cert_size; out->der = b ? b : c->cert_buf;
    return RES_OK;
}
// ALPN: the game's protocols in TLS's wire form (each a length byte and the name), offered as they are. GetNextAlpnProto's state: 0 none offered, 1 agreed, 2 the
// server took none of them.
static Result cn_set_alpn(const void *self, const uint8_t *w, uint32_t n) {
    CONN(self, c);
    unsigned k = 0; char names[160] = "";
    for (uint32_t i = 0; w && i < n && k < 8;) {
        unsigned l = w[i++];
        if (!l || i + l > n || l >= sizeof c->alpn[0]) break;
        memcpy(c->alpn[k], w + i, l); c->alpn[k][l] = 0; c->alpn_list[k] = c->alpn[k];
        snprintf(names + strlen(names), sizeof names - strlen(names), "%s%s", k ? ", " : "", c->alpn[k]);
        k++; i += l;
    }
    c->alpn_list[k] = NULL; c->alpn_asked = k > 0;
    LOG("online: ssl %llu: ALPN offers %s", (unsigned long long)c->id, k ? names : "nothing");
    return RES_OK;
}
static Result cn_get_alpn(const void *self, uint32_t *state, uint8_t *out, uint32_t *len, uint32_t cap) {
    CONN(self, c);
    const char *p = c->handshaken ? mbedtls_ssl_get_alpn_protocol(&c->ssl) : NULL;
    uint32_t n = 0;
    if (p && out) { n = (uint32_t)strlen(p); if (n > cap) n = cap; memcpy(out, p, n); }
    if (state) *state = p ? 1 : c->alpn_asked ? 2 : 0;
    if (len) *len = n;
    TRACE("GetNextAlpnProto(%llu) = %s", (unsigned long long)c->id, p ? p : "(none)");
    return RES_OK;
}
static Result cn_poll(const void *self, uint32_t *out, const uint32_t *in, uint32_t ms) {
    CONN(self, c);
    uint32_t want = in ? *in : EV_READ, got = 0;
    if (out) *out = 0;
    if (c->hfd < 0) return c->last = R_NO_SOCKET;
    if (want & EV_READ && pending(c)) got |= EV_READ;
    struct pollfd p = {c->hfd, (short)((want & EV_READ ? POLLIN : 0) | (want & EV_WRITE ? POLLOUT : 0)), 0};
    pthread_mutex_unlock(&c->mu);   // the wait lets the lock go, as io_wait does: a Write on another thread (the request this Poll waits to be answered) goes on
    int r = pn_wait(&p, 1, got ? 0 : ms == UINT32_MAX ? -1 : (int64_t)ms);   // in slices, the core released
    pthread_mutex_lock(&c->mu);
    if (atomic_load(&c->dead)) return c->last = R_NO_SOCKET;   // Destroyed while it waited
    if (r > 0) {
        if (want & EV_READ && p.revents & (POLLIN | POLLHUP)) got |= EV_READ;
        if (want & EV_WRITE && p.revents & POLLOUT) got |= EV_WRITE;
        if (p.revents & (POLLERR | POLLNVAL)) got |= EV_EXCEPT;
    }
    if (out) *out = got;
    return RES_OK;
}
static Result cn_id(const void *self, uint64_t *out, int which) { CONN(self, c); if (out) *out = which ? c->ctx_id : c->id; return RES_OK; }
static Result cn_pending(const void *self, int *out) { CONN(self, c); if (out) *out = pending(c); return RES_OK; }
static Result cn_last(const void *self, Result *out) { CONN(self, c); if (out) *out = c->last; return RES_OK; }
static Result cn_verify_err(const void *self, Result *out) { CONN(self, c); if (out) *out = c->verify; return RES_OK; }
static Result cn_read(const void *self, char *b, int *out, unsigned n) { CONN(self, c); Result r = tls_read(c, b, out, n, 0); TRACE("Read(%llu, %u) = %#x, %d bytes", (unsigned long long)c->id, n, r, out ? *out : -1); return r; }
static Result cn_peek(const void *self, char *b, int *out, unsigned n) { CONN(self, c); return tls_read(c, b, out, n, 1); }
static Result cn_write(const void *self, const char *b, int *out, unsigned n) { CONN(self, c); Result r = tls_write(c, b, out, n); TRACE("Write(%llu, %u) = %#x, %d bytes", (unsigned long long)c->id, n, r, out ? *out : -1); return r; }

// ================= the table: C++ methods, and the C interface with the same arguments =================
#define WHY "online (dm/peanuts/net): nn::ssl on Mbed TLS"
#define BOTH(cpp, c, ret, cname, ...)                                                                \
    extern const char cname##_bs[];                                                                 \
    PLAT_TABLE(pnforce) static const hle_force_ent pn_force_##cname##_c = {c, (void *)(uintptr_t)cname##_bs, WHY}; \
    PN_FORCE_BIG(cpp, WHY, ret, cname, __VA_ARGS__)
// Context
PN_FORCE_BIG("_ZN2nn3ssl7Context6CreateENS1_10SslVersionE", WHY, Result, pn_ssl_CtxCreate, const void *s, int v) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return ctx_create(s, v); }
PN_FORCE_BIG("nnsslContextCreate", WHY, Result, pn_ssl_CtxCreate_c, const void *s, int v) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return ctx_create(s, v); }
PN_FORCE_BIG("_ZN2nn3ssl7Context7DestroyEv", WHY, Result, pn_ssl_CtxDestroy, const void *s) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return ctx_destroy(s); }
PN_FORCE_BIG("nnsslContextDestroy", WHY, Result, pn_ssl_CtxDestroy_c, const void *s) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return ctx_destroy(s); }
PN_FORCE_BIG("_ZN2nn3ssl7Context12GetContextIdEPm", WHY, Result, pn_ssl_CtxId, const void *s, uint64_t *o) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return ctx_id(s, o); }
PN_FORCE_BIG("nnsslContextGetContextId", WHY, Result, pn_ssl_CtxId_c, const void *s, uint64_t *o) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return ctx_id(s, o); }
PN_FORCE_BIG("_ZN2nn3ssl7Context15ImportServerPkiEPmPKcjNS0_17CertificateFormatE", WHY, Result, pn_ssl_CtxServerPki, const void *s, uint64_t *id, const char *b, unsigned n, int f) { (void)b; (void)f; return ctx_pki(s, id, "server certificate", n); }
PN_FORCE_BIG("_ZN2nn3ssl7Context15ImportClientPkiEPmPKcS4_jj", WHY, Result, pn_ssl_CtxClientPki, const void *s, uint64_t *id, const char *c, const char *k, unsigned n, unsigned kn) { (void)c; (void)k; (void)kn; return ctx_pki(s, id, "client certificate", n); }
PN_FORCE_BIG("_ZN2nn3ssl7Context19RegisterInternalPkiEPmNS1_11InternalPkiE", WHY, Result, pn_ssl_CtxInternalPki, const void *s, uint64_t *id, int p) { (void)p; return ctx_pki(s, id, "the system's client certificate", 0); }
PN_FORCE_BIG("_ZN2nn3ssl7Context9RemovePkiEm", WHY, Result, pn_ssl_CtxRemovePki, const void *s, uint64_t id) { (void)s; (void)id; return RES_OK; }
// Connection
PN_FORCE_BIG("_ZN2nn3ssl10Connection6CreateEPNS0_7ContextE", WHY, Result, pn_ssl_Create, const void *s, const void *x) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_create(s, x); }
PN_FORCE_BIG("nnsslConnectionCreate", WHY, Result, pn_ssl_Create_c, const void *s, const void *x) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_create(s, x); }
PN_FORCE_BIG("_ZN2nn3ssl10Connection7DestroyEv", WHY, Result, pn_ssl_Destroy, const void *s) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_destroy(s); }
PN_FORCE_BIG("nnsslConnectionDestroy", WHY, Result, pn_ssl_Destroy_c, const void *s) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_destroy(s); }
BOTH("_ZN2nn3ssl10Connection19SetSocketDescriptorEi", "nnsslConnectionSetSocketDescriptor", Result, pn_ssl_Socket, const void *s, int fd) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_socket(s, fd); }
BOTH("_ZN2nn3ssl10Connection11SetHostNameEPKcj", "nnsslConnectionSetHostName", Result, pn_ssl_Host, const void *s, const char *h, unsigned n) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_host(s, h, n); }
BOTH("_ZN2nn3ssl10Connection15SetVerifyOptionENS1_12VerifyOptionE", "nnsslConnectionSetVerifyOption", Result, pn_ssl_Verify, const void *s, int v) { CONN(s, c); (void)c; (void)v; return RES_OK; }
BOTH("_ZN2nn3ssl10Connection9SetIoModeENS1_6IoModeE", "nnsslConnectionSetIoMode", Result, pn_ssl_IoMode, const void *s, int m) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_iomode(s, m); }
BOTH("_ZN2nn3ssl10Connection19SetSessionCacheModeENS1_16SessionCacheModeE", "nnsslConnectionSetSessionCacheMode", Result, pn_ssl_Cache, const void *s, int m) { CONN(s, c); (void)c; (void)m; return RES_OK; }
BOTH("_ZN2nn3ssl10Connection9SetOptionENS1_10OptionTypeEb", "nnsslConnectionSetOption", Result, pn_ssl_Option, const void *s, int o, unsigned on) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_option(s, o, on & 1); }
PN_FORCE_BIG("_ZN2nn3ssl10Connection11DoHandshakeEv", WHY, Result, pn_ssl_Handshake0, const void *s) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_handshake(s, NULL, NULL); }
PN_FORCE_BIG("nnsslConnectionDoHandshake", WHY, Result, pn_ssl_Handshake0_c, const void *s) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_handshake(s, NULL, NULL); }
BOTH("_ZN2nn3ssl10Connection11DoHandshakeEPjS2_", "nnsslConnectionDoHandshakeWithCertBuffer", Result, pn_ssl_Handshake2, const void *s, uint32_t *sz, uint32_t *n) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_handshake(s, sz, n); }
PN_FORCE_BIG("_ZN2nn3ssl10Connection11DoHandshakeEPjS2_Pcj", WHY, Result, pn_ssl_Handshake4, const void *s, uint32_t *sz, uint32_t *n, char *b, unsigned bn) { (void)b; (void)bn; return cn_handshake(s, sz, n); }
BOTH("_ZN2nn3ssl10Connection19SetServerCertBufferEPcj", "nnsslConnectionSetServerCertBuffer", Result, pn_ssl_CertBuf, const void *s, char *b, unsigned n) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_certbuf(s, b, n); }
BOTH("_ZNK2nn3ssl10Connection19GetServerCertDetailEPNS1_16ServerCertDetailEPKcj", "nnsslConnectionGetServerCertDetail", Result, pn_ssl_CertDetail, const void *s, cert_detail_t *o, const char *b, unsigned i) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_certdetail(s, o, b, i); }
BOTH("_ZN2nn3ssl10Connection16SetNextAlpnProtoEPKhj", "nnsslConnectionSetNextAlpnProto", Result, pn_ssl_SetAlpn, const void *s, const uint8_t *w, unsigned n) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_set_alpn(s, w, n); }
BOTH("_ZN2nn3ssl10Connection16GetNextAlpnProtoEPNS1_14AlpnProtoStateEPhPjj", "nnsslConnectionGetNextAlpnProto", Result, pn_ssl_GetAlpn, const void *s, uint32_t *st, uint8_t *o, uint32_t *l, unsigned cap) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_get_alpn(s, st, o, l, cap); }
BOTH("_ZN2nn3ssl10Connection4ReadEPcPij", "nnsslConnectionRead", Result, pn_ssl_Read, const void *s, char *b, int *o, unsigned n) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_read(s, b, o, n); }
BOTH("_ZN2nn3ssl10Connection5WriteEPKcPij", "nnsslConnectionWrite", Result, pn_ssl_Write, const void *s, const char *b, int *o, unsigned n) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_write(s, b, o, n); }
BOTH("_ZN2nn3ssl10Connection4PeekEPcPij", "nnsslConnectionPeek", Result, pn_ssl_Peek, const void *s, char *b, int *o, unsigned n) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_peek(s, b, o, n); }
BOTH("_ZN2nn3ssl10Connection7PendingEPi", "nnsslConnectionPending", Result, pn_ssl_Pending, const void *s, int *o) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_pending(s, o); }
BOTH("_ZN2nn3ssl10Connection4PollEPNS1_9PollEventES3_j", "nnsslConnectionPoll", Result, pn_ssl_Poll, const void *s, uint32_t *o, const uint32_t *i, unsigned ms) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_poll(s, o, i, ms); }
BOTH("_ZN2nn3ssl10Connection18GetVerifyCertErrorEPNS_6ResultE", "nnsslConnectionGetVerifyCertError", Result, pn_ssl_VerifyErr, const void *s, Result *o) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_verify_err(s, o); }
BOTH("_ZN2nn3ssl10Connection15GetConnectionIdEPm", "nnsslConnectionGetConnectionId", Result, pn_ssl_ConnId, const void *s, uint64_t *o) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_id(s, o, 0); }
BOTH("_ZN2nn3ssl10Connection12GetContextIdEPm", "nnsslConnectionGetContextId", Result, pn_ssl_ConnCtxId, const void *s, uint64_t *o) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_id(s, o, 1); }
PN_FORCE_BIG("_ZN2nn3ssl10Connection12GetLastErrorEPNS_6ResultE", WHY, Result, pn_ssl_LastErr, const void *s, Result *o) { t_ra = dm_bigstack_caller(__builtin_return_address(0)); return cn_last(s, o); }
// The older SDK's forms: the count (or -1) is the return value
PN_FORCE_BIG("_ZN2nn3ssl10Connection4ReadEPcj", WHY, int, pn_ssl_Read1, const void *s, char *b, unsigned n) { int o = 0; return cn_read(s, b, &o, n) ? -1 : o; }
PN_FORCE_BIG("_ZN2nn3ssl10Connection5WriteEPKcj", WHY, int, pn_ssl_Write1, const void *s, const char *b, unsigned n) { int o = 0; return cn_write(s, b, &o, n) ? -1 : o; }
PN_FORCE_BIG("_ZN2nn3ssl10Connection7PendingEv", WHY, int, pn_ssl_Pending1, const void *s) { int o = 0; return cn_pending(s, &o) ? -1 : o; }
