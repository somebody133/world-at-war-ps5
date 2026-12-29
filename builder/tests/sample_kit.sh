#!/usr/bin/env bash
# A kit like World at War's whose game is make_sample.py's: sample_kit.sh KIT SAMPLE OUT RUNTIME_LIBRARY
set -euo pipefail
mkdir -p "$3"; cp -r "$1/." "$3/"; cp "$4" "$3/lib/sample.a"; cp "$2/SAMPLE.toml" "$3/config/"
{ echo "game Sample"; echo "short Sample"; echo "year 2026"; echo "edition Made-up disc"; echo "id 00000000"; echo "companies Nobody, Somebody"; echo "system xbox360"; [[ -z ${TEST:-} ]] || echo "test yes"; echo "files 5"; echo "bytes 5010"; echo "settings waw-settings.txt"; echo "image-setting MW2_DISC_IMAGE"
  for name in campaign multiplayer; do
    [[ $name == campaign ]] && executable=default.xex || executable=default_mp.xex
    echo "program $name"; echo "executable $executable"; echo "sha256 $(cat "$2/unpacked.sha256")"
    echo "config config/SAMPLE.toml"; echo "library lib/sample.a"; echo "place game/$executable"
    [[ $name == campaign ]] && echo "output eboot.bin" || { echo "output multiplayer.bin"; echo "define WAW_TITLE_MP=1"; }
  done; } >"$3/recipe.txt"
