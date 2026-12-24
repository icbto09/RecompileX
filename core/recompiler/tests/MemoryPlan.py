import re
import subprocess
import sys
import tempfile
from pathlib import Path

rx, library, plans = sys.argv[1], sys.argv[2], Path(sys.argv[3])
symbols = {name: int(address, 16) for address, name in re.findall(r"^([0-9a-f]+) \w (\w+)$", subprocess.run(["nm", library], capture_output=True, text=True, check=True).stdout, re.M)}


def run(directory, *options):
    return subprocess.run([rx, library, "--output-dir", directory, "--parts", "3", *options], capture_output=True, text=True)


def translate(directory, *options):
    result = run(directory, *options)
    assert result.returncode == 0, result.stderr
    return {path.name: path.read_text() for path in directory.iterdir()}, result.stdout


def body(files, name):
    source = "".join(text for file, text in files.items() if file.startswith("Part"))
    return re.search(rf"^void F_{symbols[name]:x}\(rx::GuestContext\* ctx\) \{{\n(.*?)^\}}\n", source, re.M | re.S).group(1)


with tempfile.TemporaryDirectory() as work:
    work = Path(work)

    def plan(*lines):
        path = work / "plan.txt"
        path.write_text("\n".join(("title TEST00001", *lines)) + "\n")
        return "--memory-plan", path

    base, size, short, flag = (f"{symbols[name]:#x}" for name in ("rx_plan_base", "rx_plan_size", "rx_plan_short", "rx_plan_flag"))
    plain, _ = translate(work / "plain")
    moved, output = translate(work / "moved", *plan(f"{base} 0x2000000000 0x7500000000", "", f"{size} 0x1c00000000 0x300000000"))
    before, after = body(plain, "rx_plan_area"), body(moved, "rx_plan_area")
    assert before.count("0x2000000000ull") == 2 and before.count("0x1c00000000ull") == 1
    assert after == before.replace("0x2000000000ull", "0x7500000000ull", 1).replace("0x1c00000000ull", "0x0300000000ull")
    assert body(plain, "rx_plan_flags") == body(moved, "rx_plan_flags"), "the same value elsewhere stays"
    assert {name: len(text) for name, text in moved.items()} == {name: len(text) for name, text in plain.items()}, "file names and sizes stay, so the split stays"
    assert f"changed the constant at {base} to 0x7500000000" in output and f"changed the constant at {size} to 0x300000000" in output

    for lines, reason in (((f"{base} 0x2000000000 0x7500000000", f"{size} 0x1d00000000 0x300000000"), "loads 0x1c00000000, not 0x1d00000000"),
                          ((f"{base} 0x2000000000 0x7500000000", f"{short} 0x20000000 0x10000000"), "is not a 64-bit constant load"),
                          (("0x10 0x2000000000 0x7500000000",), "is not a 64-bit constant load")):
        other, output = translate(work / "other", *plan(*lines))
        assert other == plain and "memory plan not used" in output and reason in output, output

    for lines, reason in ((("0x10 0x20",), "are needed"), (("0x10 0x20 30",), "hexadecimal"), (("0x10 0x20 0x3g",), "not a 64-bit number"),
                          (("0x10 0x20 0x11111111111111111",), "not a 64-bit number"), (("0x10 0x20 0x300",), "more digits"),
                          (("0x10 0x20 0x30", "0x10 0x20 0x30"), "listed twice"), (("title TEST00002",), "one title"), ((), "changes nothing")):
        result = run(work / "bad", *plan(*lines))
        assert result.returncode == 1 and reason in result.stderr, (lines, result.stderr)

    result = run(work / "bad", *plan(f"{symbols['rx_plan_overlap'] + 8:#x} 0xb948 0x1"))
    assert result.returncode == 1 and "was not translated" in result.stderr, "bytes that only look like an instruction"

    for path in sorted(plans.glob("*.txt")):
        (work / "plan.txt").write_text(path.read_text())
        result = run(work / "shipped", "--memory-plan", work / "plan.txt")
        assert result.returncode == 0 and "memory plan not used" in result.stdout, (path.name, result.stderr)
        assert path.read_text().split()[:2] == ["title", path.stem], path.name
print("ok memory plan")
