#!/usr/bin/env python3
"""Complexity of the ratsnest C++ source. Stdlib only.

Counts decision points (if/for/while/case/catch/&&/||/?) over every function
body in src/, plus 10 for each hotspot: a function whose cyclomatic complexity
exceeds 15 or whose body exceeds 80 lines. Three groups:

  core    the language, the graph, the engine and the tracker's reader
  sounds  src/dsp: the modules and what they share
  tools   the command line, diagnostics, file formats, the plugin

`--check` fails when `core` is over its ceiling in docs/complexity.json. The
other ceiling there, `surface` (modules + inputs + configs: what a patch author
has to learn), is held by tests/test_surface.cpp, which can count them.
Sounds and tools are reported, not limited. No option raises a ceiling: that is
the owner's decision.
"""
import argparse
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "src"
CEILINGS = ROOT / "docs" / "complexity.json"
CC_LIMIT = 15
LEN_LIMIT = 80
# The first prefix that matches a file's path under src/ names its group.
GROUPS = [("graph/lint", "tools"), ("graph/tap", "tools"), ("io/trk_list", "tools"),
          ("io/trk", "core"), ("dsl/", "core"), ("graph/", "core"), ("engine/", "core"),
          ("rt/", "core"), ("dsp/", "sounds"), ("", "tools")]

DECISION = re.compile(r"\b(if|for|while|case|catch)\b|&&|\|\||\?")
KEYWORDS = {"if", "for", "while", "switch", "catch", "return", "sizeof",
            "decltype", "alignof", "static_assert", "noexcept", "requires"}


def strip(text):
    """Blank out comments, string and char literals, keeping line breaks."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("\n" * text.count("\n", i, j))
            i = j
        elif text.startswith('R"', i):
            m = re.match(r'R"([^(]*)\(', text[i:])
            end = text.find(")" + m.group(1) + '"', i) if m else -1
            j = n if end < 0 else end + len(m.group(1)) + 2
            out.append('""' + "\n" * text.count("\n", i, j))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            out.append(c + c)
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def functions(code):
    """Yield (name, body) for each function definition body.

    A '{' opens a function body when the text before it ends with a
    parameter list ')' optionally followed by qualifiers, an initializer
    list, or a trailing return type, and the name before '(' is not a
    control keyword. Lambdas inside a body count toward their enclosing
    function.
    """
    sig = re.compile(
        r"([A-Za-z_~][\w:<>~]*|operator\s*[^\s(]+)\s*\([^;{}]*\)\s*"
        r"(?:const|override|final|noexcept|mutable|->\s*[\w:<>*&\s]+|\s)*"
        r"(?::[^;{}]*)?$")
    depth, i, n = 0, 0, len(code)
    while i < n:
        c = code[i]
        if c == "{":
            head = code[max(0, i - 400):i]
            m = sig.search(head)
            name = m.group(1).split("::")[-1] if m else None
            if m and name not in KEYWORDS:
                d, j = 1, i + 1
                while j < n and d:
                    d += {"{": 1, "}": -1}.get(code[j], 0)
                    j += 1
                yield m.group(1), code[i:j]
                i = j
                continue
            depth += 1
        elif c == "}":
            depth -= 1
        i += 1


def measure():
    """Each group's score, and the hotspots, worst first."""
    score, hotspots = dict.fromkeys(("core", "sounds", "tools"), 0), []
    for path in sorted(SRC.rglob("*")):
        if path.suffix not in {".cpp", ".h"}:
            continue
        name = path.relative_to(SRC).as_posix()
        group = next(g for prefix, g in GROUPS if name.startswith(prefix))
        for function, body in functions(strip(path.read_text())):
            d = len(DECISION.findall(body))
            lines = sum(1 for line in body.splitlines() if line.strip())
            hot = d + 1 > CC_LIMIT or lines > LEN_LIMIT
            score[group] += d + 10 * hot
            if hot:
                hotspots.append((d + 1, lines, f"src/{name}:{function}"))
    return score, sorted(hotspots, reverse=True)


def main(argv):
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--hotspots", action="store_true", help="list the hotspots, worst first")
    ap.add_argument("--check", action="store_true", help="fail when core is over its ceiling")
    args = ap.parse_args(argv)
    score, hot = measure()
    ceiling = json.loads(CEILINGS.read_text())["core"]
    print(f"core {score['core']} of {ceiling}   sounds {score['sounds']}   "
          f"tools {score['tools']}   hotspots {len(hot)}")
    if args.hotspots:
        for cc, lines, where in hot:
            print(f"  cc {cc:4d}  lines {lines:4d}  {where}")
    if args.check and score["core"] > ceiling:
        print("FAIL: core is over its ceiling. Simplify or remove something in the same "
              "change; raising the ceiling is the owner's decision.")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
