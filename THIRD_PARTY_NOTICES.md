# Third-party notices

LangSwitch.exe statically links the following third-party code and embeds the fonts,
icons and data listed below. No other third-party code, font or icon is distributed.

## CUI

- Source: https://github.com/yappologistic/CUI
- Version: v1.5.0, commit `f9597a30d3bba4f7ef3e0f918e31c28bdcd4d2a3` (pinned and verified at configure time)
- Parts linked: the core library, the software renderer and CUI's Arabic-script shaping and
  bidi (built with `CUI_WITH_APP=OFF`, `CUI_DEFAULT_FONTS=OFF`, `CUI_STB_IMAGE=OFF`,
  `CUI_TEXT_SHAPING=ON`). CUI's embedded fonts
  (Inter, Geist) and Lucide icons are **not** compiled in. CUI's Unicode bidi and joining
  tables are (see Unicode below).
- Modification: one line in `src/render/cui_render_sw.c` so the software renderer keeps the
  clear color's alpha (see `third_party/patches/cui-sw-clear-alpha.patch`).
- License: MIT

```
MIT License

Copyright (c) 2026 The CUI authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## stb_truetype, stb_rect_pack, stb_image_write (Sean Barrett)

Included inside CUI (`third_party/`), used for font rasterization and glyph packing.
Public domain (Unlicense) or MIT, at the user's choice:

```
This software is available under 2 licenses -- choose whichever you prefer.
ALTERNATIVE A - MIT License
Copyright (c) 2017 Sean Barrett
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
ALTERNATIVE B - Public Domain (www.unlicense.org)
This is free and unencumbered software released into the public domain.
Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
software, either in source code form or as a compiled binary, for any purpose,
commercial or non-commercial, and by any means.
```

## Unicode Character Database (inside CUI: bidi and Arabic joining tables)

```
UNICODE LICENSE V3

COPYRIGHT AND PERMISSION NOTICE

Copyright © 1991-2026 Unicode, Inc.

NOTICE TO USER: Carefully read the following legal agreement. BY
DOWNLOADING, INSTALLING, COPYING OR OTHERWISE USING DATA FILES, AND/OR
SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO BE BOUND BY, ALL OF THE
TERMS AND CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT
DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES OR SOFTWARE.

Permission is hereby granted, free of charge, to any person obtaining a
copy of data files and any associated documentation (the "Data Files") or
software and any associated documentation (the "Software") to deal in the
Data Files or Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, and/or sell
copies of the Data Files or Software, and to permit persons to whom the
Data Files or Software are furnished to do so, provided that either (a)
this copyright and permission notice appear with all copies of the Data
Files or Software, or (b) this copyright and permission notice appear in
associated Documentation.

THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
THIRD PARTY RIGHTS.

IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE
BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL DAMAGES,
OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THE DATA
FILES OR SOFTWARE.

Except as contained in this notice, the name of a copyright holder shall
not be used in advertising or otherwise to promote the sale, use or other
dealings in these Data Files or Software without prior written
authorization of the copyright holder.
```

## Correction lexicon (embedded as data/lexicon.bin)

Built by tools/build_lexicon.py; details in docs/linguistic-resources.md.

### Lilak Persian dictionary

- Source: https://github.com/b00f/lilak, commit 4f1f426113e764ea099865232fd5e0fa34563c60
- License: Apache License 2.0 (http://www.apache.org/licenses/LICENSE-2.0)
- Copyright 2015 Mostafa Sedaghat Joo
- Changes: words folded (Persian yeh/kaf, no ZWNJ, tatweel or diacritics), part of speech reduced
  to a verb flag, packed into the index.

### SCOWL (Spell Checker Oriented Word Lists) 2020.12.07

- Source: http://wordlist.aspell.net/
- Changes: levels up to 70 of the English, American and British lists; lower-cased; flags for
  capitalized-only words and abbreviations.

```
Copyright 2000-2018 by Kevin Atkinson

Permission to use, copy, modify, distribute and sell these word
lists, the associated scripts, the output created from the scripts,
and its documentation for any purpose is hereby granted without fee,
provided that the above copyright notice appears in all copies and
that both that copyright notice and this permission notice appear in
supporting documentation. Kevin Atkinson makes no representations
about the suitability of this array for any purpose. It is provided
"as is" without express or implied warranty.
```

SCOWL also includes material from the Moby project (public domain), 12Dicts and other sources
whose notices are in the SCOWL distribution's Copyright file.

### FrequencyWords (OpenSubtitles 2018 word frequencies)

- Source: https://github.com/hermitdave/FrequencyWords, commit 525f9b560de45753a5ea01069454e72e9aa541c6,
  content/2018/fa/fa_50k.txt and content/2018/en/en_50k.txt
- Copyright (c) 2016 Hermit Dave. Content licensed CC BY-SA 4.0
  (https://creativecommons.org/licenses/by-sa/4.0/).
- Changes: counts reduced to 15 frequency classes; non-word tokens dropped. The derived frequency
  classes in data/lexicon.bin are shared under CC BY-SA 4.0.

## Not distributed in the package (repository only)

- data/eval/*.tsv: Tatoeba sentences (https://tatoeba.org), CC BY 2.0 FR; each row keeps its
  sentence id (https://tatoeba.org/sentences/show/<id>).

## Fonts and icons

### Vazirmatn (embedded)

- Source: https://github.com/rastikerdar/vazirmatn, release v33.003
  (`vazirmatn-v33.003.zip`, sha256 `0a9afd41967e6f57096a56a181a23f81a2b999b62f1f2a4e4b26736580854fdb`)
- Files embedded unmodified as resources: `fonts/ttf/Vazirmatn-Regular.ttf`, `-Medium.ttf`,
  `-SemiBold.ttf`, `-Bold.ttf` (copies in `resources/`).
- Copyright 2015 The Vazirmatn Project Authors. Licensed under the SIL Open Font License,
  Version 1.1; the full license is in `resources/LICENSE-Vazirmatn.txt` and is reproduced in
  the portable package.

### Hugeicons Stroke Rounded (embedded subset)

- Source: the official free package `@hugeicons/core-free-icons` 4.4.0
  (https://registry.npmjs.org/@hugeicons/core-free-icons/-/core-free-icons-4.4.0.tgz,
  sha256 `c69dae55981a6316bcfe90037dc54dab008367d032344930d1f021a3c691c3d1`), the free
  Stroke Rounded set. No Pro icons are used.
- Only the 25 icons CSL uses are taken (list and roles in `tools/build_icons.py`). Their SVG
  geometry (24 x 24 grid, stroke 1.5, round caps and joins) is stroked to outlines and written
  to `resources/hugeicons-csl.ttf` by `tools/build_icons.py`; the geometry is not changed.
- License: MIT, Copyright (c) 2025 Hugeicons (`resources/LICENSE-Hugeicons.txt`):

```
MIT License

Copyright (c) 2025 Hugeicons

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### Other

- No system font is used; CSL does not need any font installed.
- The application icon (`resources/langswitch.ico`) was drawn for this project and is covered
  by the LangSwitch MIT license.
