// PEANUTS: pn_trust.c's verification on the PC, without a network (peanuts/tests/test_online_trust.py builds it with Mbed TLS). The certificates in this folder are
// made for the test only (self-signed, CN=nintendo-private-server, keys not kept): pin_valid.pem and its key's twins pin_expired.pem (2020 to 2021) and
// pin_future.pem (2040 to 2041), and other_valid.pem with another key. The pin is given as the launcher would, PN_NEXTENDO_PIN=host=key.
#include "pn_trust.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PIN_HOST "g2test-lp1.s.n.srv.nintendo.net"
#define PIN_KEY "f4528ed310557b0cf92f59221ea8317e337bab9a3fd209e7f50e7947ca69ef2b"
static int fails;
static void check(const char *what, const char *dir, const char *file, int redirected, const char *host, int want_ok, int want_pinned, uint32_t want_flag) {
    char path[1024]; snprintf(path, sizeof path, "%s/%s", dir, file);
    mbedtls_x509_crt c; mbedtls_x509_crt_init(&c);
    if (mbedtls_x509_crt_parse_file(&c, path)) { printf("FAIL %s: cannot read %s\n", what, path); fails++; return; }
    pn_trust_t t = {.redirected = redirected}; snprintf(t.host, sizeof t.host, "%s", host);
    uint32_t f = pn_trust_verify(&t, &c);
    int ok = (f == 0) == want_ok && t.pinned == want_pinned && (!want_flag || (f & want_flag));
    printf("%s %s (flags %#x, pinned %d)\n", ok ? "ok  " : "FAIL", what, f, t.pinned);
    fails += !ok;
    mbedtls_x509_crt_free(&c);
}
int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    setenv("PN_NEXTENDO_PIN", PIN_HOST "=" PIN_KEY, 1);
    static const char *const none[] = {NULL};
    pn_trust_set_system_dirs(none);   // no system store: an unredirected connection trusts nothing here
    check("the pinned key, for its host", dir, "pin_valid.pem", 1, PIN_HOST, 1, 1, 0);
    check("the pinned key, host name in other case", dir, "pin_valid.pem", 1, "G2TEST-LP1.S.N.SRV.NINTENDO.NET", 1, 1, 0);
    check("the pinned key, for another host", dir, "pin_valid.pem", 1, "g2b309e01-lp1.s.n.srv.nintendo.net", 0, 0, MBEDTLS_X509_BADCERT_NOT_TRUSTED);
    check("the pinned key, no host name", dir, "pin_valid.pem", 1, "", 0, 0, MBEDTLS_X509_BADCERT_NOT_TRUSTED);
    check("the pinned key, expired", dir, "pin_expired.pem", 1, PIN_HOST, 0, 0, MBEDTLS_X509_BADCERT_EXPIRED);
    check("the pinned key, not valid yet", dir, "pin_future.pem", 1, PIN_HOST, 0, 0, MBEDTLS_X509_BADCERT_FUTURE);
    check("another key, for the pinned host", dir, "other_valid.pem", 1, PIN_HOST, 0, 0, MBEDTLS_X509_BADCERT_NOT_TRUSTED);
    check("the pinned key, off the redirect", dir, "pin_valid.pem", 0, PIN_HOST, 0, 0, MBEDTLS_X509_BADCERT_NOT_TRUSTED);
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
