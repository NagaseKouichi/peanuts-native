#pragma once

#include <stdint.h>
#include <string.h>

#define NVN2_KEY_CTL 0x48

static inline int nvn2_ctl(const uint8_t *control)
{
    uint32_t magic, version;
    memcpy(&magic, control, sizeof(magic));
    memcpy(&version, control + 4, sizeof(version));
    return magic == 0x98761234u && version == 0xc9;
}

static inline void nvn_shader_control_lengths(const void *control, uint32_t *control_bytes, uint32_t *code_bytes)
{
    const uint8_t *bytes = (const uint8_t *)control;
    if (nvn2_ctl(bytes)) {
        memcpy(code_bytes, bytes + 0x44, 4);
        *control_bytes = NVN2_KEY_CTL;
        return;
    }
    uint32_t own;
    memcpy(code_bytes, bytes + 0x704, 4);
    memcpy(&own, bytes + 0x20, 4);
    *control_bytes = own >= 0x760 && own < 0x880 ? own : 0x880;
}
