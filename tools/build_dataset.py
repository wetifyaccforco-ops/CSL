#!/usr/bin/env python3
"""Build-time tool: the independent accuracy dataset (data/eval/*.tsv).

Source: Tatoeba sentence exports (https://tatoeba.org, CC BY 2.0 FR), per-language
files pes_sentences.tsv (Persian) and eng_sentences.tsv (English). Every row keeps
its Tatoeba sentence id, so each sentence is attributable at
https://tatoeba.org/sentences/show/<id>.

Selection is deterministic: Persian sentences whose characters are Persian letters,
ZWNJ, spaces and common punctuation; English sentences of ASCII letters and
punctuation with id % 100 == 7. Split: Persian id % 5 == 0, English (id // 100) % 5 == 0
-> "test" (held out, never used for tuning), otherwise "dev".

The wrong-layout versions are not stored: tools/eval_accuracy.c generates them
from these sentences with the verified Windows layout tables.
"""
import re, sys

FA_OK = re.compile('^[\u0621-\u063A\u0641-\u064A\u067E\u0686\u0698\u06A9\u06AF\u06CC\u0622\u200c \u060C\u061F\u061B.!:\u00AB\u00BB\u064B-\u0652]+$')
EN_OK = re.compile(r"^[A-Za-z ,.'?!:;\-]+$")

def main(pes, eng, outdir):
    n = {'fa': [0, 0], 'en': [0, 0]}
    with open(f'{outdir}/fa.tsv', 'w', encoding='utf-8', newline='\n') as o, open(pes, encoding='utf-8') as f:
        for line in f:
            p = line.rstrip('\n').split('\t')
            if len(p) < 3: continue
            sid, text = int(p[0]), p[2].strip()
            if not (2 <= len(text) <= 160) or not FA_OK.match(text): continue
            split = 'test' if sid % 5 == 0 else 'dev'
            n['fa'][split == 'test'] += 1
            o.write(f'{sid}\t{split}\t{text}\n')
    with open(f'{outdir}/en.tsv', 'w', encoding='utf-8', newline='\n') as o, open(eng, encoding='utf-8') as f:
        for line in f:
            p = line.rstrip('\n').split('\t')
            if len(p) < 3: continue
            sid, text = int(p[0]), p[2].strip()
            if sid % 100 != 7 or not (2 <= len(text) <= 160) or not EN_OK.match(text): continue
            split = 'test' if (sid // 100) % 5 == 0 else 'dev'
            n['en'][split == 'test'] += 1
            o.write(f'{sid}\t{split}\t{text}\n')
    print(n)

if __name__ == '__main__':
    main(*sys.argv[1:4])
