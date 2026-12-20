// Stub for t_fs: strong implementation of the front end's save-failure notification (a separate compilation unit that replaces the weak implementation in hle_fs.c at link time, the same way the iOS front end does it)
int g_nfail, g_lasterr;
void front_save_failed(int err) { g_nfail++; g_lasterr = err; }

// the loader's module table (dm.h): the unit test has no modules, so the table is empty
#include "../dm.h"
module_t *g_mod;
int g_nmod;
// the guest address space (hle_svc.c): the unit test has none, so every stack is a host stack and the big-stack takeovers run on it directly (hle_bigstack.c)
#include <stdint.h>
int dm_guest_as_contains(uintptr_t a) { (void)a; return 0; }
// main's imports (loader.c) and the MiiModel stand-in (hle_mii.c): no main module, no system data
int dm_game_imports(const char *prefix) { (void)prefix; return 0; }
int dm_mii_standin(const char *dir) { (void)dir; return 0; }
// the console's users (hle_account.c): one, as hle_fs.c's weak form says; t_fs sets more to check Unmount
int g_test_users = 1;
int dm_account_users(void) { return g_test_users; }
// the guest scheduler (hle_thread.c): no guest threads, so no handoff to leave
void dm_thread_service_request(void) {}
void dm_thread_save_request(void) {}   // PEANUTS
// no mod library (hle_mod.c): each hook gives the host's own answer
const char *dm_mod_rom_redirect(const char *rest) { (void)rest; return NULL; }
void dm_mod_save_commit_extra(const char *name, const char *work_dir) { (void)name; (void)work_dir; }
int dm_mod_save_hidden(const char *file) { (void)file; return 0; }
