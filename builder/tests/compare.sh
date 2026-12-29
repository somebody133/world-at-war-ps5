#!/usr/bin/env bash
# The builder's translation against the PC tools', on a made-up executable (make_sample.py): the same files, byte for byte.
#   compare.sh GENERATE_ONLY REFERENCE_XENONRECOMP_BUILD WAW_RECOMP [functions]
# REFERENCE: XenonRecomp with waw-recomp's patch alone, built. WAW_RECOMP: its checkout. XEX_RETAIL_KEY as xexdump.py wants it.
set -euo pipefail
only=$(realpath "$1") reference=$(realpath "$2") waw=$(realpath "$3") here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
python3 "$here/make_sample.py" "$work/sample" --functions "${4:-900}" 2>/dev/null
mkdir -p "$work"/pc/{tools,config,waw/tu0,ppc_waw} "$work/ours"
cp "$waw"/tools/{title,xexdump,intext_switch_tables,genshared}.py "$work/pc/tools/"
cp "$work/sample/SAMPLE.toml" "$work/pc/config/WAW.toml"
cp "$work/sample/default.xex" "$work/pc/waw/tu0/"
context=$reference/../XenonUtils/ppc_context.h
export MW2_TITLE=waw MW2_VERSION=tu0
(cd "$work/pc"
 python3 tools/xexdump.py waw/tu0/default.xex waw/tu0/default.pe >/dev/null 2>&1
 "$reference/XenonAnalyse/XenonAnalyse" waw/tu0/default.xex config/waw_switch_tables.toml
 python3 tools/intext_switch_tables.py | sed -n 1p
 (cd config && "$reference/XenonRecomp/XenonRecomp" WAW.toml "$context") >recompile.txt
 grep -c "Unrecognized\|outside function" recompile.txt || true
 python3 tools/genshared.py
 cp config/waw_switch_tables.toml ppc_waw/switch_tables.toml; mv ppc_waw/kernel_imports.txt .)
(cd "$work/pc/tools" && python3 -c "import re; s = open('genshared.py').read(); exec(s[s.index('HEADER = '):s.index('with open')]); open('$work/opening.txt', 'w').write(HEADER)")
time "$only" "$work/sample/sample.iso" "$work/sample/SAMPLE.toml" "$context" "$work/opening.txt" "$work/ours"
diff -rq "$work/pc/ppc_waw" "$work/ours" && echo "identical: $(ls "$work/ours" | wc -l) files, $(du -sh "$work/ours" | cut -f1)"
