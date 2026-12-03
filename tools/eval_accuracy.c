/*
 * Independent accuracy evaluation of the correction engine.
 *
 *   eval_accuracy <lexicon.bin> <data/eval dir> <dev|test> [report.md]
 *
 * Valid text comes from Tatoeba (CC BY 2.0 FR, data/eval/ fa.tsv and en.tsv). Wrong-layout
 * text is generated from it with the verified Windows layout tables: a Persian
 * sentence typed on an English layout, and an English sentence typed on a
 * Persian layout, for each supported layout pair. The engine never sees the
 * label. Thresholds were set on the spec examples and the dev split; the test
 * split is held out.
 *
 * Smart mode is evaluated as the user would meet it: the text, then a space
 * (a typing pause after a word). A proposal is a medium or high result.
 */
#include "ls_correct.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct counter {
    long n;          /* examples */
    long proposed;   /* proposals (medium or high) */
    long correct;    /* proposals whose result is the expected text */
    long high, high_correct;
} counter;

enum { C_VALID_FA, C_VALID_EN, C_VALID_SHORT, C_VALID_MIXED, C_FINGLISH,
       C_WRONG_EN_FA, C_WRONG_FA_EN, C_WRONG_SHORT, C_WRONG_MIXED, C_COUNT };
static const char *NAMES[C_COUNT] = {
    "valid Persian sentence", "valid English sentence", "valid short (first 2 words)", "valid mixed (Persian + tech term)",
    "Finglish (author-written, valid)", "wrong layout: Persian typed on English", "wrong layout: English typed on Persian",
    "wrong layout: short (first 2 words)", "wrong layout: mixed (+ tech term kept)" };
static bool is_valid_class(int c) { return c <= C_FINGLISH; }

static counter K[C_COUNT];
static counter KL[4][2];          /* per layout pair: [en layout*2 + fa layout][valid/wrong] */
static counter MAN[2];            /* manual mode on wrong layout: [0] EN->FA, [1] FA->EN */
static long man_ambiguous[2];
static double total_ms;
static long evals;

static const ls_keymap *EN[2], *FA[2];

static void norm(const char *s, char *out, int cap) {
    static char tmp[LS_CORR_MAX];
    int n = ls_fa_fold(s, (int)strlen(s), tmp, sizeof tmp);   /* yeh/kaf, ZWNJ, diacritics */
    int o = 0;
    for (int i = 0; i < n && o < cap - 1; i++) if (tmp[i] != ' ') out[o++] = tmp[i];
    out[o] = 0;
}

static void map_text(const ls_keymap *from, const ls_keymap *to, const char *in, char *out, int cap) {
    int o = 0, n = (int)strlen(in);
    for (int i = 0; i < n;) {
        uint32_t cp, m;
        i += ls_utf8_decode(in + i, n - i, &cp);
        if (cp == 0x200C) cp = ' ';                              /* English layouts have no ZWNJ key */
        ls_map_char(from, to, cp, &m);
        int k = ls_utf8_encode(m, out + o, cap - o - 1);
        o += k;
    }
    out[o] = 0;
}

static void first_words(const char *in, int words, char *out, int cap) {
    int w = 0, i = 0;
    while (in[i] && i < cap - 1) {
        if (in[i] == ' ' && ++w >= words) break;
        out[i] = in[i];
        i++;
    }
    out[i] = 0;
}

static ls_correction C;

static void run(int cls, int pair, const char *text, const char *expected, const ls_keymap *en, const ls_keymap *fa) {
    static char in[LS_CORR_MAX];
    snprintf(in, sizeof in, "%s ", text);
    ls_correct_opts o;
    memset(&o, 0, sizeof o);
    o.en = en; o.fa = fa;
    clock_t t0 = clock();
    bool r = ls_correct(in, (int)strlen(in), &o, &C);
    total_ms += (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
    evals++;
    counter *k = &K[cls], *kl = &KL[pair][is_valid_class(cls) ? 0 : 1];
    k->n++; kl->n++;
    if (!r || C.confidence < LS_CONF_MEDIUM) return;
    k->proposed++; kl->proposed++;
    if (is_valid_class(cls) && getenv("LS_SHOW")) printf("FP[%d] %s\n   got %s\n", cls, in, C.text);
    bool ok = false;
    if (!is_valid_class(cls) && expected) {
        static char a[LS_CORR_MAX], b[LS_CORR_MAX];
        norm(C.text, a, sizeof a);
        norm(expected, b, sizeof b);
        ok = strcmp(a, b) == 0;
    }
    if (ok) { k->correct++; kl->correct++; }
    else if (!is_valid_class(cls) && getenv("LS_SHOW") && rand() % 50 == 0) printf("MISS[%d] %s\n   got %s\n   exp %s\n", cls, in, C.text, expected);
    if (C.confidence == LS_CONF_HIGH) { k->high++; if (ok) k->high_correct++; }
}

static void run_manual(int dir, const char *text, const char *expected, const ls_keymap *en, const ls_keymap *fa) {
    ls_correct_opts o;
    memset(&o, 0, sizeof o);
    o.manual = true; o.target = dir == 0 ? LS_LANG_FA : LS_LANG_EN; o.en = en; o.fa = fa;
    MAN[dir].n++;
    if (!ls_correct(text, (int)strlen(text), &o, &C)) return;
    MAN[dir].proposed++;
    if (C.ambiguous) man_ambiguous[dir]++;
    static char a[LS_CORR_MAX], b[LS_CORR_MAX];
    norm(C.text, a, sizeof a);
    norm(expected, b, sizeof b);
    if (strcmp(a, b) == 0) MAN[dir].correct++;
}

/* Wilson score interval for k successes in n trials (95%). */
static void wilson(long k, long n, double *lo, double *hi) {
    if (n == 0) { *lo = 0; *hi = 1; return; }
    double z = 1.959964, p = (double)k / (double)n, d = 1 + z * z / (double)n;
    double c = p + z * z / (2.0 * (double)n), r = z * sqrt(p * (1 - p) / (double)n + z * z / (4.0 * (double)n * (double)n));
    *lo = (c - r) / d; *hi = (c + r) / d;
}

static const char *TECH[] = { "API", "GitHub", "JSON", "Windows", "USB", "Python", "HTTP", "Linux" };
static const char *FINGLISH[] = {
    "salam", "salam chetori", "merci azizam", "khoobi?", "man khoobam merci", "che khabar", "kojaei?", "bashe", "farda mibinamet",
    "dooset daram", "mamnoon", "baleh", "na merci", "chi shode?", "alan miam", "ghorbanet beram", "khodahafez", "areh",
    "kheili khoob", "inja chi kar mikoni", "dirooz kojaa boodi", "mersi az lotfet", "chera?", "boro bia", "mishe komakam koni",
};

static char *slurp(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)*len + 1);
    if (!b || fread(b, 1, (size_t)*len, f) != (size_t)*len) { fclose(f); free(b); return NULL; }
    b[*len] = 0;
    fclose(f);
    return b;
}

static int eval_file(const char *path, const char *split, bool persian) {
    long len;
    char *data = slurp(path, &len);
    if (!data) { fprintf(stderr, "cannot read %s\n", path); return 0; }
    int rows = 0;
    for (char *line = strtok(data, "\n"); line; line = strtok(NULL, "\n")) {
        char *t1 = strchr(line, '\t');
        if (!t1) continue;
        char *t2 = strchr(t1 + 1, '\t');
        if (!t2) continue;
        *t1 = 0; *t2 = 0;
        long id = atol(line);
        if (strcmp(t1 + 1, split) != 0) continue;
        const char *text = t2 + 1;
        int e = (int)(id % 2), f = (int)((id / 2) % 2), pair = e * 2 + f;
        static char wrong[LS_CORR_MAX], s1[LS_CORR_MAX], s2[LS_CORR_MAX], mix[LS_CORR_MAX], mixw[LS_CORR_MAX];
        if (persian) {
            run(C_VALID_FA, pair, text, NULL, EN[e], FA[f]);
            map_text(FA[f], EN[e], text, wrong, sizeof wrong);
            run(C_WRONG_EN_FA, pair, wrong, text, EN[e], FA[f]);
            run_manual(0, wrong, text, EN[e], FA[f]);
            first_words(text, 2, s1, sizeof s1);
            first_words(wrong, 2, s2, sizeof s2);
            if (id % 3 == 0) { run(C_VALID_SHORT, pair, s1, NULL, EN[e], FA[f]); run(C_WRONG_SHORT, pair, s2, s1, EN[e], FA[f]); }
            const char *tech = TECH[id % 8];
            if (id % 4 == 1) {
                snprintf(mix, sizeof mix, "%s %s", text, tech);
                run(C_VALID_MIXED, pair, mix, NULL, EN[e], FA[f]);
                snprintf(mixw, sizeof mixw, "%s %s", wrong, tech);
                run(C_WRONG_MIXED, pair, mixw, mix, EN[e], FA[f]);
            }
        } else {
            run(C_VALID_EN, pair, text, NULL, EN[e], FA[f]);
            map_text(EN[e], FA[f], text, wrong, sizeof wrong);
            run(C_WRONG_FA_EN, pair, wrong, text, EN[e], FA[f]);
            run_manual(1, wrong, text, EN[e], FA[f]);
            first_words(text, 2, s1, sizeof s1);
            first_words(wrong, 2, s2, sizeof s2);
            if (id % 3 == 0) { run(C_VALID_SHORT, pair, s1, NULL, EN[e], FA[f]); run(C_WRONG_SHORT, pair, s2, s1, EN[e], FA[f]); }
        }
        rows++;
    }
    free(data);
    return rows;
}

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: eval_accuracy <lexicon.bin> <eval dir> <dev|test> [report.md]\n"); return 2; }
    long ln;
    char *lex = slurp(argv[1], &ln);
    if (!lex || !ls_lex_init(lex, (size_t)ln)) { fprintf(stderr, "bad lexicon\n"); return 2; }
    EN[0] = ls_keymap_find(0x00000409); EN[1] = ls_keymap_find(0x00000809);
    FA[0] = ls_keymap_find(0x00000429); FA[1] = ls_keymap_find(0x00050429);
    char path[1024];
    snprintf(path, sizeof path, "%s/fa.tsv", argv[2]);
    int nfa = eval_file(path, argv[3], true);
    snprintf(path, sizeof path, "%s/en.tsv", argv[2]);
    int nen = eval_file(path, argv[3], false);
    for (size_t i = 0; i < sizeof FINGLISH / sizeof FINGLISH[0]; i++) run(C_FINGLISH, 0, FINGLISH[i], NULL, EN[0], FA[0]);

    FILE *out = argc > 4 ? fopen(argv[4], "w") : stdout;
    if (!out) out = stdout;
    fprintf(out, "Split: **%s** (%d Persian, %d English source sentences)\n\n", argv[3], nfa, nen);
    fprintf(out, "| Class | Examples | Proposed | Correct proposals | Wrong proposals | High-confidence (correct) |\n|---|---:|---:|---:|---:|---:|\n");
    long tp = 0, fp = 0, fn = 0, tn = 0, wrong_prop = 0, valid_n = 0, wrong_n = 0, abst = 0, hi = 0, hi_ok = 0, hi_valid = 0;
    for (int c = 0; c < C_COUNT; c++) {
        counter *k = &K[c];
        fprintf(out, "| %s | %ld | %ld | %ld | %ld | %ld (%ld) |\n", NAMES[c], k->n, k->proposed, k->correct, k->proposed - k->correct, k->high, k->high_correct);
        if (is_valid_class(c)) { valid_n += k->n; fp += k->proposed; tn += k->n - k->proposed; hi_valid += k->high; }
        else { wrong_n += k->n; tp += k->correct; wrong_prop += k->proposed - k->correct; fn += k->n - k->correct; abst += k->n - k->proposed; hi += k->high; hi_ok += k->high_correct; }
    }
    long all_prop = tp + fp + wrong_prop;
    double lo, up;
    fprintf(out, "\n**Suggestion mode** (medium or high):\n\n");
    fprintf(out, "- True positives (correct proposal on wrong-layout text): %ld\n", tp);
    fprintf(out, "- False positives (any proposal on valid text): %ld; wrong proposals on wrong-layout text: %ld\n", fp, wrong_prop);
    fprintf(out, "- True negatives: %ld; false negatives (wrong-layout text not correctly proposed): %ld\n", tn, fn);
    wilson(tp, all_prop, &lo, &up);
    fprintf(out, "- Precision: %.4f%% (95%% CI %.4f%% - %.4f%%), %ld of %ld proposals\n", all_prop ? 100.0 * (double)tp / (double)all_prop : 0.0, 100 * lo, 100 * up, tp, all_prop);
    wilson(tp, wrong_n, &lo, &up);
    fprintf(out, "- Recall: %.2f%% (95%% CI %.2f%% - %.2f%%)\n", 100.0 * (double)tp / (double)(wrong_n ? wrong_n : 1), 100 * lo, 100 * up);
    wilson(fp, valid_n, &lo, &up);
    fprintf(out, "- False-positive rate on valid text: %.4f%% (95%% CI %.4f%% - %.4f%%)\n", 100.0 * (double)fp / (double)(valid_n ? valid_n : 1), 100 * lo, 100 * up);
    fprintf(out, "- Abstention rate on wrong-layout text: %.2f%%\n", 100.0 * (double)abst / (double)(wrong_n ? wrong_n : 1));
    long hi_all = hi + hi_valid;
    wilson(hi_ok, hi_all, &lo, &up);
    fprintf(out, "\n**Automatic candidates** (high confidence only): %ld proposals, %ld correct, %ld on valid text, %ld wrong on wrong-layout text; precision %.4f%% (95%% CI lower bound %.4f%%); coverage %.2f%% of wrong-layout examples\n",
            hi_all, hi_ok, hi_valid, hi - hi_ok, hi_all ? 100.0 * (double)hi_ok / (double)hi_all : 0.0, 100 * lo, 100.0 * (double)hi_ok / (double)(wrong_n ? wrong_n : 1));
    fprintf(out, "\n**Manual mode** (explicit target, whole text): Persian typed on English %ld/%ld correct (%ld shown as preview); English typed on Persian %ld/%ld correct (%ld preview)\n",
            MAN[0].correct, MAN[0].n, man_ambiguous[0], MAN[1].correct, MAN[1].n, man_ambiguous[1]);
    static const char *pairs[4] = { "US + Persian", "US + Persian (Standard)", "UK + Persian", "UK + Persian (Standard)" };
    fprintf(out, "\n| Layout pair | Valid examples | False positives | Wrong-layout examples | Correct proposals |\n|---|---:|---:|---:|---:|\n");
    for (int p = 0; p < 4; p++)
        fprintf(out, "| %s | %ld | %ld | %ld | %ld |\n", pairs[p], KL[p][0].n, KL[p][0].proposed, KL[p][1].n, KL[p][1].correct);
    fprintf(out, "\nEngine time: %.3f ms per evaluation on average (%ld evaluations)\n", total_ms / (double)(evals ? evals : 1), evals);
    bool gate = all_prop > 0 && hi_all > 0;
    wilson(hi_ok, hi_all, &lo, &up);
    double fpr_hi = (double)hi_valid / (double)(valid_n ? valid_n : 1);
    gate = gate && lo >= 0.999 && fpr_hi <= 0.001 && (double)hi_ok / (double)(wrong_n ? wrong_n : 1) >= 0.90;
    fprintf(out, "\nAutomatic-mode gate (precision CI lower bound >= 99.9%%, FPR <= 0.1%%, coverage >= 90%%): **%s**\n", gate ? "PASSED" : "NOT MET");
    if (out != stdout) fclose(out);
    printf("evaluated %ld (fa %d, en %d) gate=%s\n", evals, nfa, nen, gate ? "passed" : "not met");
    free(lex);
    return 0;
}
