#!/usr/bin/env python3
"""
Reads serial/log from stdin, parses PC addresses from 'Backtrace: 0x...' lines, and decodes them to human readable format.

Usage:
  cat serial.log | python3 decode_backtrace.py firmware.elf
"""

import sys
import re
import subprocess

HEX_REGEX = re.compile(r"0x[0-9a-fA-F]++")
MALLOC_LINE_REGEX = re.compile(rf"\[(malloc|free|calloc|realloc)\] [^\n]+ (\d+) bytes \(ptr ({HEX_REGEX.pattern})\)")
BACKTRACE_ITEM_REGEX = re.compile(rf"({HEX_REGEX.pattern}):(?:{HEX_REGEX.pattern})")
BACKTRACE_LINE_REGEX = re.compile(rf"Backtrace:(?: (?:{BACKTRACE_ITEM_REGEX.pattern})+)+")

ADDR2LINE = "xtensa-esp-elf-addr2line"
ELF_PATH = sys.argv[1]
ADDR2LINE_CACHE = {}

def decodePcAddress(address: int) -> str:
    if address not in ADDR2LINE_CACHE:
        try:
            cmd = [ADDR2LINE, "-aCfp", "-e", ELF_PATH, hex(address)]
            res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            lines = res.stdout.strip().splitlines()
            assert(len(lines) == 1), f"{len(lines)} lines != 1"
            parts = [v.strip() for v in lines[0].split(":", 1)]
            assert(parts[0] == hex(address)), f"\"({parts[0]}\" != \"{hex(address)}\""
            ADDR2LINE_CACHE[int(parts[0], 16)] = parts[1]
        except Exception as e:
            ADDR2LINE_CACHE[address] = f"[decode error: {type(e).__name__}: {e}]"
    return ADDR2LINE_CACHE[address]

def main() -> None:
    prevMallocLine = False
    for line in sys.stdin:
        if MALLOC_LINE_REGEX.fullmatch(line.strip()):
            assert(prevMallocLine == False), "unexpected malloc line"
            prevMallocLine = line.strip()
        elif prevMallocLine != False:
            # https://github.com/espressif/esp-idf/blob/v5.5.6/components/esp_system/port/arch/xtensa/debug_helpers.c#L71
            if line.strip() == "":
                pass
            elif "Backtrace: " in line:
                print(prevMallocLine)
                prevMallocLine = False
                print("Backtrace:")
                assert(BACKTRACE_LINE_REGEX.fullmatch(line.strip())), "unexpected backtrace format"
                pcAddresses = [int(v, 16) for v in BACKTRACE_ITEM_REGEX.findall(line)]
                for pcAddress in pcAddresses:
                    decoded = decodePcAddress(pcAddress)
                    print(f"    {hex(pcAddress)} -> {decoded}")
            else:
                assert(False), "backtrace line expected"
        else:
            sys.stdout.write(line)
        sys.stdout.flush()

if __name__ == "__main__":
    main()
