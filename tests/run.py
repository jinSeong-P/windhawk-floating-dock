"""Run the portable production policies and the preset checks without loading Windhawk."""

import os
import subprocess
import tempfile
from pathlib import Path

from check_presets import ROOT, check_presets


def extract_policy(filename):
    path = ROOT / "mods" / filename
    lines = path.read_text(encoding="utf-8").splitlines()
    begin = "// BEGIN PORTABLE POLICY"
    end = "// END PORTABLE POLICY"
    if lines.count(begin) != 1 or lines.count(end) != 1:
        raise ValueError(f"{filename}: expected one portable policy block")
    first = lines.index(begin) + 1
    last = lines.index(end)
    if first >= last:
        raise ValueError(f"{filename}: empty or misordered policy block")
    return f'#line {first + 1} "{filename}"\n' + "\n".join(lines[first:last]) + "\n"


def main():
    check_presets()
    compiler = os.environ.get("CXX")
    windhawk = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Windhawk"
    clang = windhawk / "Compiler" / "bin" / "clang++.exe"
    if os.name == "nt" and not compiler and clang.is_file():
        # Windhawk defaults to i686 and shared runtimes from the host process.
        toolchain = [str(clang), "-target", "x86_64-w64-mingw32", "-static"]
    else:
        toolchain = [compiler or "g++"]
    with tempfile.TemporaryDirectory(prefix="dock-tests-") as directory:
        build = Path(directory)
        header = build / "policies.h"
        header.write_text(
            extract_policy("floating-dock-helpers.wh.cpp")
            + extract_policy("taskbar-autohide-motion.wh.cpp"),
            encoding="utf-8",
        )
        program = build / ("regression.exe" if os.name == "nt" else "regression")
        command = [
            *toolchain, "-std=c++17", "-Wall", "-Wextra", "-Werror",
            "-I", str(build), str(ROOT / "tests" / "regression.cpp"), "-o", str(program),
        ]
        subprocess.run(command, check=True)
        subprocess.run([str(program)], check=True)


if __name__ == "__main__":
    main()
