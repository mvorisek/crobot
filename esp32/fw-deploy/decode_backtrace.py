#!/usr/bin/env python3
"""
Reads serial/log from stdin, parses PC addresses from 'Backtrace: 0x...' lines, and decodes them to human readable format.

Usage:
  cat serial.log | python3 decode_backtrace.py firmware.elf
"""

import sys
import re
import subprocess

# https://github.com/espressif/binutils-gdb/blob/esp-gdb-v17.1_20260402/binutils/addr2line.c
ADDR2LINE = "xtensa-esp-elf-addr2line"
ELF_PATH = sys.argv[1]

HEX_WITHOUT_0X_REGEX = re.compile(r"[0-9a-fA-F]++")
HEX_REGEX = re.compile(rf"0x{HEX_WITHOUT_0X_REGEX.pattern}")
MALLOC_LINE_REGEX = re.compile(
    r"\[(malloc|free|calloc|realloc)\]"
    r" (alloc|free|realloc|error):"
    r" (\d+)(?: -> (\d+))? bytes(?: requested)?"
    rf" \((?:ptr ({HEX_REGEX.pattern})(?: -> ({HEX_REGEX.pattern}))?, )?#(\d+)\)"
)
BACKTRACE_ITEM_REGEX = re.compile(rf"({HEX_WITHOUT_0X_REGEX.pattern})")
BACKTRACE_LINE_REGEX = re.compile(rf"Backtrace:((?: {BACKTRACE_ITEM_REGEX.pattern})+)")

PATH_SOURCE_ESPIDF_REGEX = re.compile(r"(?<= at )/opt/esp/idf/(.*?):(?=\d)")
PATH_SOURCE_MICROPYTHON_REGEX = re.compile(r"(?<= at )/usr/local/app/micropython/(.*?):(?=\d)")

ADDR2LINE_PROC = None
ADDR2LINE_CACHE = {}

def getAddr2lineProcess() -> subprocess.Popen:
    global ADDR2LINE_PROC
    if ADDR2LINE_PROC is None:
        cmd = [ADDR2LINE, "-aCfp", "-e", ELF_PATH]
        ADDR2LINE_PROC = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            bufsize=1,
        )
    assert ADDR2LINE_PROC.poll() is None
    assert ADDR2LINE_PROC.stdin is not None
    assert ADDR2LINE_PROC.stdout is not None
    return ADDR2LINE_PROC

def decodePcAddress(address: int) -> str:
    if address not in ADDR2LINE_CACHE:
        try:
            proc = getAddr2lineProcess()
            proc.stdin.write(f"{hex(address)}\n")
            proc.stdin.flush()

            line = proc.stdout.readline()
            parts = [v.strip() for v in line.split(":", 1)]
            assert(parts[0] == hex(address)), f"\"{parts[0]}\" != \"{hex(address)}\""
            decoded = parts[1]

            decoded = PATH_SOURCE_ESPIDF_REGEX.sub(lambda m: "esp-idf/" + m.group(1) + "#L", decoded)
            decoded = PATH_SOURCE_MICROPYTHON_REGEX.sub(lambda m: "micropython/" + m.group(1) + "#L", decoded)

            ADDR2LINE_CACHE[address] = decoded
        except Exception as e:
            ADDR2LINE_CACHE[address] = f"[decode error: {type(e).__name__}: {e}]"
    return ADDR2LINE_CACHE[address]

def main() -> None:
    prevMallocLine = None
    nextPrintCounter = None
    for line in sys.stdin:
        try:
            match = MALLOC_LINE_REGEX.fullmatch(line.strip())
            if match:
                assert(prevMallocLine is None), "unexpected malloc line"
                prevMallocLine = line.strip()

                if nextPrintCounter is None:
                    nextPrintCounter = int(match.group(7))
                assert(int(match.group(7)) == nextPrintCounter), "unexpected print counter"
                nextPrintCounter = nextPrintCounter + 1
            elif prevMallocLine is not None:
                # https://github.com/espressif/esp-idf/blob/v5.5.6/components/esp_system/port/arch/xtensa/debug_helpers.c#L71
                if line.strip() == "":
                    pass
                elif "Backtrace: " in line:
                    print(prevMallocLine)
                    prevMallocLine = None
                    print("Backtrace:")
                    match = BACKTRACE_LINE_REGEX.fullmatch(line.strip())
                    assert(match), "unexpected backtrace format"
                    pcAddresses = [int(v, 16) for v in BACKTRACE_ITEM_REGEX.findall(match.group(1))]
                    for i, pcAddress in enumerate(pcAddresses):
                        decoded = decodePcAddress(pcAddress)
                        if i == 0:
                            assert(decoded.startswith("malloc_print_backtrace at ")), "unexpected top function"
                        else:
                            print(f"  {(len(pcAddresses) - i):4d}. {hex(pcAddress)} -> {decoded}")
                else:
                    assert(False), "backtrace line expected"
            else:
                sys.stdout.write(line)
        except Exception as e:
            sys.stdout.write(line)
            raise
        sys.stdout.flush()

if __name__ == "__main__":
    main()
