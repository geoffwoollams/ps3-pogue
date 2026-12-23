"""Makes texts.inc from RPCS3's list of texts, which is written for Qt: texts.py localized_emu.h > texts.inc"""
import re
import sys

source = open(sys.argv[1], encoding="utf-8").read()
for name, text in re.findall(r'case localized_string_id::(\w+): return (?:tr\()?("(?:[^"\\]|\\.)*")', source):
    print(f"case localized_string_id::{name}: return {text};")
