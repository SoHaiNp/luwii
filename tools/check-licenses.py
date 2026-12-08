#!/usr/bin/env python3
"""Checks the licenses of everything linked into a program, from its link
map (#54). Made after #50, where Gambatte's GPL-3.0 cc_resampler.c and .h
were found inside a GPL-2.0-only core only by reading headers by hand.

    tools/check-licenses.py --map build/wii/luwii.elf.map --core gambatte --core fceumm
    tools/check-licenses.py --map build/linux/luwii-sdl2.map --core gambatte \\
        --core fceumm --sources-only --warn-only

One program holds several cores (#115): give --core once for each.

What it does:
  - reads the GNU ld map (-Wl,-Map): the objects given on the command line
    and the archive members the linker pulled in. Every archive of the
    repository that the map loads must show at least one member, and a
    member line it cannot read is an error: a map read wrong must never
    pass as "nothing to check";
  - maps each one back to the file it was compiled from. Only known places
    are trusted: build/<platform>/obj/X.o (its .d file names the source and
    every header it used), members of build/<platform>/libluwii_core.a (the
    same objects), members of build/lib/<platform>/lib<core>_libretro*.a
    (the object of that name in the core's copy,
    build/cores/<core>/<platform>/, overrides included). Any other object
    or archive of the repository fails, as does a member it cannot trace;
  - follows each file's includes: the .d file's headers (exact), and
    #include "..." (and, in the core's copy, which has no .d files,
    #include <...>) by name;
  - classifies each file: an SPDX-License-Identifier, else known phrases in
    the leading comments (GPL and LGPL with their versions, MIT, BSD, zlib,
    ISC, ZPL, MPL, Apache, non-commercial, public domain); and, anywhere in
    the file, red flags (a GPL version 3, non-commercial terms), even after
    the code or next to an SPDX tag. A file with no class found takes its
    project's license (`default` lines) only if it has no license-like word
    at all; otherwise it fails as "license notice not recognised";
  - compares the classes with the cores' allow-lists,
    dist/wii/licenses/<core>.allow: a class is allowed only if every
    core's list has it (the program must meet each core's license); a class
    not allowed fails, naming the file and the text found. Two notices need both allowed; an SPDX
    "A OR B" needs one;
  - system archives and objects must be under $DEVKITPRO (default
    /opt/devkitpro), each matched by its path there to an `archive` line
    naming its license text in dist/wii/licenses/, and the text must be
    there. A new one, or one from anywhere else, fails.

Each core's copy is read, not the submodule: it is what was compiled.
Files are named by where they come from (cores/<core>/...,
cores/overrides/<core>/..., src/...); a copied file that matches neither is
named by its path in build/.

--sources-only skips the system libraries (for the Linux programs, which
link the PC's shared libraries and are not distributed); --warn-only prints
the problems but exits 0. Exit status: 0 OK, 1 a license problem, 2 an
error (no map, a file that cannot be read, a bad allow-list line, a map it
cannot read).

The allow-list format is described in dist/wii/licenses/gambatte.allow.

Python standard library only.
"""
import argparse
import os
import re
import sys

SOURCE_EXTS = (".c", ".cpp", ".cc", ".cxx", ".S", ".s")
HEADER_LINES = 300  # a header notice further down is not looked for
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*(["<])([^">]+)[">]', re.M)
# A file with one of these and no class found has a notice the check does
# not know: it must not fall back to its project's `default`.
LICENSE_WORDS = re.compile(
    r"licen[cs]|copyright|\bGPL|commercial|rights reserved|SPDX|warranty|public domain|"
    r"redistribut|\bsold\b|personal use|confidential|proprietary", re.I)


class UsageError(Exception):
    """A map, file or allow-list that cannot be read: exit status 2."""


class Problem:
    """One reason the check fails: a file (or archive) and what was found."""

    def __init__(self, where, message):
        self.where = where
        self.message = message

    def __str__(self):
        return f"{self.where}: {self.message}"


def read_text(path):
    # utf-8-sig: a byte order mark must not hide the first comment.
    with open(path, encoding="utf-8-sig", errors="replace") as f:
        return f.read()


# ---- The link map -----------------------------------------------------------

MEMBER_RE = re.compile(r"^(\S+?\.a)\(([^()\s]+)\)")
# An "as needed" shared library line: "libstdc++.so.6   x.a(y.o) (symbol)".
AS_NEEDED_RE = re.compile(r"^\S+\.so(?:\.\d+)*\s")


def parse_map(path):
    """Returns (members, objects, archives): the archive members pulled in,
    as (archive, member) pairs; the plain objects and shared libraries
    loaded; the archives loaded (LOAD lines), all in map order.

    Section titles are translated with ld's locale (a Portuguese map says
    "Membro de arquivo incluído..."), so none is relied on: members are the
    lines that start with "archive.a(member)" before the first LOAD line;
    the lines under them, and the discarded sections, are indented. A line
    there that names an archive member in another shape is an error."""
    members, objects, archives = [], [], []
    seen = set()
    text = read_text(path)
    first_load = text.find("\nLOAD ")
    head = text[:first_load if first_load >= 0 else len(text)]
    for n, line in enumerate(head.splitlines(), 1):
        m = MEMBER_RE.match(line)
        if m:
            if (m.group(1), m.group(2)) not in seen:
                seen.add((m.group(1), m.group(2)))
                members.append((m.group(1), m.group(2)))
        elif line[:1].strip() and re.search(r"\.a\s*\(", line) and not AS_NEEDED_RE.match(line):
            raise UsageError(f"check-licenses: {path}:{n}: an archive member line it cannot "
                             f"read: {line.strip()}")
    for m in re.finditer(r"^LOAD (.+)$", text, re.M):
        p = m.group(1).strip()
        if p in seen:
            continue
        seen.add(p)
        (archives if p.endswith(".a") else objects).append(p)
    if not objects:
        raise UsageError(f"check-licenses: {path}: no LOAD lines: not a GNU ld map?")
    return members, objects, archives


def parse_deps(path):
    """A gcc -MMD .d file: the first rule's prerequisites (the source, then
    the headers it used), or None without one."""
    if not os.path.isfile(path):
        return None
    rule = read_text(path).replace("\\\n", " ").split("\n", 1)[0]
    if ":" not in rule:
        return None
    return rule.split(":", 1)[1].split()


# ---- Classifying a file -----------------------------------------------------

def _strip_comment_markers(lines):
    text = " ".join(re.sub(r"^[\s*/]+|\*/\s*$", "", x) for x in lines)
    return re.sub(r"\s+", " ", text).strip()


def header_lines(text):
    """The comment lines at the top of a source file: every comment before
    the first line of code (preprocessor lines and blank lines do not end
    the header), within the first HEADER_LINES lines."""
    out, in_block = [], False
    for line in text.splitlines()[:HEADER_LINES]:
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
    return out


def whole_text(text):
    """The whole file as one line, comment markers gone and words cut by a
    hyphen at the end of a line joined ("Li-" / "* cense")."""
    text = re.sub(r"(\w)-[ \t]*\n[\s*/]*(\w)", r"\1\2", text)
    return _strip_comment_markers(text.splitlines())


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
SPDX_TOKEN = re.compile(r"\(|\)|[A-Za-z0-9.+-]+")
# MAME's per-file tag: "license:" then an SPDX id, no space between, at the
# start of a comment line.
MAME_TAG = re.compile(r"^\s*(?:/[/*]+|\*)?\s*license:([A-Za-z0-9.+-]+)(?=\s|\*/|$)")


def spdx_requirements(expr, snippet):
    """An SPDX expression as requirements: "A OR B" one requirement with two
    choices, "A AND B" two. It ends at the first word that cannot continue
    it (a comment going on after the tag on the same line). Parentheses are
    flattened, good enough for the expressions source headers carry."""
    tokens, want_id = [], True
    for tok in SPDX_TOKEN.findall(expr):
        if tok in ("(", ")"):
            continue
        if want_id:
            tokens.append(tok)
            want_id = False
        elif tok in ("AND", "OR", "WITH"):
            tokens.append(tok)
            want_id = True
        else:
            break
    reqs = []
    for part in " ".join(tokens).split(" AND "):
        choices = set()
        for alt in part.split(" OR "):
            base, _, exc = alt.strip().partition(" WITH ")
            if not base:
                continue
            name = SPDX_IDS.get(base.lower(), base)
            choices.add(f"{name} WITH {exc}" if exc else name)
        if choices:
            reqs.append((frozenset(choices), snippet))
    return reqs


def _gnu_version(text, end, family):
    """The version after a "GNU ... General Public License" phrase ending at
    `end`, and whether a later version is allowed, as a class name; the
    family alone (never allowed) when no version is said near it."""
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


def _zpl(text, end):
    v = re.match(r"\W{0,3}(?:\(ZPL\)\W{0,2})?(?:Version\s*|v)?(\d\.\d)", text[end:end + 40], re.I)
    return f"ZPL-{v.group(1)}" if v and v.group(1).startswith("2.") else "ZPL"


GNU_LICENSE = r"General\s+Public\s+Licen[cs]e"
# (regex, class or function of the match and the text): every match is one
# requirement. Read in the leading comments only.
PHRASES = [
    (re.compile(r"GNU\s+(?:Lesser|Library)\s+" + GNU_LICENSE, re.I),
     lambda m, t: _gnu_version(t, m.end(), "LGPL")),
    (re.compile(r"GNU\s+Affero\s+" + GNU_LICENSE, re.I),
     lambda m, t: _gnu_version(t, m.end(), "AGPL")),
    (re.compile(r"(?<!Lesser )(?<!Library )(?<!Affero )GNU\s+" + GNU_LICENSE, re.I),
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
    # ZPL 1.x is not GPL-compatible: ZPL-2.x only when it says so.
    (re.compile(r"Zope Public Licen[cs]e", re.I), lambda m, t: _zpl(t, m.end())),
    (re.compile(r"Mozilla Public Licen[cs]e", re.I), "MPL-2.0"),
    (re.compile(r"Apache[\s-]+(?:Licen[cs]e|2\.0)", re.I), "Apache-2.0"),
    (re.compile(r"\bnon-?commercial\b|not for commercial|may not be sold", re.I), "NonCommercial"),
    (re.compile(r"Creative Commons", re.I), "CC"),
    (re.compile(r"\bpublic domain\b", re.I), "public-domain"),
]


def _gpl3_class(m, text):
    family = (m.group("fam") or "").upper() + "GPL"
    after = text[m.end():m.end() + 120]
    later = m.group(0).endswith("+") or re.match(r"\s*(?:-or-later|or later|or any later)",
                                                  after, re.I)
    return f"{family}-3.0-{'or-later' if later else 'only'}"


def _gnu_gpl3(m, text):
    fam = (m.group("fam") or "").strip().lower()
    family = {"lesser": "LGPL", "library": "LGPL", "affero": "AGPL"}.get(fam, "GPL")
    after = text[m.end():m.end() + 120]
    later = re.search(r"or later|any later|\(at your option\)", after, re.I)
    return f"{family}-3.0-{'or-later' if later else 'only'}"


# Red flags, looked for in the whole file (code and comments, a notice
# after the code included), whatever its header or SPDX tag says.
RED_FLAGS = [
    # GPLv3, GPL v3, GPL-3.0+, LGPLv3, "the GPL, version 3", "GNU GPL version 3".
    (re.compile(r"\b(?P<fam>A|L)?GPL\s*[-,]?\s*(?:v(?:ersion)?\.?\s*)?3(?:\.0)?\b\+?", re.I),
     _gpl3_class),
    # A GNU license whose first version said, within 400 characters, is 3.
    (re.compile(r"GNU\s+(?P<fam>Lesser\s+|Library\s+|Affero\s+)?(?:" + GNU_LICENSE + r"|GPL)\b"
                r"(?:(?!\bversion\b|\bv\d).){0,400}?\b(?:version\s*|v)3\b", re.I), _gnu_gpl3),
    (re.compile(r"\bnon[\s-]?commercial\b|\b(?:not|no)\b[^.;]{0,60}\bcommercial\b|"
                r"\bBY-NC\b|(?:cannot|can not|may not|must not)\s+be\s+sold|personal use only",
                re.I), "NonCommercial"),
]


def file_requirements(text):
    """The license requirements a file's text states, as a list of
    (choices, snippet): its SPDX tags, else its header's phrases, plus the
    red flags found anywhere in it."""
    reqs, seen = [], set()

    def add(names, snippet):
        key = frozenset(names)
        if key not in seen:
            seen.add(key)
            reqs.append((key, snippet))

    lines = header_lines(text)
    spdx = [m.group(1) for m in (re.search(r"SPDX-License-Identifier:\s*(.*)", x) for x in lines)
            if m]
    # MAME's tag, "license:BSD-3-Clause" (FCEUmm's pic16c5x, #15), read as
    # SPDX; a looser marker than SPDX's, so the header's phrases still count.
    mame = [m.group(1) for m in (MAME_TAG.search(x) for x in lines) if m]
    for expr in spdx + mame:
        for choices, snip in spdx_requirements(expr, f"SPDX-License-Identifier: {expr.strip()}"):
            add(choices, snip)
    if not spdx:
        head = _strip_comment_markers(lines)
        found = []
        for regex, cls in PHRASES:
            for m in regex.finditer(head):
                found.append((cls(m, head) if callable(cls) else cls, _snippet(head, m)))
        # The FSF's notice names its license again with no version ("See the
        # GNU General Public License for more details", "You should have
        # received a copy of the GNU ..."): a bare family is that reference
        # when the same header gives the family's version (#15, FCEUmm), and
        # a requirement of its own (never allowed) only when it does not.
        versioned = {c.split("-", 1)[0] for c, _ in found if c.startswith(("GPL-", "LGPL-", "AGPL-"))}
        for cls, snippet in found:
            if cls not in versioned:
                add([cls], snippet)
    for choices, snippet in red_flags(text):
        add(choices, snippet)
    return reqs


# A license family named with no version: never allowed, and what a `file`
# line may decide.
BARE_FAMILIES = frozenset({"GPL", "LGPL", "AGPL"})


def red_flags(text):
    """The red flags anywhere in the file, as requirements."""
    whole = whole_text(text)
    return [(frozenset([cls(m, whole) if callable(cls) else cls]), _snippet(whole, m))
            for regex, cls in RED_FLAGS for m in regex.finditer(whole)]


def _snippet(text, m):
    # Long enough after a GNU license's name to show its version.
    tail = 160 if "public" in m.group(0).lower() else 60
    return text[max(0, m.start() - 40):min(len(text), m.end() + tail)].strip()


# ---- The allow-list ---------------------------------------------------------

class AllowList:
    """dist/wii/licenses/<core>.allow (format in that file), one per core of
    the program (#115): a class is allowed only if every core's list allows
    it (the program meets each core's license); the other lines add up."""

    def __init__(self, paths):
        self.paths = list(paths)
        self.classes = None
        self.defaults = []  # (path prefix, class), longest first
        self.archives = []  # (regex of the path under $DEVKITPRO, text or None)
        self.files = {}     # source path -> class, decided one by one
        self.files_used = set()
        for path in self.paths:
            self._read(path)
        self.classes = self.classes or set()
        self.defaults.sort(key=lambda d: -len(d[0]))

    def _read(self, path):
        classes = set()
        for n, raw in enumerate(read_text(path).splitlines(), 1):
            line = raw.split("#", 1)[0].split()
            if not line:
                continue
            kind, args = line[0], line[1:]
            ok = ((kind == "allow" and args) or
                  (kind == "default" and len(args) == 2 and args[0].endswith("/")) or
                  (kind == "archive" and len(args) == 2) or
                  (kind == "file" and len(args) == 2 and not args[0].endswith("/")))
            if not ok:
                raise UsageError(f"check-licenses: {path}:{n}: cannot read (see the format at "
                                 f"the top of gambatte.allow): {raw.strip()}")
            if kind == "allow":
                classes.update(args)
            elif kind == "default":
                self.defaults.append((args[0], args[1]))
            elif kind == "file":
                self.files[args[0]] = args[1]
            else:
                # "*" stands for one folder name (a GCC version), never a "/".
                rx = re.compile("^" + "[^/]*".join(re.escape(p) for p in args[0].split("*")) + "$")
                self.archives.append((rx, None if args[1] == "none" else args[1]))
        self.classes = classes if self.classes is None else self.classes & classes

    def file_for(self, name):
        """The class a `file` line gives this source file, or None."""
        cls = self.files.get(name)
        if cls:
            self.files_used.add(name)
        return cls

    def default_for(self, name):
        for prefix, cls in self.defaults:
            if name.startswith(prefix):
                return cls
        return None

    def archive(self, rel):
        """(True, text or None) for a path under $DEVKITPRO with a line."""
        for rx, text in self.archives:
            if rx.match(rel):
                return True, text
        return False, None


# ---- From the map to the source files ---------------------------------------

class Tree:
    """A tree of files, for finding objects and resolving includes by name:
    the core's copy, build/<platform>/obj, or the repository's own folders."""

    def __init__(self, root, dirs=None):
        self.by_name = {}
        for top in (dirs or ["."]):
            for dirpath, dirnames, filenames in os.walk(os.path.join(root, top)):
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
        self.cores = args.core or ["gambatte"]
        self.map = args.map
        self.platform = args.platform or os.path.basename(
            os.path.dirname(os.path.abspath(args.map)))
        self.allow = AllowList(args.allow or [os.path.join(
            self.root, "dist/wii/licenses", f"{c}.allow") for c in self.cores])
        self.licenses = args.licenses or os.path.join(self.root, "dist/wii/licenses")
        self.devkitpro = os.path.normpath(
            args.devkitpro or os.environ.get("DEVKITPRO") or "/opt/devkitpro")
        self.sources_only = args.sources_only
        self.verbose = args.verbose
        self.problems = []
        # Each core's copy, where its objects were compiled.
        self.copies = {c: os.path.join(self.root, "build/cores", c, self.platform)
                       for c in self.cores}
        self.obj_dir = os.path.join(self.root, "build", self.platform, "obj")
        self.repo_tree = Tree(self.root, [d for d in ("src", "third_party")
                                          if os.path.isdir(os.path.join(self.root, d))])
        self.copy_trees = {c: Tree(d) if os.path.isdir(d) else None
                           for c, d in self.copies.items()}
        self.obj_tree = None  # build/<platform>/obj, made when first needed
        self.checked = {}  # absolute path -> (name, requirements)
        self.system = {}   # system archive or object -> its text

    def rel(self, path):
        return os.path.relpath(path, self.root)

    def allow_names(self):
        return ", ".join(self.rel(p) for p in self.allow.paths)

    def copy_of(self, path):
        """The core whose copy holds path, or None."""
        for c, d in self.copies.items():
            if self.inside(path, d):
                return c
        return None

    @staticmethod
    def inside(path, folder):
        return path.startswith(folder + os.sep)

    def full(self, path):
        return os.path.normpath(path if os.path.isabs(path) else os.path.join(self.root, path))

    def name_of(self, path):
        """Where a file comes from: for the core's copy, the override or the
        submodule file it was copied from; otherwise its path in the repo."""
        core = self.copy_of(path)
        if core:
            sub = os.path.relpath(path, self.copies[core])
            for origin in (f"cores/overrides/{core}/{sub}", f"cores/{core}/{sub}"):
                full = os.path.join(self.root, origin)
                if os.path.isfile(full) and _same(full, path):
                    return origin
            return self.rel(path)  # changed or made by the build: named as built
        return self.rel(path)

    def link_units(self):
        """Checks every object and archive member in the map: ours through
        their source files, the system's through the allow-list."""
        members, objects, archives = parse_map(self.map)
        with_members = {self.full(a) for a, _ in members}
        for a in archives:
            if self.inside(self.full(a), self.root) and self.full(a) not in with_members:
                self.problems.append(Problem(a, "loaded, but no member of it found in the "
                                             "map: a line the check could not read?"))
        units = [(obj, obj, None) for obj in objects]
        units += [(f"{archive}({member})", archive, member) for archive, member in members]
        for where, path, member in units:
            full = self.full(path)
            if not self.inside(full, self.root):
                self.check_system(where, full)
            elif member is None:
                if self.inside(full, self.obj_dir):
                    self.check_object(full, where)
                else:
                    self.problems.append(Problem(where, f"an object outside build/"
                                                 f"{self.platform}/obj: the check does not "
                                                 "know where it comes from"))
            else:
                objs = self.member_objects(full, member, where)
                if objs == []:
                    self.problems.append(Problem(
                        where, "its object is not in build/: cannot tell which file it "
                        "was compiled from"))
                for o in objs or []:
                    self.check_object(o, where)

    def member_objects(self, archive, member, where):
        """The objects named like an archive member, for the archives the
        build makes: the core's libraries (in the core's copy) and
        libluwii_core.a (in build/<platform>/obj). Any other archive of the
        repository fails (None). Two objects of the same name are both
        checked."""
        rel = self.rel(archive)
        for core in self.cores:
            if rel in (f"build/lib/{self.platform}/lib{core}_libretro.a",
                       f"build/lib/{self.platform}/lib{core}_libretro_common.a"):
                tree = self.copy_trees[core]
                return tree.find(member) if tree else []
        if rel == f"build/{self.platform}/libluwii_core.a":
            if self.obj_tree is None:
                self.obj_tree = Tree(self.obj_dir)
            return self.obj_tree.find(member)
        self.problems.append(Problem(where, "an archive of the repository the check does not "
                                     "know: only the cores' libraries (of --core) and "
                                     "libluwii_core.a are "
                                     "traced to their sources"))
        return None

    def check_object(self, obj, where):
        """An object of ours: its source and headers from its .d file when
        the build wrote one (our objects); else the source next to it (the
        core's copy) with the same name, every such source if several."""
        stem = os.path.splitext(obj)[0]
        deps = parse_deps(stem + ".d")
        if deps:
            files = [f for f in (self.full(d) for d in deps) if self.inside(f, self.root)]
            if not files or not os.path.isfile(files[0]):
                self.problems.append(Problem(where, f"{self.rel(stem)}.d does not name a "
                                             "source file that exists"))
                return
            self.check_file(files[0], where)
            for h in files[1:]:
                if os.path.isfile(h):
                    self.check_file(h, f"{where}, by its .d file")
            return
        if self.inside(obj, self.obj_dir):
            stem = os.path.join(self.root, os.path.relpath(stem, self.obj_dir))
        sources = [stem + ext for ext in SOURCE_EXTS if os.path.isfile(stem + ext)]
        if not sources:
            self.problems.append(Problem(where, f"no source file for {self.rel(obj)} "
                                         f"(looked for {', '.join(SOURCE_EXTS)})"))
        for src in sources:
            self.check_file(src, where)

    def check_system(self, where, full):
        if full in self.system:
            return
        if self.sources_only:
            self.system[full] = "not checked (--sources-only)"
            return
        if not self.inside(full, self.devkitpro):
            self.system[full] = "outside $DEVKITPRO"
            self.problems.append(Problem(where, f"a library from outside {self.devkitpro} and "
                                         "the repository: the check cannot tell what it is"))
            return
        rel = os.path.relpath(full, self.devkitpro)
        known, text = self.allow.archive(rel)
        if not known:
            self.system[full] = "unknown"
            self.problems.append(Problem(
                where, f"system archive or object {rel} (under $DEVKITPRO) is not in "
                f"{self.allow_names()}: add its license text to dist/wii/licenses/ "
                "and an `archive` line"))
        elif text is None:
            self.system[full] = "no text needed (see the allow-list)"
        elif not os.path.isfile(os.path.join(self.licenses, text)):
            self.system[full] = "text missing"
            self.problems.append(Problem(
                where, f"its license text {text} is not in {self.rel(self.licenses)}/"))
        else:
            self.system[full] = text

    def check_file(self, path, via):
        """Classifies a source file and the headers it includes."""
        if path in self.checked:
            return
        name = self.name_of(path)
        text = read_text(path)
        decided = self.allow.file_for(name)
        reqs = file_requirements(text)
        if decided:
            # Its notice decided by hand (the reason is in the allow-list): it
            # stands for what the check cannot read (no class, or a bare "GPL"
            # with no version). Any license it does read, and the red flags,
            # still count.
            reqs = [(frozenset([decided]), "`file` line in the allow-list")] + [
                (c, s) for c, s in reqs if not c <= BARE_FAMILIES]
        if not reqs:
            words = LICENSE_WORDS.search(text)
            cls = self.allow.default_for(name)
            if words:
                found = re.sub(r"\s+", " ", text[max(0, words.start() - 40):words.end() + 60])
                self.problems.append(Problem(
                    name, f"license notice not recognised (linked via {via}); text found: "
                    f"\"{found.strip()}\": give it an SPDX-License-Identifier, or teach "
                    "tools/check-licenses.py the wording"))
            elif cls:
                reqs = [(frozenset([cls]), "no notice: `default` line in the allow-list")]
            else:
                self.problems.append(Problem(
                    name, f"no license notice found, and no `default` line covers it "
                    f"(linked via {via})"))
        self.checked[path] = (name, reqs)
        for choices, snippet in reqs:
            if not choices & self.allow.classes:
                self.problems.append(Problem(
                    name, f"{' or '.join(sorted(choices))} is not allowed in this program "
                    f"(linked via {via}); text found: \"{snippet}\""))
        in_copy = self.copy_of(path) is not None
        for kind, inc in INCLUDE_RE.findall(text):
            # <...> only in the core's copy, which has no .d files: cores put
            # their own folders on the include path (libretro-common's
            # <file/file_path.h>). Ours come from the .d files.
            if kind == "<" and not in_copy:
                continue
            for h in self.resolve_include(path, inc, kind == "<"):
                self.check_file(h, f"{via}, #include in {name}")

    def resolve_include(self, path, inc, angle=False):
        """Next to the including file or in a folder above it (how -Isrc and
        the core's include folders find them), else anywhere in its tree by
        name. Not found: a system header, or one for another platform."""
        core = self.copy_of(path)
        tree_root = self.copies[core] if core else self.root
        d = os.path.dirname(path)
        while not angle:
            cand = os.path.normpath(os.path.join(d, inc))
            if os.path.isfile(cand):
                return [cand]
            if d == tree_root or not d.startswith(tree_root):
                break
            d = os.path.dirname(d)
        tree = self.copy_trees[core] if core else self.repo_tree
        return tree.find(inc) if tree else []

    def run(self):
        self.link_units()
        for name in sorted(set(self.allow.files) - self.allow.files_used):
            self.problems.append(Problem(
                name, f"a `file` line in {self.allow_names()} names a file this program "
                "does not link: remove it"))
        if self.verbose:
            for path, (name, reqs) in sorted(self.checked.items(), key=lambda x: x[1][0]):
                classes = "; ".join(" or ".join(sorted(c)) for c, _ in reqs) or "none"
                print(f"  {name}: {classes}")
            for full, text in sorted(self.system.items()):
                shown = os.path.relpath(full, self.devkitpro) \
                    if self.inside(full, self.devkitpro) else full
                print(f"  [system] {shown}: {text}")
        return self.problems


def _same(a, b):
    with open(a, "rb") as fa, open(b, "rb") as fb:
        return fa.read() == fb.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--map", required=True, help="the GNU ld map (-Wl,-Map)")
    ap.add_argument("--core", action="append",
                    help="a core linked into the program, once per core (default: gambatte)")
    ap.add_argument("--allow", action="append",
                    help="an allow-list, once per list (default: dist/wii/licenses/<core>.allow "
                    "for each --core)")
    ap.add_argument("--licenses", help="the license texts (default dist/wii/licenses)")
    ap.add_argument("--platform", help="build/<platform>/ (default: the map's folder name)")
    ap.add_argument("--devkitpro", help="where system libraries may come from "
                    "(default $DEVKITPRO, else /opt/devkitpro)")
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
    except UsageError as e:
        print(str(e), file=sys.stderr)
        return 2
    except (OSError, UnicodeError) as e:
        print(f"check-licenses: {e}", file=sys.stderr)
        return 2
    label = "warning" if args.warn_only else "error"
    for p in problems:
        print(f"check-licenses: {label}: {p}", file=sys.stderr)
    summary = (f"{args.map}: {len(checker.checked)} source files and headers, "
               f"{len(checker.system)} system archives and objects")
    if problems:
        print(f"check-licenses: {summary}: {len(problems)} problem(s)"
              f"{' (warnings only)' if args.warn_only else ''}", file=sys.stderr)
        return 0 if args.warn_only else 1
    print(f"check-licenses: {summary}: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
