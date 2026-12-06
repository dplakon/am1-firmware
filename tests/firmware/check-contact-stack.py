"""Check contact stack frames in the actual ESP32-S3 ELF, not a desktop build.

This guards application frames; it cannot measure library call depth or replace
the hardware stack low-water diagnostics. Use the Xtensa toolchain's objdump.
"""
import argparse
import re
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--elf", required=True)
parser.add_argument("--objdump", required=True)
args = parser.parse_args()
listing = subprocess.check_output([args.objdump, "-d", "-C", args.elf], text=True)
frames = {}
for match in re.finditer(r"^[0-9a-f]+ <([^\n]+)>:\n[^\n]*\bentry\s+a1,\s*(0x[0-9a-f]+|[0-9]+)", listing, re.M):
    frames[match[1]] = int(match[2], 0)

# The original boot chain reserved 3,152 + 3,136 bytes before entering SD.
# Leave at least 6 KiB of the default 8 KiB stack for setup and library work.
begin = next((n for name, n in frames.items() if name.startswith("ContactBook::begin(")), None)
save = frames.get("ContactBook::save()")
apply = next((n for name, n in frames.items() if name.startswith("am1contacts::apply(")), None)
assert None not in (begin, save, apply), "Expected contact symbols missing; review the generated code"
load = frames.get("ContactBook::loadLatest()", 0)
independent = next((n for name, n in frames.items() if name.startswith("ContactBook::beginIndependent(")), 0)
boot = independent + begin + max(load, save)
assert boot <= 2048, f"Contact boot stack regression: {boot} bytes"
assert apply + save <= 2048, f"Contact sync stack regression: {apply} + {save} bytes"
assert save <= 512, f"Contact persistence stack regression: {save} bytes"
print(f"Contact application frames: boot {boot} bytes; sync {apply + save} bytes; save {save} bytes")
