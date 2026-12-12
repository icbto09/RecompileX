#!/usr/bin/env python3
import argparse
import json
import pathlib
import re
import shlex
import subprocess
import sys

TARGET_DEFINES = {
    "__APPLE__": 1,
    "__MACH__": 1,
    "ANYPS5_IOS": 1,
    "TARGET_OS_IOS": 1,
    "TARGET_OS_IPHONE": 1,
    "__aarch64__": 1,
    "__arm64__": 1,
    "__LP64__": 1,
    "__clang__": 1,
    "__GNUC__": 1,
    "__cplusplus": 1,
    "_WIN32": 0,
    "_WIN64": 0,
    "_MSC_VER": 0,
    "__MINGW32__": 0,
    "__linux__": 0,
    "__ANDROID__": 0,
    "__EMSCRIPTEN__": 0,
    "APS5_WASM_EXPORT_SCAN": 0,
    "__x86_64__": 0,
    "__i386__": 0,
    "_M_X64": 0,
    "__FreeBSD__": 0,
    "_LIBCPP_VERSION": 1,
    "__GLIBCXX__": 0,
    "APS5_MQUEUE_TESTING": 0,
    "APS5_SLEEP_HOLD_TESTING": 0,
}

COUNTERPART_OVERRIDES = {
    "libc_printf_nid_postfix": "vprintf_nid_postfix",
    "sceAudioPropagationReportApi": "AudioPropagationReportApiV_nid_no_patch",
}

DECLARATION = re.compile(r"\bAPS5_VABI\s*(\**)\s*([A-Za-z_]\w*)\s*\(")
SKIP_WORDS = re.compile(r"\b(typedef|using|friend|static|inline|constexpr|consteval|virtual|operator|template|return|throw)\b")


def strip_comments(text):
    result = []
    index = 0
    length = len(text)
    while index < length:
        character = text[index]
        if text.startswith("//", index):
            end = text.find("\n", index)
            index = length if end < 0 else end
            continue
        if text.startswith("/*", index):
            end = text.find("*/", index + 2)
            segment = text[index:length if end < 0 else end + 2]
            result.append("\n" * segment.count("\n"))
            index = length if end < 0 else end + 2
            continue
        if character in "\"'":
            if character == '"' and index > 0 and text[index - 1] == "R":
                match = re.match(r'"([^(\s]*)\(', text[index:])
                if match:
                    terminator = ")" + match.group(1) + '"'
                    end = text.find(terminator, index + len(match.group(0)))
                    end = length if end < 0 else end + len(terminator)
                    result.append(text[index:end])
                    index = end
                    continue
            end = index + 1
            while end < length and text[end] != character:
                if text[end] == "\\":
                    end += 1
                elif text[end] == "\n":
                    break
                end += 1
            result.append(text[index:end + 1])
            index = end + 1
            continue
        result.append(character)
        index += 1
    return "".join(result)


def evaluate_condition(expression):
    unknown = False

    def defined(match):
        nonlocal unknown
        name = match.group(1) or match.group(2)
        if name in TARGET_DEFINES:
            return " 1 " if TARGET_DEFINES[name] else " 0 "
        unknown = True
        return " 0 "

    text = re.sub(r"defined\s*\(\s*(\w+)\s*\)|defined\s+(\w+)", defined, expression)

    def identifier(match):
        nonlocal unknown
        name = match.group(0)
        if name in ("and", "or", "not"):
            return name
        if name in TARGET_DEFINES:
            return str(TARGET_DEFINES[name])
        unknown = True
        return "0"

    text = re.sub(r"\b[A-Za-z_]\w*\b", identifier, text)
    text = text.replace("&&", " and ").replace("||", " or ").replace("!=", " __ne__ ").replace("!", " not ").replace(" __ne__ ", "!=")
    text = re.sub(r"(\d+)[uUlL]+\b", r"\1", text)
    if unknown:
        return None
    try:
        return bool(eval(text, {"__builtins__": {}}, {}))
    except Exception:
        return None


def preprocess(text):
    lines = text.replace("\\\n", " ").split("\n")
    output = []
    stack = []
    for line in lines:
        stripped = line.strip()
        directive = re.match(r"#\s*(\w+)\s*(.*)", stripped)
        active = all(frame["active"] for frame in stack)
        if directive:
            name, rest = directive.group(1), directive.group(2)
            if name in ("if", "ifdef", "ifndef"):
                if name == "ifdef":
                    value = evaluate_condition(f"defined({rest.split()[0]})") if rest else None
                elif name == "ifndef":
                    value = evaluate_condition(f"!defined({rest.split()[0]})") if rest else None
                else:
                    value = evaluate_condition(rest)
                stack.append({"active": value is not False, "taken": value is True, "known": value is not None})
            elif name == "elif" and stack:
                frame = stack[-1]
                if frame["taken"]:
                    frame["active"] = False
                else:
                    value = evaluate_condition(rest)
                    frame["active"] = value is not False
                    frame["taken"] = value is True
                    frame["known"] = frame["known"] and value is not None
            elif name == "else" and stack:
                frame = stack[-1]
                frame["active"] = not frame["taken"] or not frame["known"]
                frame["taken"] = True
            elif name == "endif" and stack:
                stack.pop()
            output.append("")
            continue
        output.append(line if active else "")
    return "\n".join(output)


def matching_paren(text, start):
    depth = 0
    for index in range(start, len(text)):
        if text[index] == "(":
            depth += 1
        elif text[index] == ")":
            depth -= 1
            if depth == 0:
                return index
    return -1


def split_parameters(text):
    parameters = []
    depth = 0
    current = []
    for character in text:
        if character in "(<[{":
            depth += 1
        elif character in ")>]}":
            depth -= 1
        if character == "," and depth == 0:
            parameters.append("".join(current).strip())
            current = []
        else:
            current.append(character)
    last = "".join(current).strip()
    if last and last != "void":
        parameters.append(last)
    return parameters


def scan_declarations(text, path):
    text = preprocess(strip_comments(text))
    declarations = []
    stack = []
    statement = []

    def analyze(body, externc_statement):
        in_externc = externc_statement or any(kind == "externc" for kind, _ in stack)
        if not in_externc or any(kind in ("block", "anonymous") for kind, _ in stack):
            return
        flat = " ".join(body.split())
        for match in DECLARATION.finditer(flat):
            prefix = flat[:match.start()]
            if SKIP_WORDS.search(prefix.split(";")[-1]):
                return
            if "(" in prefix.replace("extern \"C\"", ""):
                return
            open_paren = match.end() - 1
            close = matching_paren(flat, open_paren)
            if close < 0:
                return
            parameters = split_parameters(flat[open_paren + 1:close])
            namespaces = [name for kind, name in stack if kind == "namespace" and name]
            returns = re.sub(r'extern\s+"C"', "", prefix).strip()
            declarations.append({
                "name": match.group(2),
                "returns": returns + match.group(1),
                "qualified": "::".join(namespaces + [match.group(2)]),
                "parameters": parameters,
                "variadic": any(parameter == "..." or parameter.endswith("...") for parameter in parameters),
                "header": str(path),
            })
            return

    index = 0
    while index < len(text):
        character = text[index]
        if character in "\"'":
            end = index + 1
            while end < len(text) and text[end] != character:
                if text[end] == "\\":
                    end += 1
                end += 1
            statement.append(text[index:end + 1])
            index = end + 1
            continue
        if character == "{":
            body = "".join(statement)
            head = " ".join(body.split())
            if re.search(r'extern\s+"C(\+\+)?"\s*$', head):
                stack.append(("externc", None))
            elif re.search(r"(?:^|[\s;}])(?:inline\s+)?namespace\s*$", head):
                stack.append(("anonymous", None))
            elif match := re.search(r"(?:^|[\s;}])(?:inline\s+)?namespace\s+([\w:]+)\s*$", head):
                for part in match.group(1).split("::"):
                    stack.append(("namespace", part))
                stack.append(("group", len(match.group(1).split("::"))))
            else:
                analyze(body, head.startswith('extern "C"'))
                stack.append(("block", None))
            statement = []
        elif character == "}":
            if stack:
                kind, value = stack.pop()
                if kind == "group":
                    for _ in range(value):
                        if stack:
                            stack.pop()
            statement = []
        elif character == ";":
            body = "".join(statement)
            analyze(body, " ".join(body.split()).startswith('extern "C"'))
            statement = []
        else:
            statement.append(character)
        index += 1
    return declarations


def compiled_sources(listing, skip):
    lines = [line.strip() for line in listing.read_text().splitlines() if line.strip()]
    root = pathlib.Path(lines[0])
    sources = []
    for line in lines[1:]:
        path = pathlib.Path(line)
        if not path.is_absolute():
            path = root / path
        if path.suffix in (".cpp", ".cc", ".c") and path.exists() and path.resolve() not in skip:
            sources.append(path)
    return sources


def defined_names(library, sources=None):
    names = set()
    if sources is None:
        sources = [path for path in library.rglob("*.cpp") if "tests" not in path.relative_to(library).parts]
    for path in sources:
        text = strip_comments(path.read_text(errors="ignore"))
        names.update(match.group(2) for match in DECLARATION.finditer(text))
    return names


def counterpart(variadic, candidates):
    name = variadic["name"]
    if name in COUNTERPART_OVERRIDES and COUNTERPART_OVERRIDES[name] in candidates:
        return candidates[COUNTERPART_OVERRIDES[name]]
    fixed = [parameter for parameter in variadic["parameters"] if not parameter.endswith("...")]
    for position in range(len(name) + 1):
        candidate = candidates.get(name[:position] + "v" + name[position:])
        if candidate is None or candidate["variadic"]:
            continue
        parameters = candidate["parameters"]
        if len(parameters) == len(fixed) + 1 and re.search(r"\b(VaList|GuestVaList|va_list)\b\s*\*", parameters[-1]):
            return candidate
    return None


def by_value_names(declaration):
    texts = [declaration["returns"]] + declaration["parameters"]
    names = set()
    for text in texts:
        if "*" in text or "&" in text:
            continue
        names.update(re.findall(r"[A-Za-z_]\w*", text))
    return names


def definition_headers(library, headers, used, declarations):
    forward = set()
    for header in used:
        text = strip_comments(pathlib.Path(header).read_text(errors="ignore"))
        forward.update(re.findall(r"\b(?:struct|class|union)\s+([A-Za-z_]\w*)\s*;", text))
    wanted = set()
    for declaration in declarations:
        wanted.update(forward & by_value_names(declaration))
    extra = set()
    if not wanted:
        return extra
    for header in headers:
        if str(header) in used:
            continue
        text = strip_comments(header.read_text(errors="ignore"))
        for name in wanted:
            if re.search(r"\b(?:struct|class|union)\s+" + re.escape(name) + r"\s*(?:final\s*)?[:{]", text):
                extra.add(str(header))
    return extra


def include_lines(headers, include_root):
    return [f'#include "{pathlib.Path(header).resolve().relative_to(include_root.resolve()).as_posix()}"' for header in sorted(headers)]


def probe_source(includes, declarations):
    lines = list(includes)
    lines += [
        "#include <type_traits>",
        "#include <typeinfo>",
        "",
        "namespace rx_probe {",
        "",
        "template <typename T>",
        "[[gnu::used, gnu::noinline]] T Probe(T value) {",
        '    __asm__ volatile("" : : "r"(&typeid(T)));',
        "    return value;",
        "}",
        "",
        "template <typename T>",
        "void One() {",
        "    using U = std::remove_cv_t<T>;",
        "    if constexpr (!std::is_reference_v<T> && (std::is_class_v<U> || std::is_union_v<U>)) {",
        "        if constexpr (sizeof(U) <= 16 && std::is_trivially_copyable_v<U> && std::is_trivially_destructible_v<U>) static_cast<void>(&Probe<U>);",
        "    }",
        "}",
        "",
        "template <typename R, typename... A>",
        "void Signature(R (*)(A...)) {",
        "    One<R>();",
        "    (One<A>(), ...);",
        "}",
        "",
        "template <typename R, typename... A>",
        "void Signature(R (*)(A..., ...)) {",
        "    One<R>();",
        "    (One<A>(), ...);",
        "}",
        "",
        "template <typename R, typename... A>",
        "void Signature(R (*)(A...) noexcept) {",
        "    One<R>();",
        "    (One<A>(), ...);",
        "}",
        "",
        "[[gnu::used]] void All() {",
    ]
    lines += [f"    Signature(&{declaration['qualified']});" for declaration in declarations]
    lines += ["}", "", "}", ""]
    return "\n".join(lines)


IR_DEFINE = re.compile(r"^define\s+(.*?)\s+@(_ZN8rx_probe5Probe\w*)\(")


def ir_class(element):
    element = element.strip()
    if re.fullmatch(r"i\d+", element) or element == "ptr":
        return "Integer"
    if element in ("double", "float", "half") or re.fullmatch(r"<\d+ x (float|double|half|i\d+)>", element):
        return "Sse"
    return None


def classify_ir(text):
    classes = {}
    lines = text.split("\n")
    for index, line in enumerate(lines):
        match = IR_DEFINE.match(line)
        if not match:
            continue
        body = []
        for following in lines[index + 1:]:
            if following.startswith("}"):
                break
            body.append(following)
        typeinfo = re.search(r"@_ZTI(\w+)", "\n".join(body))
        if not typeinfo:
            continue
        signature = match.group(1).split()
        returns = match.group(1)
        brace = returns.find("{")
        if brace >= 0:
            parts = [ir_class(element) for element in returns[brace + 1:returns.rfind("}")].split(",")]
        else:
            vector = re.search(r"<[^>]*>\s*$", returns)
            parts = [ir_class(vector.group(0) if vector else signature[-1])]
        if any(part is None for part in parts) or len(parts) > 2:
            continue
        classes[typeinfo.group(1)] = (parts + ["None"])[:2]
    return classes


def probe_classes(command, source, work):
    work.mkdir(parents=True, exist_ok=True)
    cpp = work / "probe.cpp"
    ll = work / "probe.ll"
    cpp.write_text(source)
    result = subprocess.run(shlex.split(command) + ["-S", "-emit-llvm", "-O0", "-w", "-o", str(ll), str(cpp)], capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError("the x86-64 probe did not compile:\n" + result.stderr[-4000:])
    return classify_ir(ll.read_text(errors="ignore"))


def generate(library, include_root, probe_command=None, work=None, sources=None):
    headers = sorted(path for path in library.rglob("*") if path.suffix in (".hpp", ".h") and "tests" not in path.relative_to(library).parts)
    defined = defined_names(library, sources)
    declarations = {}
    for header in headers:
        for declaration in scan_declarations(header.read_text(errors="ignore"), header):
            if declaration["name"] in defined:
                declarations.setdefault(declaration["qualified"], declaration)
    by_name = {declaration["name"]: declaration for declaration in declarations.values()}
    used_headers = {declaration["header"] for declaration in declarations.values()}
    used_headers |= definition_headers(library, headers, used_headers, declarations.values())
    includes = include_lines(used_headers, include_root)
    classes = {}
    if probe_command and declarations:
        classes = probe_classes(probe_command, probe_source(includes, [declarations[name] for name in sorted(declarations)]), work or pathlib.Path("."))
    lines = list(includes)
    lines.append('#include "rx/Bridge.hpp"')
    lines.append("")
    lines.append("namespace {")
    lines.append("")
    if classes:
        lines.append("const rx::AggregateClass rxAggregateClasses[] = {")
        for name in sorted(classes):
            first, second = classes[name]
            lines.append(f'    {{"{name}", rx::ArgumentClass::{first}, rx::ArgumentClass::{second}}},')
        lines.append("};")
        lines.append("")
    lines.append("[[maybe_unused]] const bool rxBridgesRegistered = [] {")
    if classes:
        lines.append("    rx::RegisterAggregateClasses(rxAggregateClasses, sizeof(rxAggregateClasses) / sizeof(rxAggregateClasses[0]));")
    counts = {"typed": 0, "variadic_counterpart": 0, "variadic_forward": 0}
    for qualified in sorted(declarations):
        declaration = declarations[qualified]
        if declaration["variadic"]:
            match = counterpart(declaration, by_name)
            if match is not None:
                lines.append(f"    rx::RegisterVariadicBridge<&{match['qualified']}>(reinterpret_cast<std::uint64_t>(&{qualified}));")
                counts["variadic_counterpart"] += 1
            else:
                lines.append(f"    rx::RegisterVariadicForward<&{qualified}>();")
                counts["variadic_forward"] += 1
        else:
            lines.append(f"    rx::RegisterBridge<&{qualified}>();")
            counts["typed"] += 1
    lines.append("    return true;")
    lines.append("}();")
    lines.append("")
    lines.append("}")
    lines.append("")
    undeclared = sorted(defined - set(by_name))
    counts["classified_structs"] = len(classes)
    return "\n".join(lines), counts, undeclared


def main():
    parser = argparse.ArgumentParser(description="Generate rx bridge registrations for an AnyPS5 library")
    parser.add_argument("--library", type=pathlib.Path, required=True, help="library source directory, for example core/libs/prx/libSceAudioOut")
    parser.add_argument("--include-root", type=pathlib.Path, required=True, help="directory the library's headers are included relative to")
    parser.add_argument("--output", type=pathlib.Path, help="generated C++ file")
    parser.add_argument("--report", type=pathlib.Path, help="JSON report of the counts and of exports with no header declaration")
    parser.add_argument("--probe-command", help="compiler command line that builds the library's headers for x86-64, used to classify structs passed by value")
    parser.add_argument("--work", type=pathlib.Path, help="directory for the probe's files")
    parser.add_argument("--sources", type=pathlib.Path, help="file whose first line is the library's source directory and whose other lines are the sources it compiles; exports are only bridged when one of them defines them")
    arguments = parser.parse_args()
    sources = None
    if arguments.sources:
        skip = {arguments.output.resolve()} if arguments.output else set()
        sources = compiled_sources(arguments.sources, skip)
    source, counts, undeclared = generate(arguments.library, arguments.include_root, arguments.probe_command, arguments.work, sources)
    if arguments.output:
        arguments.output.parent.mkdir(parents=True, exist_ok=True)
        if not arguments.output.exists() or arguments.output.read_text() != source:
            arguments.output.write_text(source)
    if arguments.report:
        arguments.report.parent.mkdir(parents=True, exist_ok=True)
        arguments.report.write_text(json.dumps({"library": arguments.library.name, **counts, "undeclared": undeclared}, indent=2) + "\n")
    if not arguments.output and not arguments.report:
        sys.stdout.write(source)
    return 0


if __name__ == "__main__":
    sys.exit(main())
