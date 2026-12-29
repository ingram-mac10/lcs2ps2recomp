#!/usr/bin/env python3
"""A file as a C array: embed.py FILE NAME OUT.h (launcher/CMakeLists.txt runs it)."""
import os
import sys

source, name, out = sys.argv[1:]
with open(source, "rb") as f:
    data = f.read()
lines = ["// Generated from %s by launcher/embed.py - do not edit." % os.path.basename(source), "#pragma once",
         "alignas(4) static const unsigned char %s[] = {" % name]
lines += ["    " + ",".join(map(str, data[i:i + 24])) + "," for i in range(0, len(data), 24)]
with open(out, "w", encoding="utf-8") as f:
    f.write("\n".join(lines + ["};", ""]))
