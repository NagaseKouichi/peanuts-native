// SPDX-License-Identifier: GPL-3.0-or-later
#include "lsfg.h"
#include <stdio.h>

// The launcher supplies a private staging directory. Never load the DLL as code.
int main(void) {
    lsfg_modules modules = {0};
    int status = lsfg_dll_load("input.dll", &modules);
    if (status != LSFG_OK) {
        fprintf(stderr, "Lossless.dll: %s\n", lsfg_status_name(status));
        return 1;
    }
    for (int i = 0; i < modules.n; ++i) {
        char name[48];
        snprintf(name, sizeof(name), "%u.spv", modules.m[i].id);
        FILE *out = fopen(name, "wb");
        if (!out || fwrite(modules.m[i].words, 4, modules.m[i].nwords, out) != modules.m[i].nwords ||
            fclose(out)) return 2;
    }
    lsfg_modules_free(&modules);
    return 0;
}
