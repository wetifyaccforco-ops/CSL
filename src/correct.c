/*
 * LangSwitch: the English/Persian correction engine (see include/ls_correct.h).
 *
 * Conservative by design: a token is only mapped when it does not read as a
 * word as typed and does read as a word (by the lexicon) in the other
 * layout; protected patterns are never touched; Persian normalization only
 * applies to text the engine itself produced.
 */
#include "ls_correct.h"

#include <string.h>

/* ---------------------------------------------------------------------- */
/* character classes                                                      */

static bool ls__latin(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool ls__digit(uint32_t c) { return (c >= '0' && c <= '9') || (c >= 0x06F0 && c <= 0x06F9) || (c >= 0x0660 && c <= 0x0669); }
static bool ls__fa_letter(uint32_t c) {
    return (c >= 0x0621 && c <= 0x063A) || (c >= 0x0641 && c <= 0x064A) || c == 0x067E || c == 0x0686 ||
           c == 0x0698 || c == 0x06A9 || c == 0x06AF || c == 0x06CC || c == 0x06C0 || c == 0x0622;
}
static bool ls__fa_mark(uint32_t c) { return (c >= 0x064B && c <= 0x0652) || c == 0x0670 || c == 0x0640; }
static bool ls__space(uint32_t c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0x00A0 || c == 0x2009; }

/* Edge punctuation stripped before a lexicon check. */
static bool ls__edge_en(uint32_t c) { return c && c < 0x80 && strchr(".,!?;:\"'()[]{}<>", (int)c) != NULL; }
static bool ls__edge_fa(uint32_t c) {
    return c == 0x060C || c == 0x061B || c == 0x061F || c == 0x00AB || c == 0x00BB || c == '.' || c == '!' ||
           c == ':' || c == '(' || c == ')' || c == '"' || c == 0x066B || c == 0x066C;
}

/* ---------------------------------------------------------------------- */
/* small UTF-32 strings                                                   */

#define LS__TOK 96

typedef struct ls__u32s { uint32_t c[LS__TOK]; int n; } ls__u32s;

static void ls__from_utf8(const char *s, int len, ls__u32s *o) {
    o->n = 0;
    for (int i = 0; i < len && o->n < LS__TOK;) { uint32_t cp; i += ls_utf8_decode(s + i, len - i, &cp); o->c[o->n++] = cp; }
}

static int ls__to_utf8(const uint32_t *c, int n, char *out, int cap) {
    int o = 0;
    for (int i = 0; i < n; i++) { int k = ls_utf8_encode(c[i], out + o, cap - o - 1); if (!k) break; o += k; }
    if (cap > 0) out[o] = 0;
    return o;
}

/* Punctuation stripped from an English token before checking it as typed:
 * only what cannot be a Persian letter key ([ ] ' ; , are letters there,
 * except a trailing , or ; which English uses after a word). */
static void ls__core_en_src(const ls__u32s *s, int *b, int *e) {
    *b = 0; *e = s->n;
    while (*b < *e && s->c[*b] < 0x80 && strchr(".!?:\"()", (int)s->c[*b])) (*b)++;
    while (*e > *b && s->c[*e - 1] < 0x80 && strchr(".!?:\"()", (int)s->c[*e - 1])) (*e)--;
    if (*e > *b + 1 && (s->c[*e - 1] == ',' || s->c[*e - 1] == ';')) (*e)--;
    while (*e > *b && s->c[*e - 1] < 0x80 && strchr(".!?:\"()", (int)s->c[*e - 1])) (*e)--;
}

/* [*b, *e) without edge punctuation. */
static void ls__core(const ls__u32s *s, bool fa, int *b, int *e) {
    *b = 0; *e = s->n;
    while (*b < *e && (fa ? ls__edge_fa(s->c[*b]) : ls__edge_en(s->c[*b]))) (*b)++;
    while (*e > *b && (fa ? ls__edge_fa(s->c[*e - 1]) : ls__edge_en(s->c[*e - 1]))) (*e)--;
}

/* ---------------------------------------------------------------------- */
/* protected patterns                                                     */

static const char *const ls__tech[] = {
    "api", "apis", "url", "urls", "uri", "http", "https", "html", "css", "json", "xml", "yaml", "yml", "toml", "sql",
    "git", "github", "gitlab", "npm", "pnpm", "yarn", "pip", "apt", "brew", "sudo", "ssh", "scp", "curl", "wget",
    "cd", "ls", "rm", "mv", "cp", "mkdir", "rmdir", "chmod", "chown", "grep", "sed", "awk", "cat", "echo", "pwd",
    "cmake", "make", "msvc", "gcc", "clang", "vscode", "docker", "kubectl", "linux", "macos", "ios", "android",
    "windows", "python", "java", "javascript", "typescript", "golang", "rust", "kotlin", "swift", "php", "ruby",
    "commit", "push", "pull", "merge", "rebase", "checkout", "branch", "fetch", "clone", "stash", "diff",
    "null", "nil", "true", "false", "int", "char", "void", "bool", "struct", "enum", "typedef", "const", "static",
    "return", "def", "func", "fn", "let", "var", "async", "await", "import", "export", "printf", "malloc", "free",
    "localhost", "admin", "root", "dev", "prod", "config", "env", "src", "lib", "bin", "tmp", "usr", "etc",
    "ok", "okay", "lol", "btw", "wifi", "usb", "pdf", "png", "jpg", "jpeg", "gif", "svg", "mp3", "mp4", "zip",
    "ui", "ux", "cli", "gui", "ai", "ml", "llm", "gpu", "cpu", "ram", "ssd", "os", "id", "ip", "dns", "vpn",
    "telegram", "whatsapp", "instagram", "google", "youtube", "chrome", "edge", "firefox", "word", "excel",
    /* common Finglish (Persian written in Latin letters): never mapped */
    "salam", "salaam", "merci", "mersi", "mamnoon", "mamnun", "khoobi", "khubi", "khoob", "khub", "chetori",
    "chera", "chi", "kojaei", "kojai", "koja", "bale", "baleh", "na", "nah", "are", "areh", "dooset", "dustet",
    "daram", "nadaram", "mikonam", "mikham", "nemikham", "boro", "bia", "bashe", "ghorbanet", "azizam", "joon",
    "jan", "khodafez", "khodahafez", "mibinamet", "mishe", "nemishe", "inja", "oonja", "alan", "farda", "dirooz",
};

bool ls_is_protected(const char *tok, int len) {
    ls__u32s s;
    ls__from_utf8(tok, len, &s);
    int b, e;
    ls__core(&s, false, &b, &e);
    if (e <= b) return false;
    bool lower = false, upper = false, camel = false;
    int letters = 0;
    for (int i = b; i < e; i++) {
        uint32_t c = s.c[i];
        if (ls__digit(c)) return true;                                   /* numbers, IPs, versions, hashes, UUIDs */
        if (c == '@' || c == '#' || c == '\\' || c == '/' || c == '_' || c == '=' || c == '$' || c == '%' ||
            c == '&' || c == '|' || c == '~' || c == '*' || c == '+' || c == '^' || c == '`') return true;
        if (c == '-' && (i == b || (i > b && i + 1 < e && ls__latin(s.c[i - 1]) && ls__latin(s.c[i + 1])))) return true;
        if (c == '.' && i > b && i + 1 < e && ls__latin(s.c[i - 1]) && ls__latin(s.c[i + 1])) return true; /* file.txt, a.b.com */
        if (c == ':' && i + 2 < e && s.c[i + 1] == '/' ) return true;
        if (c >= 'a' && c <= 'z') { if (upper && letters > 0) camel = camel || (i > b && s.c[i - 1] >= 'A' && s.c[i - 1] <= 'Z' && letters > 1); lower = true; letters++; }
        else if (c >= 'A' && c <= 'Z') { if (lower) camel = true; upper = true; letters++; }
    }
    if (camel) return true;                                               /* camelCase, PascalCase, iPhone */
    if (upper && !lower && letters >= 2 && letters <= 6) return true;     /* API, HTTP, JSON */
    if (letters == e - b && letters <= 24) {
        char low[32];
        for (int i = b; i < e; i++) { uint32_t c = s.c[i]; low[i - b] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c); }
        low[e - b] = 0;
        for (size_t k = 0; k < sizeof ls__tech / sizeof ls__tech[0]; k++)
            if (strcmp(low, ls__tech[k]) == 0) return true;
    }
    return false;
}

/* ---------------------------------------------------------------------- */
/* lexical validity                                                       */

/* Frequency class + 1 of an English word with a sensible case shape, or 0. */
static int ls__en_valid1(const uint32_t *c, int n);
static int ls__en_valid(const uint32_t *c, int n) {
    /* hyphenated compounds: every part a word (T-shirts, ex-con, well-known) */
    for (int i = 1; i + 1 < n; i++)
        if (c[i] == '-') {
            int a = ls__en_valid1(c, i), b = ls__en_valid(c + i + 1, n - i - 1);
            if (!a && i == 1 && ((c[0] >= 'a' && c[0] <= 'z') || (c[0] >= 'A' && c[0] <= 'Z'))) a = 1;   /* T-shirt, X-ray */
            return a && b ? (a < b ? a : b) : 0;
        }
    return ls__en_valid1(c, n);
}

static int ls__en_valid1(const uint32_t *c, int n) {
    if (n <= 0 || n > 40) return 0;
    /* I'm, I've, I'll, I'd: the pronoun's contractions are common */
    if (n >= 3 && c[0] == 'I' && c[1] == '\'' && n <= 4) {
        static const char *ok[] = { "m", "ve", "ll", "d" };
        for (int k = 0; k < 4; k++) {
            int L = (int)strlen(ok[k]);
            if (n - 2 == L) { bool m = true; for (int j = 0; j < L; j++) if (c[2 + j] != (uint32_t)ok[k][j]) m = false; if (m) return 13; }
        }
    }
    char w[48];
    int lowers = 0, uppers = 0;
    for (int i = 0; i < n; i++) {
        if (!(ls__latin(c[i]) || c[i] == '\'')) return 0;
        if (c[i] >= 'a' && c[i] <= 'z') lowers++;
        if (c[i] >= 'A' && c[i] <= 'Z') uppers++;
        w[i] = (char)c[i];
    }
    bool title = uppers == 1 && c[0] >= 'A' && c[0] <= 'Z';
    if (n == 1 && !(c[0] == 'a' || c[0] == 'A' || c[0] == 'I')) return 0;   /* lone letters are not words */
    if (n == 1 && c[0] == 'I') return 16;
    if (uppers && lowers && !title) return 0;                            /* hELLO: not a word as typed */
    int f = ls_lex_lookup(LS_LANG_EN, w, n);
    if (!f) return 0;
    int flags = f - 1, cls = flags & LS_LEX_FREQ_MASK;
    if ((flags & LS_LEX_PROPER) && !title && !(uppers && !lowers)) cls = 0;   /* "london" still counts, weakly */
    if ((flags & LS_LEX_ABBREV) && !(uppers && !lowers)) cls = 0;            /* "ld": an abbreviation typed in lower case */
    if ((flags & LS_LEX_FREQ_ONLY) && n <= 3 && cls <= 5) cls = 0;           /* rare subtitle-only short strings */
    return 1 + cls;
}

static int ls__fa_lookup_cls(const uint32_t *c, int n) {
    char w[LS__TOK * 4];
    int len = ls__to_utf8(c, n, w, (int)sizeof w);
    int f = ls_lex_lookup(LS_LANG_FA, w, len);
    return f ? 1 + ((f - 1) & LS_LEX_FREQ_MASK) : 0;
}

static int ls__fa_flags(const uint32_t *c, int n) {
    char w[LS__TOK * 4];
    int len = ls__to_utf8(c, n, w, (int)sizeof w);
    return ls_lex_lookup(LS_LANG_FA, w, len);
}

/* Persian word validity, with a conservative suffix check. */
static int ls__fa_valid(const uint32_t *c, int n) {
    if (n <= 0) return 0;
    if (ls__fa_mark(c[0])) return 0;                 /* no Persian word starts with a diacritic */
    for (int i = 0; i < n; i++) if (!ls__fa_letter(c[i]) && c[i] != 0x200C && !ls__fa_mark(c[i])) return 0;
    int v = ls__fa_lookup_cls(c, n);
    if (v) return v;
    static const uint32_t sfx[][4] = {
        { 0x0647, 0x0627, 0x06CC, 0x06CC }, { 0x0647, 0x0627, 0x06CC }, { 0x0647, 0x0627 },          /* هایی های ها */
        { 0x062A, 0x0631, 0x06CC, 0x0646 }, { 0x062A, 0x0631 },                                      /* ترین تر */
        { 0x0634, 0x0627, 0x0646 }, { 0x062A, 0x0627, 0x0646 }, { 0x0645, 0x0627, 0x0646 },          /* شان تان مان */
        { 0x0627, 0x0645 }, { 0x0627, 0x062A }, { 0x0627, 0x0634 }, { 0x06CC, 0x0645 }, { 0x06CC, 0x062F }, /* ام ات اش یم ید */
        { 0x0646, 0x062F }, { 0x0627, 0x06CC }, { 0x0645 }, { 0x062A }, { 0x0634 }, { 0x06CC },     /* ند ای م ت ش ی */
    };
    for (size_t k = 0; k < sizeof sfx / sizeof sfx[0]; k++) {
        int sl = 0;
        while (sl < 4 && sfx[k][sl]) sl++;
        int base = n - sl;
        if (base < 2) continue;
        bool match = true;
        for (int i = 0; i < sl; i++) if (c[base + i] != sfx[k][i]) { match = false; break; }
        if (!match) continue;
        int bn = base;
        if (bn > 0 && c[bn - 1] == 0x200C) bn--;
        int f = ls__fa_flags(c, bn);
        if (f && !((f - 1) & LS_LEX_FREQ_ONLY)) return 1;                /* derived form: weakest class */
    }
    return 0;
}

static bool ls__fa_plausible(const uint32_t *c, int n) {
    int letters = 0;
    for (int i = 0; i < n; i++) {
        if (ls__fa_letter(c[i])) letters++;
        else if (!(c[i] == 0x200C || ls__edge_fa(c[i]) || ls__fa_mark(c[i]))) return false;
    }
    return letters > 0;
}

static bool ls__en_plausible(const uint32_t *c, int n) {
    int letters = 0;
    for (int i = 0; i < n; i++) {
        if (ls__latin(c[i])) letters++;
        else if (!(c[i] == '\'' || ls__edge_en(c[i]))) return false;
    }
    return letters > 0;
}

/* ---------------------------------------------------------------------- */
/* tokens                                                                 */

typedef enum { LS__SCRIPT_NONE, LS__SCRIPT_LATIN, LS__SCRIPT_FA } ls__script;

typedef struct ls__token {
    int start, end;                 /* bytes in the input */
    bool space;
    ls__script script;
    ls_verdict v;
    ls__u32s mapped;                /* converted form (normalized) */
    int src_cls, tgt_cls;
    bool map_issue;                 /* a character could not be mapped cleanly */
    bool convert;                   /* chosen for conversion */
    bool join_next;                 /* Persian می / نمی joined to the next token with ZWNJ */
    bool ctx_word;                  /* a valid word already in the target script (context) */
} ls__token;

typedef struct ls__ctx {
    const char *in;
    int len;
    const ls_keymap *en, *fa;
    ls__token t[LS_MAX_TOKENS];
    int n;
} ls__ctx;

static void ls__tokenize(ls__ctx *x) {
    x->n = 0;
    int i = 0;
    while (i < x->len && x->n < LS_MAX_TOKENS) {
        uint32_t cp;
        int k = ls_utf8_decode(x->in + i, x->len - i, &cp);
        bool sp = ls__space(cp);
        ls__token *t = &x->t[x->n++];
        memset(t, 0, sizeof *t);
        t->start = i;
        t->space = sp;
        i += k;
        while (i < x->len) {
            k = ls_utf8_decode(x->in + i, x->len - i, &cp);
            if (ls__space(cp) != sp) break;
            i += k;
        }
        t->end = i;
    }
    if (i < x->len && x->n > 0) x->t[x->n - 1].end = x->len;   /* over the limit: the tail is one token, kept */
}

static ls__script ls__script_of(const ls__u32s *s) {
    int lat = 0, fa = 0, other = 0;
    for (int i = 0; i < s->n; i++) {
        if (ls__latin(s->c[i])) lat++;
        else if (ls__fa_letter(s->c[i]) || ls__fa_mark(s->c[i])) fa++;
        else if (s->c[i] == ',' || s->c[i] == ';' || s->c[i] == '\'' || s->c[i] == '[' || s->c[i] == ']') other++;
    }
    if (lat && !fa) return LS__SCRIPT_LATIN;
    if (fa && !lat) return LS__SCRIPT_FA;
    if (!lat && !fa && other && other == s->n) return LS__SCRIPT_LATIN;   /* ",": the Persian و key */
    return LS__SCRIPT_NONE;
}

/* Maps a token; returns false when nothing could be mapped. */
static bool ls__map(const ls_keymap *from, const ls_keymap *to, const ls__u32s *src, ls__u32s *dst, bool *issue) {
    dst->n = 0;
    *issue = false;
    int changed = 0;
    for (int i = 0; i < src->n; i++) {
        uint32_t o;
        ls_map_status st = ls_map_char(from, to, src->c[i], &o);
        if (st == LS_MAP_NONE || st == LS_MAP_AMBIGUOUS) *issue = true;
        if (o != src->c[i]) changed++;
        dst->c[dst->n++] = o;
    }
    return changed > 0;
}

/* Arabic letter forms a layout produced -> Persian forms. */
static void ls__fa_forms(ls__u32s *s) {
    for (int i = 0; i < s->n; i++) {
        if (s->c[i] == 0x064A || s->c[i] == 0x0649) s->c[i] = 0x06CC;
        else if (s->c[i] == 0x0643) s->c[i] = 0x06A9;
    }
}

/* ا -> آ at the start of a mapped word, only when the lexicon establishes it. */
static void ls__fa_alef_madda(ls__u32s *s, int b, int e) {
    if (e - b < 2 || s->c[b] != 0x0627) return;
    int f0 = ls__fa_flags(s->c + b, e - b);
    s->c[b] = 0x0622;
    int f1 = ls__fa_flags(s->c + b, e - b);
    s->c[b] = 0x0627;
    if (!f1) return;
    int c0 = f0 ? ((f0 - 1) & LS_LEX_FREQ_MASK) : -1, c1 = (f1 - 1) & LS_LEX_FREQ_MASK;
    bool curated1 = !((f1 - 1) & LS_LEX_FREQ_ONLY), curated0 = f0 && !((f0 - 1) & LS_LEX_FREQ_ONLY);
    /* both spellings are words: the more frequent one (this only runs on text
     * the engine produced, never on what the user typed in Persian) */
    if (!f0 || (curated1 && !curated0 && c1 >= c0) || c1 > c0) s->c[b] = 0x0622;
}

/* می / نمی at the start of a mapped single word that is a verb: insert ZWNJ. */
static void ls__fa_mi_zwnj(ls__u32s *s, int b, int *e) {
    int pre = (*e - b > 3 && s->c[b] == 0x0645 && s->c[b + 1] == 0x06CC) ? 2 :
              (*e - b > 4 && s->c[b] == 0x0646 && s->c[b + 1] == 0x0645 && s->c[b + 2] == 0x06CC) ? 3 : 0;
    if (!pre || s->c[b + pre] == 0x200C || s->n >= LS__TOK) return;
    int f = ls__fa_flags(s->c + b, *e - b);
    if (!f || !((f - 1) & LS_LEX_VERB)) return;
    memmove(s->c + b + pre + 1, s->c + b + pre, sizeof(uint32_t) * (size_t)(s->n - b - pre));
    s->c[b + pre] = 0x200C;
    s->n++;
    (*e)++;
}

/* Protected-pattern check that knows the layout: in a Latin token, a
 * character that is a Persian letter or punctuation key (], &, T, # on some
 * layouts) is part of a wrong-layout word, not of an identifier. A token in
 * the technical list, or written in capitals only, is checked as typed. */
static bool ls__protected_for(ls__ctx *x, const ls__u32s *src, bool to_fa, const char *tok, int len) {
    if (ls_is_protected(tok, len) == false) return false;
    if (!to_fa) return true;
    int lowers = 0;
    for (int i = 0; i < src->n; i++) if (src->c[i] >= 'a' && src->c[i] <= 'z') lowers++;
    if (lowers == 0) return true;                                   /* API, NASA, HTTP */
    char low[64];
    int ln = 0;
    for (int i = 0; i < src->n && ln < 63; i++) {
        uint32_t c = src->c[i];
        if (!(ls__latin(c))) { ln = 0; break; }
        low[ln++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    low[ln] = 0;
    for (size_t k = 0; ln && k < sizeof ls__tech / sizeof ls__tech[0]; k++) if (!strcmp(low, ls__tech[k])) return true;
    char buf[LS__TOK * 4];
    int o = 0;
    for (int i = 0; i < src->n; i++) {
        uint32_t c = src->c[i], m;
        if (!ls__latin(c) || (c >= 'A' && c <= 'Z')) {
            if (ls_map_char(x->en, x->fa, c, &m) == LS_MAP_OK && (ls__fa_letter(m) || ls__edge_fa(m) || ls__fa_mark(m))) c = 'a';
        }
        o += ls_utf8_encode(c, buf + o, (int)sizeof buf - o - 1);
    }
    return ls_is_protected(buf, o);
}

static void ls__classify(ls__ctx *x, ls__token *t, ls_lang only_target) {
    ls__u32s src;
    ls__from_utf8(x->in + t->start, t->end - t->start, &src);
    t->script = ls__script_of(&src);
    if (t->script == LS__SCRIPT_NONE) { t->v = LS_V_KEEP_PROTECTED; return; }
    bool to_fa = t->script == LS__SCRIPT_LATIN;
    if ((only_target == LS_LANG_FA && !to_fa) || (only_target == LS_LANG_EN && to_fa)) {
        t->v = LS_V_KEEP_TARGET;
        int b, e;
        ls__core(&src, !to_fa, &b, &e);
        t->ctx_word = !to_fa ? ls__fa_valid(src.c + b, e - b) > 0 : ls__en_valid(src.c + b, e - b) > 0;
        return;
    }
    if (ls__protected_for(x, &src, to_fa, x->in + t->start, t->end - t->start)) { t->v = LS_V_KEEP_PROTECTED; return; }

    int sb, se;
    if (to_fa) ls__core_en_src(&src, &sb, &se); else ls__core(&src, true, &sb, &se);
    t->src_cls = to_fa ? ls__en_valid(src.c + sb, se - sb) : ls__fa_valid(src.c + sb, se - sb);
    if (!to_fa && t->src_cls == 0) {
        /* A Persian-script token that is a real word in the context sense (for
         * the other direction's segments) is recorded by KEEP_TARGET above. */
    }

    const ls_keymap *from = to_fa ? x->en : x->fa, *to = to_fa ? x->fa : x->en;
    if (!ls__map(from, to, &src, &t->mapped, &t->map_issue)) { t->v = LS_V_KEEP_VALID; return; }
    int tb, te;
    if (to_fa) {
        ls__fa_forms(&t->mapped);
        ls__core(&t->mapped, true, &tb, &te);
        ls__fa_alef_madda(&t->mapped, tb, te);
        ls__fa_mi_zwnj(&t->mapped, tb, &te);
        t->tgt_cls = ls__fa_valid(t->mapped.c + tb, te - tb);
        /* "hello," style: a trailing , ; typed as punctuation */
        if (!t->tgt_cls && se < src.n && (src.c[src.n - 1] == ',' || src.c[src.n - 1] == ';')) { /* handled by core */ }
    } else {
        ls__core(&t->mapped, false, &tb, &te);
        t->tgt_cls = ls__en_valid(t->mapped.c + tb, te - tb);
    }
    int letters = 0;
    for (int i = tb; i < te; i++) if (ls__latin(t->mapped.c[i]) || ls__fa_letter(t->mapped.c[i])) letters++;
    bool plausible = to_fa ? ls__fa_plausible(t->mapped.c, t->mapped.n) : ls__en_plausible(t->mapped.c, t->mapped.n);

    int S = t->src_cls, T = t->tgt_cls;
    if (S && !T) t->v = LS_V_KEEP_VALID;
    else if (!S && T) {
        bool strong = (letters >= 4 && T >= 3) || (letters == 3 && T >= 5) || (letters == 2 && T >= 9) || (letters >= 6 && T >= 2);
        t->v = (strong && !t->map_issue && plausible) ? LS_V_CONVERT_STRONG : LS_V_CONVERT_WEAK;
    } else if (S && T) {
        if (T >= S + 6 && (letters >= 3 || T >= S + 8) && plausible) t->v = LS_V_CONVERT_WEAK;
        else if (S >= T + 2) t->v = LS_V_KEEP_VALID;                  /* clearly a word as typed */
        else t->v = LS_V_AMBIGUOUS;
    } else {
        t->v = LS_V_UNKNOWN;
    }
    if (!plausible && (t->v == LS_V_UNKNOWN || t->v == LS_V_AMBIGUOUS)) t->v = LS_V_KEEP_VALID;  /* never produce junk */
}

static bool ls__is_convert(ls_verdict v);
static bool ls__candidate(ls_verdict v) {
    return v == LS_V_CONVERT_STRONG || v == LS_V_CONVERT_WEAK || v == LS_V_UNKNOWN || v == LS_V_AMBIGUOUS;
}

/* Context between neighbouring tokens, before any segment is chosen:
 *  - "می" + one space + W -> "می‌W" when that is a verb form (both strong);
 *  - a token valid both ways next to a strong conversion leans to the
 *    conversion when its mapped form is clearly more frequent. */
static void ls__context_pass(ls__ctx *x) {
    for (int i = 0; i + 2 < x->n; i++) {
        ls__token *a = &x->t[i], *sp = &x->t[i + 1], *b = &x->t[i + 2];
        if (!ls__candidate(a->v) || !ls__candidate(b->v) || !sp->space) continue;
        if (a->script != LS__SCRIPT_LATIN || b->script != LS__SCRIPT_LATIN) continue;
        bool mi = (a->mapped.n == 2 && a->mapped.c[0] == 0x0645 && a->mapped.c[1] == 0x06CC) ||
                  (a->mapped.n == 3 && a->mapped.c[0] == 0x0646 && a->mapped.c[1] == 0x0645 && a->mapped.c[2] == 0x06CC);
        if (!mi || b->mapped.n + a->mapped.n + 1 > LS__TOK) continue;
        if (sp->end - sp->start != 1 || x->in[sp->start] != ' ') continue;     /* one plain space only */
        int bb, be;
        ls__core(&b->mapped, true, &bb, &be);
        if (bb != 0) continue;
        uint32_t joined[LS__TOK];
        int n = 0;
        for (int k = 0; k < a->mapped.n; k++) joined[n++] = a->mapped.c[k];
        for (int k = 0; k < be; k++) joined[n++] = b->mapped.c[k];
        int f = ls__fa_flags(joined, n);
        if (f && ((f - 1) & LS_LEX_VERB)) {
            a->join_next = true;
            a->v = LS_V_CONVERT_STRONG;
            b->v = LS_V_CONVERT_STRONG;
        }
    }
    for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < x->n; i++) {
        ls__token *t = &x->t[i];
        if (t->space || !t->mapped.n) continue;
        ls__token *nb[2] = { NULL, NULL };       /* left, right neighbours (same line) */
        for (int d = -1, k = 0; d <= 1; d += 2, k++) {
            int j = i + d;
            while (j >= 0 && j < x->n && x->t[j].space && !memchr(x->in + x->t[j].start, '\n', (size_t)(x->t[j].end - x->t[j].start))) j += d;
            if (j >= 0 && j < x->n && !x->t[j].space && x->t[j].script == t->script) nb[k] = &x->t[j];
        }
        bool strong_near = (nb[0] && nb[0]->v == LS_V_CONVERT_STRONG) || (nb[1] && nb[1]->v == LS_V_CONVERT_STRONG);
        bool weak_near = (nb[0] && ls__is_convert(nb[0]->v)) || (nb[1] && ls__is_convert(nb[1]->v));
        if (t->v == LS_V_AMBIGUOUS) {
            if ((strong_near && t->tgt_cls >= t->src_cls + 2) || (weak_near && t->tgt_cls >= t->src_cls + 4)) t->v = LS_V_CONVERT_WEAK;
        } else if (t->v == LS_V_KEEP_VALID && t->tgt_cls >= 3) {
            /* a word that reads both ways, inside a clear wrong-layout run */
            bool left = nb[0] && nb[0]->v == LS_V_CONVERT_STRONG;
            bool right = !nb[1] || nb[1]->v == LS_V_CONVERT_STRONG || nb[1]->v == LS_V_KEEP_PROTECTED;
            if (left && right) t->v = LS_V_CONVERT_WEAK;
        }
    }
}

static bool ls__is_convert(ls_verdict v) { return v == LS_V_CONVERT_STRONG || v == LS_V_CONVERT_WEAK; }

/* Writes the input with chosen tokens converted. */
static int ls__assemble(const ls__ctx *x, int from_tok, int to_tok, char *out, int cap) {
    int o = 0;
    for (int i = from_tok; i < to_tok; i++) {
        const ls__token *t = &x->t[i];
        if (t->space && i > 0 && x->t[i - 1].join_next && x->t[i - 1].convert) {
            int k = ls_utf8_encode(0x200C, out + o, cap - o - 1);
            o += k;
            continue;
        }
        if (t->convert) {
            o += ls__to_utf8(t->mapped.c, t->mapped.n, out + o, cap - o);
        } else {
            int n = t->end - t->start;
            if (o + n >= cap) n = cap - o - 1;
            if (n > 0) { memcpy(out + o, x->in + t->start, (size_t)n); o += n; }
        }
    }
    if (cap > 0) out[o] = 0;
    return o;
}

static bool ls__fill(const ls__ctx *x, int seg_a, int seg_b, ls_correction *out) {
    out->text_len = ls__assemble(x, 0, x->n, out->text, LS_CORR_MAX);
    out->seg_start = seg_a < x->n ? x->t[seg_a].start : x->len;
    out->seg_end = seg_b > 0 ? x->t[seg_b - 1].end : 0;
    out->seg_len = ls__assemble(x, seg_a, seg_b, out->seg_text, LS_CORR_MAX);
    out->token_count = x->n;
    for (int i = 0; i < x->n && i < LS_MAX_TOKENS; i++) out->verdicts[i] = x->t[i].v;
    out->changed = out->text_len != x->len || memcmp(out->text, x->in, (size_t)x->len) != 0;
    return out->changed;
}

bool ls_correct(const char *in, int len, const ls_correct_opts *opts, ls_correction *out) {
    static ls__ctx x;   /* large; one call at a time (the UI thread) */
    memset(out, 0, sizeof *out);
    if (!in || len <= 0 || !opts) return false;
    if (len >= LS_CORR_MAX) return false;
    memset(&x, 0, sizeof x);
    x.in = in; x.len = len;
    x.en = opts->en ? opts->en : ls_keymap_find(0x00000409);
    x.fa = opts->fa ? opts->fa : ls_keymap_find(0x00000429);
    if (!x.en || !x.fa || x.en->lang != LS_LANG_EN || x.fa->lang != LS_LANG_FA || !ls_lex_ready()) return false;
    ls__tokenize(&x);

    ls_lang only = opts->manual ? opts->target : LS_LANG_NONE;
    if (opts->manual && only != LS_LANG_EN && only != LS_LANG_FA) return false;
    for (int i = 0; i < x.n; i++) if (!x.t[i].space) ls__classify(&x, &x.t[i], only);
    ls__context_pass(&x);
    if (!opts->manual) {
        /* Smart: context words of the other script count for both directions. */
        for (int i = 0; i < x.n; i++) {
            ls__token *t = &x.t[i];
            if (t->space || t->script == LS__SCRIPT_NONE) continue;
            if (t->v == LS_V_KEEP_VALID) t->ctx_word = true;
        }
    }

    if (opts->manual) {
        out->from = only == LS_LANG_FA ? LS_LANG_EN : LS_LANG_FA;
        out->to = only;
        bool unclear = false;
        for (int i = 0; i < x.n; i++) {
            ls__token *t = &x.t[i];
            if (t->space) continue;
            if (ls__is_convert(t->v) || t->v == LS_V_UNKNOWN || t->v == LS_V_AMBIGUOUS) t->convert = true;
        }
        for (int i = 0; i < x.n; i++) {
            ls__token *t = &x.t[i];
            if (t->space) continue;
            if (t->convert) {
                out->converted++;
                if (t->v == LS_V_UNKNOWN || t->v == LS_V_AMBIGUOUS || t->map_issue) unclear = true;
            } else if (t->v == LS_V_KEEP_VALID && t->script != LS__SCRIPT_NONE) {
                unclear = true;   /* a word of the source script left alone: let the user see it */
            }
        }
        out->ambiguous = unclear;
        out->confidence = unclear ? LS_CONF_MEDIUM : LS_CONF_HIGH;
        return ls__fill(&x, 0, x.n, out) && out->converted > 0;
    }

    /* Smart: the wrong-layout segment nearest the end. */
    int last = -1;
    for (int i = x.n - 1; i >= 0; i--) if (!x.t[i].space && ls__is_convert(x.t[i].v)) { last = i; break; }
    if (last < 0) return false;
    ls__script dir = x.t[last].script;
    int a = last, b = last;
    for (int i = last - 1; i >= 0; i--) {
        ls__token *t = &x.t[i];
        if (t->space) { if (memchr(x.in + t->start, '\n', (size_t)(t->end - t->start))) break; continue; }
        if (t->script != dir || t->v == LS_V_KEEP_VALID || t->v == LS_V_KEEP_TARGET) break;
        a = i;
    }
    for (int i = last + 1; i < x.n; i++) {
        ls__token *t = &x.t[i];
        if (t->space) { if (memchr(x.in + t->start, '\n', (size_t)(t->end - t->start))) break; continue; }
        if (t->script != dir || t->v == LS_V_KEEP_VALID || t->v == LS_V_KEEP_TARGET) break;
        b = i;
    }
    while (a < last && !ls__is_convert(x.t[a].v)) a++;      /* segment ends are conversions */
    int strong = 0, weak = 0, unknown = 0, ambig = 0, letters = 0;
    bool issue = false;
    for (int i = a; i <= b; i++) {
        ls__token *t = &x.t[i];
        if (t->space || t->v == LS_V_KEEP_PROTECTED) continue;
        t->convert = true;
    }
    while (b > last && !ls__is_convert(x.t[b].v)) { x.t[b].convert = false; b--; }
    for (int i = a; i <= b; i++) {
        ls__token *t = &x.t[i];
        if (!t->convert) continue;
        if (t->v == LS_V_CONVERT_STRONG) strong++;
        else if (t->v == LS_V_CONVERT_WEAK) weak++;
        else if (t->v == LS_V_UNKNOWN) unknown++;
        else if (t->v == LS_V_AMBIGUOUS) ambig++;
        issue |= t->map_issue;
        for (int k = 0; k < t->mapped.n; k++) if (ls__latin(t->mapped.c[k]) || ls__fa_letter(t->mapped.c[k])) letters++;
    }
    /* context: a valid word of the target script right before the segment */
    bool ctx = false;
    for (int i = a - 1; i >= 0; i--) {
        if (x.t[i].space) continue;
        ctx = x.t[i].ctx_word && x.t[i].script != dir && x.t[i].script != LS__SCRIPT_NONE;
        break;
    }
    out->from = dir == LS__SCRIPT_LATIN ? LS_LANG_EN : LS_LANG_FA;
    out->to = dir == LS__SCRIPT_LATIN ? LS_LANG_FA : LS_LANG_EN;
    out->converted = strong + weak + unknown + ambig;
    /* Wrong-layout typing comes in runs. A short conversion standing next to
     * words that are valid as typed is more likely a typo or a name in the
     * user's language than a layout mistake. */
    bool beside_valid = false;
    for (int d = -1; d <= 1; d += 2) {
        int j = d < 0 ? a - 1 : b + 1;
        while (j >= 0 && j < x.n && x.t[j].space) j += d;
        if (j >= 0 && j < x.n && x.t[j].script == dir && x.t[j].v == LS_V_KEEP_VALID) beside_valid = true;
    }
    int max_letters = 0;
    for (int i = a; i <= b; i++) {
        if (!x.t[i].convert) continue;
        int l = 0;
        for (int k = 0; k < x.t[i].mapped.n; k++) if (ls__latin(x.t[i].mapped.c[k]) || ls__fa_letter(x.t[i].mapped.c[k])) l++;
        if (l > max_letters) max_letters = l;
    }
    if (strong >= 2 && unknown == 0 && ambig == 0 && weak <= 1 && letters >= 6 && !issue) out->confidence = LS_CONF_HIGH;
    else if ((strong >= 1 && unknown + ambig <= strong) || (weak >= 1 && ctx && unknown == 0) || (weak >= 2 && unknown == 0 && ambig == 0))
        out->confidence = LS_CONF_MEDIUM;
    else out->confidence = LS_CONF_LOW;
    if (issue && out->confidence == LS_CONF_HIGH) out->confidence = LS_CONF_MEDIUM;
    if (beside_valid) {
        if (out->converted == 1 && !(strong == 1 && max_letters >= 4 && x.t[last].tgt_cls >= 6)) out->confidence = LS_CONF_LOW;
        else if (max_letters <= 3) out->confidence = LS_CONF_LOW;
        else if (out->confidence == LS_CONF_HIGH && out->converted < 3) out->confidence = LS_CONF_MEDIUM;
    }
    return ls__fill(&x, a, b + 1, out);
}

const char *ls_verdict_name(ls_verdict v) {
    switch (v) {
    case LS_V_SPACE: return "space";
    case LS_V_KEEP_TARGET: return "keep-target";
    case LS_V_KEEP_PROTECTED: return "keep-protected";
    case LS_V_KEEP_VALID: return "keep-valid";
    case LS_V_CONVERT_STRONG: return "convert-strong";
    case LS_V_CONVERT_WEAK: return "convert-weak";
    case LS_V_AMBIGUOUS: return "ambiguous";
    case LS_V_UNKNOWN: return "unknown";
    }
    return "?";
}
