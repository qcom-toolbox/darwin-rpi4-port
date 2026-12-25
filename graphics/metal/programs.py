#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""programs.py SHADERS OUT < PROGRAMS: the compositor's fixed GPU programs as a C header (OUT/malum_programs.h).
SHADERS/link.py of ProjectMalum does the work, but it knows the checksums for V3D 7.1 only. Those for 4.2 are written to
OUT/programs.sha256; programs.sha256 beside this file has the ones that ran on the Pi 4, and another result is an error."""
import json, pathlib, sys

sys.path.insert(0, sys.argv[1])
import link

records, sums = [json.loads(line) for line in sys.stdin], {}
for record in records:
    for part in record.values():
        if isinstance(part, dict):
            program = dict(part)
            name = program.pop("name")
            sums[name] = link.digest(program)
out, known = pathlib.Path(sys.argv[2]), pathlib.Path(__file__).with_name("programs.sha256")
text = "".join("%s  %s\n" % (s, n) for n, s in sums.items())
(out / "programs.sha256").write_text(text)
if known.exists() and known.read_text().replace("\r", "") != text:
    sys.exit("the fixed programs differ from %s, compare %s" % (known, out / "programs.sha256"))
image = link.link(records, sums)
(out / "malum_programs.h").write_text("\n".join(link.header(image)) + "\n")
print("%d fixed programs, %d bytes" % (len(sums), 8 * len(image.words)))
