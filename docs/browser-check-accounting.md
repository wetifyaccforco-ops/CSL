# Browser suite check accounting (446 → 435 → 518)

`tests/test_browser.c` was **not changed** between the two runs whose counts
differed (CI run 47124235749 at `28fdc6d`, 446 checks; CI run 47138820128 at
`8b78a57`, 435 checks). The only differences between the two versions of the
file are diagnostics (`unit_map`, extra output after a failed Apply); no
`CHECK` was added, removed or merged. The difference came entirely from checks
that the harness of that time executed only when an earlier step had passed.

## How the old harness counted

A `CHECK` was counted only when it was reached:

| Case | Checks when every step passes | Reached when an earlier step fails |
|---|---|---|
| manual (EN→FA) | 9 (10 for `ce_nested`) | correction failed: 5 (6): continuation, Undo, layout restored and the final focus/submit check were skipped |
| manual FA→EN | 3 | correction failed: 2 (continuation skipped) |
| smart | 9 | not shown: 2; Apply failed: 4; continuation failed: 6 (Undo, layout restored and the final check skipped) |
| any case | as above | window never reached the foreground: 0 (`NOT RUN`) |

Two checks were also vacuous (`CHECK(!fixed || caret_ok)`, `CHECK(!undo || back)`):
they passed whenever the step they depended on had failed.

## Reconciliation, run by run (from the CI logs)

| Event | Run 47124235749 | Run 47138820128 | Effect on the count |
|---|---|---|---|
| Edge `search` manual case: window not in the foreground (NOT RUN) | no | yes | −9 |
| Chrome `input` manual correction failed (5 of 9 checks reached) | yes | no | +4 |
| Smart cases whose caret continuation failed (6 of 9 reached), `CHECK failed: ok` | 22 | 24 | −6 |
| Manual Undo failed (same number of checks reached either way) | 7 | 0 | 0 |
| FA→EN correction failed (2 of 3 reached) | 2 | 2 | 0 |
| **Total** | **446** | **435** | **−11** |

The full plan of that harness was therefore **518** checks in both runs:
446 + 4 (Chrome `input` manual) + 66 (22 × 3 smart continuation) + 2 (FA→EN) = 518,
and 435 + 9 (Edge `search` NOT RUN) + 72 (24 × 3) + 2 = 518 (the 2 FA→EN steps
that were not reached in both runs are part of both sums).

## What changed (commit `e2b4086` and later)

- Every case has a fixed number of planned checks. A check that cannot be
  reached because an earlier step failed is counted as **blocked**, with the
  reason printed, never silently left out.
- Vacuous checks were rewritten as `if (step) CHECK(x); else blocked(1, ...)`,
  so a dependent check no longer passes when its prerequisite failed.
- A window that does not reach the foreground is retried once with a new
  window; if it still does not, the case **fails** (it is no longer NOT RUN
  while the browser is installed).
- The suite prints `check accounting: run + blocked = planned` at the end.

Results since: run 47150090448 (`e2b4086`) 500 run + 18 blocked = 518 planned,
5 failed; run 47154441698 (`50ed92e`) 518 run + 0 blocked = 518 planned,
0 failed. Coverage is the same 518 checks as before, now always accounted for;
no check was removed or weakened.
