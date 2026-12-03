/*
 * LangSwitch: compact word index (see include/ls_correct.h and
 * tools/build_lexicon.py for the format). Lookups are a binary search over
 * 16-entry front-coded blocks of the memory-mapped data: no parsing at
 * start-up, no allocation, and only the pages a lookup touches are read.
 */
#include "ls_correct.h"

#include <string.h>

typedef struct ls__section {
    uint32_t lang, count, blocks;
    const uint8_t *index;     /* blocks x u32 */
    const uint8_t *data;
    uint32_t size;
} ls__section;

static struct { bool ready; ls__section sec[2]; int n; } L;

static uint32_t ls__u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

bool ls_lex_init(const void *blob, size_t size) {
    const uint8_t *b = blob;
    memset(&L, 0, sizeof L);
    if (!b || size < 12 || memcmp(b, "LSLX", 4) != 0 || ls__u32(b + 4) != 1) return false;
    uint32_t n = ls__u32(b + 8);
    if (n > 2 || 12 + 24 * (size_t)n > size) return false;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *t = b + 12 + 24 * i;
        ls__section *s = &L.sec[i];
        s->lang = ls__u32(t); s->count = ls__u32(t + 4); s->blocks = ls__u32(t + 8);
        uint32_t io = ls__u32(t + 12), dofs = ls__u32(t + 16), ds = ls__u32(t + 20);
        if ((size_t)io + 4 * (size_t)s->blocks > size || (size_t)dofs + ds > size) return false;
        s->index = b + io; s->data = b + dofs; s->size = ds;
    }
    L.n = (int)n;
    L.ready = true;
    return true;
}

bool ls_lex_ready(void) { return L.ready; }

/* Reads the first key of block `blk` (always stored whole). */
static int ls__block_first(const ls__section *s, uint32_t blk, const uint8_t **key) {
    uint32_t o = ls__u32(s->index + 4 * blk);
    if (o + 2 > s->size) return -1;
    *key = s->data + o + 2;
    return s->data[o + 1];
}

static int ls__cmp(const uint8_t *a, int an, const uint8_t *b, int bn) {
    int n = an < bn ? an : bn;
    int c = memcmp(a, b, (size_t)n);
    return c ? c : an - bn;
}

static int ls__find(const ls__section *s, const uint8_t *key, int len) {
    if (!s->blocks || len <= 0 || len > 255) return 0;
    uint32_t lo = 0, hi = s->blocks;          /* last block whose first key <= key */
    while (hi - lo > 1) {
        uint32_t mid = (lo + hi) / 2;
        const uint8_t *k;
        int kn = ls__block_first(s, mid, &k);
        if (kn < 0) return 0;
        if (ls__cmp(k, kn, key, len) <= 0) lo = mid; else hi = mid;
    }
    uint32_t o = ls__u32(s->index + 4 * lo);
    uint32_t end = lo + 1 < s->blocks ? ls__u32(s->index + 4 * (lo + 1)) : s->size;
    uint8_t cur[256];
    int cn = 0;
    while (o + 2 <= end) {
        int shared = s->data[o], sl = s->data[o + 1];
        if (o + 2 + (uint32_t)sl + 1 > end || shared > cn) return 0;
        memcpy(cur + shared, s->data + o + 2, (size_t)sl);
        cn = shared + sl;
        uint8_t flags = s->data[o + 2 + sl];
        int c = ls__cmp(cur, cn, key, len);
        if (c == 0) return flags + 1;
        if (c > 0) return 0;
        o += 3 + (uint32_t)sl;
    }
    return 0;
}

int ls_fa_fold(const char *in, int len, char *out, int cap) {
    int o = 0;
    for (int i = 0; i < len;) {
        uint32_t cp;
        i += ls_utf8_decode(in + i, len - i, &cp);
        if (cp == 0x064A || cp == 0x0649) cp = 0x06CC;          /* Arabic yeh, alef maksura -> Persian yeh */
        else if (cp == 0x0643) cp = 0x06A9;                     /* Arabic kaf -> keheh */
        if (cp == 0x200C || cp == 0x200D || cp == 0x0640 || (cp >= 0x064B && cp <= 0x0652) || cp == 0x0670) continue;
        int n = ls_utf8_encode(cp, out + o, cap - o - 1);
        if (!n) break;
        o += n;
    }
    if (cap > 0) out[o < cap ? o : cap - 1] = 0;
    return o;
}

int ls_lex_lookup(ls_lang lang, const char *word, int len) {
    if (!L.ready || len <= 0 || len > 255) return 0;
    const ls__section *s = NULL;
    for (int i = 0; i < L.n; i++) if (L.sec[i].lang == (uint32_t)lang) s = &L.sec[i];
    if (!s) return 0;
    uint8_t key[256];
    int kn = 0;
    if (lang == LS_LANG_EN) {
        for (int i = 0; i < len; i++) {
            char c = word[i];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            else if (!((c >= 'a' && c <= 'z') || c == '\'')) return 0;
            key[kn++] = (uint8_t)c;
        }
    } else {
        kn = ls_fa_fold(word, len, (char *)key, (int)sizeof key);
    }
    return ls__find(s, key, kn);
}
