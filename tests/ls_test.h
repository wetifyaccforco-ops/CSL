/* Minimal test helpers: no framework, plain C99. */
#ifndef LS_TEST_H
#define LS_TEST_H
#include <stdio.h>
#include <string.h>

static int ls_t_run = 0, ls_t_failed = 0, ls_t_skipped = 0;
#define CHECK(cond) do { ls_t_run++; if (!(cond)) { ls_t_failed++; \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_STR(a, b) do { ls_t_run++; if (strcmp((a), (b)) != 0) { ls_t_failed++; \
    fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); } } while (0)
#define CHECK_NEAR(a, b, eps) do { ls_t_run++; double _a = (a), _b = (b); \
    if (_a - _b > (eps) || _b - _a > (eps)) { ls_t_failed++; \
    fprintf(stderr, "%s:%d: %s = %g, expected %g\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)
#define TEST(name) static void name(void)
#define RUN(name) do { int _f = ls_t_failed, _s = ls_t_skipped; name(); \
    printf("%-44s %s\n", #name, _f != ls_t_failed ? "FAIL" : _s != ls_t_skipped ? "NOT RUN" : "PASS"); } while (0)
/* Marks the running test as not run (prints the reason; RUN prints the status). */
#define SKIP_TEST(why) do { ls_t_skipped++; printf("    not run: %s\n", why); } while (0)
#define TEST_SUMMARY() (printf("\n%d checks, %d failed\n", ls_t_run, ls_t_failed), ls_t_failed ? 1 : 0)
#endif
