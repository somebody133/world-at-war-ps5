#!/usr/bin/env python3
"""Link the builder and lay out the folder a player copies to the console.

    make_title.py --kit KIT --core BUILD --llvm LLVM_BUILD/lib --app APP --lld ld.lld --ps5link PS5LINK
                  --id PPSA99242 --name "World at War Builder" --icon WAW --out OUT

KIT is make_kit.py's, BUILD this project's PS5 build, LLVM_BUILD clang and lld built for the PS5, APP the folder with
sce_sys/ and sce_module/. The link is the kit's own (link.txt) with the builder where the game would be. OUT/ID gets
eboot.bin, sce_sys/, sce_module/ and builder/ (the kit). tools/check_release.py looks at the result.
"""
import argparse, hashlib, json, re, shutil, struct, subprocess, sys, zlib
from pathlib import Path

here = Path(__file__).resolve().parent.parent
ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
for name in ("--kit", "--core", "--llvm", "--app", "--lld", "--ps5link", "--out"): ap.add_argument(name, type=Path, required=True)
ap.add_argument("--id", required=True); ap.add_argument("--name", required=True); ap.add_argument("--icon", required=True, help="up to four letters or digits on the icon")
a = ap.parse_args()
kit, core, title, work = a.kit.resolve(), a.core.resolve(), a.out.resolve() / a.id, a.out.resolve() / "work"
if title.exists():
    if not (title / "builder/recipe.txt").is_file(): sys.exit(f"{title} is something else than a builder")
    shutil.rmtree(title)
work.mkdir(parents=True, exist_ok=True)

def run(*command): subprocess.run([str(c) for c in command], check=True)

# What vendor/clang_bench_stubs.c defines is taken from there and not from the kit's platform layer, and stays local.
own = re.findall(r"^ ?(?!static)\w[^(\n]*?\b(\w+)\(", re.sub(r"__attribute__\(\(.*?\)\)", "", (here / "vendor/clang_bench_stubs.c").read_text()), re.M)
(work / "stubs-local.map").write_text("{ local: " + " ".join(f"{name};" for name in own) + " };\n")
libraries = [core / name for name in ("libtitle.a", "libgaps.a")]
rest = sorted(p for p in core.rglob("lib*.a") if p not in libraries)
rest += sorted(p for p in a.llvm.resolve().glob("lib*.a") if p.name.startswith(("libclang", "libLLVM", "liblld")))
line = []
for argument in (kit / "link.txt").read_text().splitlines():
    if argument.startswith("--defsym=") and argument[9:].split("=")[0] in own: continue
    if argument == "{library}": line += libraries       # whole, as the game's runtime is
    elif argument == "{objects}": line += ["--start-group", *rest, "--end-group"]
    elif argument.endswith("/libffmpeg_xma.a"): continue
    elif argument == "--wrap=sceVideoOutOpen": continue   # the game's runtime has the function behind it, this title has not
    else: line.append(argument.replace("{kit}", str(kit)).replace("{out}", str(work / "title.elf")))
(work / "link.rsp").write_text("\n".join(f'"{x}"' for x in ["--gc-sections", "--version-script", work / "stubs-local.map", *line]) + "\n")
run(a.lld, f"@{work / 'link.rsp'}")

stubs = [x.replace("{kit}", str(kit)) for x in (kit / "stubs.txt").read_text().split()]
def names(path, defined):
    said = subprocess.run([a.lld.resolve().parent / "llvm-nm", "-D", "--defined-only" if defined else "--undefined-only", path],
                          capture_output=True, text=True, check=True).stdout.splitlines()
    # A weak name nothing defines is null, and is asked for before it is called.
    return {l.split()[-1].split("@")[0] for l in said if l.strip() and (defined or l.split()[-2] == "U")}
exported = set().union(*(names(s, True) for s in stubs if Path(s).name not in ("libkernel_sys.so", "libScePosixForWebKit.so")))
null = sorted(names(work / "title.elf", False) - exported)
if null: sys.exit("imports nothing exports: " + " ".join(null))

title.mkdir()
run(a.ps5link, "link", "--in", work / "title.elf", "--out", work / "eboot.elf", *(x for s in stubs for x in ("--stub", s)),
    "--module-sdk", "0x02000009", "--companion-sdk", "0x08050001", "--file-name", "eboot.elf")
run(a.ps5link, "self", work / "eboot.elf", title / "eboot.bin")
(title / "eboot.bin").chmod(0o777)

shutil.copytree(a.app / "sce_module", title / "sce_module")
(title / "sce_sys").mkdir()
param = json.loads((a.app / "sce_sys/param.json").read_text())
param.update(titleId=a.id, conceptId=a.id[4:], contentId=f"UP9000-{a.id}_00-PORTBUILDER00000")
param["attribute3"] = 0x80040           # high frame rates: without it the console refuses the game a 120 Hz output
param["localizedParameters"]["en-US"]["titleName"] = a.name
(title / "sce_sys/param.json").write_text(json.dumps(param, indent=2) + "\n")

# The icon, in letters of 5 by 7 dots.
glyphs = {   # a row a number, the left dot the highest of five bits
    "A": (14,17,17,31,17,17,17), "B": (30,17,17,30,17,17,30), "C": (14,17,16,16,16,17,14), "D": (30,17,17,17,17,17,30), "E": (31,16,16,30,16,16,31),
    "F": (31,16,16,30,16,16,16), "G": (14,17,16,23,17,17,15), "H": (17,17,17,31,17,17,17), "I": (14,4,4,4,4,4,14), "J": (7,2,2,2,2,18,12),
    "K": (17,18,20,24,20,18,17), "L": (16,16,16,16,16,16,31), "M": (17,27,21,21,17,17,17), "N": (17,17,25,21,19,17,17), "O": (14,17,17,17,17,17,14),
    "P": (30,17,17,30,16,16,16), "Q": (14,17,17,17,21,18,13), "R": (30,17,17,30,20,18,17), "S": (15,16,16,14,1,1,30), "T": (31,4,4,4,4,4,4),
    "U": (17,17,17,17,17,17,14), "V": (17,17,17,17,17,10,4), "W": (17,17,17,21,21,21,10), "X": (17,17,10,4,10,17,17), "Y": (17,17,17,10,4,4,4),
    "Z": (31,1,2,4,8,16,31), "0": (14,17,19,21,25,17,14), "1": (4,12,4,4,4,4,14), "2": (14,17,1,2,4,8,31), "3": (31,2,4,2,1,17,14),
    "4": (2,6,10,18,31,2,2), "5": (31,16,30,1,1,17,14), "6": (6,8,16,30,17,17,14), "7": (31,1,2,4,8,8,8), "8": (14,17,17,14,17,17,14),
    "9": (14,17,17,15,1,2,12), "_": (0,0,0,0,0,0,31),
}
side = 512
pixels = [[(10, 13, 18)] * side for _ in range(side)]
def write(text, top, dot, colour):
    left = (side - (len(text) * 6 - 1) * dot) // 2
    for i, c in enumerate(text):
        for y in range(7 * dot):
            for x in range(5 * dot):
                if glyphs[c][y // dot] >> (4 - x // dot) & 1: pixels[top + y][left + i * 6 * dot + x] = colour
write(a.icon.upper(), 110, 20, (235, 240, 245)); write("BUILDER", 310, 10, (250, 191, 51))
raw = b"".join(b"\0" + bytes(v for p in row for v in p) for row in pixels)
chunk = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
(title / "sce_sys/icon0.png").write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)) +
                                          chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
shutil.copytree(kit, title / "builder", ignore=lambda folder, names: ["licenses"] if Path(folder) == kit else [])
(title / "builder/builder.id").write_text(hashlib.sha256((title / "eboot.bin").read_bytes()).hexdigest() + "\n")     # core/build.cpp, KeepBuilder
shutil.copytree(kit / "licenses", title / "licenses")
shutil.copytree(here / "licenses", title / "licenses", dirs_exist_ok=True)      # README.txt is the builder's own
files = [f for f in title.rglob("*") if f.is_file()]
print(f"{title}: {len(files)} files, {sum(f.stat().st_size for f in files) / 2**20:.0f} MB, of them eboot.bin {(title / 'eboot.bin').stat().st_size / 2**20:.0f} MB")
