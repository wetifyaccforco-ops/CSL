/*
 * LangSwitch: physical-key mapping between the supported layouts
 * (see include/ls_correct.h). Tables: src/keymaps_data.h (generated).
 */
#include "ls_correct.h"

#include <stddef.h>

const uint8_t LS_KEY_SCANS[LS_KEY_COUNT] = {
    0x29, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B,
    0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x2B,
    0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x56, 0x39
};

#include "keymaps_data.h"

int ls_keymap_count(void) { return (int)(sizeof ls__keymaps / sizeof ls__keymaps[0]); }

const ls_keymap *ls_keymap_at(int i) {
    return i >= 0 && i < ls_keymap_count() ? &ls__keymaps[i] : NULL;
}

const ls_keymap *ls_keymap_find(uint32_t klid) {
    for (int i = 0; i < ls_keymap_count(); i++)
        if (ls__keymaps[i].klid == klid) return &ls__keymaps[i];
    return NULL;
}

static bool ls__usable(uint16_t c) { return c != 0 && c != 0xFFFF; }

ls_map_status ls_map_char(const ls_keymap *from, const ls_keymap *to, uint32_t cp, uint32_t *out) {
    *out = cp;
    if (!from || !to || cp > 0xFFFF) return LS_MAP_SAME;
    /* Plain and Shift first; AltGr only when the character is nowhere else. */
    static const int passes[2][2] = { { 0, 1 }, { 2, 3 } };
    for (int p = 0; p < 2; p++) {
        int found = 0;
        uint32_t result = cp;
        bool none = false, differ = false;
        for (int k = 0; k < LS_KEY_COUNT; k++)
            for (int s = 0; s < 2; s++) {
                int col = passes[p][s];
                if (from->ch[k][col] != cp || (from->dead[k] >> col & 1)) continue;
                uint16_t t = to->ch[k][col];
                bool ok = ls__usable(t) && !(to->dead[k] >> col & 1);
                if (found == 0) { result = ok ? t : cp; none = !ok; }
                else if ((ok ? t : cp) != result) differ = true;
                found++;
            }
        if (found) {
            if (differ) { *out = result; return LS_MAP_AMBIGUOUS; }
            if (none) return LS_MAP_NONE;
            *out = result;
            return LS_MAP_OK;
        }
    }
    return LS_MAP_SAME;
}

/* ---- UTF-8 ---- */

int ls_utf8_decode(const char *s, int len, uint32_t *cp) {
    const unsigned char *u = (const unsigned char *)s;
    if (len <= 0) { *cp = 0; return 1; }
    unsigned c = u[0];
    int n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (n == 0 || n > len) { *cp = 0xFFFD; return 1; }
    uint32_t v = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
    for (int i = 1; i < n; i++) {
        if ((u[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        v = (v << 6) | (u[i] & 0x3F);
    }
    static const uint32_t min[5] = { 0, 0, 0x80, 0x800, 0x10000 };
    if (v < min[n] || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) { *cp = 0xFFFD; return 1; }
    *cp = v;
    return n;
}

int ls_utf8_encode(uint32_t cp, char *out, int cap) {
    if (cp < 0x80) { if (cap < 1) return 0; out[0] = (char)cp; return 1; }
    if (cp < 0x800) { if (cap < 2) return 0; out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        if (cap < 3) return 0;
        out[0] = (char)(0xE0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cap < 4) return 0;
    out[0] = (char)(0xF0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}
