#!/usr/bin/env python3
"""Compiles the Vulkan shaders (Engine/RT/shaders/*.comp) to SPIR-V headers beside them, checked in (GFX-9).

    python tools/make_spirv.py          compile (needs glslang: BDG_GLSLANG or C:/GameProjects/tools-dl)
    python tools/make_spirv.py --check  every header was made from the source as it is now (no compiler needed)
"""
import glob, hashlib, os, struct, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHADERS = os.path.join(ROOT, "Engine", "RT", "shaders")
GLSLANG = os.environ.get("BDG_GLSLANG", r"C:\GameProjects\tools-dl\glslang-16.7.0\x\bin\glslang.exe")


def source_hash(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read().replace(b"\r\n", b"\n")).hexdigest()


def main():
    check = "--check" in sys.argv
    bad = 0
    for src in sorted(glob.glob(os.path.join(SHADERS, "*.comp"))):
        name = os.path.splitext(os.path.basename(src))[0]
        out = src[: -len(".comp")] + ".spv.h"
        mark = "// source sha256 " + source_hash(src)
        if check:
            have = open(out, encoding="utf-8").read() if os.path.exists(out) else ""
            if mark not in have:
                print(f"out of date: {os.path.relpath(out, ROOT)} (run python tools/make_spirv.py)")
                bad += 1
            continue
        with tempfile.TemporaryDirectory() as tmp:
            spv = os.path.join(tmp, name + ".spv")
            subprocess.run([GLSLANG, "-V", "--target-env", "vulkan1.2", src, "-o", spv], check=True)
            data = open(spv, "rb").read()
        words = struct.unpack(f"<{len(data) // 4}I", data)
        lines = [", ".join(f"0x{w:08x}" for w in words[i : i + 8]) + "," for i in range(0, len(words), 8)]
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            f.write(f"// Made by tools/make_spirv.py from {name}.comp. Do not edit.\n{mark}\n#pragma once\n#include <cstdint>\n")
            f.write(f"inline constexpr uint32_t kSpirv_{name}[] = {{\n  " + "\n  ".join(lines) + "\n};\n")
        print(os.path.relpath(out, ROOT), len(words), "words")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
