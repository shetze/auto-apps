#!/usr/bin/env python3
"""Require a standalone success marker in a captured Jumpstarter log.

Serial login shells may emit bracketed-paste mode transitions next to a
marker. Ignore those exact control sequences only at line boundaries; never
accept command echoes, prompt text, substrings or a failed transport as success.
"""
import argparse
from pathlib import Path
import re
import sys

MARKERS = {
    'flash': b'AUTO_APPS_CI_FLASHED',
    'validation': b'AUTO_APPS_CI_VALIDATION_PASSED',
}
PASTE = rb'\x1b\[\?2004[hl]'


def has_marker(contents, phase):
    expected = MARKERS[phase]
    # Strip CRLF terminators, not arbitrary terminal control characters.
    pattern = re.compile(rb'(?:' + PASTE + rb')*' + re.escape(expected) + rb'(?:' + PASTE + rb')*')
    return any(pattern.fullmatch(line.rstrip(b'\r')) is not None
               for line in contents.split(b'\n'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('phase', choices=MARKERS)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    try:
        matched = has_marker(args.log.read_bytes(), args.phase)
    except OSError as exc:
        print(f'CI: cannot read {args.phase} log: {exc}', file=sys.stderr)
        return 1
    if not matched:
        print(f'CI: missing standalone {MARKERS[args.phase].decode()} in {args.log}', file=sys.stderr)
        return 1
    print(f'CI: verified standalone {MARKERS[args.phase].decode()} marker', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
