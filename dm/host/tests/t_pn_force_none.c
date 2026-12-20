// PEANUTS: loader.c's online hook (pn_force_lookup, dm/peanuts/net, PLAT_ANDROID only) for a host test that builds loader.c without the online host:
// it answers no online hook, as the host does while PN_ONLINE is not set
#include <stddef.h>
void *pn_force_lookup(const char *name);
void *pn_force_lookup(const char *name) { (void)name; return NULL; }
