#!/usr/bin/env python3
"""Build-time data tool: builds data/lexicon.bin, the compact word index the
correction engine embeds (Windows: RCDATA resource; tests: read from file).

Not needed at run time and not run by the CI build: the generated file is
committed. Re-running this script on the same pinned inputs reproduces the
same bytes (see docs/linguistic-resources.md for the exact sources).

Usage:
  build_lexicon.py --lilak <lilak checkout> --scowl <scowl-2020.12.07 dir>
                   --fa-freq fa_50k.txt --en-freq en_50k.txt --out data/lexicon.bin

Format (little endian):
  "LSLX" u32 version(1) u32 section_count
  per section: u32 lang (1 en, 2 fa) u32 entry_count u32 block_count
               u32 index_offset u32 data_offset u32 data_size
  index: block_count x u32 offsets into data (block = 16 entries)
  entry: u8 shared_prefix u8 suffix_len suffix[suffix_len] u8 flags
         (first entry of a block has shared_prefix 0)
  flags: bits 0-3 frequency class (0 listed only, 1..15 more frequent),
         bit 4 capitalized only (proper noun), bit 5 abbreviation/acronym,
         bit 6 verb form, bit 7 attested only in the frequency list
Keys: English lower case a-z and apostrophe; Persian folded (fold_fa).
"""
import argparse, math, os, re, struct, sys, unicodedata

FA_LETTERS = set('آابپتثجچحخدذرزژسشصضطظعغفقکگلمنوهیءأؤئإة')

def fold_fa(w):
    w = unicodedata.normalize('NFC', w)
    w = w.replace('\u064a', '\u06cc').replace('\u0649', '\u06cc').replace('\u0643', '\u06a9')
    w = re.sub('[\u200c\u200d\u0640\u064b-\u0652\u0670]', '', w)
    return w

def freq_class(c):
    return max(1, min(15, 1 + int(math.log2(max(c, 10) / 10.0) / 1.15)))

def read_scowl(d, kinds, maxlevel):
    out = {}
    for name in sorted(os.listdir(os.path.join(d, 'final'))):
        m = re.match(r'(english|american|british)-([a-z-]+)\.(\d+)$', name)
        if not m or m.group(2) not in kinds or int(m.group(3)) > maxlevel: continue
        with open(os.path.join(d, 'final', name), encoding='latin-1') as f:
            for line in f:
                w = line.strip()
                if w: out.setdefault(w, set()).add(m.group(2))
    return out

def build_en(scowl_dir, freq_path):
    words = {}  # key -> flags
    lists = read_scowl(scowl_dir, {'words', 'upper', 'proper-names', 'abbreviations', 'contractions'}, 70)
    lower_seen = set()     # appears in lower case in an ordinary word list
    abbrev = set()
    for w, kinds in lists.items():
        if not re.fullmatch(r"[A-Za-z']+", w): continue
        k = w.lower()
        words.setdefault(k, 0)
        if w == k and kinds & {'words', 'contractions'}: lower_seen.add(k)
        if 'abbreviations' in kinds or (len(w) > 1 and w.isupper()): abbrev.add(k)
    for k in list(words):
        if k not in lower_seen:
            words[k] |= 0x10
            if k in abbrev: words[k] |= 0x20
    with open(freq_path, encoding='utf-8') as f:
        for line in f:
            p = line.split()
            if len(p) != 2: continue
            w, c = p[0], int(p[1])
            if not re.fullmatch(r"[a-z']+", w) or w.strip("'") != w: continue
            if w not in words:
                if c < 100: continue
                words[w] = 0x80
            words[w] = (words[w] & 0xF0) | max(words[w] & 0x0F, freq_class(c))
            if w in lower_seen or (words[w] & 0x80): words[w] &= ~0x10
    return words

def build_fa(lilak_dir, freq_path):
    words = {}
    for fn in ('lexicon', 'dic_users'):
        with open(os.path.join(lilak_dir, 'src', 'data', fn), encoding='utf-8') as f:
            for line in f:
                line = line.strip()
                if not line or line.startswith('#'): continue
                parts = line.split(',')
                w = fold_fa(parts[0].strip())
                if not w or any(ch not in FA_LETTERS for ch in w): continue
                fl = words.get(w, 0)
                if len(parts) > 1 and parts[1].strip() == 'verb': fl |= 0x40
                words[w] = fl
    with open(freq_path, encoding='utf-8') as f:
        for line in f:
            p = line.split()
            if len(p) != 2: continue
            w, c = fold_fa(p[0]), int(p[1])
            if not w or any(ch not in FA_LETTERS for ch in w): continue
            if len(w) == 1 and w != 'و': continue
            if w not in words:
                if c < 30: continue
                words[w] = 0x80
            words[w] = (words[w] & 0xF0) | max(words[w] & 0x0F, freq_class(c))
    return words

def encode_section(lang, words):
    keys = sorted(words, key=lambda k: k.encode('utf-8'))
    data = bytearray(); index = []
    prev = b''
    for i, k in enumerate(keys):
        kb = k.encode('utf-8')
        if len(kb) > 255: continue
        if i % 16 == 0:
            index.append(len(data)); shared = 0
        else:
            shared = 0
            while shared < min(len(prev), len(kb), 255) and prev[shared] == kb[shared]: shared += 1
        suf = kb[shared:]
        data += bytes([shared, len(suf)]) + suf + bytes([words[k] & 0xFF])
        prev = kb
    return lang, len(keys), index, bytes(data)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--lilak', required=True); ap.add_argument('--scowl', required=True)
    ap.add_argument('--fa-freq', required=True); ap.add_argument('--en-freq', required=True)
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    secs = [encode_section(1, build_en(a.scowl, a.en_freq)), encode_section(2, build_fa(a.lilak, a.fa_freq))]
    header = b'LSLX' + struct.pack('<II', 1, len(secs))
    off = len(header) + 24 * len(secs)
    table = b''; body = b''
    for lang, n, index, data in secs:
        idx = struct.pack('<%dI' % len(index), *index)
        table += struct.pack('<IIIIII', lang, n, len(index), off + len(body), off + len(body) + len(idx), len(data))
        body += idx + data
    with open(a.out, 'wb') as f: f.write(header + table + body)
    for lang, n, index, data in secs:
        print('section', lang, 'entries', n, 'bytes', len(data) + 4 * len(index))
    print('total', len(header + table + body))

if __name__ == '__main__':
    main()
