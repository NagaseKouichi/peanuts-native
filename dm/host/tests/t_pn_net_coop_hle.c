// PEANUTS: upstream's side of t_pn_net_coop.c: hle_net.c (eventfds, the socket error code, Poll and Select for what is not Android's), hle_coop.c (the co-op node) and
// hle_friends.c (the play history key, its hooks as plain functions of this file)
#include "../hle.h"
#pragma push_macro("HLE_FORCE")
#undef HLE_FORCE
#define HLE_FORCE(mangled, why, ret, cname, ...) static ret plain_##cname(__VA_ARGS__)
#pragma push_macro("HLE_FORCE_BIG")
#undef HLE_FORCE_BIG
#define HLE_FORCE_BIG(mangled, why, ret, cname, ...) static ret plain_##cname(__VA_ARGS__)
#include "../hle_friends.c"
#pragma pop_macro("HLE_FORCE_BIG")
#pragma pop_macro("HLE_FORCE")
#include "../hle_net.c"
#include "../hle_coop.c"

Result t_upstream_key(void *k, const void *u, int local) { return plain_h_fr_GetPHKey(k, u, local); }
