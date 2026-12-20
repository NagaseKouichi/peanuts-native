// PEANUTS: the friends service online (PN_ONLINE=1), replacing hle_friends.c's "unavailable" for the calls a game makes around online play. Each succeeds and
// changes nothing: no friends, nothing recorded, no presence sent (as Lemon's friends service answers them, GPL-3.0-or-later). Mario Kart 8 Deluxe declares an online
// play session and registers the players it meets once it is in a room; with upstream's failures it showed "An error has occurred" at character select.
// Each call is logged the first few times, to see where a game is.
#include "pn_net.h"
#include "../../host/hle_coop.h"   // Peanuts Co-op beside online play: its play history key
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>

#define WHY "online (dm/peanuts/net): friends, succeeds and changes nothing"
#define SEEN(what) do { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 3) LOG("online: friends %s", what); } while (0)

// The game's own online play, as it declares it (DeclareOpen/CloseOnlinePlaySession), and the players it meets there (AddPlayHistory: their in-game names), for
// the quick menu's Online card (Bridge.onlineState, Bridge.onlinePlayers). Mario Kart 8 Deluxe registers the players of a room just before it opens its session,
// so the names gather from the last Close on. They come from other players: kept as printable text of the Basic Multilingual Plane only (what Java's
// modified UTF-8 takes), never logged.
enum { MET_MAX = 12, NAME_B = 64 };
typedef struct { char name[NAME_B]; char lang[8]; } screen_name_t;   // nn::friends::InAppScreenName
static _Atomic int g_session;
static pthread_mutex_t g_met_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_met[MET_MAX][NAME_B]; static int g_nmet;   // under g_met_mu
static size_t clean_name(char *out, const char *s) {   // out: NAME_B bytes; the name's first NAME_B bytes, invalid UTF-8, controls, breaks, zero-width and direction marks dropped
    const unsigned char *in = (const unsigned char *)s; size_t o = 0, i = 0;
    while (i < NAME_B && in[i]) {
        unsigned c = in[i], cp = c, len = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : 0;
        if (!len || i + len > NAME_B) { i++; continue; }   // a 4-byte form (outside the plane) or a stray byte
        if (len > 1) cp = c & (len == 2 ? 0x1f : 0x0f);
        int ok = 1; for (unsigned k = 1; k < len; k++) { if ((in[i + k] & 0xc0) != 0x80) ok = 0; cp = cp << 6 | (in[i + k] & 0x3f); }
        if (!ok || (len == 2 && cp < 0x80) || (len == 3 && (cp < 0x800 || (cp >= 0xd800 && cp <= 0xdfff)))) { i++; continue; }
        i += len;
        if (cp < 0x20 || (cp >= 0x7f && cp < 0xa0) || (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2066 && cp <= 0x2069) || cp == 0xfeff) continue;
        if (cp == ' ' && (!o || out[o - 1] == ' ')) continue;   // no leading or doubled spaces
        if (o + len >= NAME_B) break;
        memcpy(out + o, in + i - len, len); o += len;
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0; return o;
}
#define MET_LOG(what) do { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 6) LOG("online: friends AddPlayHistory: %s", what); } while (0)   // never the name
static void met(const void *other, const void *mine) {   // AddPlayHistory's names: the other player's, then the player's own
    char n[NAME_B], m[NAME_B] = "";
    if (!other || !clean_name(n, ((const screen_name_t *)other)->name)) { MET_LOG("no name left after cleaning"); return; }
    if (mine) clean_name(m, ((const screen_name_t *)mine)->name);
    if (!strcmp(n, m)) { MET_LOG("the same name as the player's own: left out"); return; }
    pthread_mutex_lock(&g_met_mu);
    int seen = 0; for (int i = 0; i < g_nmet; i++) seen |= !strcmp(g_met[i], n);
    if (!seen) { if (g_nmet == MET_MAX) { memmove(g_met[0], g_met[1], sizeof g_met[0] * (MET_MAX - 1)); g_nmet--; } memcpy(g_met[g_nmet++], n, NAME_B); }
    int now = g_nmet;
    pthread_mutex_unlock(&g_met_mu);
    char what[64]; snprintf(what, sizeof what, "%s, %d in the list", seen ? "a name already listed" : "a name kept", now); MET_LOG(what);
}
int pn_online_session(void) { return atomic_load(&g_session); }
size_t pn_online_players(char *out, size_t cap) {   // the names, one a line; a name that does not fit whole is left out
    size_t o = 0; if (!cap) return 0;
    pthread_mutex_lock(&g_met_mu);
    for (int i = 0; i < g_nmet; i++) { size_t l = strlen(g_met[i]); if (o + (o > 0) + l >= cap) break; if (o) out[o++] = '\n'; memcpy(out + o, g_met[i], l); o += l; }
    pthread_mutex_unlock(&g_met_mu);
    out[o] = 0; return o;
}
PN_FORCE_BIG("_ZN2nn7friends28DeclareOpenOnlinePlaySessionERKNS_7account3UidE", WHY, Result, pn_fr_Open, const void *u) { (void)u; SEEN("DeclareOpenOnlinePlaySession"); atomic_store(&g_session, 1); return RES_OK; }
PN_FORCE_BIG("_ZN2nn7friends29DeclareCloseOnlinePlaySessionERKNS_7account3UidE", WHY, Result, pn_fr_Close, const void *u) {
    (void)u; SEEN("DeclareCloseOnlinePlaySession"); atomic_store(&g_session, 0);
    pthread_mutex_lock(&g_met_mu); g_nmet = 0; pthread_mutex_unlock(&g_met_mu);   // the next room's players gather anew
    return RES_OK;
}
// The key is left as the game passed it, as Lemon's service leaves its buffer. With local wireless over IP in the same start (DM_COOP), upstream's key
// (hle_friends.c: local play's Pia takes a real one from each player, and a missing one ends the session), for online play as well: it is valid for both
#define KEY "_ZN2nn7friends29GetPlayHistoryRegistrationKeyEPNS0_26PlayHistoryRegistrationKeyERKNS_7account3UidEb"
PN_FORCE_BIG(KEY, WHY, Result, pn_fr_Key, void *key, const void *u, unsigned local) {
    Result (*up)(void *, const void *, int) = dm_coop_node() ? (Result (*)(void *, const void *, int))pn_upstream(KEY) : NULL;
    if (up) { SEEN("GetPlayHistoryRegistrationKey (local wireless's)"); return up(key, u, (int)local); }
    (void)key; (void)u; (void)local; SEEN("GetPlayHistoryRegistrationKey"); return RES_OK;
}
PN_FORCE_BIG("_ZN2nn7friends14AddPlayHistoryERKNS_7account3UidERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameESA_", WHY, Result, pn_fr_AddU, const void *u, const void *k, const void *a, const void *b) {
    (void)u; (void)k; SEEN("AddPlayHistory"); met(a, b); return RES_OK;
}
PN_FORCE_BIG("_ZN2nn7friends14AddPlayHistoryERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameES6_", WHY, Result, pn_fr_Add, const void *k, const void *a, const void *b) {
    (void)k; SEEN("AddPlayHistory"); met(a, b); return RES_OK;
}
PN_FORCE_BIG("_ZN2nn7friends13GetFriendListEPiPNS0_6FriendERKNS_7account3UidEiiRKNS0_12FriendFilterE", WHY, Result, pn_fr_ListU, int *n, void *f, const void *u, int off, int cap, const void *flt) {
    (void)f; (void)u; (void)off; (void)cap; (void)flt; if (n) *n = 0; SEEN("GetFriendList (none)"); return RES_OK;
}
PN_FORCE_BIG("_ZN2nn7friends13GetFriendListEPiPNS0_6FriendEiiRKNS0_12FriendFilterE", WHY, Result, pn_fr_List, int *n, void *f, int off, int cap, const void *flt) {
    (void)f; (void)off; (void)cap; (void)flt; if (n) *n = 0; SEEN("GetFriendList (none)"); return RES_OK;
}
PN_FORCE_BIG("_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", WHY, Result, pn_fr_PresInit, void *self, const void *u) { (void)self; (void)u; SEEN("UserPresence::Initialize"); return RES_OK; }
PN_FORCE_BIG("_ZN2nn7friends12UserPresence14SetDescriptionEPKc", WHY, Result, pn_fr_PresDesc, void *self, const char *d) { (void)self; (void)d; SEEN("UserPresence::SetDescription"); return RES_OK; }
PN_FORCE_BIG("_ZN2nn7friends12UserPresence6CommitEv", WHY, Result, pn_fr_PresCommit, void *self) { (void)self; SEEN("UserPresence::Commit"); return RES_OK; }
