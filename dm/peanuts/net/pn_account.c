// PEANUTS: the online account for Nextendo Network (PN_ONLINE=1), replacing hle_account.c's "network service account unavailable".
//
// The network service account is the Nextendo account: its ID is the Nextendo PID, and its id_token is a BAAS-shaped JWT (RS256) whose "nnex" claim carries Nextendo's
// signed 24-hour game token, which the game servers verify. The JWT's own signature is checked by no server but Splatoon 2, so a key made on the phone for this run does
// (the token layout of Nextendo's reference emulator, Ryujinx-Nextendo, as citron-nextendo and Lemon build it, GPL-3.0-or-later).
// The PID and game token come from PN_NEXTENDO_PID / PN_NEXTENDO_TOKEN (the launcher's sign-in). Without them online play stays off for the run (pn_online,
// pn_net.c), so 0xcafe below is never sent. Neither value is ever logged.
//
// Also the error applet, on the big host stack: upstream's hooks (hle_offline.c, hle_misc.c) print on the game thread's own stack, and Mario Kart 8 Deluxe's main thread
// reaches nn::err::ShowError(const ErrorResultVariant &) online with too little of it left: Android's vfprintf ran into the guard page (sig 11 in libc, sp just above the
// stack's end). Offline the game never got there. These versions decode the error code too.
#include "pn_net.h"
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <mbedtls/base64.h>
#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>

#define WHY "online (dm/peanuts/net)"
#define UP(type, name) ((type)pn_upstream(name))
static void code_of(Result r, unsigned *a, unsigned *b) { *a = 2000 + (r & 0x1ff); *b = (r >> 9) & 0x1fff; }   // a Result as the console shows it: 2<module>-<description>

// ---------- error applet ----------
PN_FORCE_BIG("_ZN2nn3err9ShowErrorENS_6ResultE", WHY ": error applet, logged on the host stack", void, pn_err_ShowRes, Result r) {
    unsigned a, b; code_of(r, &a, &b); DM_APPLET("error"); LOG("online: game asks to show error %04u-%04u (Result %#x)", a, b, r);
}
PN_FORCE_BIG("_ZN2nn3err9ShowErrorENS0_9ErrorCodeE", WHY ": error applet, logged on the host stack", void, pn_err_ShowCode, uint64_t c) {
    DM_APPLET("error"); LOG("online: game asks to show error %04u-%04u", (unsigned)(c & 0xffffffff), (unsigned)(c >> 32));
}
// ErrorResultVariant: a state byte (1: holds a Result, 2: holds an ErrorCode {u32 category, u32 number}), the value 4 bytes in (seen in Mario Kart 8 Deluxe: 02 / 0x872 / 1 for 2162-0001)
PN_FORCE_BIG("_ZN2nn3err9ShowErrorERKNS0_18ErrorResultVariantE", WHY ": error applet, logged on the host stack", void, pn_err_ShowVar, const uint8_t *v) {
    DM_APPLET("error");
    if (!v) { LOG("online: game asks to show an error (no variant)"); return; }
    uint32_t w[4]; memcpy(w, v, sizeof w);
    if (v[0] == 1) { unsigned a, b; code_of(w[1], &a, &b); LOG("online: game asks to show error %04u-%04u (Result %#x)", a, b, w[1]); }
    else if (v[0] == 2) LOG("online: game asks to show error %04u-%04u", w[1], w[2]);
    else LOG("online: game asks to show an error (variant %08x %08x %08x %08x)", w[0], w[1], w[2], w[3]);
}

// ---------- the Nextendo identity ----------
static uint64_t g_pid = 0xcafe; static char g_nex[2048];
static pthread_mutex_t g_nex_mu = PTHREAD_MUTEX_INITIALIZER;   // g_nex: a new game token can come in during the run (nxhost_nextendo_token)
static pthread_once_t g_id_once = PTHREAD_ONCE_INIT;
static int token_ok(const char *t) {   // the game token goes into the id_token's JSON unescaped: printable, no quote or backslash, and it fits
    size_t n = t ? strlen(t) : 0;
    if (!n || n >= sizeof g_nex) return 0;
    for (const char *c = t; *c; c++) if ((unsigned char)*c < 0x21 || *c == 0x7f || *c == '"' || *c == '\\') return 0;
    return 1;
}
static int g_renewed;   // a renewed token came in (nxhost_nextendo_token): the start line's older one does not replace it. Under g_nex_mu
static void id_init(void) {   // at the first sign-in, after start has set the environment
    const char *p = getenv("PN_NEXTENDO_PID"), *t = getenv("PN_NEXTENDO_TOKEN");
    if (p && *p) g_pid = strtoull(p, NULL, 10);   // the launcher writes it in decimal: a leading 0 is no octal
    pthread_mutex_lock(&g_nex_mu);
    if (!g_renewed && token_ok(t)) snprintf(g_nex, sizeof g_nex, "%s", t);
    else if (!g_renewed && t && *t) LOG("[RED] online: account: the game token from the launcher is not one (its length or characters): left out");
    int have = g_nex[0] != 0;
    pthread_mutex_unlock(&g_nex_mu);
    LOG("online: account: %s, %s", g_pid != 0xcafe ? "a Nextendo PID" : "no Nextendo PID (0xcafe: the servers will turn it away)", have ? "a game token" : "no game token");
}
// A game token renewed during the run: Nextendo's game token lasts 24 hours and a start takes one with 4 left, so a run that outlives it would fail its next
// sign-in (after a disconnect, or a new online session). The game's process asks Nextendo for a new one before the old one runs out and hands it here
// (dev.nxnative.android.Native.nextendoToken, nxlaunch.c); the next id_token carries it. Never logged. It does not read the environment itself: a call before
// start has set it would have settled the account (PID) on none for the whole run, so id_init stays the first sign-in's
__attribute__((visibility("default"))) void nxhost_nextendo_token(const char *t) {
    if (!token_ok(t)) { LOG("[RED] online: account: a renewed game token that is not one (its length or characters): the old one stays"); return; }
    pthread_mutex_lock(&g_nex_mu); snprintf(g_nex, sizeof g_nex, "%s", t); g_renewed = 1; pthread_mutex_unlock(&g_nex_mu);
    LOG("online: account: a renewed game token");
}

static size_t b64url(const unsigned char *in, size_t n, char *out, size_t cap) {
    size_t k = 0;
    if (mbedtls_base64_encode((unsigned char *)out, cap, &k, in, n)) return 0;
    while (k && out[k - 1] == '=') k--;
    for (size_t i = 0; i < k; i++) out[i] = out[i] == '+' ? '-' : out[i] == '/' ? '_' : out[i];
    out[k] = 0; return k;
}
static void hex(char *out, size_t bytes) { unsigned char b[32]; pn_random(NULL, b, bytes); for (size_t i = 0; i < bytes; i++) sprintf(out + 2 * i, "%02x", b[i]); }

static mbedtls_pk_context g_key; static int g_key_ok;
static pthread_once_t g_key_once = PTHREAD_ONCE_INIT;
static void key_init(void) {   // RSA-2048, made once per run (a second or two on the phone)
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    mbedtls_pk_init(&g_key);
    g_key_ok = !mbedtls_pk_setup(&g_key, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA)) && !mbedtls_rsa_gen_key(mbedtls_pk_rsa(g_key), pn_random, NULL, 2048, 65537);
    clock_gettime(CLOCK_MONOTONIC, &b);
    LOG("online: account: id_token signing key %s (%lld ms)", g_key_ok ? "made" : "[RED] could not be made", (long long)((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000));
}

// The id_token: header and claims as Ryujinx-Nextendo / citron-nextendo / Lemon make them
// The game's installed display version ("4.0.1"), for the id_token's "tv" claim: the profile's build row for this exact main, as nn::oe::GetDisplayVersion
// answers it (hle_sdk16.c), but with no "1.0.0" fallback: an unknown build gets no claim rather than a wrong one. NULL then.
static const char *installed_version(void) {
    const char *v = NULL, *bid = dm_main_build();
#ifdef DM_RUNTIME_PROFILE
    for (unsigned j = 0; j < g_profile.ndisplay_versions; j++) if (!strcasecmp(bid, g_profile.display_versions[j].build)) v = g_profile.display_versions[j].ver;
#elif defined(DM_GAME_DISPLAY_VERSIONS)
    static const struct { const char *build, *ver; } k[] = {DM_GAME_DISPLAY_VERSIONS};
    for (unsigned j = 0; j < sizeof k / sizeof *k; j++) if (!strcasecmp(bid, k[j].build)) v = k[j].ver;
#endif
    if (!v || !*v || strlen(v) > 15) return NULL;
    for (const char *c = v; *c; c++) if (!((*c >= '0' && *c <= '9') || *c == '.')) return NULL;   // digits and dots: it goes into JSON unescaped
    return v;
}

// The id_token: header and claims as Nextendo's developer reference lists them (wiki.nextendo.network/integration, the authentication reference), the layout of
// Ryujinx-Nextendo / citron-nextendo / Lemon. "tv" is the installed display version: the server checks it and refuses any version but the one it serves the game
// at ("Online play needs one exact version of each game", Nextendo's integration guide). Super Smash Bros. Ultimate's login without it answered
// Authentication::ApplicationVersionIsOld (0x80680013, shown as 2306-0819); Mario Kart 8 Deluxe 4.0.1 was taken without it then.
static int make_token(char *out, size_t cap) {
    pthread_once(&g_id_once, id_init); pthread_once(&g_key_once, key_init);
    if (!g_key_ok) return -1;
    static const char *iss = "https://e0d67c509fb203858ebcb2fe3f88c2aa.baas.nintendo.com", *jku = "https://e0d67c509fb203858ebcb2fe3f88c2aa.baas.nintendo.com/1.0.0/certificates";
    long long now = (long long)time(NULL);
    char sub[33], di[33], bsdid[33], jti[37], r[33];
    hex(sub, 16); hex(di, 16); hex(bsdid, 16); hex(r, 16);
    snprintf(jti, sizeof jti, "%.8s-%.4s-4%.3s-a%.3s-%.12s", r, r + 8, r + 12, r + 15, r + 18);
    const char *tv = installed_version();
    static _Atomic int tv_logged;
    if (!atomic_exchange(&tv_logged, 1)) LOG("online: account: id_token's installed version (tv) %s", tv ? tv : "[RED] not known for this build: left out");
    char head[256], *body = malloc(4096), nex[sizeof g_nex]; if (!body) return -1;
    pthread_mutex_lock(&g_nex_mu); memcpy(nex, g_nex, sizeof nex); pthread_mutex_unlock(&g_nex_mu);
    snprintf(head, sizeof head, "{\"alg\":\"RS256\",\"kid\":\"nextendo-baas-key-1\",\"typ\":\"id_token\",\"jku\":\"%s\"}", jku);
    snprintf(body, 4096, "{\"sub\":\"%s\",\"aud\":\"ed9e2f05d286f7b8\",\"iss\":\"%s\",\"typ\":\"id_token\",\"iat\":%lld,\"exp\":%lld,\"jku\":\"%s\",\"jti\":\"%s\","
             "\"di\":\"%s\",\"sn\":\"XAW10000000000\",\"bs:did\":\"%s\",\"hm\":true,"
             "\"nintendo\":{\"dt\":\"NX Prod 1\",\"pc\":\"HAC\",\"di\":\"%s\",\"sn\":\"XAW10000000000\",\"ist\":false},%s%s%s\"nnex\":\"%s\"}",
             sub, iss, now, now + 3 * 60 * 60, jku, jti, di, bsdid, di, tv ? "\"tv\":\"" : "", tv ? tv : "", tv ? "\"," : "", nex);
    size_t k = b64url((const unsigned char *)head, strlen(head), out, cap);
    if (!k || k + 2 >= cap) { free(body); return -1; }
    out[k++] = '.';
    size_t m = b64url((const unsigned char *)body, strlen(body), out + k, cap - k); free(body);
    if (!m || k + m + 2 >= cap) return -1;
    k += m;
    unsigned char hash[32], sig[512]; size_t sl = 0;
    if (mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const unsigned char *)out, k, hash) ||
        mbedtls_pk_sign(&g_key, MBEDTLS_MD_SHA256, hash, sizeof hash, sig, sizeof sig, &sl, pn_random, NULL)) return -1;
    out[k++] = '.';
    m = b64url(sig, sl, out + k, cap - k);
    return m ? (int)(k + m) : -1;
}

// ---------- network service account ----------
PN_FORCE_BIG("_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE", WHY ": the Nextendo account", Result, pn_acc_IsNsa, uint8_t *out, const void *u) {
    (void)u; if (out) *out = 1; return RES_OK;
}
PN_FORCE_BIG("_ZN2nn7account36EnsureNetworkServiceAccountAvailableERKNS0_10UserHandleE", WHY ": the Nextendo account", Result, pn_acc_EnsureNsa, const void *u) { (void)u; return RES_OK; }
PN_FORCE_BIG("_ZN2nn7account26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdERKNS0_10UserHandleE", WHY ": the Nextendo PID", Result, pn_acc_NsaId, uint64_t *id, const void *u) {
    (void)u; pthread_once(&g_id_once, id_init); if (id) *id = g_pid; return RES_OK;
}
// The token is made at the first load; the async request only has to succeed (its context completes at once, upstream's GetSystemEvent / HasDone)
PN_FORCE_BIG("_ZN2nn7account44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextERKNS0_10UserHandleE", WHY ": succeeds", Result, pn_acc_EnsureToken, void *ctx, const void *u) {
    (void)ctx; (void)u; pthread_once(&g_key_once, key_init); return RES_OK;
}
PN_FORCE_BIG("_ZN2nn7account12AsyncContext9GetResultEv", WHY ": the account's requests succeed", Result, pn_acc_AsyncResult, void *self) { (void)self; return RES_OK; }
PN_FORCE_BIG("_ZN2nn7account37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE", WHY ": the Nextendo id_token", Result, pn_acc_LoadToken, uint64_t *n, char *b, uint64_t cap, const void *u) {
    (void)u;
    char *t = malloc(8192); int k = t ? make_token(t, 8192) : -1;
    if (k < 0 || !b || (uint64_t)k >= cap) { LOG("online: account: id_token %s (buffer %" PRIu64 ")", k < 0 ? "[RED] not made" : "does not fit", cap); free(t); if (n) *n = 0; return RES_FAIL; }
    memcpy(b, t, (size_t)k + 1); free(t);
    if (n) *n = (uint64_t)k;
    LOG("online: account: id_token handed out (%d bytes)", k);
    return RES_OK;
}
// The Nintendo Account's cached info, for its country: Mario Kart 8 Deluxe shows a player's flag from CachedNintendoAccountInfo::GetCountry, and upstream's answer (no
// Nintendo Account, 2162-0001) left it with none. CachedNintendoAccountInfo, as the SDK's getters read it (Mario Kart 8 Deluxe's SDK 4.4: GetBirthday, GetGender and
// GetCountry return the object at +0x00, +0x10 and +0x20, with the string's length from a bounded strlen of 16, 8 and 4): the birthday, the gender, and the country as
// an ISO 3166-1 alpha-2 code, which PN_NEXTENDO_COUNTRY gives (the launcher's, dev.peanuts.online.Nextendo.country). The birthday and gender are left empty. Without
// PN_NEXTENDO_COUNTRY, upstream's answer. The player's name is not this file's: the game asks GetNickname, which hle_account.c answers from Settings › Users (DM_USERS)
PN_FORCE_BIG("_ZN2nn7account29LoadCachedNintendoAccountInfoEPNS0_25CachedNintendoAccountInfoERKNS0_10UserHandleEPvm", WHY ": the account's country (PN_NEXTENDO_COUNTRY)", Result, pn_acc_NaInfo, void *info, const void *u, void *buf, uint64_t n) {
    const char *cc = getenv("PN_NEXTENDO_COUNTRY");
    int ok = cc && strlen(cc) == 2 && cc[0] >= 'A' && cc[0] <= 'Z' && cc[1] >= 'A' && cc[1] <= 'Z';
    static _Atomic int once;
    if (ok && info) {
        memset(info, 0, 0x24); memcpy((char *)info + 0x20, cc, 2);
        if (!atomic_exchange(&once, 1)) LOG("online: account LoadCachedNintendoAccountInfo: the account's country (PN_NEXTENDO_COUNTRY; not written to the log)");
        return RES_OK;
    }
    Result r = UP(Result (*)(void *, const void *, void *, uint64_t), "_ZN2nn7account29LoadCachedNintendoAccountInfoEPNS0_25CachedNintendoAccountInfoERKNS0_10UserHandleEPvm")(info, u, buf, n);
    if (!atomic_exchange(&once, 1)) { unsigned a, c; code_of(r, &a, &c); LOG("online: account LoadCachedNintendoAccountInfo -> %04u-%04u (no PN_NEXTENDO_COUNTRY%s: upstream's answer)", a, c, cc && !ok ? " of two capital letters" : ""); }
    return r;
}
