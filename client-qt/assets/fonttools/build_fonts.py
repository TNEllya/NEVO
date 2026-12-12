#!/usr/bin/env python
"""把下载的 SF Pro / PingFang 精简成客户端用的小字库。

- SF Pro Text：只保拉丁与常用标点（去掉西里尔/希腊/越南语），每个 face 约几十 KB。
- PingFang SC：从 TTC 里挑 Regular/Medium/Semibold 三个 face，保留 GB 常用汉字区间与标点。
输出到 client-qt/assets/fonts/。
"""
import os
import sys
from fontTools.ttLib import TTFont, TTCollection
from fontTools import subset

ROOT = os.path.dirname(
    os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
)
SRC = os.path.join(ROOT, ".tmp", "fonts")
OUT = os.path.join(ROOT, "client-qt", "assets", "fonts")

LATIN = (
    "U+0020-007E,U+00A0-00FF,U+0131,U+0152-0153,U+02BB-02BC,U+02C6,U+02DA,U+02DC,"
    "U+2000-206F,U+2074,U+20AC,U+2122,U+2190-2193,U+2212,U+2215,U+FEFF,U+FFFD"
)
CJK = (
    "U+3000-303F,U+4E00-9FFF,U+FF00-FFEF,"
    "U+2018-201F,U+2026,U+00B7,U+00D7,U+2014,U+2015"
)

def subset_face(src_path, font_number, unicodes, dest, family_rename=None):
    args = [
        src_path,
        "--unicodes=" + unicodes,
        "--layout-features=kern,liga,vert,vrt2",
        "--no-hinting",
        "--desubroutinize",
        "--drop-tables+=DSIG",
        "--name-IDs=*",
        "--output-file=" + dest,
    ]
    if font_number is not None:
        args.insert(1, "--font-number=%d" % font_number)
    subset.main(args)
    if family_rename:
        f = TTFont(dest)
        name = f["name"]
        for rec in name.names:
            if rec.nameID in (1, 3, 4, 6, 16):
                rec.string = family_rename.encode(rec.getEncoding()) if False else rec.string
        f.save(dest)
    return os.path.getsize(dest)


def main():
    os.makedirs(OUT, exist_ok=True)

    print("== SF Pro Text ==")
    for style in ("Regular", "Medium", "Semibold", "Bold"):
        src = os.path.join(SRC, "SF-Pro-Text-%s.otf" % style)
        dest = os.path.join(OUT, "SF-Pro-Text-%s.otf" % style)
        size = subset_face(src, None, LATIN, dest)
        print("  %-22s %8d B" % (os.path.basename(dest), size))

    print("== PingFang (scan TTC) ==")
    ttc = os.path.join(SRC, "PingFang-SC.ttc")
    if not os.path.exists(ttc):
        print("  skip: %s not found" % ttc)
        return 1
    coll = TTCollection(ttc, lazy=True)
    want = {}
    for idx, font in enumerate(coll.fonts):
        n = font["name"]
        fam = (n.getDebugName(1) or "")
        sub = (n.getDebugName(2) or "")
        full = (n.getDebugName(4) or "")
        if "PingFang SC" in fam or "PingFang SC" in full:
            print("  [%d] family=%s style=%s full=%s" % (idx, fam, sub, full))
            key = sub.lower()
            if key in ("regular", "medium", "semibold", "bold") and key not in want:
                want[key] = idx
    print("  picked: %s" % want)
    for style, idx in want.items():
        dest = os.path.join(OUT, "PingFangSC-%s.otf" % style.capitalize())
        size = subset_face(ttc, idx, LATIN + "," + CJK, dest)
        print("  %-22s %8d B" % (os.path.basename(dest), size))
    return 0


if __name__ == "__main__":
    sys.exit(main())
