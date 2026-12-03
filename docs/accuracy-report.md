# Accuracy evaluation of the correction engine

Reproduce: `eval_accuracy data/lexicon.bin data/eval test report.md` (built by
CMake; it also runs as the `accuracy_test` / `accuracy_dev` CTest entries, and
CI uploads both reports in the `test-evidence` artifact). The engine is
deterministic, so the numbers below are what every build produces.

## Method

- **Source text:** Tatoeba sentences (CC BY 2.0 FR) with their ids,
  `data/eval/fa.tsv` (30,121 Persian) and `data/eval/en.tsv` (19,725 English),
  selected by `tools/build_dataset.py`.
- **Held-out split:** Persian id % 5 == 0 and English (id / 100) % 5 == 0 form
  the **test** split; everything else is **dev**. The engine's context rules
  were developed against the specification's examples and the dev split. The
  test split was run once, after the rules were frozen; these are its results.
- **Wrong-layout text** is generated, not collected: each sentence is re-typed
  key for key on the other layout with the verified Windows tables (a Persian
  sentence typed on US or UK; an English sentence typed on Persian or Persian
  Standard). The layout pair alternates by sentence id. Persian ZWNJ becomes a
  space (English layouts have no ZWNJ key).
- **Classes:** valid Persian, valid English, valid two-word fragments, valid
  Persian + a technical term (API, GitHub, ...), 25 author-written Finglish
  phrases (valid), and the wrong-layout versions of the same (whole sentences,
  two-word fragments, and with a technical term that must stay as it is).
  Realistic distribution: every class keeps its natural size; balanced
  comparisons can be read per class from the tables.
- **Smart mode** is evaluated as typed: the text followed by a space (a pause
  after a word), the whole sentence as context. A *proposal* is a medium or
  high result. A proposal on valid text is a **false positive**. A proposal on
  wrong-layout text is **correct** only if the corrected text equals the
  original sentence (ignoring spaces and ZWNJ, and Arabic/Persian yeh and kaf
  forms); any other proposal counts against precision.
- **Statistics:** 95% Wilson score intervals.

## Held-out test split


| Class | Examples | Proposed | Correct proposals | Wrong proposals | High-confidence (correct) |
|---|---:|---:|---:|---:|---:|
| valid Persian sentence | 5995 | 0 | 0 | 0 | 0 (0) |
| valid English sentence | 3938 | 1 | 0 | 1 | 0 (0) |
| valid short (first 2 words) | 3329 | 0 | 0 | 0 | 0 (0) |
| valid mixed (Persian + tech term) | 1507 | 0 | 0 | 0 | 0 (0) |
| Finglish (author-written, valid) | 25 | 0 | 0 | 0 | 0 (0) |
| wrong layout: Persian typed on English | 5995 | 5972 | 5672 | 300 | 3922 (3737) |
| wrong layout: English typed on Persian | 3938 | 3937 | 3776 | 161 | 2288 (2191) |
| wrong layout: short (first 2 words) | 3329 | 3283 | 3088 | 195 | 1725 (1641) |
| wrong layout: mixed (+ tech term kept) | 1507 | 1499 | 1419 | 80 | 989 (944) |

**Suggestion mode** (medium or high):

- True positives (correct proposal on wrong-layout text): 13955
- False positives (any proposal on valid text): 1; wrong proposals on wrong-layout text: 736
- True negatives: 14793; false negatives (wrong-layout text not correctly proposed): 814
- Precision: 94.9837% (95% CI 94.6188% - 95.3250%), 13955 of 14692 proposals
- Recall: 94.49% (95% CI 94.11% - 94.85%)
- False-positive rate on valid text: 0.0068% (95% CI 0.0012% - 0.0383%)
- Abstention rate on wrong-layout text: 0.53%

**Automatic candidates** (high confidence only): 8924 proposals, 8513 correct, 0 on valid text, 411 wrong on wrong-layout text; precision 95.3944% (95% CI lower bound 94.9397%); coverage 57.64% of wrong-layout examples

**Manual mode** (explicit target, whole text): Persian typed on English 5834/5995 correct (604 shown as preview); English typed on Persian 3928/3938 correct (425 preview)

| Layout pair | Valid examples | False positives | Wrong-layout examples | Correct proposals |
|---|---:|---:|---:|---:|
| US + Persian | 1975 | 0 | 1950 | 1819 |
| US + Persian (Standard) | 1995 | 0 | 1995 | 1856 |
| UK + Persian | 3525 | 0 | 3525 | 3304 |
| UK + Persian (Standard) | 7299 | 1 | 7299 | 6976 |

Engine time: 0.008 ms per evaluation on average (29563 evaluations)

Automatic-mode gate (precision CI lower bound >= 99.9%, FPR <= 0.1%, coverage >= 90%): **NOT MET**


## Dev split (used for development, for reference)


| Class | Examples | Proposed | Correct proposals | Wrong proposals | High-confidence (correct) |
|---|---:|---:|---:|---:|---:|
| valid Persian sentence | 24126 | 0 | 0 | 0 | 0 (0) |
| valid English sentence | 15787 | 0 | 0 | 0 | 0 (0) |
| valid short (first 2 words) | 13268 | 1 | 0 | 1 | 0 (0) |
| valid mixed (Persian + tech term) | 5958 | 0 | 0 | 0 | 0 (0) |
| Finglish (author-written, valid) | 25 | 0 | 0 | 0 | 0 (0) |
| wrong layout: Persian typed on English | 24126 | 24041 | 22788 | 1253 | 15768 (14998) |
| wrong layout: English typed on Persian | 15787 | 15784 | 15059 | 725 | 9238 (8771) |
| wrong layout: short (first 2 words) | 13268 | 13103 | 12177 | 926 | 6747 (6464) |
| wrong layout: mixed (+ tech term kept) | 5958 | 5936 | 5635 | 301 | 3875 (3694) |

**Suggestion mode** (medium or high):

- True positives (correct proposal on wrong-layout text): 55659
- False positives (any proposal on valid text): 1; wrong proposals on wrong-layout text: 3205
- True negatives: 59163; false negatives (wrong-layout text not correctly proposed): 3480
- Precision: 94.5536% (95% CI 94.3674% - 94.7341%), 55659 of 58865 proposals
- Recall: 94.12% (95% CI 93.92% - 94.30%)
- False-positive rate on valid text: 0.0017% (95% CI 0.0003% - 0.0096%)
- Abstention rate on wrong-layout text: 0.47%

**Automatic candidates** (high confidence only): 35628 proposals, 33927 correct, 0 on valid text, 1701 wrong on wrong-layout text; precision 95.2257% (95% CI lower bound 94.9993%); coverage 57.37% of wrong-layout examples

**Manual mode** (explicit target, whole text): Persian typed on English 23442/24126 correct (2520 shown as preview); English typed on Persian 15756/15787 correct (1766 preview)

| Layout pair | Valid examples | False positives | Wrong-layout examples | Correct proposals |
|---|---:|---:|---:|---:|
| US + Persian | 8165 | 0 | 8140 | 7600 |
| US + Persian (Standard) | 8019 | 1 | 8019 | 7422 |
| UK + Persian | 13888 | 0 | 13888 | 13017 |
| UK + Persian (Standard) | 29092 | 0 | 29092 | 27620 |

Engine time: 0.008 ms per evaluation on average (118303 evaluations)

Automatic-mode gate (precision CI lower bound >= 99.9%, FPR <= 0.1%, coverage >= 90%): **NOT MET**


## Reading the results

- **Suggestion Only** is conservative on valid text: 1 proposal in 14,794 valid
  test examples (0.0068%, 95% CI up to 0.038%), 0 in the valid Persian, mixed
  and Finglish classes. It finds about 94% of the wrong-layout examples.
- About 5% of proposals on wrong-layout text are **not exactly right** (most
  are partial: one word of a sentence left unconverted because it is also a
  valid word as typed, or an ا/آ choice that differs from the original). In
  Suggestion Only mode the user sees the complete proposal and decides.
- **Automatic correction stays disabled.** The high-confidence subset has 0
  proposals on valid text, but 4.6% of its proposals on wrong-layout text are
  not exactly the intended text (precision 95.39%, CI lower bound 94.94%), far
  from the required 99.9%, and it covers 57.6% of wrong-layout examples, below
  the 90% target. The tray shows "Automatic (locked until its accuracy gate
  passes)". The thresholds were not relaxed.
- Limits of this evaluation: generated wrong-layout text is cleaner than real
  typing (no typos, no backspacing, no mid-sentence layout switches); Tatoeba
  sentences are short and fairly formal; colloquial and technical writing are
  only partly represented. Real-desktop results may be lower.
