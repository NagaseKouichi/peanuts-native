#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t Result;
enum { RES_OK = 0 };

typedef struct { const char *name; uintptr_t address; } amiibo_import;
const amiibo_import *windows_amiibo_imports(size_t *count);
void *peanuts_amiibo_force(const char *name);
int nxhost_peanuts_amiibo_place(const char *descriptor);
void nxhost_peanuts_amiibo_remove(void);
int windows_write_amiibo_file(const char *directory, const char *name, const void *data, size_t size);

void hle_bind_system_event(void *event, int clear_mode);
uint64_t hle_system_event_binding(const void *event);
void hle_signal_system_event_binding(uint64_t binding);
uint32_t hle_hid_connected_npad(void);
void windows_release_amiibo_events(void);

#define LOG(...) do { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
#define DM_APPLET(name) LOG("Applet: %s", name)
#define PN_FORCE(mangled, why, ret, cname, ...) \
    static ret cname(__VA_ARGS__); \
    static const amiibo_import amiibo_import_##cname __attribute__((section(".amiibo$m"), used)) = \
        {mangled, (uintptr_t)cname}; \
    static ret cname(__VA_ARGS__)

#ifdef __cplusplus
}

bool windows_prepare_amiibo();
void test_windows_amiibo();
#endif
