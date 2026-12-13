#pragma once

#include <stdint.h>
#include <string.h>

// Horizon's Language enum indexes these eight-byte language codes.
static const char k_lang_code[][8] = {
    "ja", "en-US", "fr", "de", "it", "es", "zh-CN", "ko", "nl", "pt", "ru", "zh-TW",
    "en-GB", "fr-CA", "es-419", "zh-Hans", "zh-Hant", "pt-BR", "pl", "th"
};

// Older SDKs use the region-specific codes for Simplified and Traditional Chinese.
static inline unsigned language_code_matches(int32_t lang, const char *code)
{
    if ((unsigned)lang >= sizeof k_lang_code / sizeof *k_lang_code) return 0;
    if (!strncmp(k_lang_code[lang], code, 8)) return 1;
    switch (lang) {
        case 6:  return !strncmp(code, "zh-Hans", 8);
        case 15: return !strncmp(code, "zh-CN", 8);
        case 11: return !strncmp(code, "zh-Hant", 8);
        case 16: return !strncmp(code, "zh-TW", 8);
        default: return 0;
    }
}
