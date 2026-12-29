#!/usr/bin/env python3
"""Make an Xbox 360 executable and disc image of our own to test the builder with: no game is involved.

    make_sample.py OUT [--functions N] [--base-toml FILE]

OUT gets sample.iso (an XDVDFS image holding default.xex and default_mp.xex), default.xex and SAMPLE.toml (its recompiler
configuration). The code is made up: arithmetic, loads and stores, floating point, calls, imports, and a switch of
each form the analyser and tools/intext_switch_tables.py look for. It is wrapped as a retail disc's executable is
(basic compression; decrypted, as the builder wants it; encrypted, which it refuses, when XEX_RETAIL_KEY holds the key)."""
import hashlib
import argparse, os, random, struct, subprocess, tempfile

BASE = 0x82000000
ap = argparse.ArgumentParser()
ap.add_argument("out"); ap.add_argument("--functions", type=int, default=900)
a = ap.parse_args()
os.makedirs(a.out, exist_ok=True)
rng = random.Random(1)
RDATA, PDATA, TEXT = 0x1000, 0x10000, 0x20000       # section addresses in the image
asm, sizes = [], []
def fn(name, body, pdata=True): asm.append((name, body, pdata))

# the C runtime's register helpers, as the compiler lays them out
fn("savegpr", [f"std {r},{-(32 - r) * 8 - 8}(1)" for r in range(14, 32)] + ["stw 12,-8(1)", "blr"], False)
fn("restgpr", [f"ld {r},{-(32 - r) * 8 - 8}(1)" for r in range(14, 32)] + ["lwz 12,-8(1)", "mtlr 12", "blr"], False)
fn("savefpr", [f"stfd {r},{-(32 - r) * 8}(12)" for r in range(14, 32)] + ["blr"], False)
fn("restfpr", [f"lfd {r},{-(32 - r) * 8}(12)" for r in range(14, 32)] + ["blr"], False)
def vmx(op, first, last): return [x for r in range(first, last) for x in (f"li 11,{-(last - r) * 16}", f"{op} {r % 32},11,12")] + ["blr"]
fn("savevmx", vmx("stvx", 14, 32), False); fn("restvmx", vmx("lvx", 14, 32), False)
fn("savevmx64", vmx("stvx", 64, 128), False); fn("restvmx64", vmx("lvx", 64, 128), False)
fn("import0", [".long 0x01000003", ".long 0x02000003", "mtctr 11", "bctr"], False)      # a thunk: DbgPrint
PLAIN = ["add {d},{x},{y}", "subf {d},{x},{y}", "mullw {d},{x},{y}", "and {d},{x},{y}", "or {d},{x},{y}", "xor {d},{x},{y}",
         "slw {d},{x},{y}", "srawi {d},{x},7", "addi {d},{x},{i}", "ori {d},{x},{u}", "rlwinm {d},{x},{s},3,28",
         "lwz {d},{o}(1)", "stw {x},{o}(1)", "lbz {d},{o}(1)", "sth {x},{o}(1)", "ld {d},{o}(1)", "divwu {d},{x},{y}",
         "addic {d},{x},{i}", "adde {d},{x},{y}", "cntlzw {d},{x}", "extsh {d},{x}", "mulhwu {d},{x},{y}"]
FLOAT = ["fadd {d},{x},{y}", "fmuls {d},{x},{y}", "fmadd {d},{x},{y},{z}", "fneg {d},{x}", "lfs {d},{o}(1)", "stfd {x},{o}(1)", "fctiwz {d},{x}"]
tables, rdata = {}, []
def straight(n):
    out = []
    for _ in range(n):
        r = lambda: rng.choice([3, 4, 5, 6, 7, 8, 9, 10, 11, 14, 20, 30, 31])
        out.append(rng.choice(FLOAT if rng.random() < .25 else PLAIN).format(d=r(), x=r(), y=r(), z=r(), i=rng.randint(-3000, 3000),
                   u=rng.randint(0, 65535), s=rng.randint(1, 30), o=rng.randint(4, 60) * 8))
    return out
for i in range(a.functions):
    body = ["mflr 12", "bl savegpr", "stwu 1,-1024(1)"] + straight(rng.randint(3, 60))
    body += ["cmpwi 6,3,%d" % rng.randint(-9, 9), f"beq 6,.Lz{i}"] + straight(4) + [f".Lz{i}:"]
    if i: body.append(f"bl f{rng.randrange(i)}")
    if i % 50 == 0: body.append("bl import0")
    kind, n = i % 40, rng.randint(3, 12)
    cases = [f".Lc{i}_{c}" for c in range(n)]
    tail = [x for c in cases for x in (c + ":", *straight(2), f"b .Le{i}")] + [f".Le{i}:"]
    if kind == 1:       # guarded, a table of words in .rdata
        body += [f"cmplwi 6,3,{n - 1}", f"bgt 6,.Le{i}", f"lis 12,T{i}@ha", f"addi 12,12,T{i}@l", "rlwinm 0,3,2,0,29", "lwzx 0,12,0", "mtctr 0", "bctr"] + tail
        rdata.append((f"T{i}", [f".long {c}" for c in cases]))
    elif kind == 2:     # guarded, halfword distances
        body += [f"cmplwi 6,3,{n - 1}", f"bgt 6,.Le{i}", f"lis 12,T{i}@ha", f"addi 12,12,T{i}@l", "rlwinm 0,3,1,0,30", "lhzx 0,12,0",
                 f"lis 12,{cases[0]}@ha", f"addi 12,12,{cases[0]}@l", "nop", "add 12,12,0", "mtctr 12", "bctr"] + tail
        rdata.append((f"T{i}", [f".short {c}-{cases[0]}" for c in cases]))
    elif kind == 3:     # in the text, its address formed far away: intext_switch_tables.py's first search
        body += [f"lis 12,.Lt{i}@ha", f"addi 12,12,.Lt{i}@l"] + straight(20) + ["rlwinm 0,4,2,0,29", "lwzx 0,12,0", "mtctr 0", "bctr", f".Lt{i}:"] + [f".long {c}" for c in cases] + tail
    elif kind == 4:     # no guard: its second search
        body += [f"lis 12,T{i}@ha", "rlwinm 0,5,1,0,30", f"addi 12,12,T{i}@l", "lhzx 0,12,0", f"lis 12,{cases[0]}@ha", f"addi 12,12,{cases[0]}@l",
                 "nop", "add 12,12,0", "mtctr 12", "bctr"] + tail
        rdata.append((f"T{i}", [f".short {c}-{cases[0]}" for c in cases] + [".short 0x7fff", ".balign 4"]))
    body += ["addi 1,1,1024", "b restgpr"]
    fn(f"f{i}", body)
with tempfile.TemporaryDirectory() as tmp:
    s = [".section .rdata,\"a\"", ".balign 4"]
    for name, lines in rdata: s += [".balign 4", name + ":"] + lines
    s.append(".text")
    for name, body, _ in asm: s += [f"{name}:"] + body + [f"{name}_end:"]
    s += [".section .pd,\"a\""]
    for name, _, pdata in asm:
        if pdata: s += [f".long {name}", f".long {name}_end-{name}"]
    s += [".section .names,\"a\""] + [f".long {n}" for n in ("savegpr", "restgpr", "savefpr", "restfpr", "savevmx", "restvmx", "savevmx64", "restvmx64", "import0", "f0")]
    src, obj, elf, ld = (os.path.join(tmp, n) for n in ("s.s", "s.o", "s.elf", "s.ld"))
    open(src, "w").write("\n".join(s) + "\n")
    open(ld, "w").write(f"SECTIONS {{ .rdata {BASE + RDATA:#x} : {{ *(.rdata) }} .text {BASE + TEXT:#x} : {{ *(.text) }} .pd 0x90000000 : {{ *(.pd) }} .names 0x91000000 : {{ *(.names) }} }}")
    subprocess.run(["llvm-mc", "-triple=powerpc-unknown-elf", "-mcpu=pwr4", "-mattr=+altivec", "-filetype=obj", src, "-o", obj], check=True)
    subprocess.run(["ld.lld", "-m", "elf32ppc", "-T", ld, "--no-check-sections", obj, "-o", elf], check=True)
    def section(name):
        out = os.path.join(tmp, "x"); subprocess.run(["llvm-objcopy", "-O", "binary", f"--only-section={name}", elf, out], check=True)
        return open(out, "rb").read()
    text, ro, pd, names = section(".text"), section(".rdata"), section(".pd"), section(".names")
symbol = dict(zip(("savegpr", "restgpr", "savefpr", "restfpr", "savevmx", "restvmx", "savevmx64", "restvmx64", "import0", "f0"), struct.unpack(">10I", names)))
pdata = b"".join(struct.pack(">II", x, (y // 4) << 8 | 0x40000003) for x, y in struct.iter_unpack(">II", pd)) + bytes(8)
assert RDATA + len(ro) <= PDATA and PDATA + len(pdata) <= TEXT
size = (TEXT + len(text) + 0xFFFF) & ~0xFFFF
image = bytearray(size)
image[0:2] = b"MZ"; struct.pack_into("<I", image, 0x3C, 0x80)
image[0x80:0x84] = b"PE\0\0"
struct.pack_into("<HHIIIHH", image, 0x84, 0x1F2, 3, 0, 0, 0, 224, 0x102)
struct.pack_into("<H", image, 0x98, 0x10B); struct.pack_into("<I", image, 0x98 + 28, BASE); struct.pack_into("<I", image, 0x98 + 16, symbol["f0"] - BASE)
for i, (name, at, data, flags) in enumerate(((b".rdata", RDATA, ro, 0x40000040), (b".pdata", PDATA, pdata, 0x40000040), (b".text", TEXT, text, 0x60000020))):
    struct.pack_into("<8sIIIIIIHHI", image, 0x98 + 224 + i * 40, name, len(data), at, len(data), at, 0, 0, 0, 0, flags)
    image[at:at + len(data)] = data
# basic compression: the last zeros of the image are a zero run
data_size = (TEXT + len(text) + 15) & ~15
payload = bytes(image[:data_size]); blocks = [(data_size // 32 * 16, 0), (data_size - data_size // 32 * 16, size - data_size)]
key = os.environ.get("XEX_RETAIL_KEY")
session = bytes(range(16)); wrapped = bytes(16)
def aes(op, k, data): return subprocess.run(["openssl", "enc", "-aes-128-cbc", op, "-K", k, "-iv", "00" * 16, "-nopad"], input=data, capture_output=True, check=True).stdout
if key: wrapped, payload = aes("-e", key, session), aes("-e", session.hex(), payload)
security, fmt = 0x100, 0x400
strings = b"xboxkrnl.exe\0\0\0\0"
library = struct.pack(">I20sIIIHH", 40 + 4, bytes(20), 0, 0, 0, 0, 1) + struct.pack(">I", symbol["import0"])
imports = struct.pack(">III", 12 + len(strings) + len(library), len(strings), 1) + strings + library
header = bytearray(0x1000)
options = [(0x3FF, fmt), (0x10100, symbol["f0"]), (0x10201, BASE), (0x103FF, 0x500)]
struct.pack_into(">4sIIIII", header, 0, b"XEX2", 1, len(header), 0, security, len(options))
for i, (k, v) in enumerate(options): struct.pack_into(">II", header, 24 + 8 * i, k, v)
struct.pack_into(">II", header, security, 0x184, size); struct.pack_into(">I", header, security + 0x110, BASE)
header[security + 336:security + 352] = wrapped
struct.pack_into(">IHH", header, fmt, 8 + 8 * len(blocks), 1 if key else 0, 1)
for i, b in enumerate(blocks): struct.pack_into(">II", header, fmt + 8 + 8 * i, *b)
header[0x500:0x500 + len(imports)] = imports
xex = bytes(header) + payload
open(os.path.join(a.out, "default.xex"), "wb").write(xex)
open(os.path.join(a.out, "unpacked.sha256"), "w").write(hashlib.sha256(image[:data_size] + bytes(size - data_size)).hexdigest())
with open(os.path.join(a.out, "SAMPLE.toml"), "w") as o:
    o.write('[main]\nfile_path = "../waw/tu0/default.xex"\nout_directory_path = "../ppc_waw"\nswitch_table_file_path = "waw_switch_tables.toml"\n')
    o.write("skip_lr = false\nskip_msr = false\n" + "".join(f"{k}_as_local = true\n" for k in ("ctr", "xer", "reserved", "cr", "non_argument", "non_volatile")))
    for k, n in (("savegprlr_14", "savegpr"), ("restgprlr_14", "restgpr"), ("savefpr_14", "savefpr"), ("restfpr_14", "restfpr"), ("savevmx_14", "savevmx"),
                 ("restvmx_14", "restvmx"), ("savevmx_64", "savevmx64"), ("restvmx_64", "restvmx64")): o.write(f"{k}_address = {symbol[n]:#X}\n".replace("0X", "0x"))
# the disc: the game partition at the place an XGD2 dump has it, sparse
part, sector = 0xFD90000, 2048
def entry(name, at, n, right=0): return struct.pack("<HHIIBB", 0, right, at, n, 0x80, len(name)) + name
# Both programs of the disc are the one executable. Each node's right child is the next.
root = b""
for name, at, size in ((b"AvatarAwards.bin", 300, 5), (b"default.xex", 400, len(xex)), (b"default_mp.xex", 400, len(xex))):
    node = entry(name, at, size); node += bytes(-len(node) % 4)
    root += node if name == b"default_mp.xex" else struct.pack("<HH", 0, (len(root) + len(node)) // 4) + node[4:]
root += b"\xff" * (sector - len(root))
volume = bytearray(sector); volume[:20] = volume[0x7EC:0x800] = b"MICROSOFT*XBOX*MEDIA"; struct.pack_into("<II", volume, 20, 264, len(root))
with open(os.path.join(a.out, "sample.iso"), "wb") as o:
    for at, data in ((32, volume), (264, root), (300, b"hello"), (400, xex)): o.seek(part + at * sector); o.write(data)
    o.truncate(part + (400 + len(xex) // sector + 2) * sector)
os.makedirs(os.path.join(a.out, "folder/main"), exist_ok=True)
for name in ("default.xex", "Default_MP.xex"): open(os.path.join(a.out, "folder", name), "wb").write(xex)
for i in range(5): open(os.path.join(a.out, f"folder/main/part{i}.ff"), "wb").write(bytes(1000 + i))
print(f"{len(asm)} functions, {len(text)} bytes of code, executable {len(xex)} bytes, encrypted: {bool(key)}")
