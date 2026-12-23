#!/bin/bash
# Put what was changed in build/rpcs3 back into patches/0001-window-and-build.patch. Then scripts/prepare.sh gives the same again.
set -euo pipefail
cd "$(dirname "$0")/.."
new=$(mktemp)
trap 'rm -f "$new"' EXIT
git diff --no-index --no-renames upstream/rpcs3 build/rpcs3 -- > "$new" || [ $? = 1 ]
python3 -I - "$new" > patches/0001-window-and-build.patch <<'P'
import re, sys
# what scripts/prepare.sh makes itself
made = ("SPIRV/hex_float.h", "SPIRV/bitutils.h", "rpcs3/git-version.h")
for part in re.split(r"(?m)^(?=diff --git )", open(sys.argv[1], newline="").read()):
    head, at, rest = part.partition("\n@@")
    if part and not head.split("\n")[0].endswith(made):
        sys.stdout.write(re.sub(r"([ab])/(?:upstream|build)/rpcs3/", r"\1/", head) + at + rest)
P
