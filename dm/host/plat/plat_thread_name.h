// The name a thread gets on Android (plat_thread_set_name), printable ASCII only (#2745). Linux keeps 15 bytes of a thread's name, so a guest name cut there could end inside
// a UTF-8 character (Super Mario Odyssey's セーブスレッド): /proc/self/task/<tid>/comm then held bytes that are not UTF-8, and MediaTek's boostfwk, which reads every thread's
// comm over JNI on a touch, aborted the game in CheckJNI's NewStringUTF. Every byte outside 0x20-0x7e becomes '_' (a run of them one '_'); a name with nothing left is "guest"
#pragma once
#include <string.h>

static inline void plat_thread_name_ascii(char out[16], const char *name) {
    int n = 0;
    for (const unsigned char *p = (const unsigned char *)(name ? name : ""); *p && n < 15; p++)
        if (*p >= 0x20 && *p <= 0x7e) out[n++] = (char)*p;
        else if (!n || out[n - 1] != '_') out[n++] = '_';
    out[n] = 0;
    if (!n) memcpy(out, "guest", sizeof "guest");
}
