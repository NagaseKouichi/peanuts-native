// PEANUTS: which server certificates nn::ssl's connections trust (pn_ssl.c). No host code here, so the PC can test it against the live servers.
#ifndef PN_TRUST_H
#define PN_TRUST_H
#include <mbedtls/ssl.h>

typedef struct {
    int redirected;   // in: the connection goes to an address of the DNS redirect (Nextendo Network)
    char host[256];   // in: the server's name (the connection's SNI): a pinned key is taken only for the host it is pinned to
    int pinned;       // out: the handshake trusted the server by its pinned key
} pn_trust_t;

// Sets conf's verification: always required, with the host name of mbedtls_ssl_set_hostname. A redirected connection trusts Nextendo Network's CA
// (pn_nextendo_ca.h) and, for Nextendo's self-signed servers only, the key pinned to that server's name; any other trusts the phone's system CAs. t must outlive the handshake.
void pn_trust_conf(mbedtls_ssl_config *conf, pn_trust_t *t);
// The same verification of a certificate chain outside a handshake, for the tests: Mbed TLS's flags, 0 when trusted
uint32_t pn_trust_verify(pn_trust_t *t, mbedtls_x509_crt *chain);
const char *pn_trust_how(const pn_trust_t *t);       // what the server was verified against, for the log
int pn_trust_system_count(void);                     // certificates read from the system's store
void pn_trust_set_system_dirs(const char *const *dirs);   // tests only, before the first pn_trust_conf: where the system CAs are
#endif
