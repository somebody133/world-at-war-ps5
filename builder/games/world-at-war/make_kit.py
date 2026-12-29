#!/usr/bin/env python3
"""Make the kit the World at War builder carries: everything of World at War's PS5 build that is the same for every player.

    make_kit.py --pc-kit PS5Kit --clang LLVM_21_1_8/bin/clang --waw WAW_RECOMP --out KIT

PS5Kit is the kit of the build on a PC (tools/ps5_build_game.py). This lays its files out for the console: the compile
and the link as an argument a line ({kit}: the kit's folder there), the headers those name, and recipe.txt. Nothing of
the game is in either; tools/check_release.py looks at the result.
"""
import argparse, os, re, shlex, shutil, subprocess, sys, tempfile
from pathlib import Path

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
for name in ("--pc-kit", "--clang", "--waw", "--out"): ap.add_argument(name, type=Path, required=True)
ap.add_argument("--test", action="store_true", help="a copy for testing: the game's debug menu offers to build again")
a = ap.parse_args()
pc, out, clang = a.pc_kit.resolve(), a.out.resolve(), a.clang.resolve()
if out.exists():
    if any(out.iterdir()) and not (out / "recipe.txt").is_file(): sys.exit(f"{out} is something else than a kit")
    shutil.rmtree(out)
(out / "include").mkdir(parents=True)

# the compiler's inputs
simde = pc / "src/XenonRecomp/thirdparty/simde"
shutil.copytree(pc / "include/target", out / "include/sdk")
shutil.copytree(simde, out / "include/simde")
resource = Path(subprocess.run([clang, "-print-resource-dir"], capture_output=True, text=True, check=True).stdout.strip())
shutil.copytree(resource / "include", out / "include/clang")
shutil.copy2(pc / "src/runtime/mmio_hook.h", out / "include/mmio_hook.h")
shutil.copy2(pc / "src/XenonRecomp/XenonUtils/ppc_context.h", out / "include/ppc_context.h")
source = (pc / "src/tools/genshared.py").read_text()
space = {}
exec(source[source.index("HEADER = "):source.index("with open")], space)
(out / "include/shared_header.txt").write_text(space["HEADER"])
shutil.copytree(pc / "src/config", out / "config", ignore=shutil.ignore_patterns("*switch_tables.toml"))
shutil.copytree(pc / "lib", out / "lib")
shutil.copytree(pc / "licenses", out / "licenses")

# cc1.txt: what clang's driver makes of build_game.py's flags
build = (pc / "build_game.py").read_text()
def flag_list(name="flags"):
    text = re.search(r"    flags = (\[.*?\])\n", build, re.S).group(1)
    scope = dict(os=os, include="/K/include/sdk", SRC="/K/src", tree="/mem/gen", simde="/K/include/simde", p=type("P", (), {"defines": []}))
    return eval(text, scope)
flags = [f.replace("/K/src/runtime/mmio_hook.h", "/K/include/mmio_hook.h") for f in flag_list()]
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp) / "K"; root.symlink_to(out)
    flags = [f.replace("/K/", f"{root}/").replace("/mem/gen", f"{tmp}/gen") for f in flags]
    unit = Path(tmp) / "gen/unit.cpp"; unit.parent.mkdir(); unit.write_text("int x;\n")
    said = subprocess.run([clang, *flags, "-isystem", f"{root}/include/clang",
                           "-c", unit, "-o", f"{unit}.o", "-###"], capture_output=True, text=True, check=True, cwd=tmp).stderr
    line = shlex.split(next(l for l in said.splitlines() if '"-cc1"' in l))[2:]
    args, skip = [], False
    for i, arg in enumerate(line):
        if skip: skip = False; continue
        if arg in ("-fdebug-compilation-dir", "-fcoverage-compilation-dir", "-resource-dir", "-internal-isystem",
                   "-internal-externc-isystem"): skip = True; continue      # every folder is named above
        if arg.startswith(("-fdebug-compilation-dir=", "-fcoverage-compilation-dir=")): continue
        if line[i - 1] == "-main-file-name": arg = "{name}"
        args.append(arg.replace(f"{unit}.o", "{obj}").replace(str(unit), "{src}").replace(str(root), "{kit}").replace(f"{tmp}/gen", "/mem/gen"))
if any(tmp in x or x.startswith("/") and x != "/mem/gen" for x in args): sys.exit("cc1's arguments still name this PC: " + " ".join(x for x in args if tmp in x or x.startswith("/")))
at = args.index("-D")
args[at:at] = ["{defines}"]
(out / "cc1.txt").write_text("\n".join(args) + "\n")

# link.txt: lib/link.rsp, the runtime's library and the output being the program's
tokens = shlex.split((pc / "lib/link.rsp").read_text())
link = []
for token in tokens:
    if token == "@out/objects.rsp": link.append("{objects}")
    elif token == "out/title.elf": link.append("{out}")
    elif token == "lib/libwaw.a": link.append("{library}")
    elif re.match(r"lib(/|$)", token): link.append("{kit}/" + token)
    else: link.append(token)
(out / "link.txt").write_text("\n".join(link) + "\n")
stubs = ["lib/libSceAgc.so", "lib/libSceAgcDriver.so"] + sorted(f"lib/stubs/{f.name}" for f in (pc / "lib/stubs").glob("*.so"))
(out / "stubs.txt").write_text("".join("{kit}/" + s + "\n" for s in stubs))
(out / "lib/link.rsp").unlink()

# recipe.txt, from the PC build's own table and checks
space = {"__name__": "kit", "__file__": str(pc / "build_game.py")}
exec(compile(build, "build_game.py", "exec"), space)
# Of each program unpacked and decrypted (Xbox360's fingerprint), so that it is the same for every decrypted copy of the disc.
UNPACKED = {"default.xex": "d10555cf3069d17ffebc31aba77fa3de5dd25f0079e7432837c333d34845b482",
            "default_mp.xex": "e345ae09b5b4d611641fed0c60c64098918a9e7732d30288a1f44a409d4370fd"}
lines = ["# Which game this kit builds, and how. Read by core/recipe.cpp.", "game Call of Duty: World at War",
         "short World at War", "year 2008", "edition USA / Europe disc", "id 17723718", "companies Activision, Treyarch",
         "takes about 3 minutes", *(["test yes"] if a.test else []), "system xbox360", "files 16730", "bytes 6782021656", "settings waw-settings.txt", "image-setting MW2_DISC_IMAGE"]
for p in space["PROGRAMS"]:
    lines += ["", f"program {p.name}", f"executable {p.xex}", f"sha256 {UNPACKED[p.xex]}", f"config config/{p.config}",
              f"library {p.library}", f"output {p.file}", f"place game/{p.xex}", f"tables {p.count}", f"code {(pc / p.hashes).read_text().strip()}"]
    lines += [f"define {d.removeprefix('-D')}" for d in p.defines]
(out / "recipe.txt").write_text("\n".join(lines) + "\n")
print(f"{out}: {sum(f.stat().st_size for f in out.rglob('*') if f.is_file()) / 2**20:.0f} MB in {sum(1 for f in out.rglob('*') if f.is_file())} files")
