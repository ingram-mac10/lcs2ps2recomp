#!/usr/bin/env python3
"""render/d3d11/ui.hlsl -> render/compiled/spirv (committed, so building the launcher needs no shader compiler). Run it
after changing the shader; it needs glslangValidator (package glslang-tools).

    python3 launcher/compile_shaders.py
"""
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import hlsl_spirv  # noqa: E402

glslang = shutil.which("glslangValidator") or sys.exit("error: glslangValidator not found (sudo apt install glslang-tools)")
source = os.path.join(HERE, "render", "d3d11", "ui.hlsl")
with tempfile.TemporaryDirectory() as work:
    for stage, name in (("vert", "vs"), ("frag", "ps")):
        words = hlsl_spirv.compile_spirv(glslang, stage, name + "_main", [], source, "vulkan1.1", work)
        path = os.path.join(HERE, "render", "compiled", "spirv", "ui_%s.spv" % name)
        with open(path, "wb") as f:
            f.write(b"".join(w.to_bytes(4, "little") for w in words))
        print(path, len(words) * 4, "bytes")
