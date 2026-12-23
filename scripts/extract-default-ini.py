#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Extract the default TT3VR.ini text embedded in src/vr/vr_config.cpp (kDefaultVrIni)."""
import re, sys, pathlib
root = pathlib.Path(__file__).resolve().parent.parent
src = (root / "src/vr/vr_config.cpp").read_text(encoding="utf-8")
start = src.index("kDefaultVrIni")
end = src.index(";", src.index("OverrideStick", src.index("[Steering]", start)))
out = []
for line in src[start:end].splitlines()[1:]:
    m = re.search(r'"(.*)"\s*$', line.strip())
    if not m:
        continue
    s = m.group(1)
    s = re.sub(r'\\(.)', lambda k: {"r": "\r", "n": "\n", '"': '"', "\\": "\\", "t": "\t"}.get(k.group(1), k.group(1)), s)
    out.append(s)
text = "".join(out)
if "[VR]" not in text or "[Controller]" not in text:
    sys.exit("could not extract default ini")
pathlib.Path(sys.argv[1]).write_text(text, encoding="utf-8", newline="")
print(f"wrote {sys.argv[1]} ({len(text)} bytes)")
