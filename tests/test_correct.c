/*
 * Correction engine tests: physical-key mapping with the generated Windows
 * layout tables, Unicode handling, the lexicon, Persian normalization,
 * protected patterns, manual and smart decisions, and every example of the
 * specification.
 *
 * Usage: test_correct <data/lexicon.bin>
 */
#include "ls_correct.h"
#include "ls_test.h"

#include <stdlib.h>

static const ls_keymap *US, *UK, *FA, *FAS;

/* Maps a whole UTF-8 string key by key (raw conversion, no lexicon). */
static void raw(const ls_keymap *from, const ls_keymap *to, const char *in, char *out, int cap) {
    int o = 0, n = (int)strlen(in);
    for (int i = 0; i < n;) {
        uint32_t cp, m;
        i += ls_utf8_decode(in + i, n - i, &cp);
        ls_map_char(from, to, cp, &m);
        o += ls_utf8_encode(m, out + o, cap - o - 1);
    }
    out[o] = 0;
}

static ls_correction C;

static bool manual(const char *in, ls_lang target, const ls_keymap *en, const ls_keymap *fa) {
    ls_correct_opts o;
    memset(&o, 0, sizeof o);
    o.manual = true; o.target = target; o.en = en; o.fa = fa;
    return ls_correct(in, (int)strlen(in), &o, &C);
}

static bool smart(const char *in) {
    ls_correct_opts o;
    memset(&o, 0, sizeof o);
    return ls_correct(in, (int)strlen(in), &o, &C);
}

/* ---- tables ---- */

TEST(tables_cover_the_supported_layouts) {
    CHECK(ls_keymap_count() == 4);
    CHECK(US && UK && FA && FAS);
    CHECK(US->lang == LS_LANG_EN && UK->lang == LS_LANG_EN);
    CHECK(FA->lang == LS_LANG_FA && FAS->lang == LS_LANG_FA);
    CHECK(ls_keymap_find(0x00000407) == NULL);   /* German: outside the scope */
    CHECK(ls_keymap_find(0x00000401) == NULL);   /* Arabic */
    CHECK(ls_keymap_find(0x00000419) == NULL);   /* Russian */
    CHECK(LS_KEY_SCANS[13] == 0x10);             /* Q row starts at scan 10 */
}

TEST(raw_mapping_examples_both_persian_layouts) {
    char out[256];
    const ls_keymap *fas[2] = { FA, FAS };
    for (int i = 0; i < 2; i++) {
        raw(US, fas[i], "sghl", out, sizeof out);                CHECK_STR(out, "سلام");
        raw(US, fas[i], "sghl lk", out, sizeof out);             CHECK_STR(out, "سلام من");
        raw(US, fas[i], "nhvl thvsd ld k,dsl", out, sizeof out); CHECK_STR(out, "دارم فارسی می نویسم");
        raw(US, fas[i], "hfd", out, sizeof out);                 CHECK_STR(out, "ابی");
        raw(US, fas[i], "Hfd", out, sizeof out);                 CHECK_STR(out, "آبی");     /* Shift+H is آ */
        raw(fas[i], US, "اثممخ", out, sizeof out);               CHECK_STR(out, "hello");
    }
}

TEST(raw_mapping_layout_differences) {
    char out[64];
    raw(US, FA, "m", out, sizeof out);  CHECK_STR(out, "ئ");     /* Persian: M is ئ */
    raw(US, FAS, "m", out, sizeof out); CHECK_STR(out, "پ");     /* Persian Standard: M is پ */
    raw(US, FA, "\\", out, sizeof out); CHECK_STR(out, "پ");     /* Persian: backslash key is پ */
    raw(US, FAS, "\\", out, sizeof out); CHECK_STR(out, "\\");
    raw(US, FA, "123", out, sizeof out); CHECK_STR(out, "123");  /* Persian keeps ASCII digits */
    raw(US, FAS, "123", out, sizeof out); CHECK_STR(out, "۱۲۳"); /* Persian Standard: Persian digits */
    raw(FAS, US, "۱۲۳", out, sizeof out); CHECK_STR(out, "123");
    raw(US, FA, "?", out, sizeof out); CHECK_STR(out, "؟");
    raw(US, FA, "C", out, sizeof out); CHECK_STR(out, "ژ");      /* Shift+C */
    raw(FA, US, "ژ", out, sizeof out); CHECK_STR(out, "C");
    raw(FAS, US, "ي", out, sizeof out); CHECK_STR(out, "D");     /* Arabic yeh is Shift+D on Persian Standard */
    raw(US, FA, "@#", out, sizeof out); CHECK_STR(out, "@#");
}

TEST(raw_mapping_uk_layout) {
    char out[64];
    raw(UK, FA, "sghl", out, sizeof out); CHECK_STR(out, "سلام");
    raw(UK, FA, "@", out, sizeof out); CHECK_STR(out, "\"");      /* UK Shift+' is @: Persian gives " there */
    raw(US, FA, "\"", out, sizeof out); CHECK_STR(out, "\"");
    raw(UK, FA, "#", out, sizeof out); CHECK_STR(out, "پ");       /* UK # sits on the US backslash key */
    raw(FA, UK, "پ", out, sizeof out);                            /* Persian پ: two keys, UK gives # and \\ */
    uint32_t m;
    CHECK(ls_map_char(FA, UK, 0x067E, &m) == LS_MAP_AMBIGUOUS);
    CHECK(ls_map_char(FA, US, 0x067E, &m) == LS_MAP_OK && m == '\\');   /* both keys give \\ on US */
    CHECK(ls_map_char(UK, FA, 0x00E9, &m) == LS_MAP_NONE);             /* é (AltGr+E): nothing in Persian */
    CHECK(m == 0x00E9);
}

TEST(raw_mapping_unmappable_and_unknown) {
    uint32_t m;
    CHECK(ls_map_char(US, FA, 0x4E2D, &m) == LS_MAP_SAME && m == 0x4E2D);  /* CJK: not typed on US */
    CHECK(ls_map_char(US, FA, 0x1F600, &m) == LS_MAP_SAME);                 /* emoji kept */
    CHECK(ls_map_char(US, FA, ' ', &m) == LS_MAP_OK && m == ' ');
    CHECK(ls_map_char(US, FA, '\n', &m) == LS_MAP_SAME && m == '\n');
    CHECK(ls_map_char(FA, US, 0x0644, &m) == LS_MAP_OK && m == 'g');       /* ل */
}

TEST(round_trip_where_reversible) {
    /* Every letter of both Persian layouts maps to US and back to itself,
     * except the few keys whose US character is ambiguous in Persian. */
    const ls_keymap *fas[2] = { FA, FAS };
    for (int L = 0; L < 2; L++) {
        int ok = 0, total = 0;
        for (int k = 0; k < LS_KEY_COUNT; k++)
            for (int s = 0; s < 2; s++) {
                uint32_t c = fas[L]->ch[k][s], e, back;
                if (!c || c == 0xFFFF || c < 0x0600 || c > 0x06FF) continue;
                total++;
                if (ls_map_char(fas[L], US, c, &e) != LS_MAP_OK) continue;
                if (ls_map_char(US, fas[L], e, &back) == LS_MAP_OK && back == c) ok++;
            }
        printf("    %s: %d of %d Persian characters round-trip\n", fas[L]->name, ok, total);
        CHECK(total > 40);
        CHECK(ok >= total - 2);
    }
}

TEST(utf8_handling) {
    uint32_t cp;
    CHECK(ls_utf8_decode("\xD8\xB3", 2, &cp) == 2 && cp == 0x0633);        /* س */
    CHECK(ls_utf8_decode("\xE2\x80\x8C", 3, &cp) == 3 && cp == 0x200C);    /* ZWNJ */
    CHECK(ls_utf8_decode("\xF0\x9F\x98\x80", 4, &cp) == 4 && cp == 0x1F600);
    CHECK(ls_utf8_decode("\xC0\xAF", 2, &cp) == 1 && cp == 0xFFFD);        /* overlong */
    CHECK(ls_utf8_decode("\xED\xA0\x80", 3, &cp) == 1 && cp == 0xFFFD);    /* surrogate */
    CHECK(ls_utf8_decode("\xD8", 1, &cp) == 1 && cp == 0xFFFD);            /* truncated */
    char b[8];
    CHECK(ls_utf8_encode(0x0622, b, 8) == 2 && (unsigned char)b[0] == 0xD8 && (unsigned char)b[1] == 0xA2);
    CHECK(ls_utf8_encode(0x1F600, b, 3) == 0);
}

/* ---- lexicon and normalization ---- */

TEST(lexicon_lookups) {
    CHECK(ls_lex_lookup(LS_LANG_EN, "hello", 5));
    CHECK(ls_lex_lookup(LS_LANG_EN, "Hello", 5));
    CHECK(ls_lex_lookup(LS_LANG_EN, "don't", 5));
    CHECK(!ls_lex_lookup(LS_LANG_EN, "sghl", 4));
    CHECK(ls_lex_lookup(LS_LANG_FA, "سلام", 8));
    CHECK(ls_lex_lookup(LS_LANG_FA, "فارسی", 10));
    CHECK(!ls_lex_lookup(LS_LANG_FA, "اثممخ", 10));
    /* folding: Arabic yeh / kaf, ZWNJ, diacritics */
    CHECK(ls_lex_lookup(LS_LANG_FA, "فارسي", 10));                        /* Arabic ي */
    CHECK(ls_lex_lookup(LS_LANG_FA, "كتاب", 8));                          /* Arabic ك */
    CHECK(ls_lex_lookup(LS_LANG_FA, "می\xE2\x80\x8Cنویسم", 17));           /* with ZWNJ */
    CHECK(ls_lex_lookup(LS_LANG_FA, "سَلام", 10));                         /* fatha ignored */
    char f[64];
    int n = ls_fa_fold("كي\xE2\x80\x8Cـ", (int)strlen("كي\xE2\x80\x8Cـ"), f, sizeof f);
    CHECK(n == 4); CHECK_STR(f, "کی");
}

TEST(persian_normalization_is_conservative) {
    /* ا -> آ only where the lexicon establishes it, on engine output only */
    CHECK(manual("hfd", LS_LANG_FA, NULL, NULL)); CHECK_STR(C.text, "آبی");
    CHECK(manual("Hfd", LS_LANG_FA, NULL, NULL)); CHECK_STR(C.text, "آبی");
    CHECK(manual("hdk", LS_LANG_FA, NULL, NULL)); CHECK_STR(C.text, "این");          /* این stays این */
    CHECK(manual("hk", LS_LANG_FA, NULL, NULL)); CHECK_STR(C.text, "ان");           /* not آن unless justified... */
    /* Persian the user typed is never rewritten */
    CHECK(!manual("ابی", LS_LANG_FA, NULL, NULL));
    CHECK(!manual("آبی", LS_LANG_FA, NULL, NULL));
    CHECK(!manual("می نویسم", LS_LANG_FA, NULL, NULL));
    /* می + verb -> ZWNJ, from converted text */
    CHECK(manual("ld k,dsl", LS_LANG_FA, NULL, NULL)); CHECK_STR(C.text, "می\xE2\x80\x8Cنویسم");
    CHECK(manual("ldk,dsl", LS_LANG_FA, NULL, NULL)); CHECK_STR(C.text, "می\xE2\x80\x8Cنویسم");
    CHECK(manual("kldk,dsl", LS_LANG_FA, NULL, NULL)); CHECK_STR(C.text, "نمی\xE2\x80\x8Cنویسم");
    /* "می" that is not a verb prefix stays a word with its space */
    CHECK(manual("ld lk", LS_LANG_FA, NULL, NULL)); CHECK_STR(C.text, "می من");
}

/* ---- protected patterns ---- */

TEST(protected_patterns) {
    const char *yes[] = { "https://github.com/x", "www.example.com", "user@example.com", "@hassan", "#tag",
                          "C:\\Windows", "/usr/bin", "~/src", "./run.sh", "src/main.c", "192.168.1.1",
                          "550e8400-e29b-41d4-a716-446655440000", "f9597a30", "v1.5.0", "1.2.3", "3.14",
                          "camelCase", "PascalCase", "snake_case", "kebab-case", "--help", "-v", "API", "HTTP",
                          "JSON", "GitHub", "iPhone", "git", "npm", "sudo", "cmake", "x=1", "$HOME", "%PATH%",
                          "a|b", "salam", "merci", "chetori", "json", "README.md", NULL };
    for (int i = 0; yes[i]; i++) { if (!ls_is_protected(yes[i], (int)strlen(yes[i]))) printf("    not protected: %s\n", yes[i]); CHECK(ls_is_protected(yes[i], (int)strlen(yes[i]))); }
    const char *no[] = { "sghl", "hello", "Hello", "hfd", "k,dsl", "thvsd", "world.", NULL };
    for (int i = 0; no[i]; i++) { if (ls_is_protected(no[i], (int)strlen(no[i]))) printf("    protected: %s\n", no[i]); CHECK(!ls_is_protected(no[i], (int)strlen(no[i]))); }
}

/* ---- the specification's examples ---- */

TEST(spec_examples_manual) {
    CHECK(manual("sghl", LS_LANG_FA, NULL, NULL));                        CHECK_STR(C.text, "سلام");
    CHECK(manual("sghl lk", LS_LANG_FA, NULL, NULL));                     CHECK_STR(C.text, "سلام من");
    CHECK(manual("sghl lk nhvl thvsd ld k,dsl", LS_LANG_FA, NULL, NULL));
    CHECK_STR(C.text, "سلام من دارم فارسی می\xE2\x80\x8Cنویسم");
    CHECK(!C.ambiguous);                                                  /* clear: applied at once */
    CHECK(manual("sghl lk nhvl thvsd ld k,dsl", LS_LANG_FA, NULL, FAS));  /* Persian Standard target */
    CHECK_STR(C.text, "سلام من دارم فارسی می\xE2\x80\x8Cنویسم");
    CHECK(manual("hfd", LS_LANG_FA, NULL, NULL));                         CHECK_STR(C.text, "آبی");
    CHECK(manual("Hfd", LS_LANG_FA, NULL, NULL));                         CHECK_STR(C.text, "آبی");
    CHECK(manual("اثممخ", LS_LANG_EN, NULL, NULL));                       CHECK_STR(C.text, "hello");
    CHECK(manual("آثممخ", LS_LANG_EN, NULL, NULL));                       CHECK_STR(C.text, "Hello");   /* case kept */
    CHECK(manual("sghl API", LS_LANG_FA, NULL, NULL));                    CHECK_STR(C.text, "سلام API");
    CHECK(manual("رنگ hfd", LS_LANG_FA, NULL, NULL));                     CHECK_STR(C.text, "رنگ آبی");
    CHECK(manual("sghl UK", LS_LANG_FA, UK, NULL));                       CHECK_STR(C.text, "سلام UK");
}

TEST(spec_examples_manual_preserve) {
    CHECK(!manual("hello world", LS_LANG_FA, NULL, NULL));
    CHECK(!manual("سلام API و GitHub", LS_LANG_FA, NULL, NULL));
    CHECK(!manual("API", LS_LANG_FA, NULL, NULL));
    CHECK(!manual("GitHub", LS_LANG_FA, NULL, NULL));
    CHECK(!manual("salam", LS_LANG_FA, NULL, NULL));
    CHECK(!manual("سلام", LS_LANG_EN, NULL, NULL));                        /* valid Persian stays */
    /* whitespace and line breaks kept byte for byte; mixed text keeps its valid words */
    CHECK(manual("sghl\n\nlk  nhvl\thello", LS_LANG_FA, NULL, NULL));
    CHECK_STR(C.text, "سلام\n\nمن  دارم\thello");
    CHECK(C.ambiguous);                                                   /* "hello" left alone: preview */
    CHECK(manual("I wrote sghl at https://x.io/a today", LS_LANG_FA, NULL, NULL));
    CHECK_STR(C.text, "I wrote سلام at https://x.io/a today");
}

TEST(spec_examples_smart) {
    CHECK(smart("sghl lk"));                       CHECK_STR(C.seg_text, "سلام من");
    CHECK(C.confidence >= LS_CONF_MEDIUM);
    CHECK(smart("sghl lk nhvl thvsd ld k,dsl"));
    CHECK_STR(C.seg_text, "سلام من دارم فارسی می\xE2\x80\x8Cنویسم");
    CHECK(C.seg_start == 0 && C.seg_end == (int)strlen("sghl lk nhvl thvsd ld k,dsl"));   /* one segment */
    CHECK(C.confidence == LS_CONF_HIGH);
    CHECK(smart("sghl API"));                      CHECK_STR(C.text, "سلام API");
    CHECK(smart("رنگ hfd"));                       CHECK_STR(C.text, "رنگ آبی");
    CHECK(C.confidence >= LS_CONF_MEDIUM);
    CHECK(smart("Hfd"));                           CHECK_STR(C.text, "آبی");
    CHECK(smart("hfd"));                           CHECK_STR(C.text, "آبی");
    CHECK(!smart("hello world"));
    CHECK(!smart("سلام API و GitHub"));
    CHECK(!smart("API"));
    CHECK(!smart("GitHub"));
    CHECK(!smart("salam"));
    CHECK(smart("آثممخ صخقمی"));                   CHECK_STR(C.text, "Hello world");
    CHECK(C.from == LS_LANG_FA && C.to == LS_LANG_EN);
}

TEST(smart_segments_and_context) {
    /* valid English before a wrong-layout run is not merged into it */
    CHECK(smart("I said sghl lk"));
    CHECK_STR(C.seg_text, "سلام من");
    CHECK(C.seg_start == (int)strlen("I said "));
    CHECK_STR(C.text, "I said سلام من");
    /* a line break ends a segment */
    CHECK(smart("sghl\nlk nhvl"));
    CHECK(C.seg_start == (int)strlen("sghl\n"));
    /* lone short strings stay low */
    if (smart("ld")) CHECK(C.confidence == LS_CONF_LOW);
    if (smart("hk")) CHECK(C.confidence <= LS_CONF_MEDIUM);
}

TEST(engine_rejects_out_of_scope) {
    ls_correct_opts o;
    memset(&o, 0, sizeof o);
    o.manual = true; o.target = LS_LANG_FA;
    o.en = FA;                                    /* wrong language in the English slot */
    CHECK(!ls_correct("sghl", 4, &o, &C));
    o.en = NULL; o.target = LS_LANG_NONE;         /* manual needs a target */
    CHECK(!ls_correct("sghl", 4, &o, &C));
    CHECK(!smart(""));
    char big[LS_CORR_MAX + 10];
    memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0;
    CHECK(!smart(big));                           /* over the bound: nothing */
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: test_correct <lexicon.bin>\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *blob = malloc((size_t)n);
    if (!blob || fread(blob, 1, (size_t)n, f) != (size_t)n) return 2;
    fclose(f);
    if (!ls_lex_init(blob, (size_t)n)) { fprintf(stderr, "bad lexicon\n"); return 2; }
    US = ls_keymap_find(0x00000409); UK = ls_keymap_find(0x00000809);
    FA = ls_keymap_find(0x00000429); FAS = ls_keymap_find(0x00050429);
    RUN(tables_cover_the_supported_layouts);
    RUN(raw_mapping_examples_both_persian_layouts);
    RUN(raw_mapping_layout_differences);
    RUN(raw_mapping_uk_layout);
    RUN(raw_mapping_unmappable_and_unknown);
    RUN(round_trip_where_reversible);
    RUN(utf8_handling);
    RUN(lexicon_lookups);
    RUN(persian_normalization_is_conservative);
    RUN(protected_patterns);
    RUN(spec_examples_manual);
    RUN(spec_examples_manual_preserve);
    RUN(spec_examples_smart);
    RUN(smart_segments_and_context);
    RUN(engine_rejects_out_of_scope);
    int r = TEST_SUMMARY();
    free(blob);
    return r;
}
