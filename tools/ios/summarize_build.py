#!/usr/bin/env python3
import argparse
import collections
import pathlib
import re

FAILED = re.compile(r"^FAILED: (?:\[code=\d+\] )?(.+)$")
PROGRESS = re.compile(r"^\[\d+/\d+\] ")
DIAGNOSTIC = re.compile(r"^(?P<file>[^\s:][^:]*):(?P<line>\d+):(?:\d+:)? (?:fatal )?error: (?P<message>.+)$")
LINKER = re.compile(r"^(ld: .+|Undefined symbols for architecture .+|clang(?:\+\+)?: error: .+)$")
CATEGORIES = (
    ("x86 assembly", re.compile(r"invalid instruction mnemonic|unknown register name|invalid output constraint|invalid input constraint|unrecognized instruction|unknown token in expression|invalid operand for instruction|couldn't allocate output register")),
    ("x86 intrinsics", re.compile(r"immintrin|xmmintrin|emmintrin|smmintrin|x86intrin|cpuid\.h|_mm_|__m128|__m256|__rdtsc|__builtin_ia32|only meant to be used on x86")),
    ("not on iOS", re.compile(r"unavailable: not available on iOS|not available on iOS|is unavailable|AppKit|Cocoa|IOKit|CoreServices|NSWorkspace|crt_externs|DYLD_INSERT|execv|posix_spawn|fork")),
    ("missing header", re.compile(r"file not found")),
    ("link", re.compile(r"^ld: |Undefined symbols")),
)


def component(output):
    match = re.search(r"prx/([^/\s]+)", output)
    if match:
        return match.group(1).split(".dir")[0]
    match = re.search(r"3rdparty/([^/\s]+)", output)
    if match:
        return "3rdparty/" + match.group(1)
    match = re.search(r"([A-Za-z0-9_.+-]+)\.prx\b", output)
    if match:
        return match.group(1)
    return output.split("/")[0]


def category(message):
    for name, pattern in CATEGORIES:
        if pattern.search(message):
            return name
    return "other"


def parse(log):
    failures = collections.OrderedDict()
    current = None
    for raw in log.splitlines():
        line = raw.rstrip()
        failed = FAILED.match(line)
        if failed:
            current = component(failed.group(1))
            failures.setdefault(current, {"steps": 0, "errors": []})
            failures[current]["steps"] += 1
            continue
        if PROGRESS.match(line) or line.startswith("ninja: "):
            current = None
            continue
        if current is None:
            continue
        diagnostic = DIAGNOSTIC.match(line)
        if diagnostic:
            text = f"{diagnostic.group('file')}:{diagnostic.group('line')}: {diagnostic.group('message')}"
            failures[current]["errors"].append(text)
        elif LINKER.match(line):
            failures[current]["errors"].append(line)
    return failures


def main():
    parser = argparse.ArgumentParser(description="Summarize a keep-going iOS build log by library")
    parser.add_argument("log", type=pathlib.Path)
    parser.add_argument("--built", type=pathlib.Path, help="directory holding the NID-patched .prx files")
    parser.add_argument("--root", default="", help="source root to strip from paths")
    args = parser.parse_args()
    log = args.log.read_text(errors="replace")
    if args.root:
        log = log.replace(args.root.rstrip("/") + "/", "")
    failures = parse(log)
    built = sorted(path.stem for path in args.built.glob("*.prx")) if args.built and args.built.is_dir() else []

    counts = collections.Counter()
    for entry in failures.values():
        for error in set(entry["errors"]):
            counts[category(error)] += 1

    print("# iOS library build summary\n")
    print(f"- Libraries built and NID-patched: {len(built)}")
    print(f"- Libraries or dependencies with failed steps: {len(failures)}")
    if counts:
        print("- Distinct errors by kind: " + ", ".join(f"{name} {count}" for name, count in counts.most_common()))
    print()
    if failures:
        print("| Library | Failed steps | Distinct errors | Kinds | First error |")
        print("| --- | --- | --- | --- | --- |")
        for name, entry in sorted(failures.items(), key=lambda item: (-len(set(item[1]["errors"])), item[0])):
            distinct = list(dict.fromkeys(entry["errors"]))
            kinds = ", ".join(sorted({category(error) for error in distinct})) or "-"
            first = distinct[0].replace("|", "\\|") if distinct else "(no compiler diagnostic captured)"
            if len(first) > 220:
                first = first[:217] + "..."
            print(f"| {name} | {entry['steps']} | {len(distinct)} | {kinds} | `{first}` |")
        print()
        print("## Every distinct error\n")
        for name, entry in failures.items():
            distinct = list(dict.fromkeys(entry["errors"]))
            if not distinct:
                continue
            print(f"### {name}\n")
            for error in distinct:
                print(f"- [{category(error)}] `{error}`")
            print()
    if built:
        print("## Built\n")
        print(", ".join(built))


if __name__ == "__main__":
    main()
