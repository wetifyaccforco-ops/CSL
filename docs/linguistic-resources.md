# Linguistic resources

The correction engine embeds one compact word index, `data/lexicon.bin`
(1,849,021 bytes), as an RCDATA resource of `LangSwitch.exe`. It is built at
development time by `tools/build_lexicon.py` (Python, not needed to build or
run LangSwitch) and committed. No dictionary file, Hunspell library, service or
network access is used at run time.

| Source | Revision | License | Used for | Changes |
|---|---|---|---|---|
| [Lilak](https://github.com/b00f/lilak) Persian spelling dictionary, `src/data/lexicon` and `src/data/dic_users` | commit `4f1f426113e764ea099865232fd5e0fa34563c60` | Apache License 2.0 | Persian words and verb forms (POS "verb" flag) | Persian folding (Arabic yeh/kaf to Persian, ZWNJ, tatweel and diacritics removed); words with characters outside the Persian alphabet dropped |
| [SCOWL](http://wordlist.aspell.net/) 2020.12.07 (`scowl-2020.12.07.tar.gz`, SHA-256 `5587667caa20c4891390c2d42dbb4d5c4c3f41bee77af1457ece3ba23fb859cc`) | 2020.12.07 | SCOWL copyright notice (permissive, attribution) | English words, contractions, proper names (capitalized-only flag) and abbreviations, levels up to 70 of the English, American and British lists | lower-cased keys; words with characters other than a-z and apostrophe dropped |
| [FrequencyWords](https://github.com/hermitdave/FrequencyWords) `content/2018/fa/fa_50k.txt`, `content/2018/en/en_50k.txt` (OpenSubtitles 2018) | commit `525f9b560de45753a5ea01069454e72e9aa541c6`; SHA-256 fa `96ea178f…bdf7`, en `5351ff40…b57` | content CC BY-SA 4.0 (code MIT) | word frequency classes (1-15), and colloquial words attested in subtitles (Persian count >= 30, English >= 100) | counts reduced to 15 logarithmic classes; Persian folded; non-letter tokens dropped |

Size and memory: Persian 112,703 keys (801,552 bytes), English 175,633 keys
(1,047,409 bytes), stored as sorted keys in 16-entry front-coded blocks with a
block index. A lookup is a binary search over the block index and a scan of one
block, directly on the mapped resource: nothing is parsed or allocated at
start-up, and only the pages a lookup touches become resident. The resource
is never touched while correction is unused.

Redistribution obligations (also in THIRD_PARTY_NOTICES.md): the Apache 2.0
notice for Lilak; the SCOWL copyright and permission notice; attribution and
the CC BY-SA 4.0 license for the frequency data. The derived frequency
classes inside `lexicon.bin` are offered under CC BY-SA 4.0.

Rebuild:

```
python3 tools/build_lexicon.py --lilak lilak --scowl scowl-2020.12.07 \
    --fa-freq fa_50k.txt --en-freq en_50k.txt --out data/lexicon.bin
```

Keyboard layout tables (`src/keymaps_data.h`) are not a third-party resource:
they were generated from Windows itself with `tools/keymap_dump.c`
(ToUnicodeEx with the "do not change keyboard state" flag) on the CI runner
for US (00000409), United Kingdom (00000809), Persian (00000429) and Persian
Standard (00050429), and the native tests compare them with the live layouts.

Accuracy dataset: `data/eval/fa.tsv` and `data/eval/en.tsv` are Tatoeba
sentences (https://tatoeba.org, CC BY 2.0 FR) with their sentence ids, built by
`tools/build_dataset.py`. They are used only by the evaluation and are not part
of the portable package.

Test-only font: `tests/fonts/Vazirmatn-Medium.ttf` (SIL OFL 1.1, commit
`6e553e33489a8f9dfaccc76860a2e3f3c1e66de7`) gives the Linux UI tests Persian
glyphs. It is not part of the portable package; on Windows, Segoe UI is used.
