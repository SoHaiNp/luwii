#!/usr/bin/env python3
"""Turns a crash report's addresses into functions and lines (#39).

    tools/symbolize.py REPORT ELF [--force]

REPORT is a crash report: luwii/crash/<n>.txt from the Wii, or the text a
PC program wrote to stderr when it crashed (saved to a file). ELF is the
program of that exact build:

  - Wii: build/wii/luwii.elf, or the luwii-wii-elf artifact of the CI run
    (or the -elf.zip of the release) for the commit in the report's
    "build:" line;
  - PC: the program that crashed (build/linux/luwii-headless or
    luwii-sdl2), not rebuilt since.

The .elf must be that build: the Wii's names its commit (lw_build_id), a
PC program has a GNU build id; a mismatch stops here (--force goes on,
for a guess). Then each address (the pc, the Wii's LR, each return
address of the stack, these less 1 so that they name the call) is looked
up with addr2line -f -i: the function, its file and line, and the
functions inlined there. On a PC the program's load address ("base:") is
taken off first.

addr2line: the system's for a PC report. For a Wii report,
powerpc-eabi-addr2line: $DEVKITPPC/bin, then the copy of
tools/setup-ide.sh (~/.local/share/luwii/devkitpro, or
$LUWII_DEVKITPRO), then the build image through Docker
($LUWII_IMAGE, default devkitpro/devkitppc:latest).

Exit status: 0, 1 for a report or .elf that does not fit, 2 for usage.
Python standard library only.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys

IMAGE = os.environ.get("LUWII_IMAGE", "devkitpro/devkitppc:latest")
PPC_TOOL = "powerpc-eabi-addr2line"


def parse_report(text):
    """The report's fields, its stack and its registers."""
    fields, regs, stack = {}, {}, []
    in_regs = False
    for line in text.splitlines():
        if line.startswith("registers:"):
            in_regs = True
            continue
        if line.startswith("last log lines"):
            in_regs = False
            continue
        if in_regs and line.startswith("  "):
            words = line.split()
            for name, value in zip(words[0::2], words[1::2]):
                regs[name] = int(value, 16)
            continue
        if ":" in line and not line.startswith(" "):
            key, _, value = line.partition(":")
            fields[key.strip()] = value.strip()
    if "stack" in fields:
        stack = [int(w, 16) for w in fields["stack"].split()]
    return fields, regs, stack


class Elf:
    """Just enough of an ELF file: its type, sections, symbols and notes."""

    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        d = self.data
        if d[:4] != b"\x7fELF":
            raise ValueError(f"{path} is not an ELF file")
        self.is64 = d[4] == 2
        self.end = "<" if d[5] == 1 else ">"
        e = self.end
        if self.is64:
            (self.type, self.machine, _, _, _, shoff, _, _, _, _, shentsize, shnum,
             shstrndx) = struct.unpack_from(e + "HHIQQQIHHHHHH", d, 16)
        else:
            (self.type, self.machine, _, _, _, shoff, _, _, _, _, shentsize, shnum,
             shstrndx) = struct.unpack_from(e + "HHIIIIIHHHHHH", d, 16)
        self.sections = []
        for i in range(shnum):
            off = shoff + i * shentsize
            if self.is64:
                name, typ, _, addr, offset, size, link, _, _, entsize = struct.unpack_from(
                    e + "IIQQQQIIQQ", d, off)
            else:
                name, typ, _, addr, offset, size, link, _, _, entsize = struct.unpack_from(
                    e + "IIIIIIIIII", d, off)
            self.sections.append({"name": name, "type": typ, "addr": addr, "offset": offset,
                                  "size": size, "link": link, "entsize": entsize})
        names = self.sections[shstrndx]
        for s in self.sections:
            s["name"] = self.cstr(names["offset"] + s["name"])

    def cstr(self, off):
        end = self.data.index(b"\0", off)
        return self.data[off:end].decode("utf-8", "replace")

    def extent(self):
        """The end of the program's loaded sections (their addresses)."""
        return max((s["addr"] + s["size"] for s in self.sections if s["addr"]), default=0)

    def section(self, name):
        return next((s for s in self.sections if s["name"] == name), None)

    def symbol_string(self, wanted):
        """The NUL-ended string a data symbol (lw_build_id) holds."""
        symtab = self.section(".symtab")
        if not symtab:
            return None
        strtab = self.sections[symtab["link"]]
        e, d = self.end, self.data
        for off in range(symtab["offset"], symtab["offset"] + symtab["size"],
                         symtab["entsize"]):
            if self.is64:
                name, _, _, shndx, value, _ = struct.unpack_from(e + "IBBHQQ", d, off)
            else:
                name, value, _, _, _, shndx = struct.unpack_from(e + "IIIBBH", d, off)
            if name and self.cstr(strtab["offset"] + name) == wanted and \
                    0 < shndx < len(self.sections):
                sec = self.sections[shndx]
                return self.cstr(sec["offset"] + value - sec["addr"])
        return None

    def gnu_build_id(self):
        note = self.section(".note.gnu.build-id")
        if not note:
            return None
        e, d = self.end, self.data
        namesz, descsz, _ = struct.unpack_from(e + "III", d, note["offset"])
        desc = note["offset"] + 12 + ((namesz + 3) & ~3)
        return d[desc:desc + descsz].hex()


def ppc_addr2line():
    """A command that runs powerpc-eabi-addr2line, and whether it is Docker."""
    places = []
    if os.environ.get("DEVKITPPC"):
        places.append(os.path.join(os.environ["DEVKITPPC"], "bin"))
    kit = os.environ.get("LUWII_DEVKITPRO",
                         os.path.expanduser("~/.local/share/luwii/devkitpro"))
    places.append(os.path.join(kit, "devkitPPC", "bin"))
    for p in places:
        tool = os.path.join(p, PPC_TOOL)
        if os.access(tool, os.X_OK):
            return [tool], False
    if shutil.which("docker"):
        return ["docker", "run", "--rm", "-i", IMAGE,
                "/opt/devkitpro/devkitPPC/bin/" + PPC_TOOL], True
    return None, False


def lookup(cmd, docker, elf_path, addrs):
    """addr2line -f -i for each address: a list of [(function, place)]."""
    if docker:
        real = os.path.realpath(elf_path)
        cmd = cmd[:3] + ["-v", f"{os.path.dirname(real)}:/elf:ro"] + cmd[3:]
        elf_path = "/elf/" + os.path.basename(real)
    args = cmd + ["-a", "-f", "-i", "-C", "-e", elf_path] + [f"0x{a:x}" for a in addrs]
    out = subprocess.run(args, capture_output=True, text=True)
    if out.returncode != 0:
        raise RuntimeError(f"addr2line failed: {out.stderr.strip()}")
    groups, cur = [], None
    lines = out.stdout.splitlines()
    i = 0
    while i < len(lines):
        if lines[i].startswith("0x"):
            cur = []
            groups.append(cur)
            i += 1
            continue
        func = lines[i]
        place = lines[i + 1] if i + 1 < len(lines) else "??:0"
        cur.append((func, place))
        i += 2
    return groups


def short(place):
    """A path in this checkout, from its root."""
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + os.sep
    return place.replace(root, "").replace("/work/", "")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("report", help="the crash report (luwii/crash/<n>.txt, or a PC's stderr)")
    ap.add_argument("elf", help="the program of that build (build/wii/luwii.elf, ...)")
    ap.add_argument("--force", action="store_true",
                    help="go on when the .elf is not the report's build (a guess)")
    opts = ap.parse_args()

    with open(opts.report, encoding="utf-8", errors="replace") as f:
        fields, regs, stack = parse_report(f.read())
    platform = fields.get("platform")
    if platform not in ("wii", "linux") or "pc" not in fields:
        print(f"symbolize: {opts.report} is not a crash report (no platform or pc line)",
              file=sys.stderr)
        return 1
    try:
        elf = Elf(opts.elf)
    except (OSError, ValueError, struct.error) as e:
        print(f"symbolize: {e}", file=sys.stderr)
        return 1

    build = fields.get("build", "")
    have = elf.symbol_string("lw_build_id") if platform == "wii" else elf.gnu_build_id()
    if not build or have != build:
        print(f"symbolize: the report is of build {build or '(none)'}, {opts.elf} is "
              f"{have or '(no build named)'}" + ("; going on (--force)" if opts.force else
                                                 ": give the .elf of the report's build"),
              file=sys.stderr)
        if not opts.force:
            return 1

    base = 0
    if platform == "linux" and elf.type == 3:  # ET_DYN: loaded at "base"
        base = int(fields.get("base", "0"), 16)
    named = [("pc", int(fields["pc"], 16), 0)]
    if "lr" in regs:
        named.append(("lr", regs["lr"], 1))
    named += [(f"#{i + 1}", a, 1) for i, a in enumerate(stack)]
    addrs = [a - base - back for _, a, back in named]
    # An address outside the program (a system library's, on a PC) has no
    # line here: it is named so, not looked up.
    inside = [0 < a < elf.extent() for a in addrs]

    if platform == "wii":
        cmd, docker = ppc_addr2line()
        if not cmd:
            print(f"symbolize: no {PPC_TOOL}: set DEVKITPPC, run tools/setup-ide.sh, or "
                  "install Docker", file=sys.stderr)
            return 1
    else:
        cmd, docker = ["addr2line"], False
    try:
        found = lookup(cmd, docker, opts.elf, [a for a, ok in zip(addrs, inside) if ok])
    except (OSError, RuntimeError) as e:
        print(f"symbolize: {e}", file=sys.stderr)
        return 1

    print(f"{fields.get('what', 'a crash')}; LuWii {fields.get('version', '?')}, "
          f"build {build or '?'}, {platform}" +
          (f", core {fields['core']}" if fields.get("core") else ""))
    if "address" in fields:
        print(f"memory address {fields['address']}")
    found = iter(found)
    outside = "(outside the program: a system library)" if platform == "linux" else \
        "(outside the program)"
    groups = [next(found) if ok else [(outside, "")] for ok in inside]
    width = max(len(n) for n, _, _ in named)
    for (name, addr, _), group in zip(named, groups):
        for k, (func, place) in enumerate(group or [("??", "??:0")]):
            lead = f"{name:<{width}} {addr:0{len(fields['pc'])}X}" if k == 0 else \
                " " * (width + 1 + len(fields["pc"])) + " (inlined into)"
            print(f"{lead}  {func}  {short(place)}".rstrip())
    return 0


if __name__ == "__main__":
    sys.exit(main())
