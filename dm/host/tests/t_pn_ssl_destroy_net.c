// PEANUTS: t_pn_ssl_destroy.c's sockets: dm/peanuts/net/pn_net.c with its hooks as plain functions, and the two the test calls
#include "../../peanuts/net/pn_net.h"
#include <sys/types.h>
#include <sys/socket.h>
pid_t gettid(void);   // glibc declares these two only with _GNU_SOURCE, which the host headers do not take on Linux (plat.h's sigcontext)
int accept4(int, struct sockaddr *, socklen_t *, int);
#undef PN_FORCE
#undef PN_FORCE_BIG
#define PN_FORCE(mangled, why, ret, cname, ...) static ret cname(__VA_ARGS__)
#define PN_FORCE_BIG(mangled, why, ret, cname, ...) static ret cname(__VA_ARGS__)
#include "../../peanuts/net/pn_net.c"

int t_socket_tcp(void) { return pn_sk_Socket(2, 1, 6); }
int t_connect(int g, const unsigned char *sa, unsigned n) { return pn_sk2_Connect(g, sa, n); }
