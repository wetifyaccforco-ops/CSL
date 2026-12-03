/*
 * LangSwitch: the shared English/Persian layout correction engine.
 *
 * Pure C99, no Windows dependency: the same code serves manual correction
 * (Phase 02) and smart correction (Phase 03) and is unit tested on every
 * platform. It knows nothing about windows, editors or the UI.
 *
 * Scope: English (US, United Kingdom) <-> Persian (Persian, Persian
 * Standard) only. Text in any other layout is never touched.
 *
 * Pipeline for a piece of text:
 *   tokens (whitespace kept byte for byte)
 *   -> per token: script, protected-pattern check, physical-key mapping to
 *      the other layout, lexical validity and frequency on both sides,
 *      conservative Persian normalization of the mapped result
 *   -> segments of neighbouring tokens that read as one wrong-layout run
 *   -> one result per segment with a decision class (low / medium / high).
 *
 * Mapping is by physical key: a character is looked up in the layout it was
 * typed with (which key, which shift state) and replaced by what that key
 * gives in the other layout. Nothing is transliterated or translated.
 */
#ifndef LS_CORRECT_H
#define LS_CORRECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ls_lang { LS_LANG_NONE = 0, LS_LANG_EN = 1, LS_LANG_FA = 2 } ls_lang;

/* ---- keyboard layout tables (src/keymap.c, data in src/keymaps_data.h) ---- */

#define LS_KEY_COUNT 49
extern const uint8_t LS_KEY_SCANS[LS_KEY_COUNT];   /* scan code of each row */

typedef struct ls_keymap {
    uint32_t klid;                    /* 0x00000409, 0x00000809, 0x00000429, 0x00050429 */
    const char *name;
    ls_lang lang;
    uint16_t ch[LS_KEY_COUNT][4];     /* none, Shift, AltGr, Shift+AltGr */
    uint8_t dead[LS_KEY_COUNT];       /* bit per column: dead key */
} ls_keymap;

int ls_keymap_count(void);
const ls_keymap *ls_keymap_at(int i);
/* The table for a KLID, or NULL when the layout is outside the correction scope. */
const ls_keymap *ls_keymap_find(uint32_t klid);

typedef enum ls_map_status {
    LS_MAP_OK = 0,          /* one key gives cp in `from`; `to` has a character there */
    LS_MAP_SAME,            /* cp is not a typed character of `from` (kept as is) */
    LS_MAP_NONE,            /* the key exists but `to` has nothing there (kept) */
    LS_MAP_AMBIGUOUS        /* several keys give cp in `from` with different results */
} ls_map_status;

/* Maps one code point typed with `from` to what the same physical key and
 * modifier state give with `to`. *out always holds the character to use
 * (the input itself when it cannot be mapped). */
ls_map_status ls_map_char(const ls_keymap *from, const ls_keymap *to, uint32_t cp, uint32_t *out);

/* ---- UTF-8 ---- */

/* Decodes one code point; returns bytes consumed (>= 1). Invalid bytes
 * decode as U+FFFD one byte at a time. */
int ls_utf8_decode(const char *s, int len, uint32_t *cp);
/* Encodes cp; returns bytes written (1..4), 0 when it does not fit. */
int ls_utf8_encode(uint32_t cp, char *out, int cap);

/* ---- lexicon (src/lexicon.c, data/lexicon.bin) ---- */

#define LS_LEX_FREQ_MASK   0x0F
#define LS_LEX_PROPER      0x10   /* capitalized only */
#define LS_LEX_ABBREV      0x20
#define LS_LEX_VERB        0x40
#define LS_LEX_FREQ_ONLY   0x80   /* attested only in the frequency list */

/* Uses an in-memory copy of data/lexicon.bin (not copied; must outlive use). */
bool ls_lex_init(const void *blob, size_t size);
bool ls_lex_ready(void);
/* Looks up a word (UTF-8). English: case-folded. Persian: folded (Arabic yeh
 * and kaf, ZWNJ, tatweel, diacritics). Returns flags + 1 (so 0 = absent). */
int ls_lex_lookup(ls_lang lang, const char *word, int len);
/* Persian folding used for keys (exposed for tests): writes UTF-8, returns length. */
int ls_fa_fold(const char *in, int len, char *out, int cap);

/* ---- correction ---- */

#define LS_CORR_MAX 4096          /* bytes of UTF-8 handled per call */

typedef enum ls_confidence { LS_CONF_LOW = 0, LS_CONF_MEDIUM = 1, LS_CONF_HIGH = 2 } ls_confidence;

/* What the engine decided for one token (exposed for tests and tuning). */
typedef enum ls_verdict {
    LS_V_SPACE = 0,
    LS_V_KEEP_TARGET,       /* already in the target script */
    LS_V_KEEP_PROTECTED,    /* URL, e-mail, path, identifier, acronym, number, ... */
    LS_V_KEEP_VALID,        /* a valid word as typed, the mapped form is not */
    LS_V_CONVERT_STRONG,    /* invalid as typed, a valid (and not rare) word mapped */
    LS_V_CONVERT_WEAK,      /* invalid as typed, a valid but short or rare word mapped */
    LS_V_AMBIGUOUS,         /* valid both ways */
    LS_V_UNKNOWN            /* valid neither way */
} ls_verdict;

typedef struct ls_correct_opts {
    const ls_keymap *en;      /* the English layout typing happened with / goes to (US when NULL) */
    const ls_keymap *fa;      /* the Persian layout (Persian when NULL) */
    ls_lang target;           /* manual: the language asked for; LS_LANG_NONE: smart, both ways */
    bool manual;
} ls_correct_opts;

#define LS_MAX_TOKENS 256

typedef struct ls_correction {
    char text[LS_CORR_MAX];   /* the whole input with the segment (manual: all of it) corrected */
    int text_len;
    int seg_start, seg_end;   /* byte range of the input the suggestion covers */
    char seg_text[LS_CORR_MAX]; /* the corrected text of that range */
    int seg_len;
    ls_lang from, to;
    ls_confidence confidence;
    bool changed;             /* text differs from the input */
    bool ambiguous;           /* manual: show a preview instead of applying */
    int converted;            /* tokens converted */
    int token_count;
    ls_verdict verdicts[LS_MAX_TOKENS];
} ls_correction;

/* Corrects UTF-8 text. Manual (opts->manual, opts->target EN or FA): every
 * token in the other script that does not read better as typed is mapped;
 * the result is `ambiguous` when any choice was not clear. Smart: finds the
 * wrong-layout segment nearest the end of `in` and grades it. Returns false
 * when nothing would change. */
bool ls_correct(const char *in, int len, const ls_correct_opts *opts, ls_correction *out);

/* Protected patterns (exposed for tests): URLs, e-mail, paths, IPs, UUIDs,
 * hashes, versions, numbers, identifiers (camelCase, snake_case, ...),
 * acronyms, technical vocabulary, commands, handles. */
bool ls_is_protected(const char *tok, int len);

const char *ls_verdict_name(ls_verdict v);

#ifdef __cplusplus
}
#endif

#endif /* LS_CORRECT_H */
