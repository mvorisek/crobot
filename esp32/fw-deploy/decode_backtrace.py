#!/usr/bin/env python3
"""
Reads serial/log from stdin, parses PC addresses from 'Backtrace: 0x...' lines, and decodes them to human readable format.

Usage:
  cat serial.log | python3 decode_backtrace.py firmware.elf
"""

import binascii
import re
import subprocess
import sys
import threading
import traceback
import queue

from collections import deque
from collections.abc import Iterator
from typing import Final

# https://github.com/espressif/binutils-gdb/blob/esp-gdb-v17.1_20260402/binutils/addr2line.c
ADDR2LINE = "xtensa-esp-elf-addr2line"
ELF_PATH = sys.argv[1]

LAST_N_LINES_ON_EXCEPTION = 50

class ParsedThreadLine:
    HEX_WITHOUT_0X_REGEX: Final[str] = re.compile(r"(?<!\w)[0-9a-fA-F]+(?!\w)")
    HEX_WITH_0X_REGEX: Final[str] = re.compile(rf"(?<!\w)0[xX][0-9a-fA-F]+(?!\w)")

    LINE_REGEX: Final[str] = re.compile(rf"((?=\w\w\w\w\w\w\w\w ){HEX_WITHOUT_0X_REGEX.pattern}) (\d+) (.*)")

    RESET_LINE_REGEX: Final[str] = re.compile(rf"rst:({HEX_WITH_0X_REGEX.pattern}) \(([^()]+)\),boot:0x13 \(SPI_FAST_FLASH_BOOT\)")

    threadLineNum: int
    prevLineCrc: int
    threadNum: int
    line: str

    def __init__(self, line: str):
        lineMatch = self.LINE_REGEX.fullmatch(line)
        assert lineMatch is not None

        v = int(lineMatch.group(1), 16)
        self.threadLineNum = v >> 16
        self.prevLineCrc = v & 0xffff
        self.threadNum = int(lineMatch.group(2))
        self.line = lineMatch.group(3)

        assert self.threadLineNum > 0 and self.threadLineNum <= 0xffff
        assert self.threadNum > 0 and self.threadNum <= 0xffffffff

class ParsedBacktraceFrame:
    pc: int
    sp: int | None

    def __init__(self, pc: int, sp: int | None):
        self.pc = pc
        self.sp = sp

class ParsedBacktrace:
    FRAME_REGEX: Final[str] = re.compile(rf"({ParsedThreadLine.HEX_WITHOUT_0X_REGEX.pattern}|{ParsedThreadLine.HEX_WITH_0X_REGEX.pattern})(?::({ParsedThreadLine.HEX_WITH_0X_REGEX.pattern}))?")
    LINE_REGEX: Final[str] = re.compile(rf"Backtrace:((?: {FRAME_REGEX.pattern})+)(?:\|<-(CORRUPTED|CONTINUES))?")

    frames: list[ParsedBacktraceFrame]
    isCorrupted: bool = False
    isLimited: bool = False

    def __init__(self, line: str):
        lineMatch = self.LINE_REGEX.fullmatch(line)
        assert lineMatch is not None

        self.frames = []
        for frameMatch in self.FRAME_REGEX.findall(lineMatch.group(1)):
            self.frames.append(ParsedBacktraceFrame(int(frameMatch[0], 16), int(frameMatch[1], 16) if frameMatch[1] != "" else None))

        # https://github.com/espressif/esp-idf/blob/v6.1.1/components/esp_system/port/arch/xtensa/debug_helpers.c#L91
        if lineMatch.group(4) is not None:
            if lineMatch.group(4) == "CORRUPTED":
                self.isCorrupted = True
            else:
                assert lineMatch.group(4) == "CONTINUES"
                self.isLimited = True

class Addr2LineDecoder:
    PATH_SOURCE_ESPIDF_REGEX: Final[str] = re.compile(r"(?<= at )/opt/esp/idf/(.*?):(?=\d)")
    PATH_SOURCE_MICROPYTHON_REGEX: Final[str] = re.compile(r"(?<= at )/usr/local/app/micropython/(.*?):(?=\d)")

    process: subprocess.Popen = None
    cache: dict[int, str] = {}

    def createProcess(self) -> None:
        if self.process is None:
            cmd = [ADDR2LINE, "-aCfp", "-e", ELF_PATH]
            self.process = subprocess.Popen(
                cmd,
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                text=True,
                bufsize=1,
            )

        assert self.process.poll() is None
        assert self.process.stdin is not None
        assert self.process.stdout is not None

    def decodePcAddress(self, address: int) -> str:
        if address not in self.cache:
            try:
                self.createProcess()
                self.process.stdin.write(f"{hex(address)}\n")
                self.process.stdin.flush()

                line = self.process.stdout.readline()
                parts = [v.strip() for v in line.split(":", 1)]
                assert parts[0] == hex(address), f"\"{parts[0]}\" != \"{hex(address)}\""
                decoded = parts[1]

                decoded = self.PATH_SOURCE_ESPIDF_REGEX.sub(lambda m: "esp-idf/" + m.group(1) + "#L", decoded)
                decoded = self.PATH_SOURCE_MICROPYTHON_REGEX.sub(lambda m: "micropython/" + m.group(1) + "#L", decoded)

                self.cache[address] = decoded
            except Exception as e:
                self.cache[address] = f"[addr2line decode error: {type(e).__name__}: {e}]"
        return self.cache[address]

addr2LineDecoder = Addr2LineDecoder()

def decodeBacktraceToString(line: str) -> str:
    backtrace = ParsedBacktrace(line)
    res = ["Decoded backtrace:"]
    for i, frame in enumerate(backtrace.frames):
        res.append(f"  {(len(backtrace.frames) - i):4d}. {hex(frame.pc)} -> {addr2LineDecoder.decodePcAddress(frame.pc)}")
    return "\n".join(res)

def _tryDecodeAllBacktracesReplace(m: re.Match) -> str:
    try:
        return f"{m.group(0)}\n{decodeBacktraceToString(m.group(0))}\n"
    except Exception as e:
        return f"{m.group(0)}\n!! BACKTRACE DECODE FAILED:\n{"".join(traceback.format_exception(e, chain=False))}!!\n"

def tryDecodeAllBacktraces(line: str) -> str:
    return ParsedBacktrace.LINE_REGEX.sub(_tryDecodeAllBacktracesReplace, line).rstrip("\n")

def main() -> None:
    stdinQueue: queue.Queue[bytes] = queue.Queue()
    def _enqueueStdin() -> None:
        for line in sys.stdin.buffer:
            stdinQueue.put(line, block=False)
        stdinQueue.put(None, block=False)
    threading.Thread(target=_enqueueStdin, daemon=True).start()

    i = 0
    mp_call_detected = False

    lastNLines = deque(maxlen=LAST_N_LINES_ON_EXCEPTION)
    panicDetected = False
    lastLineRawWhenParsed = None
    lastLineNumByThread = {}
    for lineRaw in iter(stdinQueue.get, None):
        lineRaw = lineRaw.rstrip(b"\r\n")
        line = lineRaw.decode("utf-8", errors="replace")
        lastNLines.append(line)
        try:
            if ParsedThreadLine.LINE_REGEX.match(line) is None: # power-on, manual/wdt/panic reset...
                sys.stdout.write(tryDecodeAllBacktraces(line))
                sys.stdout.write("\n")

                if line == "Rebooting...": # https://github.com/espressif/esp-idf/blob/v6.1.1/components/esp_system/panic.c#L486
                    panicDetected = True
                elif ParsedThreadLine.RESET_LINE_REGEX.match(line) is not None:
                    if panicDetected:
                        raise Exception("Panic detected")
                    lastLineRawWhenParsed = None
                    lastLineNumByThread = {}
                    # uncomment to exit on any restart
                    # raise Exception("Restart detected")
            else:
                lineParsed = ParsedThreadLine(line)
                lastLineNumByThread[lineParsed.threadNum] = ((lastLineNumByThread[lineParsed.threadNum] if lastLineNumByThread[lineParsed.threadNum] < 0x7fff else 0) if lineParsed.threadNum in lastLineNumByThread else 0) + 1
                lastLineRawWhenParsedCrc = (binascii.crc32(lastLineRawWhenParsed) if lastLineRawWhenParsed is not None else 0) & 0xffff
                lastLineRawWhenParsed = lineRaw

                assert lineParsed.threadLineNum == lastLineNumByThread[lineParsed.threadNum], f"{lineParsed.threadLineNum} != {lastLineNumByThread[lineParsed.threadNum]}"
                assert lineParsed.prevLineCrc == lastLineRawWhenParsedCrc, f"\"{hex(lineParsed.prevLineCrc)}\" != \"{hex(lastLineRawWhenParsedCrc)}\""

                if mp_call_detected or lineParsed.line != "" and not lineParsed.line.startswith("[dwrap_") and not lineParsed.line.startswith("Backtrace: "):
                    sys.stdout.write(tryDecodeAllBacktraces(line))
                    sys.stdout.write("\n")
                    if mp_call_detected:
                        i = i + 1
                        if i > 20:
                            sys.exit(1)
                if 'network_wlan_make_new' in tryDecodeAllBacktraces(line):
                    mp_call_detected = True

                # TODO
        except Exception as e:
            sys.stdout.write("\n")
            sys.stdout.write("=" * 120)
            sys.stdout.write("\n")
            msg = f"==== last {LAST_N_LINES_ON_EXCEPTION} unfiltered lines before uncaught exception "
            sys.stdout.write(msg)
            sys.stdout.write("=" * (120 - len(msg)))
            sys.stdout.write("\n")
            sys.stdout.write("=" * 120)
            sys.stdout.write("\n")
            for line in lastNLines:
                sys.stdout.write(tryDecodeAllBacktraces(line))
                sys.stdout.write("\n")
            sys.stdout.write("=" * 120)
            sys.stdout.write("\n")
            raise
        # sys.stdout.flush()

if __name__ == "__main__":
    main()
