#!/usr/bin/env python3
"""Checks the licenses of everything linked into a program, from its link
map (#54). Made after #50, where Gambatte's GPL-3.0 cc_resampler.c and .h
were found inside a GPL-2.0-only core only by reading headers by hand.

    tools/check-licenses.py --map build/wii/luwii-gambatte.elf.map --core gambatte
    tools/check-licenses.py --map build/linux/luwii-sdl2-gambatte.map --core gambatte \\
        --sources-only --warn-only

What it does:
  - reads the GNU ld map (-Wl,-Map): the objects given on the command line
    and the archive members the linker pulled in. Archives it loaded but
    took nothing from are not in the program, so they are not checked;
  - maps each one back to the file it was compiled from: build/<platform>/
    obj/X.o -> X.c (our src/, rcheevos), a member of an archive under
    build/<platform>/ -> the object of that name in build/<platform>/obj/,
    a member of build/lib/<platform>/lib<core>_libretro*.a -> the object of
    that name in the core's copy, build/cores/<core>/<platform>/. A member
    whose object cannot be found fails: what is not found is not checked;
  - reads the header of each file, and of every header it includes with
    #include "..." (cc_resampler.h was GPL-3.0 too), and classifies it:
    SPDX-License-Identifier when present, otherwise known phrases (GPL and
    LGPL with their versions, MIT, BSD, zlib, ISC, ZPL, MPL, Apache,
    non-commercial, public domain). A file without a notice takes the
    license of its project (`default` lines);
  - compares the classes with the allow-list of the core,
    dist/wii/licenses/<core>.allow: a class not listed fails, naming the
    file and the text found. A header with two notices (a combined file)
    needs both allowed; an SPDX "A OR B" needs one;
  - system archives and objects (absolute paths: devkitPPC, libogc, libfat,
    newlib) have no sources here: each needs an `archive` line naming its
    license text in dist/wii/licenses/, and the text must be there. A new
    archive fails until one is added.

The core's copy is read, not the submodule: it is what was compiled, with
cores/overrides/ already copied over it. Files are named by where they come
from (cores/<core>/..., cores/overrides/<core>/..., src/...).

--sources-only skips the system libraries (for the Linux programs, which
link the PC's shared libraries and are not distributed); --warn-only prints
the problems but exits 0. Exit status: 0 OK, 1 a license problem, 2 a usage
error (no map, no allow-list, a bad allow-list line).

The allow-list format is described in dist/wii/licenses/gambatte.allow.

Python standard library only.
"""
import argparse
import os
import re
import sys

SOURCE_EXTS = (".c", ".cpp", ".cc", ".cxx", ".S", ".s")
HEADER_LINES = 300  # a license header further down is not looked for
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*(["<])([^">]+)[">]', re.M)


class UsageError(Exception):
    """A map or allow-list that cannot be read: exit status 2."""


class Problem:
    """One reason the check fails: a file (or archive) and what was found."""

    def __init__(self, where, message):
        self.where = where
        self.message = message

    def __str__(self):
        return f"{self.where}: {self.message}"


# ---- The link map -----------------------------------------------------------

MEMBER_RE = re.compile(r"^(\S+?\.a)\(([^()\s]+)\)")


def parse_map(path):
    """Returns (members, objects): the archive members pulled in, as
    (archive, member) pairs, and the plain objects and shared libraries
    loaded (LOAD lines that are not archives), in map order.

    Section titles are translated with ld's locale (a Portuguese map says
    "Membro de arquivo incluído..."), so none is relied on: members are the
    lines that start with "archive.a(member)" before the first LOAD line;
    the lines under them, and the discarded sections, are indented."""
    members, objects = [], []
    seen = set()
    loaded_archives = False
    with open(path, encoding="utf-8", errors="replace") as f:
        text = f.read()
    first_load = text.find("\nLOAD ")
    for line in text[:first_load if first_load >= 0 else len(text)].splitlines():
        m = MEMBER_RE.match(line)
        if m and (m.group(1), m.group(2)) not in seen:
            seen.add((m.group(1), m.group(2)))
            members.append((m.group(1), m.group(2)))
    for m in re.finditer(r"^LOAD (.+)$", text, re.M):
        p = m.group(1).strip()
        if p.endswith(".a"):
            loaded_archives = True
        elif p not in seen:
            seen.add(p)
            objects.append(p)
    if not objects:
        raise UsageError(f"check-licenses: {path}: no LOAD lines: not a GNU ld map?")
    if loaded_archives and not members:
        # Every program here takes something from its archives: a map read
        # wrong must not pass as "nothing to check".
        raise UsageError(f"check-licenses: {path}: archives loaded but no member found: "
                         "map format not understood")
    return members, objects


# ---- Classifying a header ---------------------------------------------------

def header_text(path):
    """The comments at the top of a source file, as one line of text: every
    comment before the first line of code (preprocessor lines and blank lines
    do not end the header), within the first HEADER_LINES lines."""
    with open(path, encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()[:HEADER_LINES]
    out, in_block = [], False
    for line in lines:
        s = line.strip()
        if in_block:
            end = s.find("*/")
            out.append(s if end < 0 else s[:end])
            if end >= 0:
                in_block = False
                rest = s[end + 2:].strip()
                if rest and not rest.startswith(("/*", "//")):
                    break
            continue
        if not s or s.startswith("#"):
            continue
        if s.startswith("//"):
            out.append(s[2:])
        elif s.startswith("/*"):
            end = s.find("*/", 2)
            out.append(s[2:] if end < 0 else s[2:end])
            in_block = end < 0
        else:
            break
    text = " ".join(re.sub(r"^[\s*/]+", "", x) for x in out)
    return re.sub(r"\s+", " ", text).strip()


SPDX_IDS = {
    "gpl-2.0": "GPL-2.0-only", "gpl-2.0-only": "GPL-2.0-only",
    "gpl-2.0+": "GPL-2.0-or-later", "gpl-2.0-or-later": "GPL-2.0-or-later",
    "gpl-3.0": "GPL-3.0-only", "gpl-3.0-only": "GPL-3.0-only",
    "gpl-3.0+": "GPL-3.0-or-later", "gpl-3.0-or-later": "GPL-3.0-or-later",
    "lgpl-2.0": "LGPL-2.0-only", "lgpl-2.0-only": "LGPL-2.0-only",
    "lgpl-2.0+": "LGPL-2.0-or-later", "lgpl-2.0-or-later": "LGPL-2.0-or-later",
    "lgpl-2.1": "LGPL-2.1-only", "lgpl-2.1-only": "LGPL-2.1-only",
    "lgpl-2.1+": "LGPL-2.1-or-later", "lgpl-2.1-or-later": "LGPL-2.1-or-later",
    "lgpl-3.0": "LGPL-3.0-only", "lgpl-3.0-only": "LGPL-3.0-only",
    "lgpl-3.0+": "LGPL-3.0-or-later", "lgpl-3.0-or-later": "LGPL-3.0-or-later",
    "mit": "MIT", "zlib": "zlib", "isc": "ISC", "bsd-2-clause": "BSD-2-Clause",
    "bsd-3-clause": "BSD-3-Clause", "zpl-2.1": "ZPL-2.1", "mpl-2.0": "MPL-2.0",
    "apache-2.0": "Apache-2.0",
}


def spdx_requirements(expr, snippet):
    """An SPDX expression as requirements: "A OR B" one requirement with two
    choices, "A AND B" two. Parentheses are flattened (good enough for the
    expressions source headers carry)."""
    reqs = []
    for part in re.split(r"\s+AND\s+", expr.replace("(", " ").replace(")", " ").strip()):
        choices = set()
        for alt in re.split(r"\s+OR\s+", part.strip()):
            alt = alt.strip()
            if not alt:
                continue
            base, _, exc = alt.partition(" WITH ")
            name = SPDX_IDS.get(base.strip().lower(), base.strip())
            choices.add(f"{name} WITH {exc.strip()}" if exc else name)
        if choices:
            reqs.append((frozenset(choices), snippet))
    return reqs


def _gnu_version(text, end, family):
    """The version after a "GNU ... General Public License" phrase ending at
    `end`, and whether a later version is allowed, as a class name."""
    after = text[end:end + 300]
    v = re.search(r"\bversion\s+(\d(?:\.\d)?)", after, re.I) or \
        re.search(r"\b[vV](\d(?:\.\d)?)\b", after)
    later = re.search(r"any later version|or later|\(at your option\)", after, re.I)
    if not v:
        return family
    ver = v.group(1) if "." in v.group(1) else v.group(1) + ".0"
    return f"{family}-{ver}-{'or-later' if later else 'only'}"


def _short_gpl(m):
    family, ver, rest = m.group(1).upper(), m.group(2), (m.group(3) or "").lower()
    ver = ver if "." in ver else ver + (".1" if family == "LGPL" and ver == "2" else ".0")
    later = "+" in rest or "later" in rest
    return f"{family}-{ver}-{'or-later' if later else 'only'}"


# (regex, class or function of the match): every match is one requirement.
PHRASES = [
    (re.compile(r"GNU\s+(?:Lesser|Library)\s+General\s+Public\s+Licen[cs]e", re.I),
     lambda m, t: _gnu_version(t, m.end(), "LGPL")),
    (re.compile(r"GNU\s+Affero\s+General\s+Public\s+Licen[cs]e", re.I),
     lambda m, t: _gnu_version(t, m.end(), "AGPL")),
    (re.compile(r"(?<!Lesser )(?<!Library )(?<!Affero )GNU\s+General\s+Public\s+Licen[cs]e", re.I),
     lambda m, t: _gnu_version(t, m.end(), "GPL")),
    (re.compile(r"\b(L?GPL)\s*-?\s*v?(\d(?:\.\d)?)((?:\+|-or-later|\s+or\s+later|-only))?", re.I),
     lambda m, t: _short_gpl(m)),
    (re.compile(r"Permission is hereby granted, free of charge, to any person", re.I), "MIT"),
    (re.compile(r"\bMIT\s+Licen[cs]e\b|\bLicen[cs]e:?\s+MIT\b|under the MIT\b", re.I), "MIT"),
    (re.compile(r"This software is provided ['‘`]as-is['’`], without any express or implied "
                r"warranty", re.I), "zlib"),
    (re.compile(r"Redistribution and use in source and binary forms", re.I),
     lambda m, t: ("BSD-4-Clause" if re.search(r"advertising materials", t, re.I) else
                   "BSD-3-Clause" if re.search(r"Neither the name|endorse or promote", t, re.I)
                   else "BSD-2-Clause")),
    (re.compile(r"Permission to use, copy, modify, and(?:/or)? distribute this software for "
                r"any purpose with or without fee", re.I), "ISC"),
    (re.compile(r"Zope Public Licen[cs]e", re.I), "ZPL-2.1"),
    (re.compile(r"Mozilla Public Licen[cs]e", re.I), "MPL-2.0"),
    (re.compile(r"Apache Licen[cs]e", re.I), "Apache-2.0"),
    (re.compile(r"\bnon-?commercial\b|not for commercial|may not be sold", re.I), "NonCommercial"),
    (re.compile(r"Creative Commons", re.I), "CC"),
    (re.compile(r"\bpublic domain\b", re.I), "public-domain"),
]


def classify(text):
    """The license requirements a header states: a list of (choices,
    snippet), empty when the header has no notice we know."""
    spdx = re.findall(r"SPDX-License-Identifier:\s*([^*]+?)(?=\s*(?:\*/|$|SPDX|Copyright))",
                      text)
    if spdx:
        reqs = []
        for expr in spdx:
            reqs += spdx_requirements(expr, f"SPDX-License-Identifier: {expr.strip()}")
        return reqs
    reqs, seen = [], set()
    for regex, cls in PHRASES:
        for m in regex.finditer(text):
            name = cls(m, text) if callable(cls) else cls
            if name in seen:
                continue
            seen.add(name)
            # Long enough after a GNU license's name to show its version.
            tail = 160 if "public" in m.group(0).lower() else 60
            a, b = max(0, m.start() - 40), min(len(text), m.end() + tail)
            reqs.append((frozenset([name]), text[a:b].strip()))
    return reqs


# ---- The allow-list ---------------------------------------------------------

class AllowList:
    """dist/wii/licenses/<core>.allow (format in that file)."""

    def __init__(self, path):
        self.path = path
        self.classes = set()
        self.defaults = []  # (path prefix, class), longest first
        self.files = {}     # path -> class
        self.archives = {}  # archive or object name -> license text file or None
        with open(path, encoding="utf-8") as f:
            for n, raw in enumerate(f, 1):
                line = raw.split("#", 1)[0].split()
                if not line:
                    continue
                kind, args = line[0], line[1:]
                ok = ((kind == "allow" and args) or
                      (kind in ("default", "file", "archive") and len(args) == 2))
                if not ok:
                    raise UsageError(f"check-licenses: {path}:{n}: cannot read: {raw.strip()}")
                if kind == "allow":
                    self.classes.update(args)
                elif kind == "default":
                    self.defaults.append((args[0], args[1]))
                elif kind == "file":
                    self.files[args[0]] = args[1]
                else:
                    self.archives[args[0]] = None if args[1] == "none" else args[1]
        self.defaults.sort(key=lambda d: -len(d[0]))

    def default_for(self, name):
        for prefix, cls in self.defaults:
            if name.startswith(prefix):
                return cls
        return None


# ---- From the map to the source files ---------------------------------------

class Tree:
    """A tree of sources, for finding objects and resolving #include "..."
    by name: the core's copy, or the repository's own folders."""

    def __init__(self, root, dirs=None):
        self.root = root
        self.by_name = {}
        for top in (dirs or ["."]):
            base = os.path.join(root, top)
            for dirpath, dirnames, filenames in os.walk(base):
                dirnames[:] = [d for d in dirnames if d not in (".git", "build")]
                for fn in filenames:
                    self.by_name.setdefault(fn, []).append(
                        os.path.normpath(os.path.join(dirpath, fn)))

    def find(self, name):
        """Files whose path ends with `name` (which may hold folders)."""
        cands = self.by_name.get(os.path.basename(name), [])
        if "/" in name:
            cands = [c for c in cands if c.endswith("/" + name)]
        return cands


class Checker:
    def __init__(self, args):
        self.root = os.path.abspath(args.root)
        self.core = args.core
        self.map = args.map
        self.platform = args.platform or os.path.basename(
            os.path.dirname(os.path.abspath(args.map)))
        self.allow = AllowList(args.allow or os.path.join(
            self.root, "dist/wii/licenses", f"{args.core}.allow"))
        self.licenses = args.licenses or os.path.join(self.root, "dist/wii/licenses")
        self.sources_only = args.sources_only
        self.verbose = args.verbose
        self.problems = []
        self.copy = os.path.join(self.root, "build/cores", self.core, self.platform)
        self.repo_tree = Tree(self.root, [d for d in ("src", "third_party")
                                          if os.path.isdir(os.path.join(self.root, d))])
        self.copy_tree = Tree(self.copy) if os.path.isdir(self.copy) else None
        self.obj_tree = None  # build/<platform>/obj, made when first needed
        self.checked = {}  # absolute path -> (name, classes)
        self.system = {}   # system archive or object name -> its text

    def rel(self, path):
        return os.path.relpath(path, self.root)

    def name_of(self, path):
        """Where a file comes from: for the core's copy, the override or the
        submodule file it was copied from; otherwise its path in the repo."""
        if self.copy_tree and path.startswith(self.copy + os.sep):
            sub = os.path.relpath(path, self.copy)
            for origin in (f"cores/overrides/{self.core}/{sub}", f"cores/{self.core}/{sub}"):
                full = os.path.join(self.root, origin)
                if os.path.isfile(full) and _same(full, path):
                    return origin
            return self.rel(path)  # changed or made by the build: named as built
        return self.rel(path)

    def source_of_object(self, obj):
        """The file an object was compiled from, next to it (core copy) or at
        the same path under the repo (build/<platform>/obj/X.o -> X.c)."""
        stem = os.path.splitext(obj)[0]
        obj_dir = os.path.join(self.root, "build", self.platform, "obj") + os.sep
        if obj.startswith(obj_dir):
            stem = os.path.join(self.root, stem[len(obj_dir):])
        for ext in SOURCE_EXTS:
            if os.path.isfile(stem + ext):
                return stem + ext
        return None

    def link_units(self):
        """Checks every object and archive member in the map: ours through
        their source files, the system's through the allow-list."""
        members, objects = parse_map(self.map)
        units = []
        for obj in objects:
            units.append((obj, obj, None))
        for archive, member in members:
            units.append((f"{archive}({member})", archive, member))
        for where, path, member in units:
            full = os.path.normpath(path if os.path.isabs(path) else
                                    os.path.join(self.root, path))
            if not full.startswith(self.root + os.sep):
                self.check_system(where, os.path.basename(path))
                continue
            if member is None:
                objs = [full]
            else:
                objs = self.member_objects(full, member)
                if not objs:
                    self.problems.append(Problem(
                        where, "its object is not in build/: cannot tell which file it "
                        "was compiled from"))
                    continue
            for o in objs:
                src = self.source_of_object(o)
                if src is None:
                    self.problems.append(Problem(
                        where, f"no source file next to {self.rel(o)} "
                        f"(looked for {', '.join(SOURCE_EXTS)})"))
                else:
                    self.check_file(src, where)

    def member_objects(self, archive, member):
        """The objects named like an archive member: in the core's copy for
        the core's libraries, else in build/<platform>/obj (our own
        libraries). Two objects of the same name are both checked."""
        rel = self.rel(archive)
        if rel.startswith(f"build/lib/{self.platform}/lib{self.core}_libretro"):
            tree = self.copy_tree
        else:
            if self.obj_tree is None:
                self.obj_tree = Tree(os.path.join(self.root, "build", self.platform, "obj"))
            tree = self.obj_tree
        return tree.find(member) if tree else []

    def check_system(self, where, name):
        if self.sources_only:
            self.system.setdefault(name, "not checked (--sources-only)")
            return
        if name in self.system:
            return
        if name not in self.allow.archives:
            self.system[name] = "unknown"
            self.problems.append(Problem(
                where, f"system archive or object {name} is not in {self.rel(self.allow.path)}: "
                "add its license text to dist/wii/licenses/ and an `archive` line"))
            return
        text = self.allow.archives[name]
        if text is None:
            self.system[name] = "no text needed (see the allow-list)"
        elif not os.path.isfile(os.path.join(self.licenses, text)):
            self.system[name] = "text missing"
            self.problems.append(Problem(
                where, f"its license text {text} is not in {self.rel(self.licenses)}/"))
        else:
            self.system[name] = text

    def check_file(self, path, via):
        """Classifies a source file and, through #include "...", its headers."""
        if path in self.checked:
            return
        name = self.name_of(path)
        reqs = classify(header_text(path))
        if name in self.allow.files:
            reqs = [(frozenset([self.allow.files[name]]), "`file` line in the allow-list")]
        elif not reqs:
            cls = self.allow.default_for(name)
            reqs = [(frozenset([cls]), "no notice: `default` line in the allow-list")] \
                if cls else []
        self.checked[path] = (name, reqs)
        if not reqs:
            self.problems.append(Problem(
                name, f"no license notice found, and no `default` line covers it (linked via {via})"))
        for choices, snippet in reqs:
            if not choices & self.allow.classes:
                self.problems.append(Problem(
                    name, f"{' or '.join(sorted(choices))} is not allowed in this program "
                    f"(linked via {via}); text found: \"{snippet}\""))
        with open(path, encoding="utf-8", errors="replace") as f:
            includes = INCLUDE_RE.findall(f.read())
        in_copy = path.startswith(self.copy + os.sep)
        for kind, inc in includes:
            # <...> only in the core's copy: cores put their own folders on
            # the include path (libretro-common's <file/file_path.h>); ours
            # are the system's.
            if kind == "<" and not in_copy:
                continue
            for h in self.resolve_include(path, inc, kind == "<"):
                self.check_file(h, f"{via}, #include in {name}")

    def resolve_include(self, path, inc, angle=False):
        """Next to the including file or in a folder above it (how -Isrc and
        the core's include folders find them), else anywhere in its tree by
        name. Not found: a system header, or one for another platform."""
        tree_root = self.copy if path.startswith(self.copy + os.sep) else self.root
        d = os.path.dirname(path)
        while not angle:
            cand = os.path.normpath(os.path.join(d, inc))
            if os.path.isfile(cand):
                return [cand]
            if d == tree_root or not d.startswith(tree_root):
                break
            d = os.path.dirname(d)
        tree = self.copy_tree if tree_root == self.copy else self.repo_tree
        return tree.find(inc) if tree else []

    def run(self):
        self.link_units()
        if self.verbose:
            for path, (name, reqs) in sorted(self.checked.items(), key=lambda x: x[1][0]):
                classes = "; ".join(" or ".join(sorted(c)) for c, _ in reqs) or "none"
                print(f"  {name}: {classes}")
            for name, text in sorted(self.system.items()):
                print(f"  [system] {name}: {text}")
        return self.problems


def _same(a, b):
    with open(a, "rb") as fa, open(b, "rb") as fb:
        return fa.read() == fb.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--map", required=True, help="the GNU ld map (-Wl,-Map)")
    ap.add_argument("--core", default="gambatte")
    ap.add_argument("--allow", help="the allow-list (default dist/wii/licenses/<core>.allow)")
    ap.add_argument("--licenses", help="the license texts (default dist/wii/licenses)")
    ap.add_argument("--platform", help="build/<platform>/ (default: the map's folder name)")
    ap.add_argument("--root", default=".", help="the repository (default: .)")
    ap.add_argument("--sources-only", action="store_true",
                    help="do not check the system libraries (the PC programs)")
    ap.add_argument("--warn-only", action="store_true", help="report problems, exit 0")
    ap.add_argument("-v", "--verbose", action="store_true", help="list every file and class")
    args = ap.parse_args()
    if not os.path.isfile(args.map):
        print(f"check-licenses: no map {args.map} (build the program first)", file=sys.stderr)
        return 2
    try:
        checker = Checker(args)
        problems = checker.run()
    except (UsageError, FileNotFoundError) as e:
        print(f"check-licenses: {e}" if isinstance(e, FileNotFoundError) else str(e),
              file=sys.stderr)
        return 2
    label = "warning" if args.warn_only else "error"
    for p in problems:
        print(f"check-licenses: {label}: {p}", file=sys.stderr)
    nsys = len(checker.system)
    summary = (f"{args.map}: {len(checker.checked)} source files and headers, "
               f"{nsys} system archives and objects")
    if problems:
        print(f"check-licenses: {summary}: {len(problems)} problem(s)"
              f"{' (warnings only)' if args.warn_only else ''}", file=sys.stderr)
        return 0 if args.warn_only else 1
    print(f"check-licenses: {summary}: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
