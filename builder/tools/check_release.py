#!/usr/bin/env python3
"""Look for anything of a game in a folder that is to be released, and for a copy made for testing. Exit status 1 when there is something.

    check_release.py FOLDER [--nm llvm-nm] [--game FILE ...]

Every file is looked at: executables and discs of the Xbox 360 by what they start with, code the recompiler made by its
macros and names, libraries by their symbols, the Xbox 360's key by its checksum, and kinds of file a builder has no use for. With --game (the owner's own
default.xex, decrypted image or a data file, on the machine that has it) pieces of those files are looked for as well.
"""
import argparse, hashlib, random, re, subprocess, sys
from pathlib import Path

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("folder", type=Path); ap.add_argument("--nm", default="llvm-nm"); ap.add_argument("--game", type=Path, nargs="*", default=[])
a = ap.parse_args()
KNOWN = {"", ".id", ".a", ".o", ".so", ".h", ".hpp", ".inc", ".td", ".map", ".ld", ".txt", ".toml", ".json", ".png", ".bin", ".prx", ".md", ".patch", ".modulemap", ".def", ".cppm"}
MAGIC = {b"XEX2": "an Xbox 360 executable", b"XEX1": "an Xbox 360 executable", b"IWff": "a game archive", b"PK\3\4": "a zip archive",
         b"MZ": "a Windows or Xbox executable", b"RIFF": "a sound or video"}
KEY = "a0bd3f5f56adf2b0238a2702c0c0cd8548fb34b3dc19345943dc011010723fe4"
problems = []

pieces = []
rng = random.Random(1)
for path in a.game:
    data = path.read_bytes()
    want = [data[at:at + 48] for at in rng.sample(range(0, max(len(data) - 48, 1)), min(3000, max(len(data) - 48, 1)))]
    pieces += [p for p in want if len(set(p)) > 24][:600]       # zeros and tables are everywhere

files = sorted(f for f in a.folder.rglob("*") if f.is_file())
if not files: sys.exit(f"{a.folder}: nothing there to look at")
for path in files:
    name, data = path.relative_to(a.folder), path.read_bytes()
    say = lambda what: problems.append(f"{name}: {what}")
    if path.is_symlink(): say("a link out of the folder")
    if not {"include", "licenses"} & set(name.parts) and path.suffix.lower() not in KNOWN: say(f"a kind of file a builder has no use for ({path.suffix})")
    for magic, what in MAGIC.items():
        if data.startswith(magic): say(f"starts as {what}")
    # The console's key: found by its first two bytes and its checksum, so that this file does not hold it.
    if any(hashlib.sha256(data[m.start():m.start() + 16]).hexdigest() == KEY for m in re.finditer(rb"(?=\x20\xB1)", data)): say("holds the Xbox 360's key")
    if path.name == "recipe.txt" and re.search(rb"^test\s", data, re.M): say("a copy for testing: make the kit without --test")
    if data[0x10000:0x10014] == b"MICROSOFT*XBOX*MEDIA": say("an Xbox 360 disc image")
    if re.match(r"ppc_(recomp|func_mapping|config)|switch_tables|.*-settings\.txt$|builder-log|.*\.xex$|.*\.(iso|ff|iwd|xma)$", path.name, re.I): say("named as the game's or its translation")
    if path.suffix in (".h", ".cpp", ".txt", ".inc", ".toml") and re.search(rb"PPC_FUNC_IMPL\(__imp__sub_[0-9A-F]{8}\)|^\s*PPC_FUNC\(sub_[0-9A-F]{8}\)\s*\{", data, re.M): say("translated game code")
    if path.suffix in (".a", ".o", ".so") and data[:4] in (b"!<ar", b"\x7fELF"):
        said = subprocess.run([a.nm, "--defined-only", path], capture_output=True, text=True).stdout
        for line in said.splitlines():
            part = line.split()
            # What the port replaces is defined as sub_X; the game's own version of it is __imp__sub_X.
            if len(part) == 3 and re.fullmatch(r"__imp__sub_[0-9A-F]{8}", part[2]): say(f"has the game's function {part[2]}"); break
            if len(part) == 3 and part[2] == "PPCFuncMappings": say("has the game's function table"); break
    for piece in pieces:
        if piece in data: say(f"has {len(piece)} bytes of the game's: {piece[:16].hex()}..."); break
print(f"{len(files)} files, {sum(f.stat().st_size for f in files) / 2**20:.0f} MB looked at" + (f", for {len(pieces)} pieces of {len(a.game)} files too" if a.game else ""))
print("\n".join(problems) if problems else "nothing of a game in it")
sys.exit(1 if problems else 0)
