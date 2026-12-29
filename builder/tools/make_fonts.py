#!/usr/bin/env python3
"""title/fonts.h: the letters the builder draws with, out of DejaVu Sans and its bold.
   make_fonts.py FOLDER_WITH_THE_TTF OUT      (needs fonttools)"""
import io
import sys
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont

folder, out = map(Path, sys.argv[1:])
text = "// Made by tools/make_fonts.py out of DejaVu Sans (licenses/DejaVu.txt). ASCII only.\n#pragma once\n"
for name, file in (("kRegular", "DejaVuSans.ttf"), ("kBold", "DejaVuSans-Bold.ttf")):
    font = TTFont(folder / file)
    options = subset.Options(hinting=False, layout_features=["kern"], notdef_outline=True)
    cut = subset.Subsetter(options)
    cut.populate(unicodes=range(0x20, 0x7F))
    cut.subset(font)
    data = io.BytesIO()
    font.save(data)
    data = data.getvalue()
    rows = (",".join(map(str, data[i:i + 40])) for i in range(0, len(data), 40))
    text += f"inline constexpr unsigned char {name}[] = {{\n" + ",\n".join(rows) + "\n};\n"
out.write_text(text)
