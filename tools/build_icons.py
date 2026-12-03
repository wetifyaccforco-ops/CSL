#!/usr/bin/env python3
"""Builds resources/hugeicons-csl.ttf and include/ls_icons.h from the official
Hugeicons free package (Stroke Rounded, MIT):

    @hugeicons/core-free-icons 4.4.0
    https://registry.npmjs.org/@hugeicons/core-free-icons/-/core-free-icons-4.4.0.tgz
    sha256 c69dae55981a6316bcfe90037dc54dab008367d032344930d1f021a3c691c3d1

Only the icons CSL uses are taken. Each icon's own SVG elements (24 x 24 grid,
stroke width 1.5, round caps and joins as the package specifies) are stroked
into outlines with skia-pathops, unioned and written as one glyph in the
Private Use Area, so CUI draws them as its icon font. Geometry is unchanged.

    python3 tools/build_icons.py <unpacked-package-dir>
Requires: fonttools, skia-pathops.
"""
import hashlib, os, re, sys
import pathops
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.transformPen import TransformPen
from fontTools.svgLib.path import parse_path

ICONS = [  # (CSL role, Hugeicons name)
    ("SETTINGS", "Settings01Icon"), ("GENERAL", "SlidersHorizontalIcon"), ("APPEARANCE", "PaintBoardIcon"),
    ("BEHAVIOR", "CursorPointer01Icon"), ("CORRECTION", "TextCheckIcon"), ("SHORTCUTS", "KeyboardIcon"),
    ("APPLICATIONS", "GridViewIcon"), ("INFO", "InformationCircleIcon"), ("CHECK", "Tick02Icon"),
    ("CLOSE", "Cancel01Icon"), ("UNDO", "Undo02Icon"), ("RESET", "RefreshIcon"), ("VISIBILITY", "ViewIcon"),
    ("HIDDEN", "ViewOffIcon"), ("STARTUP", "PowerIcon"), ("WARNING", "Alert02Icon"), ("CHEVRON_DOWN", "ArrowDown01Icon"),
    ("CHEVRON_RIGHT", "ArrowRight01Icon"), ("SEARCH", "Search01Icon"), ("ADD", "Add01Icon"), ("REMOVE", "Remove01Icon"),
    ("EXTERNAL_LINK", "LinkSquare02Icon"), ("MAGIC", "MagicWand01Icon"), ("TRANSLATE", "TranslateIcon"), ("PAUSE", "PauseIcon"),
    ("CHEVRON_LEFT", "ArrowLeft01Icon"), ("CHEVRON_UP", "ArrowUp01Icon"), ("UNFOLD", "UnfoldMoreIcon"),
    ("CIRCLE_CHECK", "CheckmarkCircle02Icon"), ("CIRCLE_X", "CancelCircleIcon"), ("CIRCLE_ALERT", "AlertCircleIcon"),
    ("DELETE", "Delete02Icon"), ("MORE", "MoreHorizontalIcon"), ("ARROW_UP", "ArrowUp02Icon"), ("ARROW_DOWN", "ArrowDown02Icon"),
    ("SUN", "Sun03Icon"), ("MOON", "Moon02Icon"), ("MONITOR", "ComputerIcon"), ("CLOCK", "Clock01Icon"),
]
GRID, UPM = 24.0, 960
S = UPM / GRID
CAP = {"round": pathops.LineCap.ROUND_CAP, "butt": pathops.LineCap.BUTT_CAP, "square": pathops.LineCap.SQUARE_CAP}
JOIN = {"round": pathops.LineJoin.ROUND_JOIN, "miter": pathops.LineJoin.MITER_JOIN, "bevel": pathops.LineJoin.BEVEL_JOIN}

def elements(js):
    for tag, body in re.findall(r'\["(\w+)",\s*\{([^}]*)\}\]', js):
        yield tag, dict(re.findall(r'(\w+):\s*"([^"]*)"', body))

def element_path(tag, a):
    p = pathops.Path()
    pen = p.getPen()
    if tag == "path":
        parse_path(a["d"], pen)
    elif tag == "circle":
        cx, cy, r = float(a["cx"]), float(a["cy"]), float(a["r"])
        k = 0.5522847498 * r
        pen.moveTo((cx + r, cy))
        pen.curveTo((cx + r, cy + k), (cx + k, cy + r), (cx, cy + r))
        pen.curveTo((cx - k, cy + r), (cx - r, cy + k), (cx - r, cy))
        pen.curveTo((cx - r, cy - k), (cx - k, cy - r), (cx, cy - r))
        pen.curveTo((cx + k, cy - r), (cx + r, cy - k), (cx + r, cy))
        pen.closePath()
    elif tag == "rect":
        x, y, w, h = (float(a[k]) for k in ("x", "y", "width", "height"))
        pen.moveTo((x, y)); pen.lineTo((x + w, y)); pen.lineTo((x + w, y + h)); pen.lineTo((x, y + h)); pen.closePath()
    elif tag == "line":
        pen.moveTo((float(a["x1"]), float(a["y1"]))); pen.lineTo((float(a["x2"]), float(a["y2"]))); pen.endPath()
    else:
        raise SystemExit("unsupported element " + tag)
    return p

def icon_outline(js):
    out = pathops.Path()
    for tag, a in elements(js):
        p = element_path(tag, a)
        if a.get("fill") and a["fill"] not in ("none",):
            out = pathops.op(out, p, pathops.PathOp.UNION)
        if a.get("stroke") and a["stroke"] != "none":
            w = float(a.get("strokeWidth", "1.5"))
            p.stroke(w, CAP[a.get("strokeLinecap", "butt")], JOIN[a.get("strokeLinejoin", "miter")], 4)
            p.convertConicsToQuads()
            out = pathops.op(out, p, pathops.PathOp.UNION)
    out.simplify(fix_winding=True)
    return out

# CUI's own components draw icons by the codepoints in cui/cui_icons.h (its
# Lucide font). The same codepoints map to the Hugeicons glyphs here, so every
# icon CSL shows, including the ones inside CUI components, is a Hugeicon.
CUI_ALIASES = {
    0xE06C: "CHECK", 0xE1B2: "CLOSE", 0xE13D: "ADD", 0xE11C: "REMOVE", 0xE06D: "CHEVRON_DOWN", 0xE070: "CHEVRON_UP",
    0xE06E: "CHEVRON_LEFT", 0xE06F: "CHEVRON_RIGHT", 0xE211: "UNFOLD", 0xE151: "SEARCH", 0xE18E: "DELETE",
    0xE0F9: "INFO", 0xE077: "CIRCLE_ALERT", 0xE193: "WARNING", 0xE226: "CIRCLE_CHECK", 0xE084: "CIRCLE_X",
    0xE0B6: "MORE", 0xE04A: "ARROW_UP", 0xE042: "ARROW_DOWN",
}

def main():
    pkg = sys.argv[1]
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    fb = FontBuilder(UPM, isTTF=True)
    names = [".notdef"] + [r.lower() for r, _ in ICONS]
    fb.setupGlyphOrder(names)
    cmap = {0xE000 + i: names[i + 1] for i in range(len(ICONS))}
    for cp, role in CUI_ALIASES.items():
        assert cp not in cmap, hex(cp)
        cmap[cp] = role.lower()
    fb.setupCharacterMap(cmap)
    glyphs = {".notdef": TTGlyphPen(None).glyph()}
    for role, name in ICONS:
        js = open(os.path.join(pkg, "dist", "esm", name + ".js"), encoding="utf-8").read()
        tp = TTGlyphPen(None)
        # SVG y grows down; font y grows up, the 24-unit grid filling [0, UPM]
        outline = icon_outline(js)
        outline.draw(Cu2QuPen(TransformPen(tp, (S, 0, 0, -S, 0, UPM)), 0.5, reverse_direction=True))
        glyphs[role.lower()] = tp.glyph()
    fb.setupGlyf(glyphs)
    fb.setupHorizontalMetrics({n: (UPM, 0) for n in names})
    fb.setupHorizontalHeader(ascent=UPM, descent=0, lineGap=0)
    fb.setupNameTable({"familyName": "CSL Hugeicons", "styleName": "Stroke Rounded",
                       "copyright": "Icons: Hugeicons (https://hugeicons.com), MIT License, Copyright (c) 2025 Hugeicons"})
    fb.setupOS2(sTypoAscender=UPM, sTypoDescender=0, sTypoLineGap=0, usWinAscent=UPM, usWinDescent=0)
    fb.setupPost()
    out = os.path.join(root, "resources", "hugeicons-csl.ttf")
    fb.save(out)
    data = open(out, "rb").read()
    with open(os.path.join(root, "include", "ls_icons.h"), "w", newline="\n") as h:
        h.write("/* Generated by tools/build_icons.py. Do not edit.\n"
                " * Hugeicons Stroke Rounded (free set, MIT, https://hugeicons.com),\n"
                " * @hugeicons/core-free-icons 4.4.0. Font: resources/hugeicons-csl.ttf\n"
                " * sha256 %s */\n#ifndef LS_ICONS_H\n#define LS_ICONS_H\n\n" % hashlib.sha256(data).hexdigest())
        for i, (role, name) in enumerate(ICONS):
            cp = chr(0xE000 + i).encode("utf-8")
            h.write('#define LS_ICON_%-16s "%s"   /* %s */\n' % (role, "".join("\\x%02x" % b for b in cp), name))
        h.write("#define LS_ICON_COUNT %d\n\n#endif\n" % len(ICONS))
    print(out, len(data), "bytes")

main()
