#!/usr/bin/env python3
"""Compile and link World at War for a PS5 from code already recompiled from the owner's own copy.

    python build_game.py --llvm <folder with bin/> [--jobs 6] [--program campaign|multiplayer] [--from link]

The builder on the console does all of this by itself and takes the flags and the list of programs from here
(its make_kit.py). This script is the same two steps on a computer, to check a kit. It runs in the kit's folder
(docs/build.md) and wants the recompiler's C++ in src/ppc_waw and src/ppc_waw_mp, made with src/config/*.toml and
src/tools/genshared.py. It reads no disc, decrypts nothing and signs nothing. src/ppc_waw*, obj* and out hold code made
from the game: they are for their owner's console only.
"""
import argparse, concurrent.futures, glob, hashlib, os, subprocess, sys, time

ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(ROOT, "src")
EXE = ".exe" if os.name == "nt" else ""
STEPS = ("compile", "link")


class Program:
    def __init__(self, name, title, xex, tree, config, tables, count, objects, library, elf, file, hashes, defines):
        self.name, self.title, self.xex, self.tree, self.config = name, title, xex, tree, config
        self.tables, self.count, self.objects, self.library = tables, count, objects, library
        self.elf, self.file, self.hashes, self.defines = elf, file, hashes, defines


PROGRAMS = (
    Program("campaign", "waw", "default.xex", "ppc_waw", "WAW.toml", "waw_switch_tables.toml", 265, "obj",
            "lib/libwaw.a", "title.elf", "eboot.bin", "generated_code.sha256", []),
    Program("multiplayer", "wawmp", "default_mp.xex", "ppc_waw_mp", "WAWMP.toml", "wawmp_switch_tables.toml", 244, "obj_mp",
            "lib/libwawmp.a", "multiplayer.elf", "multiplayer.bin", "generated_code_mp.sha256", ["-DWAW_TITLE_MP=1"]),
)


def say(text):
    print(time.strftime("%H:%M:%S ") + text, flush=True)


def run(command, cwd, log, title="waw"):
    os.makedirs(os.path.join(ROOT, "logs"), exist_ok=True)
    path = os.path.join(ROOT, "logs", log)
    environment = dict(os.environ, MW2_TITLE=title, MW2_VERSION="tu0")
    with open(path, "w") as out:
        code = subprocess.run(command, cwd=cwd, stdout=out, stderr=subprocess.STDOUT, env=environment).returncode
    if code != 0:
        sys.exit(f"{os.path.basename(command[0])} failed ({code}); see {path}")
    return open(path, errors="replace").read()


def tree_hash(tree):
    """Which code the recompiler made: a SHA-256 over those of its files."""
    names = [os.path.basename(f) for f in glob.glob(os.path.join(tree, "ppc_recomp.*.cpp"))]
    names += ["ppc_func_mapping.cpp", "ppc_config.h", "ppc_context.h", "ppc_recomp_shared.h"]
    lines = ""
    for name in sorted(names):
        text = open(os.path.join(tree, name), "rb").read().replace(b"\r", b"")
        lines += f"{hashlib.sha256(text).hexdigest()}  {name}\n"
    return hashlib.sha256(lines.encode()).hexdigest()


def check(p):
    made, expected = tree_hash(os.path.join(SRC, p.tree)), open(os.path.join(ROOT, p.hashes)).read().strip()
    if made != expected:
        sys.exit(f"the code in src/{p.tree} is not the code this port was tested with: {made}, expected {expected}")
    say("the recompiled code is the tested code, file for file")


def compile_all(p, llvm, jobs):
    tree, objects = os.path.join(SRC, p.tree), os.path.join(ROOT, p.objects)
    os.makedirs(objects, exist_ok=True)
    simde = os.path.join(SRC, "XenonRecomp", "thirdparty", "simde")
    include = os.path.join(ROOT, "include", "target")
    flags = ["--driver-mode=g++", "-target", "x86_64-sie-ps5", "-fvisibility-nodllstorageclass=default",
             "-nostdinc++", "-isystem", os.path.join(include, "c++", "v1"), "-isystem", include,
             "-fno-stack-protector", "-fno-plt", "-femulated-tls", "-fdenormal-fp-math=ieee",
             "-O3", "-DNDEBUG", "-std=gnu++20", "-fPIC", "-march=znver2", "-fno-omit-frame-pointer", "-w", "-fwrapv",
             "-DMW3_TITLE=1", "-DWAW_TITLE=1", "-DMW2_PS5=1", "-DMW2_TRACE_INDIRECT=1", *p.defines,
             "-include", os.path.join(SRC, "runtime", "mmio_hook.h"),
             "-I" + tree, "-I" + simde, "-I" + os.path.join(simde, "simde")]
    sources = glob.glob(os.path.join(tree, "ppc_recomp.*.cpp")) + [os.path.join(tree, "ppc_func_mapping.cpp")]
    sources.sort(key=os.path.getsize, reverse=True)     # the long ones first
    clang = os.path.join(llvm, "bin", "clang" + EXE)

    def one(source):
        target = os.path.join(objects, os.path.basename(source) + ".o")
        if os.path.exists(target) and os.path.getmtime(target) >= os.path.getmtime(source):
            return source, 0, ""
        done = subprocess.run([clang, *flags, "-c", source, "-o", target + ".part"], capture_output=True, text=True)
        if done.returncode == 0:
            os.replace(target + ".part", target)
        return source, done.returncode, done.stderr

    say(f"compiling {len(sources)} files, {jobs} at a time")
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for count, (source, code, errors) in enumerate(pool.map(one, sources), 1):
            if code != 0:
                pool.shutdown(cancel_futures=True)
                sys.exit(f"{os.path.basename(source)} failed:\n{errors[:3000]}")
            if count % 10 == 0 or count == len(sources):
                say(f"{count} of {len(sources)}")


def link(p, llvm):
    os.makedirs(os.path.join(ROOT, "out"), exist_ok=True)
    objects = sorted(glob.glob(os.path.join(ROOT, p.objects, "*.o")))
    with open(os.path.join(ROOT, "out", "objects.rsp"), "w") as out:
        out.writelines(p.objects + "/" + os.path.basename(o) + "\n" for o in objects)
    # lib/link.rsp is the campaign's: the runtime's library and the output are
    # all that differ.
    with open(os.path.join(ROOT, "lib", "link.rsp")) as recipe, open(os.path.join(ROOT, "out", "link.rsp"), "w") as out:
        out.write(recipe.read().replace("lib/libwaw.a", p.library).replace("out/title.elf", "out/" + p.elf))
    run([os.path.join(llvm, "bin", "ld.lld" + EXE), "@out/link.rsp"], ROOT, f"{p.title}-link.txt")
    # An import that no module a title loads exports is null when it runs.
    nm = os.path.join(llvm, "bin", "llvm-nm" + EXE)
    ask = lambda *a: subprocess.run([nm, "-D", *a], capture_output=True, text=True, cwd=ROOT).stdout.splitlines()
    wanted = {l.split()[-1].split("@")[0] for l in ask("--undefined-only", "out/" + p.elf) if l.split()[0] == "U"}
    given = set()
    for library in glob.glob(os.path.join(ROOT, "lib", "stubs", "*.so")) + glob.glob(os.path.join(ROOT, "lib", "*.so")):
        if os.path.basename(library) not in ("libkernel_sys.so", "libScePosixForWebKit.so"):
            given |= {l.split()[-1].split("@")[0] for l in ask("--defined-only", library) if l.strip()}
    if not wanted or wanted - given:
        sys.exit("imports nothing exports: " + (" ".join(sorted(wanted - given)) or "none were read"))
    say(f"linked, {len(wanted)} imports, none of them null")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--llvm", required=True)
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--from", dest="first", choices=STEPS, default="compile")
    parser.add_argument("--to", dest="last", choices=STEPS, default="link")
    parser.add_argument("--program", choices=[p.name for p in PROGRAMS])
    options = parser.parse_args()
    programs = [p for p in PROGRAMS if options.program in (None, p.name)]
    options.llvm = os.path.abspath(options.llvm)
    steps = STEPS[STEPS.index(options.first):STEPS.index(options.last) + 1]
    for p in programs:
        for step in steps:
            say(f"{p.name}: {step}")
            if step == "compile":
                check(p)
                compile_all(p, options.llvm, options.jobs)
            else:
                link(p, options.llvm)


if __name__ == "__main__":
    main()
