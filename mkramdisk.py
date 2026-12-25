#!/usr/bin/env python3
"""Build a deterministic, writable FAT32 Multiboot RAM disk with no mtools."""
import argparse
import hashlib
import math
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import struct
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parent
SECTOR, SPC, RESERVED = 512, 2, 32
CLUSTER = SECTOR * SPC
LABEL = b"RTOS RAM   "
PROGRAMS = (
    "web", "editf", "driverkit", "gui_demo", "gfx_demo", "hello_tcc",
    "pong", "guest", "program", "gui_demo_static", "gfx", "gfxdem",
    "disk_tcc", "keyboard_tcc", "busybox_stub",
)
GAME_PROGRAMS = {
    "dice": "Dice.c", "guess": "guess-the-number.c", "magicball": "magicBall.c",
    "rpsls": "rockPaperScissorsLizardSpock.c", "2048": "2048.c",
    "snake": "Snake.c", "tictactoe": "TicTacToe.c",
}
EXCLUDE_ROOT = {"build", "iso", "tcc-local", ".git", "__pycache__", ".codex"}
EXCLUDE_SUFFIX = {".o", ".a", ".so", ".dll", ".exe", ".obj", ".iso", ".img", ".pyc"}
EXCLUDE_NAMES = {"hello", "disk.img.xz", ".DS_Store", "tcc_stub.zip"}
GOOD = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_$~!#%&-{}()@'`")


def project_files():
    """Source, data, docs, build scripts, licenses and original source archives."""
    for base, dirs, files in os.walk(ROOT):
        dirs[:] = sorted(d for d in dirs if d not in EXCLUDE_ROOT and not d.startswith(".git"))
        for name in sorted(files):
            p = Path(base, name)
            rel = p.relative_to(ROOT)
            if p.is_symlink() or name in EXCLUDE_NAMES or p.suffix.lower() in EXCLUDE_SUFFIX:
                continue
            if p.stat().st_size > 32 * 1024 * 1024:
                raise ValueError(f"Unexpected oversized project file: {rel}")
            with p.open("rb") as f:
                magic = f.read(4)
            if magic == b"\x7fELF":
                continue  # host binaries and stale guest outputs; rebuild guests below
            yield rel.as_posix(), p.read_bytes()


def archive_files(path):
    seen = set()
    with zipfile.ZipFile(path) as z:
        for info in z.infolist():
            if info.is_dir():
                continue
            p = PurePosixPath(info.filename)
            if p.is_absolute() or ".." in p.parts or "\\" in info.filename:
                raise ValueError(f"Unsafe archive name: {info.filename}")
            if str(p).casefold() in seen:
                raise ValueError(f"Duplicate archive name: {p}")
            seen.add(str(p).casefold())
            yield str(p), z.read(info)


def compile_guests(tcc, ld):
    out = ROOT / "build/ramdisk-programs"
    out.mkdir(parents=True, exist_ok=True)
    tcc = str(Path(tcc).resolve()) if Path(tcc).exists() else tcc
    if not shutil.which(tcc):
        raise RuntimeError("i386-tcc not found; run make setup-tcc")
    def build(name, sources, includes=()):
        objects = []
        for i, source in enumerate(sources):
            obj = out / f"{name}-{i}.o"
            subprocess.run([tcc, "-c", "-nostdlib", "-I", str(ROOT),
                            *[a for p in includes for a in ("-I", str(p))],
                            "-o", str(obj), str(source)], check=True, cwd=ROOT)
            objects.append(str(obj))
        exe = out / name
        subprocess.run([ld, "-m", "elf_i386", "-static", "-nostdlib",
                        "-T", str(ROOT / "tcc_guest.ld"), "-o", str(exe), *objects],
                       check=True, cwd=ROOT)
        data = exe.read_bytes()
        if data[:6] != b"\x7fELF\x01\x01" or struct.unpack_from("<HH", data, 16) != (2, 3):
            raise ValueError(f"Not a 32-bit i386 executable: {name}")
        print(f"  built {name}: {len(data):,} bytes", flush=True)
        return data
    programs = {n: build(n, [ROOT / (n + ".c")]) for n in PROGRAMS}
    # hello is also used by the original kernel's embedded hello blob.
    programs["hello"] = (ROOT / "hello").read_bytes()
    games = out / "game-source"
    games.mkdir(exist_ok=True)
    for filename, data in archive_files(ROOT / "games.zip"):
        p = games / filename
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
    wrapper = games / "start.c"
    wrapper.write_text('extern int main(void);\nvoid _start(void) { main(); __asm__ volatile("outb %%al, $0xe8"::"a"(0)); for (;;) {} }\n')
    for n, source in GAME_PROGRAMS.items():
        programs["games/" + n] = build("game-" + n, [wrapper, games / source], [games])
    # Original game files expect the two UFO sources one level below kio.h.
    ufo = games / "ufo"
    ufo.mkdir(exist_ok=True)
    for n in ("ufo.c", "ufo_functions.c", "ufo_functions.h"):
        (ufo / n).write_bytes((games / n).read_bytes())
    programs["games/ufo"] = build("game-ufo", [wrapper, ufo/"ufo.c", ufo/"ufo_functions.c"], [games, ufo])
    return programs


class Node:
    def __init__(self, name="", data=None):
        self.name, self.data, self.children = name, data, {}
        self.first = 0
        self.chain = []
        self.alias = b""


def add(root, path, data):
    node = root
    parts = PurePosixPath(path).parts
    for i, part in enumerate(parts):
        if not part.isascii() or len(part) > 255 or any(x in part for x in '<>:"/\\|?*'):
            raise ValueError(f"Unsupported FAT name: {path}")
        key = part.casefold()
        last = i == len(parts)-1
        if key not in node.children:
            node.children[key] = Node(part, data if last else None)
        elif node.children[key].name != part or last:
            raise ValueError(f"FAT name collision: {path}")
        node = node.children[key]
        if not last and node.data is not None:
            raise ValueError(f"Not a directory: {path}")


def short_alias(name, used):
    stem, _, ext = name.rpartition(".")
    if not stem:
        stem, ext = name, ""
    def clean(s):
        return "".join(c if c in GOOD else "_" for c in s.upper())
    a, b = clean(stem), clean(ext)[:3]
    if not a:
        a = "_"
    if len(a) <= 8 and len(ext) <= 3:
        candidate = (a.ljust(8) + b.ljust(3)).encode()
        if candidate not in used:
            used.add(candidate)
            return candidate
    for i in range(1, 1000000):
        suffix = "~" + str(i)
        candidate = ((a[:8-len(suffix)] + suffix).ljust(8) + b.ljust(3)).encode()
        if candidate not in used:
            used.add(candidate)
            return candidate
    raise ValueError("Short-name namespace exhausted")


def short_display(alias):
    a = alias[:8].decode().rstrip().lower()
    b = alias[8:].decode().rstrip().lower()
    return a + ("." + b if b else "")


def checksum(alias):
    s = 0
    for c in alias:
        s = (((s & 1) << 7) + (s >> 1) + c) & 255
    return s


def short_entry(alias, attr, first=0, size=0):
    e = bytearray(32)
    e[:11] = alias
    e[11] = attr
    struct.pack_into("<H", e, 16, 0x5c21)  # fixed legal FAT date
    struct.pack_into("<H", e, 18, 0x5c21)
    struct.pack_into("<H", e, 20, first >> 16)
    struct.pack_into("<H", e, 24, 0x5c21)
    struct.pack_into("<H", e, 26, first & 0xffff)
    struct.pack_into("<I", e, 28, size)
    return e


def long_entries(name, alias):
    if name == short_display(alias):
        return b""
    units = list(struct.unpack("<" + "H"*len(name), name.encode("utf-16le")))
    if len(units) % 13:
        units += [0] + [0xffff] * ((-len(units)-1) % 13)
    entries = []
    for idx in reversed(range(len(units)//13)):
        e = bytearray(32)
        e[0] = idx+1 | (0x40 if idx == len(units)//13-1 else 0)
        e[11] = 0x0f
        e[13] = checksum(alias)
        part = units[idx*13:(idx+1)*13]
        for off, value in zip((1,3,5,7,9,14,16,18,20,22,24,28,30), part):
            struct.pack_into("<H", e, off, value)
        entries.append(e)
    return b"".join(entries)


class Fat32:
    def __init__(self, mib):
        self.sectors = mib * 2048
        # ceil(FAT entries / 128), allowing two identical FAT tables.
        self.fatsz = math.ceil((self.sectors-RESERVED+2*SPC)/(SPC*128+2))
        self.data_start = RESERVED + 2*self.fatsz
        self.clusters = (self.sectors-self.data_start)//SPC
        assert self.clusters >= 65525 and self.fatsz*128 >= self.clusters+2
        self.fat = [0]*(self.fatsz*128)
        self.fat[0], self.fat[1] = 0x0ffffff8, 0x0fffffff
        self.next = 2
    def allocate(self, node, count):
        if not count:
            return
        if self.next+count > self.clusters+2:
            raise ValueError("RAM disk full; increase the image size")
        node.chain = list(range(self.next, self.next+count))
        node.first = node.chain[0]
        for a, b in zip(node.chain, node.chain[1:]):
            self.fat[a] = b
        self.fat[node.chain[-1]] = 0x0fffffff
        self.next += count
    def layout(self, node, root=False):
        if node.data is not None:
            self.allocate(node, math.ceil(len(node.data)/CLUSTER))
            return
        children = sorted(node.children.values(), key=lambda x: x.name.casefold())
        used = set()
        slots = 1 if root else 2
        # Reserve short names for all legal lowercase short names first.
        for child in children:
            if re.fullmatch(r"[a-z0-9_!#%&()@'{}~-]{1,8}(\.[a-z0-9_!#%&()@'{}~-]{1,3})?", child.name):
                child.alias = short_alias(child.name, used)
        for child in children:
            if not child.alias:
                child.alias = short_alias(child.name, used)
            slots += 1 + len(long_entries(child.name, child.alias))//32
        self.allocate(node, math.ceil((slots+1)*32/CLUSTER))
        for child in children:
            self.layout(child)
    def write_node(self, f, node, parent=None):
        if node.data is not None:
            data = node.data
        else:
            entries = [short_entry(LABEL, 8)] if parent is None else [
                short_entry(b".          ", 0x10, node.first),
                short_entry(b"..         ", 0x10, parent.first if parent.first != 2 else 0)]
            for child in sorted(node.children.values(), key=lambda x: x.name.casefold()):
                entries += [long_entries(child.name, child.alias),
                            short_entry(child.alias, 0x10 if child.data is None else 0x20,
                                        child.first, 0 if child.data is None else len(child.data))]
            data = b"".join(entries) + bytes(32)
        for i, c in enumerate(node.chain):
            f.seek((self.data_start+(c-2)*SPC)*SECTOR)
            f.write(data[i*CLUSTER:(i+1)*CLUSTER])
        if node.data is None:
            for child in node.children.values():
                self.write_node(f, child, node)
    def write(self, root, output):
        self.layout(root, True)
        assert root.first == 2
        boot = bytearray(SECTOR)
        boot[:11] = b"\xeb\x58\x90RTOSRAM "
        struct.pack_into("<HBHBHHBHHHII", boot, 11, SECTOR, SPC, RESERVED, 2,
                         0, 0, 0xf8, 0, 63, 255, 0, self.sectors)
        struct.pack_into("<IHHIHH", boot, 36, self.fatsz, 0, 0, 2, 1, 6)
        boot[64], boot[66] = 0x80, 0x29
        struct.pack_into("<I", boot, 67, 0x52544f53)
        boot[71:82], boot[82:90], boot[510:] = LABEL, b"FAT32   ", b"\x55\xaa"
        fsinfo = bytearray(SECTOR)
        struct.pack_into("<I", fsinfo, 0, 0x41615252)
        struct.pack_into("<III", fsinfo, 484, 0x61417272, self.clusters-(self.next-2), self.next)
        struct.pack_into("<I", fsinfo, 508, 0xaa550000)
        fat = struct.pack("<" + "I"*len(self.fat), *self.fat)
        output.parent.mkdir(parents=True, exist_ok=True)
        temp = output.with_suffix(".tmp")
        with temp.open("wb") as f:
            f.truncate(self.sectors*SECTOR)
            for sector, data in ((0,boot),(1,fsinfo),(6,boot),(7,fsinfo),
                                 (RESERVED,fat),(RESERVED+self.fatsz,fat)):
                f.seek(sector*SECTOR)
                f.write(data)
            self.write_node(f, root)
        temp.replace(output)
        print(f"RAM disk: {output} ({self.sectors//2048} MiB, {(self.next-2)*CLUSTER//1024:,} KiB allocated)", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ROOT/"iso/boot/ramdisk.img")
    parser.add_argument("--tcc", default=str(ROOT/"tcc-local/bin/i386-tcc"))
    parser.add_argument("--ld", default=os.environ.get("LD", "ld"))
    parser.add_argument("--mib", type=int, default=128, choices=(80,96,128,160,192,256))
    args = parser.parse_args()
    programs = compile_guests(args.tcc, args.ld)
    files = {"/src/"+p: data for p, data in project_files()}
    for archive in ("games.zip", "lynx2.9.2.zip"):
        base = "games" if archive == "games.zip" else "archives"
        for name, data in archive_files(ROOT/archive):
            files[f"/src/{base}/{name}"] = data
    # Convenient root aliases for all guest C sources, headers, sample pages.
    for p in sorted(ROOT.iterdir()):
        if p.is_file() and (p.suffix == ".h" or p.name in {n + ".c" for n in (*PROGRAMS, "hello")}):
            files["/"+p.name] = p.read_bytes()
    for p in sorted((ROOT/"www").glob("*.htm")):
        files["/"+p.name] = p.read_bytes()
    for filename, data in programs.items():
        files["/"+filename] = data
    readme = ("RTOS++ FAT32 RAM DISK\r\n"
              "Writable volatile volume. Reboot restores the original image.\r\n"
              "Use ls, cd /src, cat <file>, edit <file>, cc web.c, or type web.\r\n"
              "To launch guest programs: web, editf, bochs /games/dice, etc.\r\n"
              "select_disk lists volumes; select_disk ram returns here.\r\n"
              "Source tree: /src. Game programs: /games. Guest headers and apps: /.\r\n"
              "Host object files, build caches and obsolete snapshots are excluded.\r\n"
              "Fresh i386 guest programs:\r\n" + "\r\n".join(sorted(programs)) + "\r\n")
    files["/ramdisk.txt"] = readme.encode()
    files["/manifest.txt"] = ("SHA256  BYTES  PATH\r\n" + "".join(
        f"{hashlib.sha256(data).hexdigest()} {len(data)} {path}\r\n"
        for path, data in sorted(files.items()))).encode()
    root = Node()
    for path, data in sorted(files.items()):
        add(root, path.lstrip("/"), data)
    Fat32(args.mib).write(root, args.output.resolve())
    print(f"Packaged {len(files)} files, {len(programs)} guest executables.", flush=True)


if __name__ == "__main__":
    main()
